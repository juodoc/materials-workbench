#include "../lib/simulation/src/liquid_flow.hpp"
#include <algorithm>
#include <array>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <stdexcept>

namespace {
using namespace wb;
struct Case {
    const char* name;
    std::size_t columns;
    double max_dt, rho, mu, temp;
};
void run(const Case& setting, std::ofstream& front, std::ofstream& events) {
    const simulation::ReferenceLiquid water{model::Density::from_si(setting.rho),
                                            model::Viscosity::from_si(setting.mu),
                                            model::Temperature::from_si(setting.temp)};
    auto flow = simulation::start_release(water, setting.columns);
    const std::array<double, 3> thresholds{.0001, .00005, .0002};
    std::array<double, 3> last_front{};
    std::array<std::array<bool, 3>, 3> crossed{};
    for (std::size_t sample = 0; sample <= 150; ++sample) {
        const double target = static_cast<double>(sample) * .02;
        while (target - flow.time_s > 1e-14) {
            const double prev = flow.time_s;
            (void)simulation::advance_flow(flow, std::min(target - prev, setting.max_dt));
            for (std::size_t h = 0; h < thresholds.size(); ++h) {
                const auto obs = simulation::measure_release_front(flow, thresholds[h]);
                if (!obs.distance_from_gate)
                    continue;
                const double x = obs.distance_from_gate->si_value();
                for (std::size_t i = 0; i < 3; ++i) {
                    const double station = static_cast<double>(i + 1);
                    if (!crossed[h][i] && last_front[h] < station && x >= station) {
                        const double at = prev + (flow.time_s - prev) * (station - last_front[h]) /
                                                     (x - last_front[h]);
                        events << setting.name << ',' << thresholds[h] << ',' << station << ','
                               << at << '\n';
                        crossed[h][i] = true;
                    }
                }
                last_front[h] = x;
            }
        }
        for (std::size_t h = 0; h < thresholds.size(); ++h)
            front << setting.name << ',' << thresholds[h] << ',' << target << ',' << last_front[h]
                  << '\n';
    }
}
} // namespace
int main(int argc, char** argv) {
    if (argc != 3) {
        std::cerr << "Supply front and arrival output CSV paths\n";
        return 2;
    }
    try {
        std::ofstream f(argv[1]), e(argv[2]);
        f.exceptions(std::ios::failbit | std::ios::badbit);
        e.exceptions(std::ios::failbit | std::ios::badbit);
        f << std::setprecision(12) << "case,threshold_m,time_s,front_m\n";
        e << std::setprecision(12) << "case,threshold_m,station_m,arrival_s\n";
        const Case cases[] = {{"primary", 1200, .00025, 998.2, .001002, 293.15},
                              {"coarse", 300, .00025, 998.2, .001002, 293.15},
                              {"medium", 600, .00025, 998.2, .001002, 293.15},
                              {"dt1", 1200, .001, 998.2, .001002, 293.15},
                              {"dt2", 1200, .0005, 998.2, .001002, 293.15},
                              {"cold", 1200, .00025, 999.1, .001138, 288.15},
                              {"warm", 1200, .00025, 997., .000890, 298.15},
                              {"crosscheck", 2400, .000125, 998.2, .001002, 293.15}};
        for (const auto& c : cases)
            run(c, f, e);
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
