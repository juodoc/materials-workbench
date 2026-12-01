#pragma once

#include <wb/model/run_spec.hpp>
#include <wb/model/snapshot.hpp>

#include <vector>

namespace wb::simulation {

struct ReferenceCirculation {
    // SI face-normal velocities in the grid basis. x: (nx+1)*ny, y: nx*(ny+1).
    // Both use x-fastest ordering and repeat at each height.
    std::vector<double> x_faces, y_faces;
};

[[nodiscard]] ReferenceCirculation make_reference_field(const model::GridGeometry& grid,
                                                        model::Time period);
[[nodiscard]] model::FieldBlock make_initial_tracer(const model::RunSpec& run);
void update_optical_attenuation(const model::RunSpec& run, model::FieldBlock& field);

} // namespace wb::simulation
