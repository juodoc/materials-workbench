#include <bit>
#include <iostream>
#include <string_view>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif
#include <stdexcept>
#include <wb/analysis/inspection.hpp>
#include <wb/analysis/sampling.hpp>
using namespace wb;
namespace {
void require(bool yes, const char* message) {
    if (!yes)
        throw std::runtime_error(message);
}
void close_to(double a, double b, const char* msg) {
    require(std::abs(a - b) < 1e-12, msg);
}
void check_sampling() {
    model::GridGeometry g{model::GeometryId{"sample-frame"}, {2, 1, 1}, {1, 1, 1}};
    model::Snapshot s{
        {model::RunId{"sample-run"}, 4}, model::Time::from_si(.5), g, {{1, 1}, {.1, .4}, {10, 40}}};
    const model::SampleRegion cropped{g.id, {.75, .125, .25}, {1.75, .625, .75}};
    auto sample = analysis::sample_region(s, model::SampleId{"bounded"}, cropped);
    close_to(*sample.mean, .325, "bounded mean");
    close_to(*sample.standard_deviation, std::sqrt(27. / 1600), "bounded spread");
    close_to(sample.occupied_volume.si_value(), .25, "fractional cell support");
    auto total = analysis::batch_statistics(s);
    close_to(*total.mean, .25, "batch mean");
    close_to(*total.standard_deviation, .15, "population spread");
    s.fields.tracer = {.2, .2};
    close_to(*analysis::sample_region(s, model::SampleId{"flat"}, cropped).mean,
             *analysis::batch_statistics(s).mean, "uniform samples");
    s.fields.occupancy = {0, 0};
    auto empty = analysis::sample_region(s, model::SampleId{"empty"}, cropped);
    require(!empty.mean && !empty.missing_reason.empty() && empty.occupied_volume.si_value() == 0,
            "empty sample");
}
void check_sphere_rays(model::Snapshot& s) {
    constexpr double radius = 0.005;
    constexpr double side = 0.05;
    constexpr double absorption_per_m = 20;
    s.fields.attenuation.assign(s.grid.cell_count(), absorption_per_m);
    const model::Vec3 center{0.025, 0.025, 0.025};
    const auto point = analysis::optical_transmission(s, center, center);
    require(point.optical_depth == 0 && point.transmission == 1, "zero-length optical path");
    const double half_diagonal = std::sqrt(3.) * s.grid.spacing[0] / 2;
    for (double offset : {0., 0.003, 0.005}) {
        const auto analytic = [offset](double r) {
            const double chord = 2 * std::sqrt(std::max(0., r * r - offset * offset));
            return std::exp(-absorption_per_m * (side - chord));
        };
        // Each voxel center is at most half a cell diagonal from any point in its cube.
        const double lower = analytic(radius - half_diagonal);
        const double upper = analytic(radius + half_diagonal);
        const auto ray = analysis::optical_transmission(s, {-0.01, center[1] + offset, center[2]},
                                                        {0.06, center[1] + offset, center[2]});
        require(ray.transmission >= lower - 1e-12 && ray.transmission <= upper + 1e-12,
                "voxel ray outside independent sphere-chord bounds");
        std::cout << "ray n=" << s.grid.shape[0] << " offset_m=" << offset
                  << " T=" << ray.transmission << " analytic=" << analytic(radius) << " bounds=["
                  << lower << "," << upper << "]\n";
    }
}
void check_inspection() {
    constexpr double pi = 3.14159265358979323846;
    for (double shift : {0., .5}) {
        double previous_width = 1.;
        for (std::size_t n : {20U, 40U, 80U}) {
            double h = .05 / static_cast<double>(n);
            model::GridGeometry grid{model::GeometryId{"cube"}, {n, n, n}, {h, h, h}};
            model::Snapshot s{{model::RunId{"sphere"}, 0}, {}, grid, {}};
            s.fields.occupancy.resize(grid.cell_count(), 1.);
            std::size_t inside = 0, possible = 0;
            for (std::size_t k = 0; k < n; ++k)
                for (std::size_t j = 0; j < n; ++j)
                    for (std::size_t i = 0; i < n; ++i) {
                        const auto c = grid.center({i, j, k});
                        const auto d =
                            std::hypot(c[0] - .025 - shift * h, c[1] - .025, c[2] - .025);
                        const double halfdiag = h * std::sqrt(3.) / 2;
                        if (d <= .005)
                            s.fields.occupancy[grid.offset({i, j, k})] = 0;
                        if (d + halfdiag <= .005)
                            ++inside;
                        if (d - halfdiag <= .005)
                            ++possible;
                    }
            if (shift == 0)
                check_sphere_rays(s);
            const auto measurement = analysis::measure_cavities(s);
            const double exact = 4. / 3 * pi * std::pow(.005, 3);
            const double lower = static_cast<double>(inside) * grid.cell_volume(),
                         upper = static_cast<double>(possible) * grid.cell_volume();
            require(lower <= exact && exact <= upper && measurement.enclosed_cells >= inside &&
                        measurement.enclosed_cells <= possible,
                    "sphere refinement bounds");
            const double width = upper - lower;
            require(width < previous_width, "sphere bounds failed to tighten");
            previous_width = width;
            close_to(*measurement.fraction,
                     measurement.enclosed_volume.si_value() / std::pow(.05, 3), "sphere envelope");
            std::cout << "sphere n=" << n << " shift_cells=" << shift
                      << " fraction=" << *measurement.fraction << " volume_bounds_m3=[" << lower
                      << "," << upper << "]\n";
        }
    }
    model::GridGeometry g{model::GeometryId{"cavity"}, {5, 5, 5}, {.01, .01, .01}};
    model::Snapshot s{{model::RunId{"optics"}, 0}, {}, g, {}};
    s.fields.occupancy.assign(125, 1);
    s.fields.attenuation.assign(125, 20);
    s.fields.occupancy[g.offset({2, 2, 2})] = 0;
    require(analysis::measure_cavities(s).enclosed_cells == 1, "closed pore missing");
    s.fields.occupancy[g.offset({3, 2, 2})] = s.fields.occupancy[g.offset({4, 2, 2})] = 0;
    require(analysis::measure_cavities(s).enclosed_cells == 0, "exterior channel called a cavity");
    for (std::size_t i = 0; i < 25; ++i)
        s.fields.occupancy[100 + i] = 0;
    require(analysis::measure_cavities(s).enclosed_cells == 0, "headspace counted");
    s.fields.occupancy.assign(125, 1);
    auto ray = [&] {
        return analysis::optical_transmission(s, {-.01, .025, .025}, {.06, .025, .025})
            .transmission;
    };
    close_to(ray(), std::exp(-1.), "one absorption length");
    for (std::size_t k = 0; k < 5; ++k)
        for (std::size_t j = 0; j < 5; ++j)
            for (std::size_t i = 0; i < 5; ++i)
                s.fields.attenuation[g.offset({i, j, k})] = i < 2 ? 10. : 40.;
    close_to(ray(), std::exp(-1.4), "layered ray");
    std::reverse(s.fields.attenuation.begin(), s.fields.attenuation.end());
    close_to(ray(), std::exp(-1.4), "swapped layers");
}
} // namespace
// The benchmark uses bounded little-endian blocks so the native inspection rule
// can be evaluated on the entire external volume without allocating a full stack.
int segment_stream() {
    if constexpr (std::endian::native != std::endian::little)
        throw std::runtime_error("Little-endian test bridge required");
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    for (;;) {
        std::uint32_t n = 0;
        if (!std::cin.read(reinterpret_cast<char*>(&n), sizeof(n))) {
            if (std::cin.eof() && std::cin.gcount() == 0)
                return 0;
            throw std::runtime_error("Truncated XCT block header");
        }
        if (n == 0 || n > 32U * 1024U * 1024U)
            throw std::runtime_error("Invalid XCT block size");
        std::vector<std::uint16_t> scan(n);
        std::vector<std::uint8_t> envelope(n);
        if (!std::cin.read(reinterpret_cast<char*>(scan.data()), 2LL * n) ||
            !std::cin.read(reinterpret_cast<char*>(envelope.data()), n))
            throw std::runtime_error("Truncated XCT block");
        const auto mask = analysis::segment_reference_pores(scan, envelope);
        if (!std::cout.write(reinterpret_cast<const char*>(mask.data()), n).flush())
            throw std::runtime_error("XCT output failed");
    }
}
int main(int argc, char** argv) {
    try {
        if (argc == 2 && std::string_view(argv[1]) == "--nist-segment")
            return segment_stream();
        const std::array<std::uint16_t, 4> values{31499, 31500, 31501, 1};
        const std::array<std::uint8_t, 4> support{1, 1, 1, 0};
        require(analysis::segment_reference_pores(values, support) ==
                    std::vector<std::uint8_t>{1, 0, 0, 0},
                "frozen native threshold or specimen envelope mismatch");
        check_sampling();
        check_inspection();
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
