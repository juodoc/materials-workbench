#pragma once
#include <string>
#include <string_view>
#include <wb/model/run_spec.hpp>
#include <wb/model/study.hpp>

namespace wb::storage {
std::string encode_record(const model::RunSpec& run);
std::string encode_record(const model::SampleRecord& sample);
std::string encode_record(const model::DevelopmentReport& report);
std::string encode_record(const model::ViewBookmark& bookmark);
model::RunSpec decode_run(std::string_view text);
model::SampleRecord decode_sample(std::string_view text);
model::DevelopmentReport decode_report(std::string_view text);
model::ViewBookmark decode_bookmark(std::string_view text);
// Scientific arrays travel in separate checked binary chunks.
std::string encode_metadata(const model::Snapshot& snapshot);
model::Snapshot decode_metadata(std::string_view text);
} // namespace wb::storage
