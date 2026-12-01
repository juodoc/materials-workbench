#include "reference_fields.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <stdexcept>
#include <utility>

namespace wb::simulation {
namespace {
std::size_t face_count(std::size_t cells, std::size_t rows) {
    if (cells == std::numeric_limits<std::size_t>::max() ||
        cells + 1 > std::numeric_limits<std::size_t>::max() / rows)
        throw std::invalid_argument("Reference field exceeds addressable face count");
    return (cells + 1) * rows;
}
} // namespace

ReferenceCirculation make_reference_field(const model::GridGeometry& grid, model::Time period) {
    grid.validate();
    if (!(period.si_value() > 0) || !std::isfinite(period.si_value()))
        throw std::invalid_argument("Reference circulation needs a finite positive period");
    const auto [nx, ny, nz] = grid.shape;
    const double dx = grid.spacing[0], dy = grid.spacing[1];
    const double amplitude = (static_cast<double>(nx) * dx) * (static_cast<double>(ny) * dy) /
                             (std::numbers::pi * period.si_value());
    if (!std::isfinite(amplitude))
        throw std::invalid_argument("Reference circulation overflows its velocity scale");
    // Finite differences of one stream function cancel pairwise around each cell.
    const auto psi = [&](std::size_t i, std::size_t j) {
        if (i == 0 || j == 0 || i == nx || j == ny)
            return 0.0;
        return amplitude *
               std::sin(std::numbers::pi * static_cast<double>(i) / static_cast<double>(nx)) *
               std::sin(std::numbers::pi * static_cast<double>(j) / static_cast<double>(ny));
    };
    ReferenceCirculation flow{std::vector<double>(face_count(nx, ny)),
                              std::vector<double>(face_count(ny, nx))};
    for (std::size_t j = 0; j < ny; ++j)
        for (std::size_t i = 0; i <= nx; ++i)
            flow.x_faces[j * (nx + 1) + i] = (psi(i, j + 1) - psi(i, j)) / dy;
    for (std::size_t j = 0; j <= ny; ++j)
        for (std::size_t i = 0; i < nx; ++i)
            flow.y_faces[j * nx + i] = (psi(i, j) - psi(i + 1, j)) / dx;
    return flow;
}

void update_optical_attenuation(const model::RunSpec& run, model::FieldBlock& field) {
    const auto count = run.geometry.cell_count();
    if (field.occupancy.size() != count || field.tracer.size() != count)
        throw std::invalid_argument("Optical field extent mismatch");
    field.attenuation.resize(count);
    const double clear = run.materials.at(0).absorption.value.si_value();
    const double tag = run.materials.at(1).absorption.value.si_value();
    for (std::size_t i = 0; i < count; ++i)
        field.attenuation[i] =
            field.occupancy[i] > 0 ? std::lerp(clear, tag, field.tracer[i]) : 0.0;
}

model::FieldBlock make_initial_tracer(const model::RunSpec& run) {
    model::validate_run(run);
    const auto& grid = run.geometry;
    const auto [nx, ny, nz] = grid.shape;
    const std::size_t count = grid.cell_count();
    const double cell_mass = grid.cell_volume() * run.materials.front().density.value.si_value();
    const double occupied_layers =
        (run.batch.total_mass().si_value() / cell_mass) / static_cast<double>(nx * ny);
    if (!std::isfinite(cell_mass) || !(occupied_layers > 0) || !std::isfinite(occupied_layers))
        throw std::invalid_argument(
            "Initial optical occupancy exceeds the representable grid range");
    double remaining_tag = 0;
    for (const auto& component : run.batch.components())
        if (component.material_id == run.materials[1].id) {
            remaining_tag = component.mass.si_value() / cell_mass;
            if (component.mass.si_value() > 0 && remaining_tag == 0)
                throw std::invalid_argument("Initial positive optical tag cannot be represented");
        }

    const auto flow = make_reference_field(grid, run.solver.circulation_period);
    model::FieldBlock field;
    field.occupancy.resize(count);
    field.tracer.resize(count);
    field.velocity.emplace(count);
    std::vector<std::pair<double, std::size_t>> positions;
    positions.reserve(count);
    const double common_scale = static_cast<double>(std::max({nx, ny, nz}));
    for (std::size_t k = 0; k < nz; ++k) {
        const double occupied = std::clamp(occupied_layers - static_cast<double>(k), 0.0, 1.0);
        for (std::size_t j = 0; j < ny; ++j) {
            for (std::size_t i = 0; i < nx; ++i) {
                const auto index = (k * ny + j) * nx + i;
                field.occupancy[index] = occupied;
                if (occupied == 0)
                    continue;
                const model::CellIndex cell{i, j, k};
                double distance_squared = 0;
                for (std::size_t d = 0; d < 3; ++d) {
                    const double extent = static_cast<double>(grid.shape[d]);
                    const double distance = (static_cast<double>(cell[d]) + .5 -
                                             run.initial.tag_center_fraction[d] * extent) *
                                            (common_scale / extent);
                    distance_squared += distance * distance;
                }
                positions.emplace_back(distance_squared, index);
                const double u =
                    .5 * (flow.x_faces[j * (nx + 1) + i] + flow.x_faces[j * (nx + 1) + i + 1]);
                const double v = .5 * (flow.y_faces[j * nx + i] + flow.y_faces[(j + 1) * nx + i]);
                for (std::size_t d = 0; d < 3; ++d)
                    (*field.velocity)[index][d] = u * grid.axes[0][d] + v * grid.axes[1][d];
            }
        }
    }
    std::ranges::sort(positions);
    for (const auto& position : positions) {
        if (remaining_tag <= 0)
            break;
        const auto index = position.second;
        const double assigned = std::min(field.occupancy[index], remaining_tag);
        field.tracer[index] = assigned / field.occupancy[index];
        remaining_tag -= assigned;
    }
    update_optical_attenuation(run, field);
    field.validate(count);
    return field;
}
} // namespace wb::simulation
