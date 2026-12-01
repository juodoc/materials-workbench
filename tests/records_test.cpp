#include <wb/model/reference_case.hpp>
#include <wb/model/study.hpp>

#include <concepts>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <type_traits>

namespace {
using namespace wb::model;

static_assert(!std::same_as<Snapshot, RestartImage> && Snapshot::schema != RestartImage::schema);
static_assert(std::is_const_v<AcceptedSnapshot::element_type>);

void check(bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}
template <class Action> void rejects(Action action, const char* message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

Snapshot fixture(const char* run, const char* frame, double time) {
    return {{RunId{run}, 7},
            Time::from_si(time),
            {GeometryId{frame}, {2, 1, 1}, {0.01, 0.01, 0.02}},
            {{1., 0.5}, {0.1, 0.4}, {10., 20.}}};
}

void paired_evidence() {
    auto a = fixture("baseline", "frame-a", 2), b = fixture("branch", "frame-b", 2.5);
    auto bookmark = paired_bookmark(a, b);
    bookmark.left.camera.position = {0.2, 0.1, 1.};
    bookmark.right.camera.parallel_scale = 1.75;
    bookmark.left.section = {{0.1, 0.2, 0.3}, {0, 1, 0}, true};
    bookmark.right.color_range = {10., 40.};
    bookmark.right.field = FieldKind::attenuation;
    bookmark.plot.left_steps.insert(bookmark.plot.left_steps.begin(), StepKey{a.key.run_id, 1});
    bookmark.plot.y_range = std::array{0.0, 0.6};
    bookmark.alignment = ClockAlignment::event;
    bookmark.event_name = "inspection";
    SampleRecord sample{SampleId{"probe"},
                        a.key,
                        a.time,
                        {a.grid.id, {0, 0, 0}, {0.01, 0.01, 0.02}},
                        {MaterialRevisionId{"optical-v1"}},
                        Volume::from_si(2e-6),
                        0.1,
                        0.0};
    sample.validate();
    bookmark.sample = sample.id;
    bookmark.validate();
    const Study study{
        "s",
        "Experiment",
        {a.key.run_id, b.key.run_id},
        {sample},
        {{"report", "Repeatability", {{"o", "Two readings", "Review", "Repeat", bookmark}}}}};
    const auto& saved = study.reports.at(0).observations.at(0).bookmark;
    check(saved.left.step == a.key && saved.right.step == b.key && saved.left.frame == a.grid.id &&
              saved.right.frame == b.grid.id && saved.left.camera.position[0] == 0.2 &&
              saved.right.camera.parallel_scale == 1.75 && saved.left.section.enabled &&
              saved.left.section.normal[1] == 1 && saved.right.color_range[1] == 40.0 &&
              saved.right.field == FieldKind::attenuation && saved.plot.left_steps.size() == 2 &&
              saved.plot.left_cursor == a.time && saved.plot.right_cursor == b.time &&
              saved.plot.y_range->at(1) == 0.6 && saved.sample == study.samples.at(0).id &&
              saved.event_name == "inspection" && study.samples.at(0).region.frame == a.grid.id,
          "paired scientific evidence lost a view, plot, frame, setting or sample");
    bookmark.plot.right_steps = bookmark.plot.left_steps;
    rejects([&] { bookmark.validate(); }, "wrong-run plot sources were accepted");
    sample.occupied_volume = Volume{};
    rejects([&] { sample.validate(); }, "empty support retained statistics");
    sample.mean.reset();
    sample.standard_deviation.reset();
    sample.missing_reason = "No occupied material";
    sample.validate();
}

void snapshot_and_restart() {
    auto current = fixture("run", "grid", 2);
    auto saved = publish_snapshot(current);
    current.fields.tracer[0] = 0.8;
    check(saved->fields.tracer[0] == 0.1, "accepted data changed when the producer changed");
    const RestartImage restart{saved->key, saved->time, "reference", 1, {std::byte{42}}};
    restart.validate();
    auto missing_payload = restart;
    missing_payload.payload.clear();
    rejects([&] { missing_payload.validate(); }, "missing solver state was accepted");
    current.fields.tracer[0] = std::numeric_limits<double>::quiet_NaN();
    rejects([&] { (void)publish_snapshot(current); }, "NaN tracer published");
    current.fields.tracer[0] = 0.1;
    current.fields.occupancy[0] = 1.001;
    rejects([&] { (void)publish_snapshot(current); }, "oversaturated cell published");
    current.fields.occupancy[0] = 1;
    current.fields.attenuation.pop_back();
    rejects([&] { (void)publish_snapshot(current); }, "short optical field published");
}

void scale_acquisition() {
    auto state = fixture("scale-run", "grid", 8);
    ScaleReading first{};
    first.physical = first.gross = first.displayed = Mass::from_si(1.25);
    first.acquired_at = first.observed_at = Time::from_si(2);
    ScaleReading stale = first;
    stale.physical = Mass::from_si(1.75);
    stale.observed_at = state.time;
    stale.status = ScaleStatus::stale;
    state.scale = stale;
    state.scale_history = {{ScaleEventKind::acquire, first}, {ScaleEventKind::freeze, stale}};
    auto published = publish_snapshot(state);
    const auto& reading = *published->scale;
    check(reading.acquired_at == Time::from_si(2) && reading.observed_at == Time::from_si(8) &&
              reading.gross == Mass::from_si(1.25) && reading.displayed == Mass::from_si(1.25) &&
              reading.physical == Mass::from_si(1.75) && reading.status == ScaleStatus::stale &&
              published->scale_history.size() == 2,
          "frozen acquisition or observation history was overwritten");
    state.scale->acquired_at = Time::from_si(9);
    rejects([&] { (void)publish_snapshot(state); }, "future acquisition time accepted");
}

void reference_metadata() {
    ReferenceSeries series{"reference",
                           "force",
                           "N",
                           {ReferenceRole::analytical, "affine bar"},
                           {{Time::from_si(0), 0., {}}, {Time::from_si(1), 1., {}}}};
    series.validate();
    series.points.back().standard_uncertainty = -1;
    rejects([&] { series.validate(); }, "negative measurement uncertainty accepted");
}
} // namespace

int main() {
    try {
        paired_evidence();
        snapshot_and_restart();
        scale_acquisition();
        reference_metadata();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}
