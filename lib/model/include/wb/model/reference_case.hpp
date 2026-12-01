#pragma once

#include <wb/model/geometry.hpp>
#include <wb/model/units.hpp>

#include <cmath>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace wb::model {

enum class ReferenceRole { analytical, synthetic, independent_measurement };
struct ReferenceProvenance {
    ReferenceRole role = ReferenceRole::analytical;
    std::string source;
    std::string sha256{};
    bool operator==(const ReferenceProvenance&) const = default;
};
struct ReferencePoint {
    Time time;
    double value;
    std::optional<double> standard_uncertainty{};
    bool operator==(const ReferencePoint&) const = default;
};
struct ReferenceSeries {
    std::string case_id, quantity, units;
    ReferenceProvenance provenance;
    std::vector<ReferencePoint> points;
    void validate() const {
        if (case_id.empty() || quantity.empty() || units.empty() || provenance.source.empty() ||
            points.empty())
            throw std::invalid_argument("Incomplete reference series");
        std::optional<Time> previous{};
        for (const auto& point : points) {
            if (!std::isfinite(point.time.si_value()) || point.time.si_value() < 0 ||
                (previous && point.time <= *previous) || !std::isfinite(point.value) ||
                (point.standard_uncertainty &&
                 (!std::isfinite(*point.standard_uncertainty) || *point.standard_uncertainty < 0)))
                throw std::invalid_argument("Invalid reference series time, value or uncertainty");
            previous = point.time;
        }
    }
    bool operator==(const ReferenceSeries&) const = default;
};
struct ReferenceVolume {
    std::string case_id, quantity, units;
    GridGeometry grid;
    ReferenceProvenance provenance;
    std::vector<double> values;
    void validate() const {
        grid.validate();
        if (case_id.empty() || quantity.empty() || units.empty() || provenance.source.empty() ||
            values.size() != grid.cell_count() ||
            !std::ranges::all_of(values, [](double v) { return std::isfinite(v); }))
            throw std::invalid_argument("Invalid reference volume metadata or voxel values");
    }
    bool operator==(const ReferenceVolume&) const = default;
};
struct ReferenceQuantity {
    double value;
    std::string units;
    bool operator==(const ReferenceQuantity&) const = default;
};
struct ReferenceCase {
    std::string id, name;
    ReferenceProvenance provenance;
    std::optional<GridGeometry> grid{};
    std::map<std::string, ReferenceQuantity> inputs{}, expected{};
    bool operator==(const ReferenceCase&) const = default;
};
} // namespace wb::model
