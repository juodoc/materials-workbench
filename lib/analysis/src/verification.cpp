#include <wb/analysis/verification.hpp>

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace wb::analysis {
ErrorSummary compare_reference(std::string id, std::string quantity, std::string coordinate_unit,
                               std::string value_unit, model::ReferenceProvenance source,
                               std::span<const ReferenceInterval> observations,
                               std::span<const SampleValue> predictions) {
    if (id.empty() || quantity.empty() || coordinate_unit.empty() || value_unit.empty() ||
        source.source.empty() || observations.empty() || predictions.empty())
        throw std::invalid_argument("Incomplete reference comparison");
    for (std::size_t i = 0; i < predictions.size(); ++i)
        if (!std::isfinite(predictions[i].coordinate) || !std::isfinite(predictions[i].value) ||
            (i > 0 && predictions[i].coordinate <= predictions[i - 1].coordinate))
            throw std::invalid_argument("Invalid prediction values or coordinates");
    ErrorSummary out{std::move(id),         std::move(quantity), std::move(coordinate_unit),
                     std::move(value_unit), std::move(source),   {}};
    const double n = static_cast<double>(observations.size());
    for (std::size_t i = 0; i < observations.size(); ++i) {
        const auto [x, v, lo, hi, u] = observations[i];
        if (!std::isfinite(x) || !std::isfinite(v) || !std::isfinite(lo) || !std::isfinite(hi) ||
            v < lo || v > hi || (u && (!std::isfinite(*u) || *u < 0)) ||
            (i > 0 && x <= observations[i - 1].coordinate) || x < predictions.front().coordinate ||
            x > predictions.back().coordinate)
            throw std::invalid_argument(
                "Invalid or unsupported observation coordinate, value or uncertainty");
        const auto upper = std::ranges::lower_bound(predictions, x, {}, &SampleValue::coordinate);
        double prediction = upper->value;
        if (upper->coordinate != x) {
            const auto& a = *(upper - 1);
            prediction = std::lerp(a.value, upper->value,
                                   (x - a.coordinate) / (upper->coordinate - a.coordinate));
        }
        const double signed_error = prediction - v;
        const double interval = prediction - std::clamp(prediction, lo, hi);
        if (!std::isfinite(signed_error) || !std::isfinite(interval))
            throw std::invalid_argument("Reference discrepancy overflow");
        out.points.push_back({x, prediction, v, lo, hi, signed_error, interval, u});
        out.mean_signed_error += signed_error / n;
        out.rms_error = std::hypot(out.rms_error, signed_error / std::sqrt(n));
        out.rms_interval_residual = std::hypot(out.rms_interval_residual, interval / std::sqrt(n));
        out.maximum_absolute_error = std::max(out.maximum_absolute_error, std::abs(signed_error));
        out.maximum_interval_distance = std::max(out.maximum_interval_distance, std::abs(interval));
    }
    return out;
}
ErrorSummary compare_reference(const model::ReferenceSeries& obs,
                               const model::ReferenceSeries& pred) {
    obs.validate();
    pred.validate();
    if (obs.quantity != pred.quantity || obs.units != pred.units || obs.case_id != pred.case_id)
        throw std::invalid_argument(
            "Reference comparison requires matching quantity, units and case");
    std::vector<ReferenceInterval> reference;
    std::vector<SampleValue> predictions;
    for (const auto& p : obs.points)
        reference.push_back({p.time.si_value(), p.value, p.value, p.value, p.standard_uncertainty});
    for (const auto& p : pred.points)
        predictions.push_back({p.time.si_value(), p.value});
    return compare_reference(obs.case_id, obs.quantity, "s", obs.units, obs.provenance, reference,
                             predictions);
}
RefinementSummary summarize_refinement(std::span<const double> h, std::span<const double> e,
                                       double floor) {
    if (h.size() < 3 || h.size() != e.size() || !std::isfinite(floor) || floor < 0)
        throw std::invalid_argument(
            "Refinement requires three or more matched levels and a finite floor");
    for (std::size_t i = 0; i < h.size(); ++i)
        if (!(h[i] > 0) || !std::isfinite(h[i]) || e[i] < 0 || !std::isfinite(e[i]) ||
            (i > 0 && h[i] >= h[i - 1]))
            throw std::invalid_argument(
                "Refinement needs decreasing positive spacing and finite errors");
    if (std::ranges::any_of(e, [&](double value) { return value <= floor; }))
        return {RefinementStatus::unresolved_precision, {}};
    RefinementSummary out{RefinementStatus::decreasing, {}};
    for (std::size_t i = 1; i < h.size(); ++i) {
        if (e[i] >= e[i - 1])
            return {RefinementStatus::nonconvergent, {}};
        const double order =
            (std::log(e[i - 1]) - std::log(e[i])) / (std::log(h[i - 1]) - std::log(h[i]));
        if (!std::isfinite(order))
            return {RefinementStatus::unresolved_precision, {}};
        out.observed_orders.push_back(order);
    }
    return out;
}
} // namespace wb::analysis
