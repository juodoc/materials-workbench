#pragma once

#include <wb/model/instruments.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace wb::model {

static_assert(std::numeric_limits<double>::is_iec559 && sizeof(double) == 8);

enum class FieldKind { occupancy, tracer, attenuation, velocity };
inline constexpr std::string_view field_unit(FieldKind field) {
    switch (field) {
    case FieldKind::occupancy:
    case FieldKind::tracer:
        return "1";
    case FieldKind::attenuation:
        return "m^-1";
    case FieldKind::velocity:
        return "m/s";
    }
    throw std::invalid_argument("Unknown field kind");
}

struct FieldBlock {
    // Cell-centred, x-fastest. Attenuation is measured in inverse metres.
    std::vector<double> occupancy, tracer, attenuation;
    std::optional<std::vector<Vec3>> velocity{};

    void validate(std::size_t count) const {
        if (occupancy.size() != count || tracer.size() != count || attenuation.size() != count ||
            (velocity && velocity->size() != count))
            throw std::invalid_argument("Snapshot field extent disagrees with its grid");
        const auto fraction = [](double x) { return x >= 0 && x <= 1; };
        if (!std::ranges::all_of(occupancy, fraction) || !std::ranges::all_of(tracer, fraction) ||
            !std::ranges::all_of(attenuation, [](double x) { return std::isfinite(x) && x >= 0; }))
            throw std::invalid_argument("Invalid cell occupancy, tracer fraction or attenuation");
        if (velocity)
            for (const auto& v : *velocity)
                for (double component : v)
                    if (!std::isfinite(component))
                        throw std::invalid_argument("Velocity must be finite");
    }
    bool operator==(const FieldBlock&) const = default;
};

struct ComponentInventory {
    MaterialRevisionId material;
    Mass initial, vessel, in_transit, mold, remainder;

    [[nodiscard]] Mass accounted() const {
        return vessel + in_transit + mold + remainder;
    }
    bool operator==(const ComponentInventory&) const = default;
};
struct Inventory {
    std::vector<ComponentInventory> components{};
    void validate() const {
        std::set<MaterialRevisionId> seen;
        for (const auto& entry : components) {
            if (!seen.insert(entry.material).second)
                throw std::invalid_argument("Duplicate component inventory");
            for (const auto mass :
                 {entry.initial, entry.vessel, entry.in_transit, entry.mold, entry.remainder})
                if (!std::isfinite(mass.si_value()) || mass.si_value() < 0)
                    throw std::invalid_argument("Inventory mass must be finite and nonnegative");
        }
    }
    bool operator==(const Inventory&) const = default;
};
struct StepDiagnostics {
    Time step_size{};
    double max_divergence_per_second{};
    Mass maximum_inventory_error{};
    bool operator==(const StepDiagnostics&) const = default;
};

struct ArrivalLayer {
    std::size_t layer;
    Time first, last;
    bool operator==(const ArrivalLayer&) const = default;
};
struct WaterFront {
    Time time;
    std::optional<Length> distance_from_gate;
    bool operator==(const WaterFront&) const = default;
};
struct StationCrossing {
    Length distance_from_gate;
    Time last_before, first_at_or_after, interpolated;
    bool operator==(const StationCrossing&) const = default;
};
struct SceneObservations {
    std::vector<ArrivalLayer> layers;
    std::vector<WaterFront> fronts;
    std::vector<StationCrossing> crossings;
    bool operator==(const SceneObservations&) const = default;
};
struct Snapshot {
    static constexpr std::string_view schema = "wb.snapshot.v1";
    StepKey key;
    Time time;
    GridGeometry grid;
    FieldBlock fields;
    Inventory inventory{};
    StepDiagnostics diagnostics{};
    std::optional<ScaleReading> scale{};
    std::vector<ScaleEvent> scale_history{};
    std::optional<BatchRevisionId> batch_revision{};
    SceneObservations observations{};

    void validate() const {
        grid.validate();
        fields.validate(grid.cell_count());
        for (const auto& layer : observations.layers)
            if (layer.layer >= grid.shape[2] ||
                !(layer.first.si_value() >= 0 && layer.first <= layer.last && layer.last <= time))
                throw std::invalid_argument("Invalid cast layer arrival times");
        for (const auto& front : observations.fronts)
            if (!(front.time.si_value() >= 0 && front.time <= time) ||
                (front.distance_from_gate && !std::isfinite(front.distance_from_gate->si_value())))
                throw std::invalid_argument("Invalid water-front observation");
        for (const auto& crossing : observations.crossings)
            if (!(crossing.distance_from_gate.si_value() > 0 &&
                  std::isfinite(crossing.distance_from_gate.si_value()) &&
                  crossing.last_before.si_value() >= 0 &&
                  crossing.last_before <= crossing.interpolated &&
                  crossing.interpolated <= crossing.first_at_or_after &&
                  crossing.first_at_or_after <= time))
                throw std::invalid_argument("Invalid water station crossing");
        inventory.validate();
        if (!std::isfinite(time.si_value()) || time.si_value() < 0 ||
            !std::isfinite(diagnostics.step_size.si_value()) ||
            diagnostics.step_size.si_value() < 0 ||
            !std::isfinite(diagnostics.max_divergence_per_second) ||
            diagnostics.max_divergence_per_second < 0 ||
            !std::isfinite(diagnostics.maximum_inventory_error.si_value()) ||
            diagnostics.maximum_inventory_error.si_value() < 0)
            throw std::invalid_argument("Invalid accepted-step time or diagnostics");
        if (scale) {
            scale->validate();
            if (scale->observed_at > time)
                throw std::invalid_argument("Scale observation lies after its snapshot");
        }
        Time previous{};
        for (const auto& event : scale_history) {
            event.reading.validate();
            if (event.reading.observed_at < previous || event.reading.observed_at > time)
                throw std::invalid_argument("Scale history is out of time order");
            previous = event.reading.observed_at;
        }
    }
    bool operator==(const Snapshot&) const = default;
};

using AcceptedSnapshot = std::shared_ptr<const Snapshot>;
inline AcceptedSnapshot publish_snapshot(Snapshot completed) {
    completed.validate();
    return std::make_shared<const Snapshot>(std::move(completed));
}

struct RestartImage {
    static constexpr std::string_view schema = "wb.restart.v1";
    StepKey key;
    Time time;
    std::string solver_id;
    std::uint32_t solver_version;
    std::vector<std::byte> payload;

    void validate() const {
        if (solver_id.empty() || solver_version == 0 || payload.empty() ||
            !std::isfinite(time.si_value()) || time.si_value() < 0)
            throw std::invalid_argument("Incomplete restart image");
    }
    bool operator==(const RestartImage&) const = default;
};
} // namespace wb::model
