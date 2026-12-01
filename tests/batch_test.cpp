#include "wb/model/batch.hpp"
#include "wb/model/identity.hpp"
#include "wb/model/run_spec.hpp"
#include "wb/model/units.hpp"

#include <algorithm>
#include <cmath>
#include <concepts>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <limits>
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

template <class Operation>
void expect_invalid(Checks& checks, Operation operation, std::string_view label) {
    try {
        operation();
        checks.expect(false, label);
    } catch (const std::invalid_argument&) {
    }
}

void check_batches(Checks& checks) {
    const MaterialRevisionId a{"a"}, b{"b"};
    const BatchRevisionId first_id{"first"}, next_id{"next"};
    const auto kg = [](double value) { return Mass::from_si(value); };
    const auto first = from_masses(first_id, {{a, kg(3)}, {b, kg(1)}});
    const auto same = from_ratios(next_id, kg(4), {{a, 3}, {b, 1}});
    checks.expect(first.components() == same.components() && first.total_mass() == kg(4) &&
                      first.mass_fraction(0) == 0.75 && first.mass_fraction(1) == 0.25,
                  "mass and ratio modes preserve the same inventory");
    const auto edited = fork_batch(first, from_ratios(next_id, kg(4), {{a, 1}, {b, 1}}));
    checks.expect(!first.parent_id() && edited.parent_id() == first.id() &&
                      edited.id() == next_id && edited.components()[0].mass == kg(2) &&
                      first.components()[0].mass == kg(3),
                  "fork links an independent revision and leaves baseline intact");
    const auto pure = from_masses(next_id, {{b, kg(0)}, {a, kg(3.141592653589793)}});
    checks.expect(pure.mass_fraction(0) == 0 && pure.components()[1].mass == kg(3.141592653589793),
                  "retain zero components, component order and unrounded SI inputs");
    const double max = std::numeric_limits<double>::max();
    const double tiny = std::numeric_limits<double>::min();
    const auto large_ratios = from_ratios(next_id, kg(4), {{a, max}, {b, max}});
    checks.expect(large_ratios.mass_fraction(0) == 0.5, "large finite ratios scale before summing");
    const auto distant_ratios = from_ratios(next_id, kg(max), {{a, max}, {b, tiny}});
    checks.expect(distant_ratios.components()[1].mass == kg(tiny),
                  "tiny positive component survives a large total and ratio range");
    for (const double bad : {-1.0, std::numeric_limits<double>::quiet_NaN(),
                             std::numeric_limits<double>::infinity()}) {
        expect_invalid(
            checks, [&] { (void)from_masses(first_id, {{a, kg(1)}, {b, kg(bad)}}); },
            "invalid component mass");
        expect_invalid(
            checks, [&] { (void)from_ratios(first_id, kg(1), {{a, 1}, {b, bad}}); },
            "invalid component ratio");
        expect_invalid(
            checks, [&] { (void)from_ratios(first_id, kg(bad), {{a, 1}}); }, "invalid target mass");
    }
    expect_invalid(checks, [&] { (void)from_masses(first_id, {}); }, "missing components");
    expect_invalid(checks, [&] { (void)from_masses(first_id, {{a, kg(0)}}); }, "zero total mass");
    expect_invalid(
        checks, [&] { (void)from_ratios(first_id, kg(0), {{a, 1}}); }, "zero target mass");
    expect_invalid(
        checks, [&] { (void)from_ratios(first_id, kg(1), {{a, 0}}); }, "zero total ratio");
    expect_invalid(
        checks, [&] { (void)from_masses(first_id, {{a, kg(1)}, {a, kg(2)}}); },
        "duplicate material identity");
    expect_invalid(
        checks, [&] { (void)from_masses(first_id, {{a, kg(max)}, {b, kg(max)}}); },
        "unrepresentable total mass");
    const double smallest = std::numeric_limits<double>::denorm_min();
    expect_invalid(
        checks, [&] { (void)from_ratios(first_id, kg(smallest), {{a, 1}, {b, 1}}); },
        "positive component underflows");
    expect_invalid(
        checks, [&] { (void)from_ratios(first_id, kg(3 * smallest), {{a, 1}, {b, 1}}); },
        "rounded subnormal components cannot invent mass");
    expect_invalid(checks, [&] { (void)fork_batch(first, first); }, "fork identity collision");
    expect_invalid(
        checks, [&] { (void)fork_batch(first, edited); }, "fork must start from a fresh revision");
}

template <class T>
concept HasCamera = requires(T v) { v.camera; };
static_assert(!HasCamera<RunSpec>);

void check_runs(Checks& checks) {
    const auto baseline = make_optical_run(RunId{"left"}, "build-a");
    const auto alternate = make_optical_run(RunId{"right"}, "build-a", OpticalPreset::development);
    const auto repeated = make_optical_run(RunId{"play-on-other-display"}, "build-a");
    checks.expect(diff_runs(baseline, repeated).empty() && baseline.initial.seed == 42 &&
                      repeated.initial.tag_center_fraction == baseline.initial.tag_center_fraction,
                  "recreating a preset on another display reproduces its scientific inputs");
    checks.expect(alternate.batch.parent_id() == baseline.batch.id(), "paired batch provenance");
    const auto differences = diff_runs(baseline, alternate);
    auto has = [&](std::string_view field, std::string_view before, std::string_view after,
                   bool derived) {
        return std::any_of(differences.begin(), differences.end(), [&](const RunDifference& d) {
            return d.field == field && d.before == before && d.after == after &&
                   d.derived == derived;
        });
    };
    checks.expect(
        differences.size() == 5 && has("batch.optical-clear-v1.mass_kg", "3", "2", false) &&
            has("batch.optical-tag-v1.mass_kg", "1", "2", false) &&
            has("derived.optical-clear-v1.mass_fraction", "0.75", "0.5", true) &&
            has("derived.optical-tag-v1.mass_fraction", "0.25", "0.5", true) &&
            has("derived.mean_absorption_per_m", "17.5", "25", true),
        "differences contain every changed input and derived value, with constant volume");
    auto varying = baseline;
    varying.initial.seed = (std::uint64_t{1} << 53) + 1;
    varying.initial.tag_center_fraction[0] = 0.6;
    varying.solver.maximum_step = Time::from_si(.001);
    varying.build_fingerprint = "build-b";
    const auto changes = diff_runs(baseline, varying);
    checks.expect(changes.size() == 4 && std::any_of(changes.begin(), changes.end(),
                                                     [](const auto& change) {
                                                         return change.field == "initial.seed" &&
                                                                change.after == "9007199254740993";
                                                     }),
                  "seed, realized placement, solver settings and build are independent inputs");
    varying = baseline;
    varying.geometry.shape[0] = 19;
    expect_invalid(
        checks, [&] { validate_run(varying); }, "capacity rejects an overfilled optical vessel");
    varying = baseline;
    varying.materials[0].density.value = Density::from_si(900);
    expect_invalid(checks, [&] { validate_run(varying); }, "incompatible optical model properties");
    varying = baseline;
    varying.batch =
        from_masses(BatchRevisionId{"bad"}, {{MaterialRevisionId{"missing"}, Mass::from_si(1)}});
    expect_invalid(
        checks, [&] { validate_run(varying); }, "component refers to missing material revision");
    varying = baseline;
    varying.solver.maximum_step = Time::from_si(std::numeric_limits<double>::quiet_NaN());
    expect_invalid(checks, [&] { validate_run(varying); }, "nonfinite step rejected");
    varying = baseline;
    varying.initial.tag_center_fraction[2] = 1.1;
    expect_invalid(checks, [&] { validate_run(varying); }, "realized position outside vessel");
}
} // namespace

int main() {
    Checks checks;
    check_units(checks);
    check_identity(checks);
    check_batches(checks);
    check_runs(checks);
    return checks.result();
}
