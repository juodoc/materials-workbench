#include <wb/model/geometry.hpp>
#include <wb/model/material.hpp>

#include <iostream>
#include <stdexcept>

using namespace wb::model;

namespace {
void require(bool pass, const char* description) {
    if (!pass)
        throw std::runtime_error(description);
}
template <class F> bool rejected(F f) {
    try {
        f();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

void check_geometry() {
    const GridGeometry grid{GeometryId{"rotated"},
                            {3, 2, 4},
                            {0.25, 0.5, 0.125},
                            {2, -1, 4},
                            {{{0, 1, 0}, {-1, 0, 0}, {0, 0, 1}}}};
    grid.validate();
    require(grid.cell_count() == 24 && grid.offset({2, 1, 3}) == 23, "storage ordering");
    for (std::size_t k = 0; k < 4; ++k)
        for (std::size_t j = 0; j < 2; ++j)
            for (std::size_t i = 0; i < 3; ++i) {
                const CellIndex c{i, j, k};
                require(grid.locate(grid.center(c)) == c, "rotated center mapping");
            }
    require(grid.locate(grid.world({0.25, 0.5, 0.125})) == CellIndex{1, 1, 1},
            "lower faces included");
    require(!grid.locate(grid.world({0.75, 0.25, 0.0})), "upper extent excluded");
    require(!grid.locate(grid.world({-0.0001, 0.25, 0.0})), "outside grid");
    auto invalid = grid;
    invalid.axes[0] = invalid.axes[1];
    require(rejected([&] { invalid.validate(); }), "repeated axes");
    invalid = grid;
    invalid.shape[0] = 0;
    require(rejected([&] { invalid.validate(); }), "empty grid");
}
void check_material() {
    const auto assigned = optical_medium(false);
    auto measured = assigned;
    measured.density.origin = PropertyOrigin::measured;
    measured.density.source = "Synthetic provenance test reading";
    measured.density.standard_uncertainty = Density::from_si(0.25);
    assigned.validate();
    measured.validate();
    require(assigned.density.origin == PropertyOrigin::assigned &&
                assigned.density != measured.density,
            "measured provenance");
    require(measured.density.standard_uncertainty->si_value() == 0.25, "density uncertainty");
    require(assigned.viscosity.state == MaterialState::liquid &&
                assigned.viscosity.value.in(units::millipascal_seconds) == 12,
            "liquid viscosity");
    require(assigned.young_modulus.state == MaterialState::solid &&
                assigned.young_modulus.value.in(units::megapascals) == 10,
            "solid stiffness");
    require(assigned.diffusivity.value.si_value() == 0.001 &&
                assigned.absorption.value.si_value() == 10 &&
                assigned.density.temperature.si_value() == 293.15,
            "property units and temperature");
    auto bad = assigned;
    bad.viscosity.state = MaterialState::solid;
    require(rejected([&] { bad.validate(); }), "phase mismatch");
    bad = measured;
    bad.density.standard_uncertainty = Density::from_si(-1);
    require(rejected([&] { bad.validate(); }), "negative uncertainty");
}
} // namespace
int main() {
    try {
        check_geometry();
        check_material();
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
    return 0;
}
