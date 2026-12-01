#include "transfer.hpp"
#include <algorithm>
#include <cmath>
#include <numeric>
#include <stdexcept>

namespace wb::simulation {
using namespace wb::model;
Volume settled_volume(Mass m, Density d) {
    if (!(d.si_value() > 0) || !std::isfinite(d.si_value()) || !(m.si_value() >= 0) ||
        !std::isfinite(m.si_value()))
        throw std::invalid_argument("Invalid mass or reference density");
    const auto v = m.si_value() / d.si_value();
    if (!std::isfinite(v))
        throw std::overflow_error("Settled volume overflow");
    return Volume::from_si(v);
}
TransferResult transfer_inventory(const GridGeometry& source_grid, const FieldBlock& source,
                                  const GridGeometry& mold, Density density, double fraction,
                                  Time start, Time end, std::span<const std::uint8_t> cavity) {
    source_grid.validate();
    mold.validate();
    source.validate(source_grid.cell_count());
    if (!(fraction >= 0 && fraction <= 1) || !(end >= start) || !(start.si_value() >= 0) ||
        !std::isfinite(end.si_value()))
        throw std::invalid_argument("Invalid transfer interval or fraction");
    (void)settled_volume(Mass{}, density);
    const auto n = mold.cell_count();
    if (!cavity.empty() && cavity.size() != n)
        throw std::invalid_argument("Cavity mask shape mismatch");
    TransferResult result{source, {}, {}, std::vector<std::optional<ArrivalInterval>>(n)};
    auto& fields = result.cast;
    fields.occupancy.assign(n, 0);
    fields.tracer.assign(n, 0);
    fields.attenuation.assign(n, 0);
    const auto plane = mold.shape[0] * mold.shape[1];
    const auto layers = mold.shape[2];
    struct Layer {
        std::size_t available = 0;
        double volume = 0, tag = 0, optical = 0;
        Time first{}, last{};
    };
    std::vector<Layer> fill(layers);
    for (std::size_t i = 0; i < n; ++i)
        if (cavity.empty() || !cavity[i])
            ++fill[i / plane].available;
    const double unit = source_grid.cell_volume(), cell = mold.cell_volume(),
                 rho = density.si_value();
    const double initial_volume =
        std::accumulate(source.occupancy.begin(), source.occupancy.end(), 0.0) * unit;
    const double requested = initial_volume * fraction;
    double withdrawn = 0;
    std::size_t layer = 0;
    std::array<double, 2> initial{}, vessel{}, deposited{}, surplus{};
    const auto record = [rho](auto& ledger, double v, double c) {
        ledger[0] += rho * v * (1 - c);
        ledger[1] += rho * v * c;
    };
    const auto time_at = [&](double v) {
        return start + (end - start) * std::clamp(v / requested, 0., 1.);
    };
    for (std::size_t i = 0; i < source.occupancy.size(); ++i) {
        const auto c = source.tracer[i];
        const double v = unit * source.occupancy[i];
        const double taken = fraction == 1 ? v : std::max(0., std::min(v, requested - withdrawn));
        record(initial, v, c);
        record(vessel, v - taken, c);
        result.vessel.occupancy[i] = (v - taken) / unit;
        double remaining = taken;
        while (remaining > 0 && layer < layers) {
            auto& row = fill[layer];
            const double capacity = static_cast<double>(row.available) * cell;
            const double room = capacity - row.volume;
            if (room <= 0) {
                ++layer;
                continue;
            }
            const double deposited_now = std::min(room, remaining);
            if (row.volume == 0)
                row.first = time_at(withdrawn + taken - remaining);
            row.volume += deposited_now;
            row.tag += deposited_now * c;
            row.optical += deposited_now * source.attenuation[i];
            remaining -= deposited_now;
            row.last = time_at(withdrawn + taken - remaining);
            record(deposited, deposited_now, c);
            if (deposited_now == room)
                ++layer;
        }
        record(surplus, remaining, c);
        withdrawn += taken;
    }
    for (std::size_t i = 0; i < n; ++i) {
        const auto& row = fill[i / plane];
        if ((!cavity.empty() && cavity[i]) || row.volume <= 0)
            continue;
        fields.occupancy[i] =
            std::clamp(row.volume / (static_cast<double>(row.available) * cell), 0., 1.);
        fields.tracer[i] = std::clamp(row.tag / row.volume, 0., 1.);
        fields.attenuation[i] = row.optical / row.volume;
        result.arrivals[i] = ArrivalInterval{row.first, row.last};
    }
    for (std::size_t i = 0; i < 2; ++i)
        result.inventory.components.push_back(
            {MaterialRevisionId{i ? "optical-tag-v1" : "optical-clear-v1"},
             Mass::from_si(initial[i]), Mass::from_si(vessel[i]), Mass{},
             Mass::from_si(deposited[i]), Mass::from_si(surplus[i])});
    return result;
}
} // namespace wb::simulation
