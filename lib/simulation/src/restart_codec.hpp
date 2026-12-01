#pragma once
#include "stepper_state.hpp"
#include <wb/model/run_spec.hpp>

namespace wb::simulation {
struct DecodedRestart {
    StepperState state;
    model::Inventory inventory;
};
[[nodiscard]] model::RestartImage encode_restart(const model::RunSpec&, const StepperState&,
                                                 const model::Inventory&);
[[nodiscard]] DecodedRestart decode_restart(const model::RunSpec&, const model::RestartImage&);
} // namespace wb::simulation
