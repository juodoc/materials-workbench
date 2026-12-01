#include <wb/analysis/verification.hpp>

#include <array>
#include <cmath>
#include <iostream>
#include <stdexcept>

namespace {
using namespace wb;
void check(bool pass, const char* name) {
    if (!pass)
        throw std::runtime_error(name);
}
void verify() {
    const model::ReferenceProvenance source{model::ReferenceRole::analytical, "affine test"};
    model::ReferenceSeries obs{"time-and-refinement-controls",
                               "front",
                               "m",
                               source,
                               {{model::Time::from_si(0), 0, .1},
                                {model::Time::from_si(.5), 1, .2},
                                {model::Time::from_si(1), 2, .3}}};
    auto computed = obs;
    computed.points.erase(computed.points.begin() + 1);
    auto identity = analysis::compare_reference(obs, computed);
    check(identity.rms_error == 0 && identity.points[1].prediction == 1 &&
              identity.points[1].standard_uncertainty == .2,
          "exact affine interpolation and uncertainty");
    for (auto& p : computed.points)
        p.value += 1;
    const auto shifted = analysis::compare_reference(obs, computed);
    check(shifted.mean_signed_error == 1 && std::abs(shifted.rms_error - 1) < 1e-12 &&
              shifted.maximum_absolute_error == 1 && shifted.value_unit == "m" &&
              shifted.coordinate_unit == "s",
          "signed manufactured offset and units");
    const std::array<analysis::ReferenceInterval, 3> bounds{
        {{1, 1, .8, 1.2}, {2, 2, 1.9, 2.2}, {3, 3, 2.9, 3.1}}};
    const std::array<analysis::SampleValue, 3> pred{{{1, .7}, {2, 2.2}, {3, 3.4}}};
    const auto arrivals =
        analysis::compare_reference("arrivals", "arrival_time", "m", "s", source, bounds, pred);
    check(std::abs(arrivals.points[0].interval_residual + .1) < 1e-12 &&
              arrivals.points[1].interval_residual == 0 &&
              std::abs(arrivals.points[2].interval_residual - .3) < 1e-12 &&
              std::abs(arrivals.rms_interval_residual - std::sqrt(.1 / 3)) < 1e-12,
          "asymmetric intervals preserve sign and unit");
    const std::array<double, 3> h{.1, .05, .025}, e{.04, .01, .0025}, plateau{.01, .01, .02},
        tiny{.01, .001, 0};
    const auto smooth = analysis::summarize_refinement(h, e);
    check(smooth.status == analysis::RefinementStatus::decreasing &&
              smooth.observed_orders.size() == 2 &&
              std::abs(smooth.observed_orders[0] - 2) < 1e-12 &&
              std::abs(smooth.observed_orders[1] - 2) < 1e-12,
          "two adjacent observed orders");
    const auto fail = analysis::summarize_refinement(h, plateau);
    check(fail.status == analysis::RefinementStatus::nonconvergent && fail.observed_orders.empty(),
          "nonconvergent sequence");
    check(analysis::summarize_refinement(h, tiny).status ==
              analysis::RefinementStatus::unresolved_precision,
          "zero error precision limit");
    computed.points.pop_back();
    bool rejected = false;
    try {
        (void)analysis::compare_reference(obs, computed);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected, "extrapolated comparison");
}
} // namespace
int main() {
    try {
        verify();
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
