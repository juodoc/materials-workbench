#include "../lib/simulation/src/transfer.hpp"
#include <iostream>
#include <stdexcept>
using namespace wb;
namespace {
void require(bool ok, const char* msg) {
    if (!ok)
        throw std::runtime_error(msg);
}
void check_transfer() {
    const model::GridGeometry source{model::GeometryId{"source"}, {2, 1, 1}, {1, 1, 1}},
        mold{model::GeometryId{"mold"}, {2, 1, 2}, {1, 1, .5}};
    model::FieldBlock raw{{1, 1}, {0, 1}, {10, 40}};
    for (double fraction : {0., .25, .75, 1.}) {
        auto r = simulation::transfer_inventory(source, raw, mold, model::Density::from_si(1),
                                                fraction, {}, model::Time::from_si(2));
        for (const auto& c : r.inventory.components)
            require(std::abs((c.accounted() - c.initial).si_value()) < 1e-12, "component missing");
        const double total =
            (r.inventory.components[0].mold + r.inventory.components[1].mold).si_value();
        require(std::abs(total - 2 * fraction) < 1e-12, "incomplete transfer");
        if (fraction == .25)
            require(r.cast.occupancy[0] == .5 && r.cast.occupancy[1] == .5 && !r.arrivals[2],
                    "layered underfill");
        if (fraction == 1)
            require(r.arrivals[0]->first.si_value() == 0 && r.arrivals[3]->last.si_value() == 2 &&
                        r.cast.tracer[0] == 0 && r.cast.tracer[3] == 1,
                    "source intervals");
    }
    const auto mass = model::Mass::from_si(1);
    for (double density : {1., 2.}) {
        model::FieldBlock pure{
            {simulation::settled_volume(mass, model::Density::from_si(density)).si_value(), 0},
            {0, 0},
            {10, 10}};
        auto r = simulation::transfer_inventory(
            source, pure, mold, model::Density::from_si(density), 1, {}, model::Time::from_si(2));
        double volume = 0;
        for (double x : r.cast.occupancy)
            volume += x * mold.cell_volume();
        require(volume == 1. / density && r.inventory.components.front().mold == mass,
                "density-volume relationship");
    }
    const model::GridGeometry grid{model::GeometryId{"block"}, {3, 3, 3}, {1, 1, 1}};
    model::FieldBlock solid;
    solid.occupancy.assign(27, 1);
    solid.tracer.assign(27, .25);
    solid.attenuation.assign(27, 17.5);
    std::vector<std::uint8_t> cavity(27);
    cavity[13] = 1;
    auto r = simulation::transfer_inventory(grid, solid, grid, model::Density::from_si(1), 1, {},
                                            model::Time::from_si(1), cavity);
    require(r.cast.occupancy[13] == 0 && r.cast.occupancy.back() == 1 && !r.arrivals[13],
            "prescribed void");
    require(r.inventory.components[1].remainder.si_value() == .25 &&
                r.inventory.components[0].remainder.si_value() == .75,
            "surplus");
}
} // namespace
int main() {
    try {
        check_transfer();
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
