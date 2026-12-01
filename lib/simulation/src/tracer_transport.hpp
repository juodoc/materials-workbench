#pragma once

#include "reference_fields.hpp"
#include <span>

namespace wb::simulation {

// Transport a dimensionless dye fraction with the accepted water depth fluxes.
// Inputs are per unit width, and dt_over_dx has units s/m.
[[nodiscard]] std::vector<double> advect_release_tracer(std::span<const double> old_depth_m,
                                                        std::span<const double> new_depth_m,
                                                        std::span<const double> fraction,
                                                        std::span<const double> face_discharge_m2_s,
                                                        double dt_over_dx);

struct TracerFace {
    std::size_t left, right;
    double flow_m3_s, diffusive_exchange_m3_s;
};
struct TracerOperator {
    std::vector<double> volume_m3;
    std::vector<TracerFace> internal_faces;
};
struct TracerBudget {
    double occupied_volume_m3, tagged_volume_m3, minimum, maximum;
};
// Closed optical reference grid; horizontal occupancy follows the settled initial layer.
[[nodiscard]] TracerOperator make_tracer_operator(const model::GridGeometry& grid,
                                                  const std::vector<double>& occupancy,
                                                  model::Diffusivity diffusivity,
                                                  const ReferenceCirculation& circulation);
[[nodiscard]] TracerOperator make_disk_rotation(double radius_m, double depth_m,
                                                std::size_t radial_cells, std::size_t angular_cells,
                                                model::Time period);
[[nodiscard]] TracerBudget tracer_budget(const TracerOperator& op,
                                         const std::vector<double>& fractions);
// On failure the caller retains its prior field. Returns the accepted internal substep count.
std::size_t advance_tracer(const TracerOperator& op, std::vector<double>& fractions,
                           model::Time elapsed);
std::size_t advance_tracer(const model::RunSpec& run, model::FieldBlock& field,
                           model::Time elapsed);

} // namespace wb::simulation
