#include <cmath>
#include <stdexcept>
#include <utility>
#include <wb/simulation/virtual_scale.hpp>

namespace wb::simulation {
using namespace wb::model;
namespace {
void check_mass(Mass m) {
    if (!std::isfinite(m.si_value()) || m.si_value() < 0)
        throw std::invalid_argument("Scale mass must be finite and nonnegative");
}
void check_time(const ScaleState& s, Time t) {
    if (!std::isfinite(t.si_value()) || t.si_value() < 0 || (s.last && t < s.last->observed_at))
        throw std::invalid_argument("Scale time must be finite and monotonic");
}
} // namespace
VirtualScale::VirtualScale(Mass resolution) : VirtualScale(ScaleState{Mass{}, resolution}) {}
VirtualScale::VirtualScale(ScaleState saved) : state_(std::move(saved)) {
    check_mass(state_.tare);
    if (!std::isfinite(state_.resolution.si_value()) || state_.resolution.si_value() <= 0)
        throw std::invalid_argument("Scale resolution must be positive");
    if (state_.last)
        state_.last->validate();
    if (state_.frozen && !state_.last)
        throw std::invalid_argument("Frozen scale needs a prior acquisition");
    Time previous{};
    for (const auto& event : state_.history) {
        event.reading.validate();
        if (!state_.last || event.reading.observed_at < previous ||
            event.reading.observed_at > state_.last->observed_at)
            throw std::invalid_argument("Invalid scale history");
        previous = event.reading.observed_at;
    }
}
ScaleReading VirtualScale::observe(Mass gross, Time time) {
    check_mass(gross);
    check_time(state_, time);
    if (state_.frozen) {
        auto reading = state_.last.value();
        reading.observed_at = time;
        reading.physical = gross;
        reading.status = ScaleStatus::stale;
        state_.last = reading;
        return reading;
    }
    const auto ticks = std::round((gross - state_.tare) / state_.resolution);
    ScaleReading reading{
        gross, gross, state_.tare,       state_.resolution * ticks, state_.resolution,
        time,  time,  ScaleStatus::valid};
    reading.validate();
    state_.last = reading;
    return reading;
}
ScaleReading VirtualScale::tare(Mass gross, Time time) {
    check_mass(gross);
    check_time(state_, time);
    if (state_.frozen)
        throw std::logic_error("Cannot tare from a stale acquisition");
    state_.tare = gross;
    auto reading = observe(gross, time);
    state_.history.push_back({ScaleEventKind::tare, reading, {}});
    return reading;
}
ScaleReading VirtualScale::freeze_reading(Mass gross, Time time) {
    check_mass(gross);
    check_time(state_, time);
    if (!state_.last)
        observe(gross, time);
    state_.frozen = true;
    auto reading = observe(gross, time);
    state_.history.push_back({ScaleEventKind::freeze, reading, {}});
    return reading;
}
ScaleReading VirtualScale::recover(Mass gross, Time time) {
    check_mass(gross);
    check_time(state_, time);
    const bool frozen = state_.frozen;
    state_.frozen = false;
    try {
        auto reading = observe(gross, time);
        state_.history.push_back({ScaleEventKind::recover, reading, {}});
        return reading;
    } catch (...) {
        state_.frozen = frozen;
        throw;
    }
}
ReferenceCheck VirtualScale::check_reference(Mass physical, Mass expected_net, Time time) {
    check_mass(expected_net);
    const auto reading = observe(physical, time);
    const auto residual = reading.displayed - expected_net;
    const bool pass = reading.status == ScaleStatus::valid &&
                      std::abs(residual.si_value()) <= state_.resolution.si_value();
    state_.history.push_back({ScaleEventKind::reference_check, reading,
                              pass ? "Within resolution" : "Reference check failed"});
    return {reading, expected_net, residual, pass};
}
} // namespace wb::simulation
