#pragma once

#include <compare>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <utility>

namespace wb::model {

template <class Tag> class Identity {
  public:
    explicit Identity(std::string value) : value_(std::move(value)) {
        if (value_.empty()) {
            throw std::invalid_argument("An identity cannot be empty");
        }
    }

    [[nodiscard]] const std::string& value() const noexcept {
        return value_;
    }

    auto operator<=>(const Identity&) const = default;

  private:
    std::string value_;
};

namespace identity_tag {
struct Run;
struct BatchRevision;
struct MaterialRevision;
struct Geometry;
struct Sample;
} // namespace identity_tag

using RunId = Identity<identity_tag::Run>;
using BatchRevisionId = Identity<identity_tag::BatchRevision>;
using MaterialRevisionId = Identity<identity_tag::MaterialRevision>;
using GeometryId = Identity<identity_tag::Geometry>;
using SampleId = Identity<identity_tag::Sample>;

struct StepKey {
    RunId run_id;
    std::uint64_t accepted_step;

    auto operator<=>(const StepKey&) const = default;
};

} // namespace wb::model
