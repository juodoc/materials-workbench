#include "../lib/session/src/snapshot_mailbox.hpp"
#include <chrono>
#include <future>
#include <iostream>
#include <stdexcept>
#include <wb/simulation/run_stepper.hpp>
using namespace wb;
using namespace std::chrono_literals;
namespace {
void require(bool pass, const char* message) {
    if (!pass)
        throw std::runtime_error(message);
}
model::AcceptedSnapshot demo(std::uint64_t i) {
    return model::publish_snapshot({{model::RunId{"mailbox"}, i},
                                    model::Time::from_si(static_cast<double>(i)),
                                    {model::GeometryId{"unit"}, {1, 1, 1}, {1, 1, 1}},
                                    {{1.0}, {0.25}, {10.0}}});
}
void check_mailbox() {
    session::SnapshotMailbox box;
    auto held = demo(0);
    box.publish(held);
    std::weak_ptr<const model::Snapshot> reclaimed;
    for (std::uint64_t i = 1; i <= 200; ++i) {
        auto next = demo(i);
        require(box.publish(next), "unexpected close");
        require(reclaimed.expired(), "old preview retained");
        reclaimed = next;
    }
    require(held->key.accepted_step == 0 && held->fields.tracer[0] == 0.25,
            "retained snapshot changed");
    require(box.take_latest()->key.accepted_step == 200 && !box.take_latest(),
            "preview mailbox not bounded");
    std::stop_source cancel;
    auto waiting = std::async(std::launch::async, [&] { return box.wait(cancel.get_token()); });
    cancel.request_stop();
    if (waiting.wait_for(2s) != std::future_status::ready) {
        box.close();
        throw std::runtime_error("wait not cancelled");
    }
    require(!waiting.get(), "cancel returned a value");
    {
        auto last = demo(202);
        reclaimed = last;
        box.publish(std::move(last));
    }
    box.close();
    require(reclaimed.expired() && !box.wait() && !box.publish(demo(203)), "shutdown ownership");
}
void check_stepper() {
    using model::Time;
    auto spec = model::make_optical_run(model::RunId{"stepper-optical"}, "verification-build");
    simulation::RunStepper worker(spec);
    const auto initial = worker.snapshot();
    const auto held_fields = initial->fields;
    require(initial->key.accepted_step == 0 && initial->scale &&
                initial->scale->physical.si_value() == 4.0,
            "Invalid initial step or physical scale load");
    const auto mixed = worker.advance(Time::from_si(0.4));
    require(mixed->fields.tracer != held_fields.tracer && initial->fields == held_fields,
            "New mixing step changed retained evidence or failed to move the tracer");
    const auto frozen = worker.apply_instrument_command(model::ScaleEventKind::freeze);
    require(frozen->time == mixed->time &&
                frozen->key.accepted_step == mixed->key.accepted_step + 1,
            "Instrument command lost its own accepted key");
    const auto poured = worker.advance(Time::from_si(0.4));
    require(poured->scale->status == model::ScaleStatus::stale &&
                poured->scale->acquired_at == mixed->time &&
                poured->scale->observed_at == poured->time &&
                poured->scale->physical < mixed->scale->physical &&
                !poured->observations.layers.empty(),
            "Frozen acquisition, live mass or transfer provenance was lost");
    bool failed = false;
    try {
        (void)worker.apply_instrument_command(model::ScaleEventKind::tare);
    } catch (const std::logic_error&) {
        failed = true;
    }
    require(failed && worker.snapshot() == poured,
            "Failed scale step partially published new state");
    failed = false;
    try {
        (void)worker.advance(Time::from_si(-0.1));
    } catch (const std::invalid_argument&) {
        failed = true;
    }
    require(failed && worker.snapshot() == poured, "Rejected advance changed the last valid step");
    (void)worker.apply_instrument_command(model::ScaleEventKind::recover);
    const auto final = worker.advance(Time::from_si(100));
    require(worker.finished() && final->time == spec.solver.duration &&
                worker.advance(Time::from_si(1.0)) == final &&
                !worker.observations().layers.empty(),
            "Finished run did not clamp to the final accepted state");
    simulation::RunStepper water(model::make_water_run(model::RunId{"stepper-water"},
                                                       "verification-build",
                                                       model::Viscosity::from_si(0.001), 100));
    const auto wet_start = water.snapshot();
    const auto wet = water.advance(Time::from_si(0.45));
    require(wet->fields.velocity && wet->fields != wet_start->fields &&
                wet->observations.fronts.size() > 2 && !wet->observations.crossings.empty() &&
                wet->scale->acquired_at == wet->time &&
                wet->diagnostics.maximum_inventory_error.si_value() < 1e-9,
            "Water lifecycle failed to bind computed fields, wet front, arrival, inventory or "
            "scale to one clock");
    std::cout << "stepper initial_key=" << initial->key.accepted_step
              << " cast_layers=" << final->observations.layers.size()
              << " water_front_samples=" << wet->observations.fronts.size()
              << " optical_time_s=" << final->time.si_value()
              << " water_time_s=" << wet->time.si_value() << '\n';
}
void refused(simulation::RunStepper& worker, const model::RestartImage& incompatible) {
    const auto before = worker.snapshot();
    const auto prior_image = worker.checkpoint();
    bool failed = false;
    try {
        (void)worker.restore(incompatible);
    } catch (const std::invalid_argument&) {
        failed = true;
    }
    require(failed && worker.snapshot() == before && worker.checkpoint() == prior_image,
            "Incompatible restart changed an accepted snapshot or its continuation state");
}

void check_restart(const model::RunSpec& spec) {
    using model::Time;
    simulation::RunStepper original(spec), restored(spec);
    (void)original.advance(Time::from_si(0.2));
    (void)original.apply_instrument_command(model::ScaleEventKind::freeze);
    const auto at_checkpoint = original.advance(Time::from_si(0.15));
    const auto image = original.checkpoint();
    const auto continued = restored.restore(image);
    require(*continued == *at_checkpoint && restored.checkpoint() == image &&
                continued->scale->status == model::ScaleStatus::stale &&
                continued->scale->acquired_at == Time::from_si(0.2) &&
                continued->scale->observed_at == continued->time,
            "Restored snapshot, frozen acquisition or exact checkpoint bytes differ");
    for (double interval : {0.11, 0.26, 0.05}) {
        const auto expected = original.advance(Time::from_si(interval));
        const auto actual = restored.advance(Time::from_si(interval));
        require(*expected == *actual && original.checkpoint() == restored.checkpoint(),
                "Restored working state diverged from uninterrupted evolution");
    }
    // This position is inside optical transfer and after an observed water crossing.
    simulation::RunStepper later(spec);
    const auto middle = original.checkpoint();
    require(*later.restore(middle) == *original.snapshot(),
            "Middle-of-process restoration lost scientific provenance");
    require(*later.advance(Time::from_si(50.0)) == *original.advance(Time::from_si(50.0)) &&
                later.checkpoint() == original.checkpoint(),
            "Final continuation differs after the second checkpoint");
    require(original.finished() && later.finished(), "Restored completion state diverged");
    auto wrong_version = image;
    ++wrong_version.solver_version;
    refused(restored, wrong_version);
    auto wrong_key = image;
    ++wrong_key.key.accepted_step;
    refused(restored, wrong_key);
    auto truncated = image;
    truncated.payload.pop_back();
    refused(restored, truncated);
    auto other_spec = spec;
    other_spec.build_fingerprint = "different-build";
    simulation::RunStepper other(other_spec);
    refused(other, image);
    if (spec.model == model::ModelKind::water_release) {
        auto altered = spec;
        altered.reference_viscosity = model::Viscosity::from_si(0.002);
        simulation::RunStepper different_viscosity(altered);
        refused(different_viscosity, image);
    } else {
        auto altered = spec;
        ++altered.initial.seed;
        simulation::RunStepper different_seed(altered);
        refused(different_seed, image);
    }
    std::cout << "restart=" << image.solver_id << " payload_bytes=" << image.payload.size()
              << " frozen_acquired_s=" << continued->scale->acquired_at.si_value()
              << " final_key=" << original.snapshot()->key.accepted_step
              << " exact_snapshots_and_payloads=true\n";
}
} // namespace
int main() {
    try {
        check_mailbox();
        check_stepper();
        check_restart(
            model::make_optical_run(model::RunId{"resume-optical"}, "verification-build"));
        check_restart(model::make_water_run(model::RunId{"resume-water"}, "verification-build",
                                            model::Viscosity::from_si(0.001), 100));
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
