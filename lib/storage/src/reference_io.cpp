#include <wb/storage/reference_io.hpp>

#include <nlohmann/json.hpp>
#include <openssl/evp.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <fstream>
#include <limits>
#include <memory>
#include <sstream>
#include <stdexcept>

namespace wb::storage {
namespace {
using J = nlohmann::json;
using Path = std::filesystem::path;

std::string digest(const unsigned char* bytes, std::size_t size) {
    static constexpr char digits[] = "0123456789abcdef";
    std::string result;
    result.reserve(size * 2);
    for (std::size_t i = 0; i < size; ++i) {
        result.push_back(digits[bytes[i] >> 4]);
        result.push_back(digits[bytes[i] & 15]);
    }
    return result;
}
bool valid_sha(std::string_view s) {
    return s.size() == 64 && std::ranges::all_of(s, [](char c) {
               return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
           });
}
std::string read_file(const Path& p) {
    std::ifstream in(p, std::ios::binary);
    if (!in)
        throw std::runtime_error("Reference file unavailable: " + p.string());
    std::ostringstream out;
    out << in.rdbuf();
    if (in.bad() || out.bad())
        throw std::runtime_error("Reference file read failed: " + p.string());
    return out.str();
}
std::string sha(std::string_view data) {
    std::array<unsigned char, EVP_MAX_MD_SIZE> hash{};
    unsigned len = 0;
    if (EVP_Digest(data.data(), data.size(), hash.data(), &len, EVP_sha256(), nullptr) != 1)
        throw std::runtime_error("Reference SHA-256 computation failed");
    return digest(hash.data(), len);
}
J versioned(std::string_view bytes) {
    auto j = J::parse(bytes);
    if (!j.at("schema_version").is_number_integer() || j.at("schema_version") != 1)
        throw std::invalid_argument("Unsupported reference schema version");
    return j;
}
const J& find_id(const J& items, std::string_view id) {
    if (!items.is_array())
        throw std::invalid_argument("Expected reference ID array");
    const J* selected = nullptr;
    for (const auto& item : items)
        if (item.at("id").get_ref<const std::string&>() == id) {
            if (selected)
                throw std::invalid_argument("Duplicate reference ID");
            selected = &item;
        }
    if (!selected)
        throw std::invalid_argument("Unknown reference ID: " + std::string(id));
    return *selected;
}
std::string text_key(const J& j, std::string_view key) {
    const auto value = j.at(std::string(key)).get<std::string>();
    if (value.empty())
        throw std::invalid_argument("Empty reference metadata: " + std::string(key));
    return value;
}
model::CellIndex indices(const J& values, bool allow_zero) {
    if (!values.is_array() || values.size() != 3)
        throw std::invalid_argument("Expected three voxel indices");
    model::CellIndex xyz{};
    for (std::size_t i = 0; i < 3; ++i) {
        if (!values[i].is_number_unsigned())
            throw std::invalid_argument("Voxel indices must be unsigned integers");
        const auto value = values[i].get<std::uint64_t>();
        if ((!allow_zero && value == 0) || value > std::numeric_limits<std::size_t>::max())
            throw std::invalid_argument("Unrepresentable voxel extent");
        xyz[i] = static_cast<std::size_t>(value);
    }
    return xyz;
}
double decimal(std::string_view token) {
    double value = 0;
    const auto p = std::from_chars(token.data(), token.data() + token.size(), value);
    if (p.ec != std::errc{} || p.ptr != token.data() + token.size() || !std::isfinite(value))
        throw std::invalid_argument("Invalid measured decimal");
    return value;
}
std::map<std::string, model::ReferenceQuantity> scalar_fields(const J& fields) {
    std::map<std::string, model::ReferenceQuantity> result;
    static constexpr std::pair<std::string_view, std::string_view> endings[] = {
        {"_kg_per_m3", "kg/m^3"},
        {"_m2_per_s", "m^2/s"},
        {"_m_per_s", "m/s"},
        {"_pa_per_m", "Pa/m"},
        {"_n_per_m", "N/m"},
        {"_pa_s", "Pa s"},
        {"_per_m", "m^-1"},
        {"_mm3", "mm^3"},
        {"_m3", "m^3"},
        {"_mm", "mm"},
        {"_kg", "kg"},
        {"_pa", "Pa"},
        {"_s", "s"},
        {"_m", "m"},
        {"_n", "N"},
        {"_j", "J"}};
    for (const auto& [key, value] : fields.items()) {
        std::string unit = "1";
        for (const auto& [suffix, name] : endings)
            if (key.ends_with(suffix)) {
                unit = name;
                break;
            }
        if (value.is_number())
            result.emplace(key, model::ReferenceQuantity{value.get<double>(), unit});
        if (value.is_array())
            for (std::size_t i = 0; i < value.size(); ++i)
                if (value[i].is_number())
                    result.emplace(key + "[" + std::to_string(i) + "]",
                                   model::ReferenceQuantity{value[i].get<double>(), unit});
    }
    return result;
}
} // namespace

ReferenceFileCheck verify_reference_file(const Path& p, std::uintmax_t bytes,
                                         std::string_view expected) {
    if (!valid_sha(expected))
        return {ReferenceFileStatus::invalid, "Invalid expected SHA-256"};
    std::error_code ec;
    const bool exists = std::filesystem::exists(p, ec);
    if (ec)
        return {ReferenceFileStatus::invalid, ec.message()};
    if (!exists)
        return {ReferenceFileStatus::missing, "Missing external file: " + p.string()};
    if (std::filesystem::file_size(p, ec) != bytes || ec)
        return {ReferenceFileStatus::invalid, "File length or access mismatch"};
    std::ifstream in(p, std::ios::binary);
    using Ctx = std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)>;
    Ctx ctx(EVP_MD_CTX_new(), EVP_MD_CTX_free);
    if (!in || !ctx || EVP_DigestInit_ex(ctx.get(), EVP_sha256(), nullptr) != 1)
        return {ReferenceFileStatus::invalid, "Cannot open or hash reference"};
    std::array<char, 65536> block{};
    while (in.read(block.data(), block.size()) || in.gcount() > 0)
        if (EVP_DigestUpdate(ctx.get(), block.data(), static_cast<std::size_t>(in.gcount())) != 1)
            return {ReferenceFileStatus::invalid, "SHA-256 update failed"};
    std::array<unsigned char, EVP_MAX_MD_SIZE> hash{};
    unsigned len = 0;
    if (in.bad() || EVP_DigestFinal_ex(ctx.get(), hash.data(), &len) != 1 ||
        digest(hash.data(), len) != expected)
        return {ReferenceFileStatus::invalid, "File read or SHA-256 mismatch"};
    return {ReferenceFileStatus::ready, {}};
}

LoadedCase load_case(const Path& path, std::string_view id) {
    const auto bytes = read_file(path);
    const auto root = versioned(bytes);
    const auto& c = find_id(root.at("cases"), id);
    for (const auto key : {"inputs", "expected", "acceptance"})
        if (!c.at(key).is_object() || c.at(key).empty())
            throw std::invalid_argument("Incomplete reference fixture");
    model::ReferenceCase record{
        std::string(id),
        std::string(id),
        {model::ReferenceRole::analytical, path.filename().string(), sha(bytes)}};
    record.inputs = scalar_fields(c.at("inputs"));
    record.expected = scalar_fields(c.at("expected"));
    return {std::move(record), c.at("inputs").dump(), c.at("expected").dump(),
            c.at("acceptance").dump()};
}

ReferenceRaster read_reference_volume(const Path& manifest, std::string_view file_id) {
    const auto j = versioned(read_file(manifest));
    const auto& spec = find_id(j.at("files"), file_id);
    const auto encoding = text_key(spec, "encoding");
    if (encoding != "u8" && encoding != "u16le")
        throw std::invalid_argument("Unknown native voxel encoding");
    ReferenceRaster r{
        text_key(j, "dataset_id"),
        text_key(j, "frame"),
        text_key(j, "axis_order"),
        text_key(spec, "units"),
        indices(j.at("shape_xyz"), false),
        indices(j.at("origin_index_xyz"), true),
        {},
        {model::ReferenceRole::synthetic, text_key(j, "source"), text_key(spec, "sha256")},
        {}};
    if (r.axis_order != "xyz-x-fastest")
        throw std::invalid_argument("Unsupported native voxel alignment");
    if ((encoding == "u16le" && r.units != "native_intensity") ||
        (encoding == "u8" && r.units != "pore_mask" && r.units != "phase_label"))
        throw std::invalid_argument(
            "Unsupported units or encoding for this native reference volume");
    if (!j.at("physical_spacing_m").is_null()) {
        r.spacing_m = j.at("physical_spacing_m").get<model::Vec3>();
        for (const auto pitch : *r.spacing_m)
            if (!(pitch > 0) || !std::isfinite(pitch))
                throw std::invalid_argument("Invalid physical voxel pitch");
    }
    std::size_t count = 1;
    for (std::size_t i = 0; i < 3; ++i) {
        if (r.shape[i] > std::numeric_limits<std::size_t>::max() / count ||
            r.shape[i] - 1 > std::numeric_limits<std::size_t>::max() - r.origin_index[i])
            throw std::invalid_argument("Voxel extent overflows");
        count *= r.shape[i];
    }
    const std::size_t width = encoding == "u8" ? 1 : 2;
    if (!spec.at("bytes").is_number_unsigned() ||
        count > std::numeric_limits<std::size_t>::max() / width ||
        spec.at("bytes") != count * width)
        throw std::invalid_argument("Voxel dimensions and byte count disagree");
    const auto name = Path(text_key(spec, "name"));
    if (name.has_parent_path() || name.has_root_path() || name == "." || name == "..")
        throw std::invalid_argument("Invalid voxel file name");
    const auto data = read_file(manifest.parent_path() / name);
    if (data.size() != count * width || sha(data) != r.provenance.sha256)
        throw std::invalid_argument("Voxel SHA-256 or byte count mismatch");
    r.values.reserve(count);
    for (std::size_t i = 0; i < data.size(); i += width) {
        unsigned value = static_cast<unsigned char>(data[i]);
        if (width == 2)
            value |= static_cast<unsigned>(static_cast<unsigned char>(data[i + 1])) << 8;
        if ((r.units == "pore_mask" && value > 1) ||
            (r.units == "phase_label" && value > 21 && value != 31))
            throw std::invalid_argument("Invalid NIST mask label");
        r.values.push_back(static_cast<std::uint16_t>(value));
    }
    return r;
}
void require_aligned(const ReferenceRaster& a, const ReferenceRaster& b) {
    if (a.dataset_id != b.dataset_id || a.frame != b.frame || a.shape != b.shape ||
        a.origin_index != b.origin_index || a.axis_order != b.axis_order ||
        a.spacing_m != b.spacing_m)
        throw std::invalid_argument("Reference volumes are misaligned");
}

MeasurementTable read_measurements(const Path& csv, const Path& companion) {
    const auto metadata = read_file(companion);
    const auto j = versioned(metadata);
    MeasurementTable t{text_key(j, "dataset_id"),
                       text_key(j, "release_id"),
                       text_key(j, "observable"),
                       text_key(j, "frame_id"),
                       text_key(j, "independent_unit"),
                       text_key(j, "value_unit"),
                       {model::ReferenceRole::independent_measurement,
                        j.value("source", text_key(j, "dataset_id")), text_key(j, "csv_sha256")},
                       {},
                       metadata};
    const bool trajectory = t.observable == "front_position",
               arrival = t.observable == "arrival_time";
    const auto role = j.value("reference_role", std::string("independent_measurement"));
    if (role == "synthetic")
        t.provenance.role = model::ReferenceRole::synthetic;
    else if (role != "independent_measurement")
        throw std::invalid_argument("Unknown measurement provenance role");
    if ((!trajectory && !arrival) || t.independent_unit != (trajectory ? "s" : "m") ||
        t.value_unit != (trajectory ? "m" : "s"))
        throw std::invalid_argument("Invalid measured observable or units");
    for (const auto k : {"value_method", "extractor_revision", "time_zero", "spatial_calibration",
                         "uncertainty_method"})
        (void)text_key(j, k);
    if (!j.at("conditions").is_object() || !j.at("source_files").is_array() ||
        j.at("source_files").empty())
        throw std::invalid_argument("Missing measurement conditions or source identity");
    for (const auto& raw : j.at("source_files")) {
        (void)text_key(raw, "id");
        if (!valid_sha(text_key(raw, "sha256")))
            throw std::invalid_argument("Invalid raw source SHA-256");
    }
    const auto data = read_file(csv);
    if (sha(data) != t.provenance.sha256)
        throw std::invalid_argument("Measurement SHA-256 mismatch");
    std::istringstream in(data);
    std::string line;
    auto next = [&]() {
        if (!std::getline(in, line))
            return false;
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        return true;
    };
    if (!next() ||
        line != (trajectory ? "time_s,value,lower,upper" : "station_m,value,lower,upper"))
        throw std::invalid_argument("Invalid measured CSV header");
    while (next()) {
        std::array<double, 4> columns{};
        std::string_view rest = line;
        for (std::size_t i = 0; i < 4; ++i) {
            const auto comma = rest.find(',');
            if ((comma == std::string_view::npos) != (i == 3))
                throw std::invalid_argument("Invalid measured row width");
            columns[i] = decimal(rest.substr(0, comma));
            if (comma != std::string_view::npos)
                rest.remove_prefix(comma + 1);
        }
        const auto [x, value, lo, hi] = columns;
        if (x < 0 || (!t.rows.empty() && x <= t.rows.back().independent) || value < lo ||
            value > hi)
            throw std::invalid_argument("Invalid measurement coordinates or uncertainty interval");
        t.rows.push_back({x, value, lo, hi});
    }
    if (t.rows.empty())
        throw std::invalid_argument("Empty measurement series");
    return t;
}
} // namespace wb::storage
