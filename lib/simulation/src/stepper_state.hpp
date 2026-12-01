#pragma once

#include "liquid_flow.hpp"

#include <wb/model/snapshot.hpp>
#include <wb/simulation/virtual_scale.hpp>

#include <variant>

namespace wb::simulation {
struct StepperState {
    // After the halfway transition, retain the final mixed source. Transfer can
    // then reconstruct the vessel, cast, and deposition history at any later accepted time.
    std::variant<model::FieldBlock, ReleaseExperiment> fixture;
    VirtualScale scale;
    std::uint64_t accepted_step{};
    model::Time time{}, last_interval{};
};
} // namespace wb::simulation
