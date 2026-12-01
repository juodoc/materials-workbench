#pragma once

#include <wb/model/units.hpp>

#include <cstddef>
#include <vector>

namespace wb::simulation {

// Single-phase, constant-property reference liquid in two fixed verification fixtures.
struct ReferenceLiquid {
    model::Density density = model::Density::from_si(1000.0);
    model::Viscosity viscosity = model::Viscosity::from_si(0.001);
    model::Temperature temperature = model::Temperature::from_si(293.15);
    [[nodiscard]] double kinematic_viscosity() const;
    bool operator==(const ReferenceLiquid&) const = default;
};

struct PlateShearState {
    static constexpr double gap_m = 0.01;
    static constexpr double speed_m_s = 0.2;
    ReferenceLiquid liquid;
    double time_s{};
    std::vector<double> velocity_m_s; // nodes, starting at the lower fixed plate
};

[[nodiscard]] PlateShearState start_plate(ReferenceLiquid liquid, std::size_t intervals);
double advance_plate(PlateShearState& state, double maximum_dt_s);

struct WallShear {
    double lower_pa;
    double upper_pa;
};
[[nodiscard]] WallShear plate_tractions(const PlateShearState& state); // wall on fluid

struct LiquidFlowState {
    static constexpr double length_m = 6.0;
    static constexpr double width_m = 0.30;
    static constexpr double gate_x_m = 1.52;
    static constexpr double reservoir_depth_m = 0.30;
    ReferenceLiquid liquid;
    double time_s{};
    std::vector<double> depth_m;
    std::vector<double> discharge_m2_s; // depth times depth-averaged axial velocity
    [[nodiscard]] double spacing_m() const;
};

struct FlowStep {
    double dt_s;
    // n+1 left-to-right liquid fluxes used in this accepted depth update, per metre of width.
    std::vector<double> face_discharge_m2_s;
};

[[nodiscard]] LiquidFlowState start_release(ReferenceLiquid liquid, std::size_t columns);
[[nodiscard]] FlowStep advance_flow(LiquidFlowState& state, double maximum_dt_s);
[[nodiscard]] double measure_volume_m3(const LiquidFlowState& state);

} // namespace wb::simulation
