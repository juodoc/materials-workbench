#pragma once

#include <wb/model/reference_case.hpp>

#include <cstdint>
#include <filesystem>
#include <string_view>

namespace wb::storage {

enum class ReferenceFileStatus { ready, missing, invalid };
struct ReferenceFileCheck {
    ReferenceFileStatus status;
    std::string reason;
};
[[nodiscard]] ReferenceFileCheck verify_reference_file(const std::filesystem::path& path,
                                                       std::uintmax_t expected_bytes,
                                                       std::string_view expected_sha256);

struct LoadedCase {
    model::ReferenceCase definition;
    // Preserve arrays, mathematical expressions and criteria beyond scalar ReferenceQuantity.
    std::string inputs_json, expected_json, acceptance_json;
};
[[nodiscard]] LoadedCase load_case(const std::filesystem::path& path, std::string_view case_id);

struct ReferenceRaster {
    std::string dataset_id, frame, axis_order, units;
    model::CellIndex shape, origin_index;
    std::optional<model::Vec3> spacing_m;
    model::ReferenceProvenance provenance;
    std::vector<std::uint16_t> values;
};
[[nodiscard]] ReferenceRaster read_reference_volume(const std::filesystem::path& manifest,
                                                    std::string_view file_id);
void require_aligned(const ReferenceRaster& left, const ReferenceRaster& right);

struct MeasurementRow {
    double independent, value, lower, upper;
};
struct MeasurementTable {
    std::string dataset_id, release_id, observable, frame, independent_unit, value_unit;
    model::ReferenceProvenance provenance;
    std::vector<MeasurementRow> rows;
    std::string metadata_json;
};
[[nodiscard]] MeasurementTable read_measurements(const std::filesystem::path& csv,
                                                 const std::filesystem::path& companion);

} // namespace wb::storage
