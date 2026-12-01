#pragma once
#include <wb/model/geometry.hpp>
#include <wb/model/snapshot.hpp>

#include <cstddef>
#include <span>
#include <vector>

namespace wb::storage {
// A chunk holds a single binary64 array. Velocity uses interleaved xyz components.
std::vector<std::byte> encode_field(model::FieldKind kind, model::CellIndex shape,
                                    std::span<const double> values);
std::vector<double> decode_field(std::span<const std::byte> bytes, model::FieldKind expected,
                                 model::CellIndex shape);
std::vector<std::byte> wrap_restart(std::span<const std::byte> payload);
std::vector<std::byte> unwrap_restart(std::span<const std::byte> bytes);
} // namespace wb::storage
