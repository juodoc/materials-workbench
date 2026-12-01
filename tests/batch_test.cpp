#include "wb/model/identity.hpp"
#include "wb/model/units.hpp"

#include <cmath>
#include <concepts>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <map>
#include <stdexcept>
#include <string_view>
#include <type_traits>

namespace {
using namespace wb::model;

template <class Left, class Right>
concept Addable = requires(Left a, Right b) { a + b; };
template <class Quantity, class Unit>
concept ConvertibleUnit = requires(Quantity q, Unit u) {
    { Quantity::from(1.0, u) } -> std::same_as<Quantity>;
    { q.in(u) } -> std::same_as<double>;
};

static_assert(Addable<Mass, Mass> && !Addable<Mass, Length>);
static_assert(ConvertibleUnit<Mass, decltype(units::grams)>);
static_assert(!ConvertibleUnit<Mass, decltype(units::seconds)>);
static_assert(!std::is_convertible_v<double, Mass> && !std::is_convertible_v<Mass, double>);
static_assert(!std::is_constructible_v<RunId, SampleId>);
static_assert(Mass::from(250.0, units::grams) * 4.0 == Mass::from_si(1.0));

class Checks {
  public:
    void expect(bool condition, std::string_view description) {
        if (!condition) {
            std::cerr << "FAIL: " << description << '\n';
            ++failures_;
        }
    }

    [[nodiscard]] int result() const {
        return failures_ == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
    }

  private:
    int failures_{};
};

bool close_to(double value, double expected) {
    return std::abs(value - expected) <= 1e-14 + 1e-12 * std::abs(expected);
}

template <class Dimension>
void check_unit(Checks& checks, double input, Unit<Dimension> display_unit, double expected_si,
                std::string_view label) {
    using Q = Quantity<Dimension>;
    const auto quantity = Q::from(input, display_unit);
    checks.expect(close_to(quantity.si_value(), expected_si), label);
    checks.expect(close_to(Q::from_si(expected_si).in(display_unit), input), label);
}

void check_units(Checks& checks) {
    check_unit(checks, 375.5, units::grams, 0.3755, "grams to kilograms and back");
    check_unit(checks, 0.0, units::kilograms, 0.0, "zero mass");
    check_unit(checks, -25.0, units::millimetres, -0.025, "signed position");
    check_unit(checks, 75.0, units::milliseconds, 0.075, "milliseconds to seconds and back");
    check_unit(checks, 4.0, units::litres, 0.004, "litres to cubic metres and back");
    check_unit(checks, 1.2, units::grams_per_cubic_centimetre, 1200.0, "density");
    check_unit(checks, 25.0, units::millipascal_seconds, 0.025, "dynamic viscosity");
    check_unit(checks, 3.0, units::square_millimetres_per_second, 3e-6, "diffusivity");
    check_unit(checks, 10.0, units::megapascals, 1e7, "elastic modulus");
    check_unit(checks, -10.0, units::degrees_celsius, 263.15, "absolute temperature");
    check_unit(checks, 1.25, units::newtons, 1.25, "force");
    check_unit(checks, 10.0, units::reciprocal_metres, 10.0, "optical attenuation");
}

void check_identity(Checks& checks) {
    constexpr std::uint64_t large_step = (std::uint64_t{1} << 53) + 1;
    const StepKey first{RunId{"baseline"}, large_step};
    const StepKey second{RunId{"development"}, large_step};
    const StepKey reopened{RunId{first.run_id.value()}, first.accepted_step};
    const StepKey next{first.run_id, first.accepted_step + 1};
    const std::map<StepKey, int> readings{{first, 20}, {second, 30}, {next, 40}};
    checks.expect(first != second && readings.size() == 3, "keys separate runs and steps");
    checks.expect(reopened == first && readings.at(reopened) == 20 && readings.at(second) == 30 &&
                      readings.at(next) == 40,
                  "stored identity fields reconnect the correct observation");
    try {
        const SampleId empty{""};
        checks.expect(false, "empty identity must be rejected");
    } catch (const std::invalid_argument&) {
    }
}
} // namespace

int main() {
    Checks checks;
    check_units(checks);
    check_identity(checks);
    return checks.result();
}
