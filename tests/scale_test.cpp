#include <cmath>
#include <iostream>
#include <stdexcept>
#include <wb/simulation/virtual_scale.hpp>
using namespace wb;
namespace {
void check(bool ok, const char* msg) {
    if (!ok)
        throw std::runtime_error(msg);
}
void test_scale() {
    auto kg = [](double v) { return model::Mass::from_si(v); };
    auto sec = [](double v) { return model::Time::from_si(v); };
    simulation::VirtualScale scale(kg(.01));
    check(scale.tare(kg(.5), sec(1)).displayed == kg(0), "tare zero");
    auto reference = scale.check_reference(kg(1.734), kg(1.234), sec(2));
    check(reference.within_resolution && reference.reading.displayed == kg(1.23) &&
              reference.reading.gross == kg(1.734),
          "reference or net");
    scale.freeze_reading(kg(1.734), sec(3));
    auto stale = scale.observe(kg(2), sec(4));
    check(stale.acquired_at == sec(2) && stale.physical == kg(2) && stale.gross == kg(1.734) &&
              stale.displayed == kg(1.23) && stale.status == model::ScaleStatus::stale,
          "frozen timestamp or physical ledger");
    auto copy = simulation::VirtualScale(scale.state());
    check(!copy.check_reference(kg(2), kg(1.23), sec(5)).within_resolution,
          "stale reference passed");
    auto recovered = copy.recover(kg(2), sec(6));
    check(recovered.acquired_at == sec(6) && recovered.displayed == kg(1.5) &&
              recovered.status == model::ScaleStatus::valid,
          "new acquisition");
    check(copy.state().history.size() == 5, "event history");
    bool rejected = false;
    try {
        copy.observe(kg(1), sec(5));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected && copy.state().last == recovered, "time reversal changed state");
}
} // namespace
int main() {
    try {
        test_scale();
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
