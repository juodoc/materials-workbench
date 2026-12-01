#pragma once

#include <wb/model/reference_case.hpp>

#include <span>

namespace wb::analysis {

struct SampleValue {
    double coordinate, value;
};
struct ReferenceInterval {
    double coordinate, value, lower, upper;
    std::optional<double> standard_uncertainty{};
};
struct ErrorPoint {
    double coordinate, prediction, measurement, lower, upper, signed_error, interval_residual;
    std::optional<double> standard_uncertainty;
};
struct ErrorSummary {
    std::string case_id, quantity, coordinate_unit, value_unit;
    model::ReferenceProvenance provenance;
    std::vector<ErrorPoint> points;
    double mean_signed_error{}, rms_error{}, maximum_absolute_error{};
    double rms_interval_residual{}, maximum_interval_distance{};
};
// Linearly interpolate predictions at reference coordinates inside their inclusive support.
[[nodiscard]] ErrorSummary compare_reference(const model::ReferenceSeries& observations,
                                             const model::ReferenceSeries& predictions);
[[nodiscard]] ErrorSummary compare_reference(std::string case_id, std::string quantity,
                                             std::string coordinate_unit, std::string value_unit,
                                             model::ReferenceProvenance source,
                                             std::span<const ReferenceInterval> observations,
                                             std::span<const SampleValue> predictions);

enum class RefinementStatus { decreasing, nonconvergent, unresolved_precision };
struct RefinementSummary {
    RefinementStatus status;
    std::vector<double> observed_orders;
};
[[nodiscard]] RefinementSummary summarize_refinement(std::span<const double> spacings,
                                                     std::span<const double> errors,
                                                     double error_floor = 0.0);
} // namespace wb::analysis
