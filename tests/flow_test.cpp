#include "../lib/simulation/src/liquid_flow.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>
#include <numbers>
#include <stdexcept>

namespace {
using namespace wb::simulation;

void require(bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

ReferenceLiquid liquid(double viscosity) {
    ReferenceLiquid result;
    result.viscosity = wb::model::Viscosity::from_si(viscosity);
    return result;
}

double exact_fraction(double y, double fourier_time) {
    double result = y;
    for (int n = 1; n <= 24; ++n) {
        const double k = n * std::numbers::pi;
        const double sign = n % 2 == 0 ? 1.0 : -1.0;
        result += 2.0 * sign / k * std::sin(k * y) * std::exp(-k * k * fourier_time);
    }
    return result;
}

void run_plate_to(PlateShearState& state, double time_s) {
    while (state.time_s < time_s)
        advance_plate(state, time_s - state.time_s);
}

void test_plate() {
    constexpr double gap = PlateShearState::gap_m;
    constexpr double speed = PlateShearState::speed_m_s;
    auto first = start_plate(liquid(0.012), 48);
    auto second = start_plate(liquid(0.024), 48);
    const double timescale = gap * gap / (0.012 / 1000.0);
    const double probe_time = 0.10 * timescale;
    run_plate_to(first, probe_time);
    run_plate_to(second, probe_time);
    double largest_error{};
    for (std::size_t j = 1; j + 1 < first.velocity_m_s.size(); ++j) {
        const double y = static_cast<double>(j) / 48.0;
        largest_error = std::max(
            {largest_error, std::abs(first.velocity_m_s[j] / speed - exact_fraction(y, 0.1)),
             std::abs(second.velocity_m_s[j] / speed - exact_fraction(y, 0.2))});
    }
    require(largest_error < 0.005, "Transient profile differs from the startup Fourier solution");
    require(second.velocity_m_s[24] > first.velocity_m_s[24],
            "Midgap velocity lost its viscosity dependence");
    run_plate_to(first, timescale);
    run_plate_to(second, timescale);
    const auto a = plate_tractions(first);
    const auto b = plate_tractions(second);
    require(std::abs(a.upper_pa / 0.24 - 1) < 0.01 && std::abs(a.lower_pa / -0.24 - 1) < 0.01 &&
                std::abs(b.upper_pa / 0.48 - 1) < 0.01 && std::abs(b.lower_pa / -0.48 - 1) < 0.01,
            "Steady wall tractions differ from independent analytical values");
    require(std::abs(b.upper_pa / a.upper_pa - 2) < 0.02 &&
                std::abs(a.upper_pa + a.lower_pa) < 0.0001,
            "Doubled viscosity or steady force balance failed");
    std::cout << "Couette transient_max_error/U=" << largest_error << " tractions_Pa=" << a.lower_pa
              << ',' << a.upper_pa << ',' << b.lower_pa << ',' << b.upper_pa << '\n';
}

// Ritter's inviscid, initially dry dam break before either end wall affects
// the wave. Integrate each cell analytically to compare actual cell averages.
double ritter_primitive(double x, double time_s) {
    constexpr double g = 9.80665;
    constexpr double h = LiquidFlowState::reservoir_depth_m;
    const double c = std::sqrt(g * h);
    const double tail = -c * time_s;
    const double front = 2.0 * c * time_s;
    if (x <= tail)
        return h * (x - tail);
    const double width = front - tail;
    const double remaining = std::max(0.0, front - x);
    return (width * width * width - remaining * remaining * remaining) /
           (27.0 * g * time_s * time_s);
}

void test_release() {
    constexpr double target = 0.16;
    constexpr double expected_volume = 0.1368;
    // The positive vanishing-viscosity numerical limit permits comparison to
    // the inviscid analytical solution. It is a numerical fixture only.
    auto state = start_release(liquid(1e-8), 600);
    const double dx = state.spacing_m();
    require(std::abs(measure_volume_m3(state) - expected_volume) < 1e-12,
            "Wrong initial reservoir volume");
    double max_conservation_error{};
    while (state.time_s < target) {
        const auto previous_depth = state.depth_m;
        const auto step = advance_flow(state, target - state.time_s);
        require(step.face_discharge_m2_s.front() == 0.0 && step.face_discharge_m2_s.back() == 0.0,
                "Closed tank leaked through an end wall");
        for (std::size_t i = 0; i < state.depth_m.size(); ++i) {
            require(state.depth_m[i] >= 0.0, "Negative water depth");
            const double balance =
                state.depth_m[i] - previous_depth[i] +
                step.dt_s / dx * (step.face_discharge_m2_s[i + 1] - step.face_discharge_m2_s[i]);
            max_conservation_error = std::max(max_conservation_error, std::abs(balance));
        }
    }
    double l1_volume_error{};
    for (std::size_t i = 0; i < state.depth_m.size(); ++i) {
        const double left = static_cast<double>(i) * dx - state.gate_x_m;
        const double exact =
            (ritter_primitive(left + dx, target) - ritter_primitive(left, target)) / dx;
        l1_volume_error += std::abs(state.depth_m[i] - exact) * dx * state.width_m;
    }
    const double volume_error = std::abs(measure_volume_m3(state) - expected_volume);
    require(l1_volume_error / expected_volume < 0.03,
            "Release profile differs from the independent Ritter solution");
    require(max_conservation_error < 1e-14 && volume_error < 1e-12,
            "Shared face flux or total volume lost conservation");
    auto resumed = state;
    const auto uninterrupted = advance_flow(state, 0.01);
    const auto restored = advance_flow(resumed, 0.01);
    require(state.depth_m == resumed.depth_m && state.discharge_m2_s == resumed.discharge_m2_s &&
                uninterrupted.face_discharge_m2_s == restored.face_discharge_m2_s &&
                state.time_s == resumed.time_s,
            "Copied release checkpoint failed deterministic continuation");
    std::cout << "Tank cells=600 at_s=" << target
              << " relative_L1=" << l1_volume_error / expected_volume
              << " volume_drift_m3=" << volume_error << " cell_balance_m=" << max_conservation_error
              << '\n';
}

void test_basal_drag() {
    for (double viscosity : {0.012, 0.024}) {
        auto state = start_release(liquid(viscosity), 40);
        std::ranges::fill(state.depth_m, 0.01);
        std::ranges::fill(state.discharge_m2_s, 0.001);
        // In this locally uniform patch the hyperbolic flux difference is
        // zero for one step. The closed walls influence only the end cells.
        const auto step = advance_flow(state, 0.01);
        const double expected = 0.001 * std::exp(-3.0 * (viscosity / 1000.0) * 0.01 / 0.0001);
        require(step.dt_s == 0.01 && std::abs(state.discharge_m2_s[20] - expected) < 1e-15,
                "Tank basal drag failed the uniform-patch exponential solution");
    }
}

void test_rejections() {
    for (double value : {0.0, -0.01, std::numeric_limits<double>::infinity(),
                         std::numeric_limits<double>::quiet_NaN()}) {
        bool plate_rejected{}, tank_rejected{};
        try {
            (void)start_plate(liquid(value), 16);
        } catch (const std::invalid_argument&) {
            plate_rejected = true;
        }
        try {
            (void)start_release(liquid(value), 16);
        } catch (const std::invalid_argument&) {
            tank_rejected = true;
        }
        require(plate_rejected && tank_rejected, "Invalid viscosity admitted to an experiment");
    }
    auto state = start_release(liquid(0.001), 123);
    require(std::abs(measure_volume_m3(state) - 0.1368) < 1e-12,
            "Gate crossing a cell changed volume");
    auto prior = state;
    bool rejected = false;
    try {
        (void)advance_flow(state, -0.01);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected && state.depth_m == prior.depth_m &&
                state.discharge_m2_s == prior.discharge_m2_s && state.time_s == prior.time_s,
            "Invalid time step modified the last valid state");
}

double tagged_volume(const ReleaseExperiment& state) {
    double depth_sum{};
    for (std::size_t i = 0; i < state.concentration.size(); ++i)
        depth_sum += state.concentration[i] * state.flow.depth_m[i];
    return depth_sum * state.flow.spacing_m() * state.flow.width_m;
}

void run_release_to(ReleaseExperiment& state, double end_s) {
    while (state.flow.time_s < end_s)
        advance_release_experiment(state, end_s - state.flow.time_s);
}

void test_moving_water_tracer() {
    constexpr std::size_t n = 300;
    constexpr double end_s = 2.0;
    auto clear_water = start_release_experiment(liquid(0.001), n);
    auto paired = start_release_experiment(liquid(0.002), n);
    require(clear_water.flow.liquid.density == paired.flow.liquid.density &&
                clear_water.flow.liquid.temperature == paired.flow.liquid.temperature &&
                clear_water.flow.liquid.viscosity != paired.flow.liquid.viscosity &&
                clear_water.flow.depth_m == paired.flow.depth_m &&
                clear_water.flow.discharge_m2_s == paired.flow.discharge_m2_s &&
                clear_water.concentration == paired.concentration &&
                clear_water.front_history == paired.front_history &&
                clear_water.arrivals == paired.arrivals,
            "Paired experiments differ in more than the assigned dynamic viscosity");
    require(std::abs(tagged_volume(clear_water) - 0.0342) < 1e-12,
            "Initial stripe did not integrate to its analytical volume");
    run_release_to(clear_water, end_s);
    run_release_to(paired, end_s);
    for (const auto* state : {&clear_water, &paired}) {
        require(std::abs(measure_volume_m3(state->flow) - 0.1368) < 1e-11 &&
                    std::abs(tagged_volume(*state) - 0.0342) < 1e-11 &&
                    std::ranges::all_of(state->concentration,
                                        [](double c) { return c >= 0 && c <= 1; }),
                "Water or tagged inventory drifted outside its tolerance");
        bool moved = false;
        for (std::size_t i = n / 3; i < n; ++i)
            moved = moved || state->concentration[i] * state->flow.depth_m[i] > 1e-6;
        require(moved, "Dye stripe did not travel beyond its original reservoir");
        require(state->front_history.front().distance_from_gate->si_value() == 0.0 &&
                    state->front_history.back().time.si_value() == end_s,
                "Front history lost its physical clock");
        for (const auto& sample : state->front_history) {
            require(sample.distance_from_gate && sample.tank_x &&
                        std::abs(sample.tank_x->si_value() - state->flow.gate_x_m -
                                 sample.distance_from_gate->si_value()) < 1e-12,
                    "Gate-relative and tank-frame front coordinates disagree");
        }
        for (std::size_t i = 0; i < state->arrivals.size(); ++i) {
            const auto& arrival = state->arrivals[i];
            require(arrival &&
                        arrival->distance_from_gate.si_value() == state->station_distances_m[i] &&
                        arrival->last_before <= arrival->interpolated &&
                        arrival->interpolated <= arrival->first_at_or_after,
                    "Missing or improperly bracketed survey-station crossing");
        }
        std::cout << "mu_Pa_s=" << state->flow.liquid.viscosity.si_value()
                  << " tag_m3=" << tagged_volume(*state)
                  << " gate_station_arrivals_s=" << state->arrivals[0]->interpolated.si_value()
                  << ',' << state->arrivals[1]->interpolated.si_value() << ','
                  << state->arrivals[2]->interpolated.si_value() << '\n';
    }
    require(clear_water.flow.depth_m != paired.flow.depth_m &&
                std::abs(clear_water.arrivals[2]->interpolated.si_value() -
                         paired.arrivals[2]->interpolated.si_value()) > 1e-5,
            "Computed liquid motion failed to respond to assigned viscosity");
    const std::vector<double> uniform(n, 0.375);
    auto constant = start_release_experiment(liquid(0.001), n, uniform);
    run_release_to(constant, end_s);
    double constant_error{};
    for (std::size_t i = 0; i < n; ++i)
        if (constant.flow.depth_m[i] > 0)
            constant_error = std::max(constant_error, std::abs(constant.concentration[i] - 0.375));
    require(constant_error < 1e-10, "Newly wetted liquid lost its uniform concentration");
    std::cout << "wet_cell_uniform_error=" << constant_error << '\n';
}

void test_front_operator() {
    auto tank = start_release(liquid(0.001), 12);
    tank.time_s = 0.75;
    tank.depth_m = {0.30, 0.20, 0.09, 0.01, 0, 0, 0, 0, 0, 0, 0.2, 0};
    auto front = measure_release_front(tank, 0.05);
    require(front.tank_x && std::abs(front.tank_x->si_value() - 1.5) < 1e-13 &&
                front.time.si_value() == 0.75,
            "Disconnected downstream island changed the front");
    std::ranges::fill(tank.depth_m, 0.0);
    front = measure_release_front(tank);
    require(!front.tank_x && !front.distance_from_gate && front.time.si_value() == 0.75,
            "Unresolved front was turned into a coordinate");
}
} // namespace

int main() {
    try {
        test_plate();
        test_release();
        test_basal_drag();
        test_rejections();
        test_moving_water_tracer();
        test_front_operator();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
