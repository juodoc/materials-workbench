#include <wb/simulation/run_stepper.hpp>

#include "reference_fields.hpp"
#include "restart_codec.hpp"
#include "stepper_state.hpp"
#include "tracer_transport.hpp"
#include "transfer.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace wb::simulation {
namespace {
using namespace model;

StepperState initialize(const RunSpec& spec) {
    validate_run(spec);
    if (spec.model == ModelKind::optical_cast)
        return {make_initial_tracer(spec), VirtualScale{}};
    ReferenceLiquid liquid;
    liquid.viscosity = spec.reference_viscosity.value();
    return {start_release_experiment(liquid, spec.geometry.shape[0]), VirtualScale{}};
}

void optical_fields(Snapshot& result, const RunSpec& spec, const FieldBlock& mixture) {
    const Time changeover = spec.solver.duration * 0.5;
    if (result.time <= changeover) {
        result.fields = mixture;
        for (const auto& c : spec.batch.components())
            result.inventory.components.push_back({c.material_id, c.mass, c.mass, {}, {}, {}});
        return;
    }
    const double progress = (result.time - changeover) / (spec.solver.duration - changeover);
    auto transfer =
        transfer_inventory(spec.geometry, mixture, spec.geometry,
                           spec.materials.front().density.value, progress, changeover, result.time);
    result.fields = std::move(transfer.cast);
    result.inventory = std::move(transfer.inventory);
    const auto plane = spec.geometry.shape[0] * spec.geometry.shape[1];
    for (std::size_t k = 0; k < spec.geometry.shape[2]; ++k) {
        const auto& entry = transfer.arrivals[k * plane];
        if (entry)
            result.observations.layers.push_back({k, entry->first, entry->last});
    }
}

void water_fields(Snapshot& result, const RunSpec& spec, const ReleaseExperiment& water) {
    const auto& grid = result.grid;
    const auto [columns, rows, levels] = grid.shape;
    const auto count = grid.cell_count();
    result.fields.occupancy.resize(count);
    result.fields.tracer.resize(count);
    result.fields.attenuation.resize(count, 0.0);
    result.fields.velocity.emplace(count);
    const auto& flow = water.flow;
    double upstream_m3{}, downstream_m3{};
    for (std::size_t i = 0; i < columns; ++i) {
        const double h = flow.depth_m[i];
        const double u = h > 0.0 ? flow.discharge_m2_s[i] / h : 0.0;
        const double dx = grid.spacing[0];
        const double upstream_width =
            std::clamp(flow.gate_x_m - static_cast<double>(i) * dx, 0.0, dx);
        upstream_m3 += h * upstream_width * flow.width_m;
        downstream_m3 += h * (dx - upstream_width) * flow.width_m;
        if (h > static_cast<double>(levels) * grid.spacing[2])
            throw std::runtime_error("Water surface exceeds the declared snapshot grid");
        for (std::size_t k = 0; k < levels; ++k) {
            const auto index = (k * rows) * columns + i;
            const double fill = std::clamp(h / grid.spacing[2] - static_cast<double>(k), 0.0, 1.0);
            result.fields.occupancy[index] = fill;
            if (fill > 0.0) {
                result.fields.tracer[index] = water.concentration[i];
                for (std::size_t d = 0; d < 3; ++d)
                    (*result.fields.velocity)[index][d] = grid.axes[0][d] * u;
            }
        }
    }
    const auto& component = spec.batch.components().front();
    const double rho = flow.liquid.density.si_value();
    result.inventory.components.push_back({component.material_id,
                                           component.mass,
                                           Mass::from_si(rho * upstream_m3),
                                           Mass::from_si(rho * downstream_m3),
                                           {},
                                           {}});
    for (const auto& point : water.front_history)
        result.observations.fronts.push_back({point.time, point.distance_from_gate});
    for (const auto& crossing : water.arrivals)
        if (crossing)
            result.observations.crossings.push_back(
                {crossing->distance_from_gate, crossing->last_before, crossing->first_at_or_after,
                 crossing->interpolated});
}

Snapshot physical_snapshot(const RunSpec& spec, const StepperState& state) {
    Snapshot result{{spec.id, state.accepted_step}, state.time, spec.geometry, {}};
    result.batch_revision = spec.batch.id();
    result.diagnostics.step_size = state.last_interval;
    if (const auto* optical = std::get_if<FieldBlock>(&state.fixture))
        optical_fields(result, spec, *optical);
    else
        water_fields(result, spec, std::get<ReleaseExperiment>(state.fixture));
    for (const auto& component : result.inventory.components) {
        const double error = std::abs((component.initial - component.accounted()).si_value());
        result.diagnostics.maximum_inventory_error =
            std::max(result.diagnostics.maximum_inventory_error, Mass::from_si(error));
    }
    return result;
}

Mass scale_load(const Snapshot& snapshot) {
    Mass load{};
    for (const auto& entry : snapshot.inventory.components)
        load = load + entry.vessel;
    return load;
}

void measure(StepperState& state, Mass physical, std::optional<ScaleEventKind> command,
             std::optional<Mass> reference) {
    if (reference && command != ScaleEventKind::reference_check)
        throw std::invalid_argument("A reference mass applies to reference checks only");
    if (!command) {
        state.scale.observe(physical, state.time);
        return;
    }
    switch (*command) {
    case ScaleEventKind::acquire: {
        const auto reading = state.scale.observe(physical, state.time);
        auto saved = state.scale.state();
        saved.history.push_back({*command, reading, {}});
        state.scale = VirtualScale(std::move(saved));
        break;
    }
    case ScaleEventKind::tare:
        state.scale.tare(physical, state.time);
        break;
    case ScaleEventKind::freeze:
        state.scale.freeze_reading(physical, state.time);
        break;
    case ScaleEventKind::recover:
        state.scale.recover(physical, state.time);
        break;
    case ScaleEventKind::reference_check: {
        const Mass mass = reference.value_or(Mass::from_si(1.0));
        state.scale.check_reference(mass, mass, state.time);
        break;
    }
    default:
        throw std::invalid_argument("Unknown virtual scale command");
    }
}

AcceptedSnapshot publish(Snapshot result, const VirtualScale& scale) {
    result.scale = scale.state().last;
    result.scale_history = scale.state().history;
    return publish_snapshot(std::move(result));
}

void increment_key(StepperState& state) {
    if (state.accepted_step == std::numeric_limits<std::uint64_t>::max())
        throw std::overflow_error("Accepted step counter overflow");
    ++state.accepted_step;
}
} // namespace

struct RunStepper::Impl {
    model::RunSpec spec;
    StepperState state;
    model::AcceptedSnapshot accepted;

    explicit Impl(model::RunSpec input) : spec(std::move(input)), state(initialize(spec)) {
        auto result = physical_snapshot(spec, state);
        measure(state, scale_load(result), model::ScaleEventKind::acquire, {});
        accepted = publish(std::move(result), state.scale);
    }
    model::AcceptedSnapshot commit(StepperState next,
                                   std::optional<model::ScaleEventKind> command = {},
                                   std::optional<model::Mass> reference = {}) {
        increment_key(next);
        auto result = physical_snapshot(spec, next);
        measure(next, scale_load(result), command, reference);
        auto valid = publish(std::move(result), next.scale);
        state = std::move(next);
        accepted = std::move(valid);
        return accepted;
    }
};

RunStepper::RunStepper(model::RunSpec spec) : impl_(std::make_unique<Impl>(std::move(spec))) {}
RunStepper::~RunStepper() = default;
RunStepper::RunStepper(RunStepper&&) noexcept = default;
RunStepper& RunStepper::operator=(RunStepper&&) noexcept = default;
const model::RunSpec& RunStepper::spec() const {
    return impl_->spec;
}
model::AcceptedSnapshot RunStepper::snapshot() const {
    return impl_->accepted;
}
model::SceneObservations RunStepper::observations() const {
    return impl_->accepted->observations;
}
bool RunStepper::finished() const {
    return impl_->state.time == impl_->spec.solver.duration;
}

model::AcceptedSnapshot RunStepper::advance(model::Time elapsed) {
    const double request = elapsed.si_value();
    if (!std::isfinite(request) || request <= 0)
        throw std::invalid_argument("Advance requires a positive finite elapsed time");
    if (finished())
        return snapshot();
    auto next = impl_->state;
    const auto& spec = impl_->spec;
    const auto remaining = spec.solver.duration - next.time;
    const auto target = elapsed >= remaining ? spec.solver.duration : next.time + elapsed;
    if (target <= next.time)
        throw std::invalid_argument("Elapsed time is below the current clock resolution");
    if (auto* mixture = std::get_if<model::FieldBlock>(&next.fixture)) {
        const auto end_mix = std::min(target, spec.solver.duration * 0.5);
        if (end_mix > next.time)
            (void)advance_tracer(spec, *mixture, end_mix - next.time);
    } else {
        auto& water = std::get<ReleaseExperiment>(next.fixture);
        while (water.flow.time_s < target.si_value())
            advance_release_experiment(water, std::min(spec.solver.maximum_step.si_value(),
                                                       target.si_value() - water.flow.time_s));
    }
    next.last_interval = target - next.time;
    next.time = target;
    return impl_->commit(std::move(next));
}

model::AcceptedSnapshot
RunStepper::apply_instrument_command(model::ScaleEventKind command,
                                     std::optional<model::Mass> expected_net) {
    auto next = impl_->state;
    next.last_interval = {};
    return impl_->commit(std::move(next), command, expected_net);
}

model::RestartImage RunStepper::checkpoint() const {
    return encode_restart(impl_->spec, impl_->state, impl_->accepted->inventory);
}

model::AcceptedSnapshot RunStepper::restore(const model::RestartImage& image) {
    auto decoded = decode_restart(impl_->spec, image);
    auto observation = physical_snapshot(impl_->spec, decoded.state);
    if (observation.inventory != decoded.inventory)
        throw std::invalid_argument("Reconstructed inventory differs from its checkpoint");
    auto accepted = publish(std::move(observation), decoded.state.scale);
    impl_->state = std::move(decoded.state);
    impl_->accepted = std::move(accepted);
    return impl_->accepted;
}
} // namespace wb::simulation
