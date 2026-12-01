#pragma once

#include <wb/model/snapshot.hpp>

#include <optional>
#include <span>
#include <string>
#include <vector>

namespace wb::analysis {

// Named origins in elapsed physical time. Empty name selects ordinary elapsed time.
struct ComparisonClock {
    std::string event{};
    model::Time left_origin{}, right_origin{};
    void validate() const;
};

// Explicitly declares two named frames as aliases of the same physical lattice.
// The comparator independently verifies shape, spacing, world origin and basis.
struct RegisteredFrames {
    model::GeometryId left, right;
};

struct FieldDifference {
    model::StepKey left_step, right_step;
    model::Time left_time, right_time;
    model::GridGeometry grid;
    model::FieldKind quantity;
    std::string units;
    std::vector<std::optional<double>> right_minus_left;
};
// Velocity selects speed magnitude. Occupancy compares whole-cell fractions.
// Other fields require a completely occupied cell on both sides.
[[nodiscard]] FieldDifference
compare_fields(const model::Snapshot& left, model::FieldKind left_quantity,
               const model::Snapshot& right, model::FieldKind right_quantity,
               const ComparisonClock& clock = {},
               const std::optional<RegisteredFrames>& registration = {});

struct SeriesReading {
    model::StepKey step;
    model::Time time;
    std::optional<double> value;
};
struct ComparisonSeries {
    model::RunId run;
    std::string quantity, units;
    std::optional<model::SampleRegion> region{};
    std::vector<SeriesReading> readings{};
};
struct AlignedReading {
    model::Time physical_time;
    std::optional<double> value;
    std::vector<model::StepKey> source_steps;
};
struct SeriesDifference {
    model::Time aligned_time;
    AlignedReading left, right;
    std::optional<double> right_minus_left;
};
[[nodiscard]] std::vector<SeriesDifference> compare_series(const ComparisonSeries& left,
                                                           const ComparisonSeries& right,
                                                           std::span<const model::Time> times,
                                                           const ComparisonClock& clock = {});

struct RepeatSummary {
    std::size_t present{}, missing{};
    std::optional<double> mean, sample_standard_deviation, minimum, maximum;
};
// Values represent one compatible quantity, sample support and comparison time.
[[nodiscard]] RepeatSummary summarize_repeats(std::span<const std::optional<double>> values);

} // namespace wb::analysis
