#include "../lib/simulation/src/reference_fields.hpp"
#include "../lib/simulation/src/tracer_transport.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <numbers>
#include <stdexcept>

namespace {
using namespace wb;

void require(bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

std::array<double, 2> field_inventory(const model::RunSpec& run, const model::FieldBlock& field) {
    std::array<double, 2> masses{};
    const auto cell_mass = run.geometry.cell_volume() * run.materials[0].density.value.si_value();
    for (std::size_t i = 0; i < field.tracer.size(); ++i) {
        const auto occupied_mass = cell_mass * field.occupancy[i];
        masses[0] += occupied_mass * (1 - field.tracer[i]);
        masses[1] += occupied_mass * field.tracer[i];
    }
    return masses;
}

void check_field(const model::RunSpec& run, double expected_band_tag) {
    const auto field = simulation::make_initial_tracer(run);
    require(field == simulation::make_initial_tracer(run),
            "reference fixture did not replay exactly");
    const auto masses = field_inventory(run, field);
    for (std::size_t component = 0; component < 2; ++component) {
        const double expected = run.batch.components()[component].mass.si_value();
        require(std::abs(masses[component] - expected) < 1e-12 + 1e-10 * expected,
                "field independently integrated to the wrong component mass");
    }
    require(field.tracer[run.geometry.offset({9, 9, 4})] == 1, "core probe missed tag");
    require(field.tracer[run.geometry.offset({5, 5, 2})] == expected_band_tag,
            "predeclared band probe mismatch");
    require(field.tracer.front() == 0, "far corner probe unexpected tag");
    require(field.attenuation.front() == 10 &&
                field.attenuation[run.geometry.offset({9, 9, 4})] == 40,
            "optical endpoints disagree with their media");
}

void check_initial_fields() {
    auto baseline = model::make_optical_run(model::RunId{"baseline"}, "test");
    check_field(baseline, 0);
    check_field(model::make_optical_run(model::RunId{"development"}, "test",
                                        model::OpticalPreset::development),
                1);
    baseline.initial.tag_center_fraction = {0, 0, 0};
    auto shifted = simulation::make_initial_tracer(baseline);
    require(shifted.tracer.front() == 1 &&
                std::abs(field_inventory(baseline, shifted)[1] - 1) < 1e-10,
            "saved placement must move tag without changing inventory");
    baseline.batch = model::from_masses(model::BatchRevisionId{"partial"},
                                        {{baseline.materials[0].id, model::Mass::from_si(.123125)},
                                         {baseline.materials[1].id, model::Mass::from_si(.07725)}});
    const auto partial = simulation::make_initial_tracer(baseline);
    const auto masses = field_inventory(baseline, partial);
    require(std::abs(masses[0] - .123125) < 1e-12 && std::abs(masses[1] - .07725) < 1e-12,
            "partial layer and fractional tag cell must preserve each component");
    require(partial.occupancy.front() > 0 && partial.occupancy.front() < 1 &&
                partial.occupancy.back() == 0 && partial.attenuation.back() == 0,
            "partial and empty optical support");
    require(std::any_of(partial.tracer.begin(), partial.tracer.end(),
                        [](double f) { return f > 0 && f < 1; }),
            "last partial tag cell was rounded");
}

void check_closed_flow() {
    const model::GridGeometry grid{model::GeometryId{"non-square"}, {9, 7, 2}, {.015, .009, .011}};
    const auto flow = simulation::make_reference_field(grid, model::Time::from_si(8));
    const auto [nx, ny, nz] = grid.shape;
    double max_div = 0, max_speed = 0;
    for (std::size_t j = 0; j < ny; ++j) {
        require(flow.x_faces[j * (nx + 1)] == 0 && flow.x_faces[j * (nx + 1) + nx] == 0,
                "x wall leaks");
        for (std::size_t i = 0; i < nx; ++i) {
            require(flow.y_faces[i] == 0 && flow.y_faces[ny * nx + i] == 0, "y wall leaks");
            const auto div =
                (flow.x_faces[j * (nx + 1) + i + 1] - flow.x_faces[j * (nx + 1) + i]) /
                    grid.spacing[0] +
                (flow.y_faces[(j + 1) * nx + i] - flow.y_faces[j * nx + i]) / grid.spacing[1];
            max_div = std::max(max_div, std::abs(div));
            max_speed = std::max(max_speed, std::abs(flow.x_faces[j * (nx + 1) + i]));
        }
    }
    require(max_div < 1e-12 && max_speed > 0,
            "prescribed circulation must be nonzero and discretely divergence-free");
}
} // namespace

namespace {
struct DecayResult {
    double crossing, spatial_error, temporal_error;
};

DecayResult decay(std::size_t n, double d, double dt) {
    const double length = .1, dx = length / static_cast<double>(n), k = std::numbers::pi / length;
    const model::GridGeometry g{model::GeometryId{"slab"}, {n, 1, 1}, {dx, 1, 1}};
    const simulation::ReferenceCirculation still{std::vector<double>(n + 1),
                                                 std::vector<double>(2 * n)};
    const auto op = simulation::make_tracer_operator(g, std::vector<double>(n, 1),
                                                     model::Diffusivity::from_si(d), still);
    std::vector<double> mode(n), c(n);
    double norm = 0;
    for (std::size_t i = 0; i < n; ++i) {
        mode[i] = (std::sin(k * dx * static_cast<double>(i + 1)) -
                   std::sin(k * dx * static_cast<double>(i))) /
                  (k * dx);
        norm += mode[i] * mode[i];
        c[i] = .5 + .25 * mode[i];
    }
    double previous = .25, crossing = 0, space = 0, time = 0;
    const auto semi_rate =
        4 * d * std::pow(std::sin(std::numbers::pi / (2 * static_cast<double>(n))), 2) / (dx * dx);
    const auto steps = std::llround(.8 / dt), observation = std::llround(.25 / dt);
    for (long long step = 1; step <= steps; ++step) {
        simulation::advance_tracer(op, c, model::Time::from_si(dt));
        double amplitude = 0;
        for (std::size_t i = 0; i < n; ++i)
            amplitude += (c[i] - .5) * mode[i];
        amplitude /= norm;
        if (previous > .125 && amplitude <= .125)
            crossing =
                (static_cast<double>(step - 1) + (.125 - previous) / (amplitude - previous)) * dt;
        if (step == observation) {
            const double t = static_cast<double>(step) * dt;
            for (std::size_t i = 0; i < n; ++i) {
                space += std::abs(c[i] - (.5 + .25 * std::exp(-d * k * k * t) * mode[i])) /
                         static_cast<double>(n);
                time += std::abs(c[i] - (.5 + .25 * std::exp(-semi_rate * t) * mode[i])) /
                        static_cast<double>(n);
            }
        }
        previous = amplitude;
    }
    const auto budget = simulation::tracer_budget(op, c);
    require(std::abs(budget.tagged_volume_m3 / budget.occupied_volume_m3 - .5) < 1e-10,
            "cosine dye mass drift");
    return {crossing, space, time};
}

void check_decay_refinement() {
    double previous_space = 1, previous_time = 1;
    for (const auto n : {16U, 32U, 64U}) {
        const auto r = decay(n, .001, .0001);
        std::cout << "slab n=" << n << " dt=0.0001 field_L1=" << r.spatial_error
                  << " half_time=" << r.crossing << '\n';
        require(r.spatial_error < previous_space,
                "independent spatial refinement did not reduce error");
        previous_space = r.spatial_error;
        if (n == 64)
            require(std::abs(r.crossing / .7023049277268288 - 1) < .01,
                    "cosine fine half-time error");
    }
    for (const auto dt : {.001, .0005, .00025}) {
        const auto r = decay(32, .001, dt);
        std::cout << "slab n=32 dt=" << dt << " temporal_L1=" << r.temporal_error << '\n';
        require(r.temporal_error < previous_time,
                "independent temporal refinement did not reduce error");
        previous_time = r.temporal_error;
    }
    const auto first = decay(64, .001, .0001), twice = decay(64, .002, .0001);
    require(std::abs(twice.crossing / .3511524638634144 - 1) < .01 &&
                std::abs(first.crossing / twice.crossing - 2) < .02,
            "doubling diffusivity did not halve the crossing time");
    std::cout << "double-D half_time=" << twice.crossing
              << " ratio=" << first.crossing / twice.crossing << '\n';
}

void rotation(std::size_t na, double dt) {
    constexpr std::size_t nr = 8;
    constexpr double radius = .05;
    const auto disk = simulation::make_disk_rotation(radius, .01, nr, na, model::Time::from_si(8));
    const double da = 2 * std::numbers::pi / static_cast<double>(na),
                 dr = radius / static_cast<double>(nr);
    auto exact = [&](std::size_t r, std::size_t a, double t) {
        const double lo = static_cast<double>(r) * dr, hi = lo + dr;
        const double rm = (2. / 3.) * (hi * hi + hi * lo + lo * lo) / (hi + lo);
        const double angle = static_cast<double>(a) * da - 2 * std::numbers::pi * t / 8;
        return .5 + .25 * (rm / radius) * (std::sin(angle + da) - std::sin(angle)) / da;
    };
    std::vector<double> c(nr * na);
    for (std::size_t r = 0; r < nr; ++r)
        for (std::size_t a = 0; a < na; ++a)
            c[r * na + a] = exact(r, a, 0);
    const auto start = simulation::tracer_budget(disk, c);
    const auto steps = std::llround(8 / dt);
    for (long long s = 1; s <= steps; ++s) {
        simulation::advance_tracer(disk, c, model::Time::from_si(dt));
        if (s != steps / 4 && s != steps)
            continue;
        double error = 0, dot = 0, norm = 0;
        for (std::size_t r = 0; r < nr; ++r)
            for (std::size_t a = 0; a < na; ++a) {
                const auto i = r * na + a;
                const double e = exact(r, a, static_cast<double>(s) * dt);
                error += disk.volume_m3[i] * std::abs(c[i] - e);
                dot += disk.volume_m3[i] * (c[i] - .5) * (e - .5);
                norm += disk.volume_m3[i] * (e - .5) * (e - .5);
            }
        error /= start.occupied_volume_m3;
        const auto end = simulation::tracer_budget(disk, c);
        require(std::abs((end.tagged_volume_m3 - start.tagged_volume_m3) /
                         start.occupied_volume_m3) < 1e-10,
                "disk dye mass drift");
        if (na == 128 && dt == .03125)
            require(error < (s == steps ? .012 : .005),
                    "fine disk fixture exceeded declared error");
        std::cout << "disk na=" << na << " dt=" << dt << " t=" << static_cast<double>(s) * dt
                  << " field_L1=" << error << " contrast_loss=" << 1 - dot / norm << '\n';
    }
}
void check_transport() {
    const auto run = model::make_optical_run(model::RunId{"uniform"}, "test");
    auto field = simulation::make_initial_tracer(run);
    std::fill(field.tracer.begin(), field.tracer.end(), .25);
    require(simulation::advance_tracer(run, field, model::Time::from_si(.1)) >= 20,
            "run ignored maximum optical solver step");
    for (double x : field.tracer)
        require(std::abs(x - .25) < 1e-10, "uniform dye developed a false gradient");
    auto changed = simulation::make_initial_tracer(run);
    const auto original = changed;
    simulation::advance_tracer(run, changed, model::Time::from_si(.01));
    require(changed.tracer != original.tracer &&
                std::abs(field_inventory(run, changed)[1] - 1) < 1e-10,
            "optical run must evolve without changing dye inventory");
    const auto valid = changed;
    try {
        simulation::advance_tracer(run, changed, model::Time::from_si(-1));
        require(false, "invalid elapsed time accepted");
    } catch (const std::invalid_argument&) {
    }
    require(changed == valid, "failed step altered the accepted optical field");
    check_decay_refinement();
    for (const auto n : {32U, 64U, 128U})
        rotation(n, .03125);
    rotation(128, .015625);
    rotation(128, .0078125);
}
} // namespace

int main() {
    try {
        check_initial_fields();
        check_closed_flow();
        check_transport();
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}
