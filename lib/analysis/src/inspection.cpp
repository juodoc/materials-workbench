#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <wb/analysis/inspection.hpp>

namespace wb::analysis {
using namespace wb::model;
std::vector<std::uint8_t> segment_reference_pores(std::span<const std::uint16_t> intensity,
                                                  std::span<const std::uint8_t> envelope,
                                                  std::uint16_t threshold) {
    if (intensity.size() != envelope.size())
        throw std::invalid_argument("XCT image and support extents differ");
    std::vector<std::uint8_t> mask(intensity.size());
    for (std::size_t i = 0; i < mask.size(); ++i) {
        if (envelope[i] > 1)
            throw std::invalid_argument("XCT envelope must be binary");
        mask[i] = static_cast<std::uint8_t>(envelope[i] != 0 && intensity[i] < threshold);
    }
    return mask;
}
CavityMeasurement measure_cavities(const Snapshot& s, double threshold) {
    const auto& g = s.grid;
    const auto count = g.cell_count();
    if (!(threshold > 0 && threshold <= 1) || s.fields.occupancy.size() != count)
        throw std::invalid_argument("Invalid cavity threshold or occupancy grid");
    // Flags initially identify air candidates. A six-connected exterior flood clears open air.
    std::vector<std::uint8_t> mask(count);
    std::size_t solid = 0;
    for (std::size_t i = 0; i < count; ++i) {
        mask[i] = static_cast<std::uint8_t>(s.fields.occupancy[i] < threshold);
        solid += mask[i] == 0 ? 1U : 0U;
    }
    std::vector<std::size_t> front;
    const auto visit = [&](std::size_t n) {
        if (mask[n]) {
            mask[n] = 0;
            front.push_back(n);
        }
    };
    const auto nx = g.shape[0], ny = g.shape[1], nz = g.shape[2], plane = nx * ny;
    for (std::size_t k = 0; k < nz; ++k)
        for (std::size_t j = 0; j < ny; ++j) {
            visit(g.offset({0, j, k}));
            visit(g.offset({nx - 1, j, k}));
        }
    for (std::size_t k = 0; k < nz; ++k)
        for (std::size_t i = 0; i < nx; ++i) {
            visit(g.offset({i, 0, k}));
            visit(g.offset({i, ny - 1, k}));
        }
    for (std::size_t j = 0; j < ny; ++j)
        for (std::size_t i = 0; i < nx; ++i) {
            visit(g.offset({i, j, 0}));
            visit(g.offset({i, j, nz - 1}));
        }
    while (!front.empty()) {
        const auto p = front.back();
        front.pop_back();
        const auto i = p % nx, j = (p / nx) % ny, k = p / plane;
        if (i)
            visit(p - 1);
        if (i + 1 < nx)
            visit(p + 1);
        if (j)
            visit(p - nx);
        if (j + 1 < ny)
            visit(p + nx);
        if (k)
            visit(p - plane);
        if (k + 1 < nz)
            visit(p + plane);
    }
    const auto enclosed =
        static_cast<std::size_t>(std::count(mask.begin(), mask.end(), std::uint8_t{1}));
    const auto envelope = solid + enclosed;
    return {s.key,
            g.id,
            g.spacing,
            threshold,
            std::move(mask),
            enclosed,
            Volume::from_si(static_cast<double>(enclosed) * g.cell_volume()),
            Volume::from_si(static_cast<double>(envelope) * g.cell_volume()),
            envelope ? std::optional<double>{static_cast<double>(enclosed) /
                                             static_cast<double>(envelope)}
                     : std::nullopt};
}
OpticalMeasurement optical_transmission(const Snapshot& s, Vec3 start, Vec3 finish) {
    const auto& g = s.grid;
    if (s.fields.occupancy.size() != g.cell_count() ||
        s.fields.attenuation.size() != g.cell_count())
        throw std::invalid_argument("Optical field extent disagrees with geometry");
    const auto a = g.local(start), b = g.local(finish);
    Vec3 delta{};
    double enter = 0, leave = 1;
    OpticalMeasurement result{s.key, start, finish, 0, 1};
    for (std::size_t axis = 0; axis < 3; ++axis) {
        delta[axis] = b[axis] - a[axis];
        if (!std::isfinite(a[axis]) || !std::isfinite(b[axis]) || !std::isfinite(delta[axis]))
            throw std::invalid_argument("Ray needs finite endpoints");
    }
    const double length = std::hypot(delta[0], delta[1], delta[2]);
    if (length == 0)
        return result;
    for (std::size_t axis = 0; axis < 3; ++axis) {
        const double maximum = static_cast<double>(g.shape[axis]) * g.spacing[axis];
        if (delta[axis] == 0) {
            if (a[axis] < 0 || a[axis] >= maximum)
                return result;
            continue;
        }
        double p = -a[axis] / delta[axis], q = (maximum - a[axis]) / delta[axis];
        if (p > q)
            std::swap(p, q);
        enter = std::max(enter, p);
        leave = std::min(leave, q);
    }
    if (enter >= leave)
        return result;
    std::vector<double> breaks{enter, leave};
    for (std::size_t axis = 0; axis < 3; ++axis)
        if (delta[axis] != 0) {
            for (std::size_t i = 1; i < g.shape[axis]; ++i) {
                const double t = (static_cast<double>(i) * g.spacing[axis] - a[axis]) / delta[axis];
                if (t > enter && t < leave)
                    breaks.push_back(t);
            }
        }
    std::sort(breaks.begin(), breaks.end());
    for (std::size_t i = 1; i < breaks.size(); ++i) {
        const double dt = breaks[i] - breaks[i - 1];
        if (dt <= 0)
            continue;
        const double t = breaks[i - 1] + .5 * dt;
        CellIndex cell{};
        for (std::size_t j = 0; j < 3; ++j) {
            const auto x = std::floor((a[j] + t * delta[j]) / g.spacing[j]);
            cell[j] =
                static_cast<std::size_t>(std::clamp(x, 0.0, static_cast<double>(g.shape[j] - 1)));
        }
        const auto k = g.offset(cell);
        result.optical_depth += dt * length * s.fields.occupancy[k] * s.fields.attenuation[k];
    }
    result.transmission = std::exp(-result.optical_depth);
    return result;
}
} // namespace wb::analysis
