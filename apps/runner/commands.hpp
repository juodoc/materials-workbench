#pragma once

#include <filesystem>
#include <iosfwd>
#include <string_view>

namespace wb::runner {
int run_study(const std::filesystem::path& study, const std::filesystem::path& scene,
              std::ostream& out);
int run_water(const std::filesystem::path& study, std::ostream& out);
int replay_study(const std::filesystem::path& study, std::string_view report,
                 std::string_view observation, std::ostream& out);
int verify_case(const std::filesystem::path& cases, std::string_view id, std::ostream& out);
} // namespace wb::runner
