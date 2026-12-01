#pragma once

#include <wb/model/identity.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <optional>
#include <stdexcept>

namespace wb::model {

using Vec3 = std::array<double, 3>;
using CellIndex = std::array<std::size_t, 3>;
using Basis3 = std::array<Vec3, 3>;
inline constexpr Basis3 world_axes{{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}};

inline double dot(const Vec3& a, const Vec3& b) {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

struct GridGeometry {
    GeometryId id;
    CellIndex shape;
    Vec3 spacing; // Metres per cell along the three grid axes.
    Vec3 origin{};
    Basis3 axes = world_axes;

    [[nodiscard]] std::size_t cell_count() const {
        std::size_t count = 1;
        for (const auto n : shape) {
            if (n == 0 || n > std::numeric_limits<std::size_t>::max() / count)
                throw std::invalid_argument("Grid shape is empty or overflows address space");
            count *= n;
        }
        return count;
    }
    void validate() const {
        (void)cell_count();
        for (std::size_t i = 0; i < 3; ++i) {
            if (!std::isfinite(origin[i]) || !std::isfinite(spacing[i]) || spacing[i] <= 0 ||
                !std::isfinite(static_cast<double>(shape[i]) * spacing[i]))
                throw std::invalid_argument("Invalid grid origin, extent or spacing");
            for (std::size_t j = 0; j < 3; ++j) {
                const auto d = dot(axes[i], axes[j]);
                if (!std::isfinite(d) || std::abs(d - (i == j ? 1.0 : 0.0)) > 1e-12)
                    throw std::invalid_argument("Grid axes must be orthonormal");
            }
        }
        const auto& a = axes[0];
        const auto& b = axes[1];
        const Vec3 normal{a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2],
                          a[0] * b[1] - a[1] * b[0]};
        if (dot(normal, axes[2]) <= 0 || !(cell_volume() > 0) || !std::isfinite(cell_volume()))
            throw std::invalid_argument("Invalid grid handedness or cell volume");
    }
    [[nodiscard]] double cell_volume() const {
        return spacing[0] * spacing[1] * spacing[2];
    }
    [[nodiscard]] std::size_t offset(CellIndex p) const {
        for (std::size_t i = 0; i < 3; ++i)
            if (p[i] >= shape[i])
                throw std::out_of_range("Cell outside grid");
        return (p[2] * shape[1] + p[1]) * shape[0] + p[0];
    }
    [[nodiscard]] Vec3 world(Vec3 local_metres) const {
        Vec3 result = origin;
        for (std::size_t i = 0; i < 3; ++i)
            for (std::size_t j = 0; j < 3; ++j)
                result[j] += axes[i][j] * local_metres[i];
        return result;
    }
    [[nodiscard]] Vec3 local(Vec3 world_point) const {
        for (std::size_t i = 0; i < 3; ++i)
            world_point[i] -= origin[i];
        return {dot(world_point, axes[0]), dot(world_point, axes[1]), dot(world_point, axes[2])};
    }
    [[nodiscard]] Vec3 center(CellIndex p) const {
        (void)offset(p);
        Vec3 c{};
        for (std::size_t i = 0; i < 3; ++i)
            c[i] = (static_cast<double>(p[i]) + 0.5) * spacing[i];
        return world(c);
    }
    [[nodiscard]] std::optional<CellIndex> locate(Vec3 point) const {
        const auto q = local(point);
        CellIndex cell{};
        for (std::size_t i = 0; i < 3; ++i) {
            const double u = q[i] / spacing[i];
            // Snap only roundoff-sized differences from integral faces. Grid intervals are [lo,hi).
            const double nearest = std::round(u);
            const double tolerance =
                8 * std::numeric_limits<double>::epsilon() * std::max(1.0, std::abs(u));
            const double v = std::abs(u - nearest) <= tolerance ? nearest : u;
            if (!(v >= 0 && v < static_cast<double>(shape[i])))
                return std::nullopt;
            cell[i] = static_cast<std::size_t>(std::floor(v));
        }
        return cell;
    }
    bool operator==(const GridGeometry&) const = default;
};

// Bounds are measured in metres in the named grid's orthonormal frame.
struct SampleRegion {
    GeometryId frame;
    Vec3 lower;
    Vec3 upper;
    void validate() const {
        for (std::size_t i = 0; i < 3; ++i)
            if (!std::isfinite(lower[i]) || !std::isfinite(upper[i]) || lower[i] >= upper[i])
                throw std::invalid_argument("Sample region needs finite increasing bounds");
    }
    bool operator==(const SampleRegion&) const = default;
};
} // namespace wb::model
