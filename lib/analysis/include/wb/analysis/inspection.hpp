#pragma once
#include <cstdint>
#include <span>
#include <wb/model/snapshot.hpp>
namespace wb::analysis {
// Native XCT intensities and an independently supplied specimen support, x fastest.
[[nodiscard]] std::vector<std::uint8_t>
segment_reference_pores(std::span<const std::uint16_t> intensity,
                        std::span<const std::uint8_t> envelope, std::uint16_t threshold = 31500);
struct CavityMeasurement {
    model::StepKey source;
    model::GeometryId frame;
    model::Vec3 spacing;
    double threshold;
    std::vector<std::uint8_t> enclosed_mask;
    std::size_t enclosed_cells;
    model::Volume enclosed_volume, envelope_volume;
    std::optional<double> fraction;
};
CavityMeasurement measure_cavities(const model::Snapshot& snapshot,
                                   double occupied_threshold = 0.5);
struct OpticalMeasurement {
    model::StepKey source;
    model::Vec3 entry_world_m, exit_world_m;
    double optical_depth, transmission;
};
OpticalMeasurement optical_transmission(const model::Snapshot& snapshot, model::Vec3 from_world,
                                        model::Vec3 to_world);
} // namespace wb::analysis
