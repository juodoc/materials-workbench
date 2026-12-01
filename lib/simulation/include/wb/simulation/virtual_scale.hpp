#pragma once
#include <wb/model/instruments.hpp>

namespace wb::simulation {
struct ScaleState {
    model::Mass tare;
    model::Mass resolution = model::Mass::from_si(0.001);
    bool frozen = false;
    std::optional<model::ScaleReading> last{};
    std::vector<model::ScaleEvent> history{};
};

struct ReferenceCheck {
    model::ScaleReading reading;
    model::Mass reference;
    model::Mass residual;
    bool within_resolution;
};

class VirtualScale {
  public:
    explicit VirtualScale(model::Mass resolution = model::Mass::from_si(0.001));
    explicit VirtualScale(ScaleState saved);
    model::ScaleReading observe(model::Mass gross, model::Time time);
    model::ScaleReading tare(model::Mass gross, model::Time time);
    model::ScaleReading freeze_reading(model::Mass gross, model::Time time);
    model::ScaleReading recover(model::Mass gross, model::Time time);
    ReferenceCheck check_reference(model::Mass physical, model::Mass expected_net,
                                   model::Time time);
    const ScaleState& state() const noexcept {
        return state_;
    }

  private:
    ScaleState state_;
};
} // namespace wb::simulation
