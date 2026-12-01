#pragma once
#include <span>
#include <wb/model/snapshot.hpp>

namespace wb::simulation {
struct ArrivalInterval {
    model::Time first, last;
};
struct TransferResult {
    model::FieldBlock vessel, cast;
    model::Inventory inventory;
    std::vector<std::optional<ArrivalInterval>> arrivals;
};
model::Volume settled_volume(model::Mass mass, model::Density density);
// Moves a specified fraction of the initial volume through the fixed optical teaching scene.
// A simultaneous, equal-height fill of the available cells in each layer defines the settled state.
TransferResult transfer_inventory(const model::GridGeometry& source_grid,
                                  const model::FieldBlock& source, const model::GridGeometry& mold,
                                  model::Density density, double fraction, model::Time start,
                                  model::Time end,
                                  std::span<const std::uint8_t> prescribed_void = {});
} // namespace wb::simulation
