#include "liquid_flow.hpp"
#include "tracer_transport.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <stdexcept>

namespace wb::simulation {
namespace {
constexpr double gravity_m_s2 = 9.80665;
constexpr double cfl = 0.45;
// Retain liquid mass at the wet/dry edge, where dividing tiny discharges by tiny
// depths can otherwise create an arbitrarily high apparent velocity.
constexpr double momentum_dry_depth_m = 1e-12;

bool positive_finite(double value) {
    return std::isfinite(value) && value > 0.0;
}

void check_clock(double time_s, double dt_s) {
    if (!std::isfinite(time_s) || time_s < 0.0 || !positive_finite(dt_s) ||
        !std::isfinite(time_s + dt_s) || time_s + dt_s <= time_s)
        throw std::invalid_argument("Flow step must advance a finite physical clock");
}

void check_resolution(std::size_t cells) {
    if (cells < 4 || cells == std::numeric_limits<std::size_t>::max())
        throw std::invalid_argument("Reference fixture needs at least four intervals");
}

void check_plate(const PlateShearState& state) {
    if (state.velocity_m_s.size() < 5 || state.velocity_m_s.front() != 0.0 ||
        state.velocity_m_s.back() != PlateShearState::speed_m_s ||
        !std::ranges::all_of(state.velocity_m_s, [](double speed) { return std::isfinite(speed); }))
        throw std::invalid_argument("Invalid plate velocity profile or wall boundary");
}

struct Column {
    double depth;
    double discharge;
    [[nodiscard]] double velocity() const {
        return depth > momentum_dry_depth_m ? discharge / depth : 0.0;
    }
};

struct Interface {
    double mass_flux;
    double momentum_flux;
    double max_wave_speed;
};

Interface riemann_flux(Column left, Column right) {
    if (left.depth == 0.0 && right.depth == 0.0)
        return {};
    const double ul = left.velocity();
    const double ur = right.velocity();
    const double cl = std::sqrt(gravity_m_s2 * left.depth);
    const double cr = std::sqrt(gravity_m_s2 * right.depth);
    // A rarefaction into dry ground reaches u +/- 2c at its dry tip.
    const double slow = left.depth == 0.0    ? ur - 2.0 * cr
                        : right.depth == 0.0 ? ul - cl
                                             : std::min(ul - cl, ur - cr);
    const double fast = right.depth == 0.0  ? ul + 2.0 * cl
                        : left.depth == 0.0 ? ur + cr
                                            : std::max(ul + cl, ur + cr);
    const double speed = std::max(std::abs(slow), std::abs(fast));
    const double fl = left.discharge * ul + 0.5 * gravity_m_s2 * left.depth * left.depth;
    const double fr = right.discharge * ur + 0.5 * gravity_m_s2 * right.depth * right.depth;
    if (slow >= 0)
        return {left.discharge, fl, speed};
    if (fast <= 0)
        return {right.discharge, fr, speed};
    const double inverse_span = 1.0 / (fast - slow);
    return {(fast * left.discharge - slow * right.discharge +
             slow * fast * (right.depth - left.depth)) *
                inverse_span,
            (fast * fl - slow * fr + slow * fast * (right.discharge - left.discharge)) *
                inverse_span,
            speed};
}

void check_release(const LiquidFlowState& state) {
    check_resolution(state.depth_m.size());
    if (state.depth_m.size() != state.discharge_m2_s.size())
        throw std::invalid_argument("Water depth and discharge sizes differ");
    for (std::size_t i = 0; i < state.depth_m.size(); ++i) {
        if (!std::isfinite(state.depth_m[i]) || state.depth_m[i] < 0.0 ||
            !std::isfinite(state.discharge_m2_s[i]) ||
            (state.depth_m[i] <= momentum_dry_depth_m && state.discharge_m2_s[i] != 0.0))
            throw std::invalid_argument("Invalid release column depth or discharge");
    }
}
} // namespace

double ReferenceLiquid::kinematic_viscosity() const {
    if (!positive_finite(viscosity.si_value()) || !positive_finite(density.si_value()) ||
        !positive_finite(temperature.si_value()))
        throw std::invalid_argument("Reference liquid requires positive finite SI properties");
    const double nu = viscosity.si_value() / density.si_value();
    if (!positive_finite(nu))
        throw std::invalid_argument("Kinematic viscosity is outside the representable range");
    return nu;
}

PlateShearState start_plate(ReferenceLiquid liquid, std::size_t intervals) {
    (void)liquid.kinematic_viscosity();
    check_resolution(intervals);
    PlateShearState state{liquid, 0.0, std::vector<double>(intervals + 1, 0.0)};
    state.velocity_m_s.back() = PlateShearState::speed_m_s;
    return state;
}

double advance_plate(PlateShearState& state, double maximum_dt_s) {
    check_clock(state.time_s, maximum_dt_s);
    check_plate(state);
    const double nu = state.liquid.kinematic_viscosity();
    const double dy = state.gap_m / static_cast<double>(state.velocity_m_s.size() - 1);
    const double dt = std::min(maximum_dt_s, cfl * dy * dy / nu);
    check_clock(state.time_s, dt);
    const double ratio = nu * dt / (dy * dy);
    auto next = state.velocity_m_s;
    for (std::size_t i = 1; i + 1 < next.size(); ++i) {
        next[i] = (1.0 - 2.0 * ratio) * state.velocity_m_s[i] +
                  ratio * (state.velocity_m_s[i - 1] + state.velocity_m_s[i + 1]);
        if (!std::isfinite(next[i]))
            throw std::runtime_error("Nonfinite plate velocity");
    }
    state.velocity_m_s.swap(next);
    state.time_s += dt;
    return dt;
}

WallShear plate_tractions(const PlateShearState& state) {
    check_plate(state);
    (void)state.liquid.kinematic_viscosity();
    const auto& u = state.velocity_m_s;
    const auto end = u.size() - 1;
    const double mu_over_2dy =
        state.liquid.viscosity.si_value() * static_cast<double>(end) / (2.0 * state.gap_m);
    return {-mu_over_2dy * (-3.0 * u[0] + 4.0 * u[1] - u[2]),
            mu_over_2dy * (3.0 * u[end] - 4.0 * u[end - 1] + u[end - 2])};
}

double LiquidFlowState::spacing_m() const {
    check_resolution(depth_m.size());
    return length_m / static_cast<double>(depth_m.size());
}

LiquidFlowState start_release(ReferenceLiquid liquid, std::size_t columns) {
    (void)liquid.kinematic_viscosity();
    check_resolution(columns);
    LiquidFlowState state{liquid, 0.0, std::vector<double>(columns),
                          std::vector<double>(columns, 0.0)};
    const double dx = state.spacing_m();
    for (std::size_t i = 0; i < columns; ++i) {
        const double start = static_cast<double>(i) * dx;
        state.depth_m[i] =
            state.reservoir_depth_m * std::clamp((state.gate_x_m - start) / dx, 0.0, 1.0);
    }
    return state;
}

FlowStep advance_flow(LiquidFlowState& state, double maximum_dt_s) {
    check_clock(state.time_s, maximum_dt_s);
    check_release(state);
    const double nu = state.liquid.kinematic_viscosity();
    const std::size_t cells = state.depth_m.size();
    std::vector<Interface> faces(cells + 1);
    Column left{state.depth_m.front(), -state.discharge_m2_s.front()};
    double maximum_speed{};
    for (std::size_t face = 0; face <= cells; ++face) {
        const Column right = face < cells ? Column{state.depth_m[face], state.discharge_m2_s[face]}
                                          : Column{left.depth, -left.discharge};
        faces[face] = riemann_flux(left, right);
        maximum_speed = std::max(maximum_speed, faces[face].max_wave_speed);
        left = right;
    }
    const double dx = state.spacing_m();
    const double dt =
        maximum_speed > 0.0 ? std::min(maximum_dt_s, cfl * dx / maximum_speed) : maximum_dt_s;
    check_clock(state.time_s, dt);
    FlowStep step{dt, std::vector<double>(cells + 1)};
    std::vector<double> depth(cells), discharge(cells);
    for (std::size_t i = 0; i <= cells; ++i)
        step.face_discharge_m2_s[i] = faces[i].mass_flux;
    for (std::size_t i = 0; i < cells; ++i) {
        depth[i] = state.depth_m[i] - dt / dx * (faces[i + 1].mass_flux - faces[i].mass_flux);
        const double conservative_q =
            state.discharge_m2_s[i] -
            dt / dx * (faces[i + 1].momentum_flux - faces[i].momentum_flux);
        if (!std::isfinite(depth[i]) || depth[i] < 0.0 || !std::isfinite(conservative_q))
            throw std::runtime_error(
                "Invalid finite-volume update; retained preceding release state");
        // Exact frozen-depth Poiseuille drag substep, q_t = -3 nu q/h^2.
        if (depth[i] > momentum_dry_depth_m)
            discharge[i] = conservative_q * std::exp(-3.0 * nu * dt / (depth[i] * depth[i]));
    }
    state.depth_m.swap(depth);
    state.discharge_m2_s.swap(discharge);
    state.time_s += dt;
    return step;
}

double measure_volume_m3(const LiquidFlowState& state) {
    check_release(state);
    return std::accumulate(state.depth_m.begin(), state.depth_m.end(), 0.0) * state.spacing_m() *
           state.width_m;
}

FrontObservation measure_release_front(const LiquidFlowState& flow, double threshold) {
    check_release(flow);
    if (!positive_finite(threshold) || !std::isfinite(flow.time_s) || flow.time_s < 0.0)
        throw std::invalid_argument("Front measurement requires a positive depth and valid time");
    FrontObservation observation{model::Time::from_si(flow.time_s), {}, {}};
    const double dx = flow.spacing_m();
    const auto wet =
        std::ranges::find_if(flow.depth_m, [threshold](double h) { return h >= threshold; });
    if (wet == flow.depth_m.end())
        return observation;
    const auto start = static_cast<std::size_t>(wet - flow.depth_m.begin());
    if (static_cast<double>(start) * dx >= flow.gate_x_m)
        return observation; // No currently resolved connection to the original reservoir.
    std::size_t last = start;
    while (last + 1 < flow.depth_m.size() && flow.depth_m[last + 1] >= threshold)
        ++last;
    double position = flow.length_m;
    if (last + 1 < flow.depth_m.size()) {
        const double fraction =
            (flow.depth_m[last] - threshold) / (flow.depth_m[last] - flow.depth_m[last + 1]);
        position = (static_cast<double>(last) + 0.5 + fraction) * dx;
    }
    observation.tank_x = model::Length::from_si(position);
    observation.distance_from_gate = model::Length::from_si(position - flow.gate_x_m);
    return observation;
}

ReleaseExperiment start_release_experiment(ReferenceLiquid liquid, std::size_t columns,
                                           std::span<const double> initial_fraction) {
    auto flow = start_release(liquid, columns);
    if (!initial_fraction.empty() &&
        (initial_fraction.size() != columns ||
         !std::ranges::all_of(initial_fraction, [](double c) { return c >= 0.0 && c <= 1.0; })))
        throw std::invalid_argument("Initial tracer fraction must match the fixed tank grid");
    const double dx = flow.spacing_m();
    std::vector<double> concentration(columns);
    for (std::size_t i = 0; i < columns; ++i) {
        if (flow.depth_m[i] == 0)
            continue;
        if (!initial_fraction.empty()) {
            concentration[i] = initial_fraction[i];
            continue;
        }
        const double x = static_cast<double>(i) * dx;
        const double tagged_width = std::max(0.0, std::min(x + dx, 0.75 * flow.gate_x_m) -
                                                      std::max(x, 0.50 * flow.gate_x_m));
        const double wet_width = dx * flow.depth_m[i] / flow.reservoir_depth_m;
        concentration[i] = std::clamp(tagged_width / wet_width, 0.0, 1.0);
    }
    // At the release instant the specified vertical gate is the exact front.
    FrontObservation initial{{}, model::Length::from_si(flow.gate_x_m), model::Length{}};
    return {std::move(flow), std::move(concentration), {initial}, {}};
}

double advance_release_experiment(ReleaseExperiment& state, double maximum_dt_s) {
    if (state.front_history.empty() ||
        state.front_history.back().time.si_value() != state.flow.time_s)
        throw std::invalid_argument("Release observation and solver clocks disagree");
    auto next = state.flow;
    const auto step = advance_flow(next, maximum_dt_s);
    auto tracer = advect_release_tracer(state.flow.depth_m, next.depth_m, state.concentration,
                                        step.face_discharge_m2_s, step.dt_s / next.spacing_m());
    const auto front = measure_release_front(next);
    const auto& previous = state.front_history.back();
    auto arrivals = state.arrivals;
    if (previous.distance_from_gate && front.distance_from_gate) {
        for (std::size_t i = 0; i < arrivals.size(); ++i) {
            const auto marker = model::Length::from_si(state.station_distances_m[i]);
            if (!arrivals[i] && *previous.distance_from_gate < marker &&
                *front.distance_from_gate >= marker) {
                const double weight = (marker - *previous.distance_from_gate) /
                                      (*front.distance_from_gate - *previous.distance_from_gate);
                arrivals[i] =
                    ArrivalCrossing{marker, previous.time, front.time,
                                    previous.time + (front.time - previous.time) * weight};
            }
        }
    }
    state.front_history.push_back(front);
    state.arrivals = arrivals;
    state.flow = std::move(next);
    state.concentration.swap(tracer);
    return step.dt_s;
}
} // namespace wb::simulation
