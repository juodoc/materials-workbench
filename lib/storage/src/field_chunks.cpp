#include "field_chunks.hpp"
#include <array>
#include <bit>
#include <cstdint>
#include <limits>
#include <stdexcept>

namespace wb::storage {
namespace {
using Bytes = std::vector<std::byte>;
constexpr std::size_t limit = 512ULL * 1024 * 1024;
constexpr std::size_t header_size = 4 + 1 + 1 + 3 * 8 + 8;
constexpr unsigned opaque = 255;
constexpr auto crc_table = [] {
    std::array<std::uint32_t, 256> table{};
    for (std::uint32_t i = 0; i < 256; ++i) {
        auto r = i;
        for (int b = 0; b < 8; ++b)
            r = (r & 1U) ? (r >> 1) ^ 0xedb88320U : r >> 1;
        table[i] = r;
    }
    return table;
}();
std::uint32_t checksum(std::span<const std::byte> bytes) {
    std::uint32_t crc = 0xffffffffU;
    for (const auto b : bytes)
        crc = (crc >> 8) ^ crc_table[(crc ^ std::to_integer<unsigned>(b)) & 255U];
    return ~crc;
}
void append(Bytes& out, std::uint64_t v, unsigned n) {
    for (unsigned i = 0; i < n; ++i)
        out.push_back(static_cast<std::byte>((v >> (8 * i)) & 255U));
}
std::uint64_t read(std::span<const std::byte> bytes, std::size_t pos, unsigned n) {
    if (pos > bytes.size() || n > bytes.size() - pos)
        throw std::runtime_error("Truncated scientific chunk");
    std::uint64_t v = 0;
    for (unsigned i = 0; i < n; ++i)
        v |= std::uint64_t(std::to_integer<unsigned>(bytes[pos + i])) << (8 * i);
    return v;
}
unsigned kind_code(model::FieldKind kind) {
    switch (kind) {
    case model::FieldKind::occupancy:
        return 1;
    case model::FieldKind::tracer:
        return 2;
    case model::FieldKind::attenuation:
        return 3;
    case model::FieldKind::velocity:
        return 4;
    }
    throw std::invalid_argument("Unknown field type");
}
std::size_t field_size(unsigned code, model::CellIndex shape) {
    std::size_t bytes = code == 4 ? 24 : 8;
    for (const auto n : shape) {
        if (n == 0 || n > limit / bytes)
            throw std::length_error("Field exceeds scientific chunk bounds");
        bytes *= n;
    }
    return bytes;
}
Bytes begin(unsigned code, model::CellIndex shape, std::size_t size) {
    if (size > limit)
        throw std::length_error("Scientific chunk exceeds size limit");
    Bytes out;
    out.reserve(header_size + size + 4);
    for (char c : std::string_view{"WBC1"})
        out.push_back(static_cast<std::byte>(c));
    append(out, 1, 1);
    append(out, code, 1);
    for (const auto n : shape)
        append(out, n, 8);
    append(out, size, 8);
    return out;
}
std::span<const std::byte> payload(std::span<const std::byte> b, unsigned code,
                                   model::CellIndex shape) {
    if (b.size() < header_size + 4 || read(b, 0, 4) != 0x31434257U || read(b, 4, 1) != 1 ||
        read(b, 5, 1) != code)
        throw std::runtime_error("Scientific chunk type or version mismatch");
    for (std::size_t i = 0; i < 3; ++i)
        if (read(b, 6 + i * 8, 8) != shape[i])
            throw std::runtime_error("Scientific chunk shape mismatch");
    const auto size = read(b, 30, 8);
    if (size > limit || size != b.size() - header_size - 4 ||
        (code != opaque && size != field_size(code, shape)))
        throw std::runtime_error("Invalid scientific chunk length");
    if (read(b, b.size() - 4, 4) != checksum(b.first(b.size() - 4)))
        throw std::runtime_error("Scientific chunk checksum mismatch");
    return b.subspan(header_size, static_cast<std::size_t>(size));
}
void seal(Bytes& out) {
    const auto crc = checksum(out);
    append(out, crc, 4);
}
} // namespace
Bytes encode_field(model::FieldKind kind, model::CellIndex shape, std::span<const double> values) {
    const auto code = kind_code(kind);
    const auto size = field_size(code, shape);
    if (values.size() != size / 8)
        throw std::invalid_argument("Wrong count for field shape");
    auto out = begin(code, shape, size);
    for (double v : values)
        append(out, std::bit_cast<std::uint64_t>(v), 8);
    seal(out);
    return out;
}
std::vector<double> decode_field(std::span<const std::byte> bytes, model::FieldKind expected,
                                 model::CellIndex shape) {
    const auto p = payload(bytes, kind_code(expected), shape);
    std::vector<double> out;
    out.reserve(p.size() / 8);
    for (std::size_t i = 0; i < p.size(); i += 8)
        out.push_back(std::bit_cast<double>(read(p, i, 8)));
    return out;
}
Bytes wrap_restart(std::span<const std::byte> p) {
    auto out = begin(opaque, {0, 0, 0}, p.size());
    out.insert(out.end(), p.begin(), p.end());
    seal(out);
    return out;
}
Bytes unwrap_restart(std::span<const std::byte> bytes) {
    auto p = payload(bytes, opaque, {0, 0, 0});
    return {p.begin(), p.end()};
}
} // namespace wb::storage
