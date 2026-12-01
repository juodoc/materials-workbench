#include <wb/analysis/comparison.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace wb::analysis {
namespace {
bool physical_time(model::Time value) {
    return std::isfinite(value.si_value()) && value.si_value() >= 0.0;
}

double checked_difference(double right, double left) {
    const double result = right - left;
    if (!std::isfinite(result))
        throw std::overflow_error("Difference exceeds the representable range");
    return result;
}

std::optional<double> scalar(const model::FieldBlock& fields, model::FieldKind kind,
                             std::size_t i) {
    if (kind == model::FieldKind::occupancy)
        return fields.occupancy[i];
    // A partial cell has no resolved subcell occupancy mask. Two material
    // averages can refer to different parts of its volume.
    if (fields.occupancy[i] != 1.0)
        return {};
    switch (kind) {
    case model::FieldKind::tracer:
        return fields.tracer[i];
    case model::FieldKind::attenuation:
        return fields.attenuation[i];
    case model::FieldKind::velocity:
        if (fields.velocity) {
            const auto& v = (*fields.velocity)[i];
            return std::hypot(v[0], v[1], v[2]);
        }
        return {};
    default:
        throw std::invalid_argument("Unsupported scalar field comparison");
    }
}

void validate_series(const ComparisonSeries& series) {
    if (series.quantity.empty() || series.units.empty())
        throw std::invalid_argument("Comparison series needs a quantity and units");
    if (series.region)
        series.region->validate();
    const SeriesReading* previous = nullptr;
    for (const auto& point : series.readings) {
        if (point.step.run_id != series.run || !physical_time(point.time) ||
            (point.value && !std::isfinite(*point.value)) ||
            (previous && (point.time <= previous->time ||
                          point.step.accepted_step <= previous->step.accepted_step)))
            throw std::invalid_argument(
                "Series contains inconsistent timestamps, source steps or values");
        previous = &point;
    }
}

AlignedReading at(const ComparisonSeries& series, model::Time time) {
    AlignedReading result{time, {}, {}};
    const auto it = std::ranges::lower_bound(series.readings, time, {}, &SeriesReading::time);
    if (it != series.readings.end() && it->time == time) {
        result.value = it->value;
        result.source_steps.push_back(it->step);
    } else if (it != series.readings.begin() && it != series.readings.end()) {
        const auto& low = *std::prev(it);
        result.source_steps = {low.step, it->step};
        if (low.value && it->value) {
            const double fraction = (time - low.time) / (it->time - low.time);
            result.value = std::lerp(*low.value, *it->value, fraction);
        }
    }
    return result;
}
} // namespace

void ComparisonClock::validate() const {
    if (!physical_time(left_origin) || !physical_time(right_origin) ||
        (event.empty() && (left_origin.si_value() != 0.0 || right_origin.si_value() != 0.0)))
        throw std::invalid_argument(
            "Elapsed clocks start at zero and each event needs both physical origins");
}

FieldDifference compare_fields(const model::Snapshot& left, model::FieldKind left_quantity,
                               const model::Snapshot& right, model::FieldKind right_quantity,
                               const ComparisonClock& clock,
                               const std::optional<RegisteredFrames>& registration) {
    left.validate();
    right.validate();
    clock.validate();
    const auto& a = left.grid;
    const auto& b = right.grid;
    if (left_quantity != right_quantity)
        throw std::invalid_argument("Field quantities or units differ");
    if ((registration && (registration->left != a.id || registration->right != b.id)) ||
        (a.id != b.id && !registration) || a.shape != b.shape || a.axes != b.axes ||
        a.origin != b.origin || a.spacing != b.spacing)
        throw std::invalid_argument(
            "Field comparison requires a registered common physical lattice");
    const double ta = (left.time - clock.left_origin).si_value();
    const double tb = (right.time - clock.right_origin).si_value();
    const double tolerance =
        8.0 * std::numeric_limits<double>::epsilon() *
        std::max({1.0, std::abs(left.time.si_value()), std::abs(right.time.si_value()),
                  std::abs(clock.left_origin.si_value()), std::abs(clock.right_origin.si_value())});
    if (std::abs(ta - tb) > tolerance)
        throw std::invalid_argument("Accepted fields refer to different aligned times");
    FieldDifference result{left.key,
                           right.key,
                           left.time,
                           right.time,
                           a,
                           left_quantity,
                           std::string(model::field_unit(left_quantity)),
                           {}};
    result.right_minus_left.reserve(a.cell_count());
    for (std::size_t i = 0; i < a.cell_count(); ++i) {
        const auto l = scalar(left.fields, left_quantity, i);
        const auto r = scalar(right.fields, right_quantity, i);
        result.right_minus_left.push_back(l && r ? std::optional{checked_difference(*r, *l)}
                                                 : std::nullopt);
    }
    return result;
}

std::vector<SeriesDifference> compare_series(const ComparisonSeries& left,
                                             const ComparisonSeries& right,
                                             std::span<const model::Time> times,
                                             const ComparisonClock& clock) {
    validate_series(left);
    validate_series(right);
    clock.validate();
    if (left.units != right.units || left.quantity != right.quantity || left.region != right.region)
        throw std::invalid_argument("Series quantities, units or spatial supports differ");
    std::vector<SeriesDifference> result;
    result.reserve(times.size());
    for (auto t : times) {
        if (!std::isfinite(t.si_value()) || (!result.empty() && t <= result.back().aligned_time) ||
            !std::isfinite((t + clock.left_origin).si_value()) ||
            !std::isfinite((t + clock.right_origin).si_value()))
            throw std::invalid_argument("Aligned times must be finite and increasing");
        auto l = at(left, t + clock.left_origin);
        auto r = at(right, t + clock.right_origin);
        const auto delta = l.value && r.value
                               ? std::optional{checked_difference(*r.value, *l.value)}
                               : std::nullopt;
        result.push_back({t, std::move(l), std::move(r), delta});
    }
    return result;
}

RepeatSummary summarize_repeats(std::span<const std::optional<double>> values) {
    RepeatSummary result{};
    double mean{}, m2{};
    for (auto value : values) {
        if (!value) {
            ++result.missing;
            continue;
        }
        if (!std::isfinite(*value))
            throw std::invalid_argument("An ensemble observation must be finite or missing");
        result.minimum = std::min(result.minimum.value_or(*value), *value);
        result.maximum = std::max(result.maximum.value_or(*value), *value);
        ++result.present;
        const double delta = *value - mean;
        mean += delta / static_cast<double>(result.present);
        m2 += delta * (*value - mean);
    }
    if (result.present)
        result.mean = mean;
    if (result.present > 1)
        result.sample_standard_deviation = std::sqrt(m2 / static_cast<double>(result.present - 1));
    if (!std::isfinite(mean) || !std::isfinite(m2))
        throw std::overflow_error("Ensemble spread exceeds the representable range");
    return result;
}
} // namespace wb::analysis
