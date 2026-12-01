#include "tracer_transport.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <stdexcept>

namespace wb::simulation {

std::vector<double> advect_release_tracer(std::span<const double> old_depth_m,
                                          std::span<const double> new_depth_m,
                                          std::span<const double> fraction,
                                          std::span<const double> face_discharge_m2_s,
                                          double dt_over_dx) {
    const auto n = old_depth_m.size();
    if (n == 0 || new_depth_m.size() != n || fraction.size() != n ||
        face_discharge_m2_s.size() != n + 1 || !(dt_over_dx > 0.0) || !std::isfinite(dt_over_dx) ||
        face_discharge_m2_s.front() != 0.0 || face_discharge_m2_s.back() != 0.0 ||
        !std::ranges::all_of(fraction, [](double c) { return c >= 0.0 && c <= 1.0; }))
        throw std::invalid_argument("Incompatible conservative water tracer inputs");
    std::vector<double> result(n);
    for (std::size_t i = 0; i < n; ++i) {
        const double left = face_discharge_m2_s[i] * dt_over_dx;
        const double right = face_discharge_m2_s[i + 1] * dt_over_dx;
        if (!std::isfinite(left) || !std::isfinite(right) || !std::isfinite(old_depth_m[i]) ||
            !std::isfinite(new_depth_m[i]) || old_depth_m[i] < 0.0 || new_depth_m[i] < 0.0)
            throw std::invalid_argument(
                "Water tracer encountered a nonfinite flux or invalid depth");
        const double retained = old_depth_m[i] + std::min(0.0, left) - std::max(0.0, right);
        const double from_left = std::max(0.0, left);
        const double from_right = -std::min(0.0, right);
        const double total = std::max(0.0, retained) + from_left + from_right;
        const double budget =
            64.0 * std::numeric_limits<double>::epsilon() *
            std::max({old_depth_m[i], new_depth_m[i], std::abs(left), std::abs(right)});
        if (retained < -budget || std::abs(total - new_depth_m[i]) > budget)
            throw std::invalid_argument("Tracer flux disagrees with the accepted liquid volume");
        if (total > 0.0 && new_depth_m[i] > 0.0) {
            // The nonnegative weights are liquid depth retained or brought by
            // the upwind donor. Dividing first avoids underflow at a dry edge.
            const double left_c = i == 0 ? fraction[i] : fraction[i - 1];
            const double right_c = i + 1 == n ? fraction[i] : fraction[i + 1];
            const double c = (std::max(0.0, retained) / total) * fraction[i] +
                             (from_left / total) * left_c + (from_right / total) * right_c;
            result[i] = std::clamp(c, 0.0, 1.0);
        }
    }
    return result;
}

TracerOperator make_tracer_operator(const model::GridGeometry& grid,
                                    const std::vector<double>& occupancy,
                                    model::Diffusivity diffusivity,
                                    const ReferenceCirculation& flow) {
    grid.validate();
    const auto [nx, ny, nz] = grid.shape;
    const auto count = grid.cell_count();
    const double d = diffusivity.si_value();
    if (!(d >= 0) || !std::isfinite(d) || occupancy.size() != count ||
        flow.x_faces.size() != (nx + 1) * ny || flow.y_faces.size() != nx * (ny + 1))
        throw std::invalid_argument("Incompatible optical dye field, flow or diffusivity");
    TracerOperator op;
    op.volume_m3.resize(count);
    const auto [dx, dy, dz] = grid.spacing;
    const double cell_volume = grid.cell_volume();
    for (std::size_t k = 0; k < nz; ++k) {
        const double layer = occupancy[k * nx * ny];
        if (!(layer >= 0 && layer <= 1))
            throw std::invalid_argument("Invalid optical layer occupancy");
        for (std::size_t j = 0; j < ny; ++j)
            for (std::size_t i = 0; i < nx; ++i) {
                const auto p = (k * ny + j) * nx + i;
                if (occupancy[p] != layer)
                    throw std::invalid_argument(
                        "Prescribed circulation requires level optical layers");
                op.volume_m3[p] = layer * cell_volume;
                if (layer == 0)
                    continue;
                if (i + 1 < nx) {
                    const double area = dy * dz * layer;
                    op.internal_faces.push_back(
                        {p, p + 1, flow.x_faces[j * (nx + 1) + i + 1] * area, d * area / dx});
                }
                if (j + 1 < ny) {
                    const double area = dx * dz * layer;
                    op.internal_faces.push_back(
                        {p, p + nx, flow.y_faces[(j + 1) * nx + i] * area, d * area / dy});
                }
                if (k + 1 < nz && occupancy[p + nx * ny] > 0) {
                    const double distance = .5 * (layer + occupancy[p + nx * ny]) * dz;
                    op.internal_faces.push_back({p, p + nx * ny, 0, d * dx * dy / distance});
                }
            }
    }
    return op;
}

TracerOperator make_disk_rotation(double radius, double depth, std::size_t nr, std::size_t na,
                                  model::Time period) {
    if (!(radius > 0 && depth > 0 && period.si_value() > 0) || !std::isfinite(radius) ||
        !std::isfinite(depth) || !std::isfinite(period.si_value()) || nr == 0 || na < 3 ||
        nr > std::numeric_limits<std::size_t>::max() / na)
        throw std::invalid_argument("Invalid closed optical disk fixture");
    TracerOperator op;
    op.volume_m3.reserve(nr * na);
    op.internal_faces.reserve(nr * na);
    const double dr = radius / static_cast<double>(nr),
                 da = 2 * std::numbers::pi / static_cast<double>(na);
    const double omega = 2 * std::numbers::pi / period.si_value();
    for (std::size_t ring = 0; ring < nr; ++ring) {
        const double lo = static_cast<double>(ring) * dr, hi = static_cast<double>(ring + 1) * dr;
        const double sector = .5 * (hi - lo) * (hi + lo) * depth;
        for (std::size_t a = 0; a < na; ++a) {
            op.volume_m3.push_back(sector * da);
            op.internal_faces.push_back(
                {ring * na + a, ring * na + (a + 1) % na, sector * omega, 0});
        }
    }
    return op;
}

TracerBudget tracer_budget(const TracerOperator& op, const std::vector<double>& c) {
    if (c.size() != op.volume_m3.size())
        throw std::invalid_argument("Optical dye extent mismatch");
    TracerBudget result{0, 0, 1, 0};
    for (std::size_t i = 0; i < c.size(); ++i) {
        const double v = op.volume_m3[i];
        if (!(v >= 0) || !std::isfinite(v) || !(c[i] >= 0 && c[i] <= 1))
            throw std::invalid_argument("Optical dye budget needs finite bounded fields");
        if (v == 0)
            continue;
        result.occupied_volume_m3 += v;
        result.tagged_volume_m3 += v * c[i];
        result.minimum = std::min(result.minimum, c[i]);
        result.maximum = std::max(result.maximum, c[i]);
    }
    if (!(result.occupied_volume_m3 > 0) || !std::isfinite(result.occupied_volume_m3))
        throw std::invalid_argument("No finite occupied optical sample");
    return result;
}

namespace {
std::size_t advance_bounded(const TracerOperator& op, std::vector<double>& fractions,
                            model::Time elapsed, model::Time maximum_step) {
    (void)tracer_budget(op, fractions);
    if (!(elapsed.si_value() > 0) || !std::isfinite(elapsed.si_value()))
        throw std::invalid_argument("Optical dye elapsed time must be finite and positive");
    std::vector<double> outgoing(fractions.size());
    for (const auto& f : op.internal_faces) {
        if (f.left >= fractions.size() || f.right >= fractions.size() || f.left == f.right ||
            !(op.volume_m3[f.left] > 0 && op.volume_m3[f.right] > 0) ||
            !std::isfinite(f.flow_m3_s) || !(f.diffusive_exchange_m3_s >= 0) ||
            !std::isfinite(f.diffusive_exchange_m3_s))
            throw std::invalid_argument("Invalid internal optical transport face");
        outgoing[f.left] += f.diffusive_exchange_m3_s + std::max(0., f.flow_m3_s);
        outgoing[f.right] += f.diffusive_exchange_m3_s + std::max(0., -f.flow_m3_s);
    }
    double rate = 0;
    for (std::size_t i = 0; i < outgoing.size(); ++i)
        if (outgoing[i] > 0)
            rate = std::max(rate, outgoing[i] / op.volume_m3[i]);
    const double requested = std::max(
        {1., std::ceil(elapsed.si_value() * rate / .9), std::ceil(elapsed / maximum_step)});
    if (!std::isfinite(requested) ||
        requested >= static_cast<double>(std::numeric_limits<std::size_t>::max()))
        throw std::invalid_argument("Optical dye timestep cannot be represented");
    const auto steps = static_cast<std::size_t>(requested);
    const double dt = elapsed.si_value() / requested;
    auto c = fractions;
    std::vector<double> change(c.size());
    constexpr double roundoff = 64 * std::numeric_limits<double>::epsilon();
    for (std::size_t s = 0; s < steps; ++s) {
        std::fill(change.begin(), change.end(), 0.);
        for (const auto& f : op.internal_faces) {
            const double upwind = f.flow_m3_s >= 0 ? c[f.left] : c[f.right];
            const double transferred =
                dt * (f.flow_m3_s * upwind + f.diffusive_exchange_m3_s * (c[f.left] - c[f.right]));
            change[f.left] -= transferred;
            change[f.right] += transferred;
        }
        for (std::size_t i = 0; i < c.size(); ++i)
            if (op.volume_m3[i] > 0) {
                const double next = c[i] + change[i] / op.volume_m3[i];
                if (!(next >= -roundoff && next <= 1 + roundoff))
                    throw std::runtime_error("Optical transport violates concentration bounds");
                c[i] = std::clamp(next, 0., 1.);
            }
    }
    fractions = std::move(c);
    return steps;
}
} // namespace

std::size_t advance_tracer(const TracerOperator& op, std::vector<double>& fractions,
                           model::Time elapsed) {
    return advance_bounded(op, fractions, elapsed, elapsed);
}

std::size_t advance_tracer(const model::RunSpec& run, model::FieldBlock& field,
                           model::Time elapsed) {
    model::validate_run(run);
    field.validate(run.geometry.cell_count());
    const auto op =
        make_tracer_operator(run.geometry, field.occupancy, run.materials[0].diffusivity.value,
                             make_reference_field(run.geometry, run.solver.circulation_period));
    auto next = field;
    const auto steps = advance_bounded(op, next.tracer, elapsed, run.solver.maximum_step);
    update_optical_attenuation(run, next);
    field = std::move(next);
    return steps;
}
} // namespace wb::simulation
