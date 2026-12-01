#include "../lib/storage/src/field_chunks.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <stdexcept>
using namespace wb;
namespace {
void require(bool q, const char* reason) {
    if (!q)
        throw std::runtime_error(reason);
}
template <class F> bool rejected(F f) {
    try {
        f();
    } catch (const std::exception&) {
        return true;
    }
    return false;
}
} // namespace
int main() {
    try {
        const std::vector<double> original{-0.0, std::nextafter(1.0, 0.0), 0.125, 1.0};
        const model::CellIndex shape{2, 2, 1};
        const auto encoded = storage::encode_field(model::FieldKind::tracer, shape, original);
        const auto restore = [&](const auto& bytes) {
            return storage::decode_field(bytes, model::FieldKind::tracer, shape);
        };
        const auto result = restore(encoded);
        for (std::size_t i = 0; i < original.size(); ++i)
            require(std::bit_cast<std::uint64_t>(result.at(i)) ==
                        std::bit_cast<std::uint64_t>(original[i]),
                    "bitwise mismatch");
        require(encoded[45] == std::byte{0x80}, "wire format needs little-endian negative zero");
        auto damaged = encoded;
        damaged[42] ^= std::byte{1};
        require(rejected([&] { restore(damaged); }), "corrupt data accepted");
        damaged = encoded;
        damaged.pop_back();
        require(rejected([&] { restore(damaged); }), "truncation accepted");
        damaged = encoded;
        std::fill_n(damaged.begin() + 30, 8, std::byte{255});
        require(rejected([&] { restore(damaged); }), "unbounded size accepted");
        require(
            rejected([&] { storage::decode_field(encoded, model::FieldKind::velocity, shape); }),
            "wrong kind accepted");
        require(rejected([&] {
                    storage::encode_field(model::FieldKind::tracer,
                                          {std::numeric_limits<std::size_t>::max(), 2, 2},
                                          original);
                }),
                "excessive shape accepted");
        require(storage::unwrap_restart(storage::wrap_restart(encoded)) == encoded,
                "opaque payload changed");
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
