#include <wb/analysis/comparison.hpp>

#include <array>
#include <iostream>
#include <stdexcept>

namespace {
using namespace wb::analysis;
using namespace wb::model;

void require(bool check, const char* message) {
    if (!check)
        throw std::runtime_error(message);
}
template <class F> void reject(F&& operation) {
    try {
        operation();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error("Incompatible comparison input was accepted");
}
Time seconds(double t) {
    return Time::from_si(t);
}
Snapshot snapshot(const char* name, const char* frame, double t) {
    return {{RunId{name}, 7},
            seconds(t),
            {GeometryId{frame}, {3, 1, 1}, {1, 1, 1}},
            {{1.0, 0.5, 0.0}, {0.7, 0.2, 0.0}, {2, 1, 0}, {}}};
}
ComparisonSeries make_series(const char* name, double offset) {
    ComparisonSeries series{RunId{name}, "front", "m"};
    for (std::uint64_t i = 0; i < 4; ++i) {
        const double t = static_cast<double>(i);
        series.readings.push_back({{series.run, i}, seconds(t), 2.0 * t + offset});
    }
    return series;
}

void check_compatibility() {
    const auto a = snapshot("a", "tank", 0);
    auto b = snapshot("b", "independent", 0);
    const auto compare = [&] { (void)compare_fields(a, FieldKind::tracer, b, FieldKind::tracer); };
    reject(compare);
    const RegisteredFrames registered{a.grid.id, b.grid.id};
    require(compare_fields(a, FieldKind::tracer, b, FieldKind::tracer, {}, registered).grid ==
                a.grid,
            "Explicitly co-registered grids did not compare");
    b.grid.origin = {0.1, 0, 0};
    reject(
        [&] { (void)compare_fields(a, FieldKind::tracer, b, FieldKind::tracer, {}, registered); });
    b.grid = a.grid;
    reject([&] { (void)compare_fields(a, FieldKind::tracer, b, FieldKind::occupancy); });
    auto left = make_series("left", 0);
    auto right = make_series("right", 0);
    right.units = "s";
    reject([&] { (void)compare_series(left, right, {}); });
    right.units = "m";
    right.region = SampleRegion{a.grid.id, {0, 0, 0}, {1, 1, 1}};
    reject([&] { (void)compare_series(left, right, {}); });
}

void check_missing() {
    auto left = make_series("left", 0);
    auto right = make_series("right", 1);
    right.readings[1].value.reset();
    const std::array times{seconds(0),   seconds(0.5), seconds(1),
                           seconds(1.5), seconds(2),   seconds(4)};
    const auto result = compare_series(left, right, times);
    require(result[0].right_minus_left == 1 && !result[1].right_minus_left &&
                !result[2].right_minus_left && !result[3].right_minus_left &&
                result[4].right_minus_left == 1 && !result[5].right_minus_left &&
                result[5].right.source_steps.empty(),
            "Missing observation was interpolated, extrapolated or filled with zero");
    auto a = snapshot("a", "tank", 0), b = snapshot("b", "tank", 0);
    b.fields.tracer[0] = 0.2;
    const auto field = compare_fields(a, FieldKind::tracer, b, FieldKind::tracer);
    require(std::abs(*field.right_minus_left[0] + 0.5) < 1e-14 && !field.right_minus_left[1] &&
                !field.right_minus_left[2],
            "Field support or right-minus-left sign is wrong");
    const auto occupancy = compare_fields(a, FieldKind::occupancy, b, FieldKind::occupancy);
    require(occupancy.right_minus_left[2] == 0, "A measured zero occupancy was lost");
    const auto velocity = compare_fields(a, FieldKind::velocity, b, FieldKind::velocity);
    require(!velocity.right_minus_left[0], "Unavailable speed field became zero");
}

void check_statistics() {
    const std::array<std::optional<double>, 4> ensemble{2.0, std::nullopt, 4.0, 6.0};
    const auto summary = summarize_repeats(ensemble);
    require(summary.present == 3 && summary.missing == 1 && summary.mean == 4.0 &&
                summary.sample_standard_deviation == 2.0 && summary.minimum == 2.0 &&
                summary.maximum == 6.0,
            "Hand-calculated ensemble mean or n-1 spread differs");
    require(!summarize_repeats({}).mean &&
                !summarize_repeats(std::span(ensemble).first(1)).sample_standard_deviation,
            "Insufficient ensemble size must keep undefined statistics missing");
}

void check_event() {
    auto left = make_series("left", 0);
    auto right = make_series("right", 1);
    const std::array times{seconds(0.5), seconds(1)};
    const auto elapsed = compare_series(left, right, times);
    require(elapsed[0].right_minus_left == 1.0 && elapsed[1].right_minus_left == 1.0,
            "Elapsed-time difference did not match g(t)-f(t)");
    const ComparisonClock clock{"release", seconds(0), seconds(0.5)};
    const auto events = compare_series(left, right, times, clock);
    require(events[0].aligned_time == seconds(0.5) &&
                events[0].left.physical_time == seconds(0.5) &&
                events[0].right.physical_time == seconds(1.0) &&
                events[0].right_minus_left == 2.0 && events[0].left.source_steps.size() == 2 &&
                events[0].right.source_steps == std::vector{right.readings[1].step},
            "Event alignment lost real times, provenance or interpolated values");
    auto a = snapshot("a", "tank", 1), b = snapshot("b", "tank", 1.5);
    reject([&] { (void)compare_fields(a, FieldKind::tracer, b, FieldKind::tracer); });
    const auto fields = compare_fields(a, FieldKind::tracer, b, FieldKind::tracer, clock);
    require(fields.left_time == a.time && fields.right_time == b.time &&
                fields.left_step == a.key && fields.right_step == b.key,
            "Field provenance lost on event alignment");
    std::cout << "elapsed_difference=1 event_difference=2 physical_times_s=0.5,1 "
                 "interpolated_left_steps=2\n";
}
} // namespace

int main() {
    try {
        check_compatibility();
        check_missing();
        check_statistics();
        check_event();
        std::cout << "ensemble mean=4 sample_sd=2 present=3 missing=1\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
