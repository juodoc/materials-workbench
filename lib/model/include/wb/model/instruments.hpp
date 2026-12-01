#pragma once

#include <wb/model/geometry.hpp>
#include <wb/model/units.hpp>

#include <cmath>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace wb::model {

enum class ScaleStatus { valid, stale, unavailable };
enum class ScaleEventKind { acquire, tare, freeze, recover, reference_check };

struct ScaleReading {
    Mass physical, gross, tare, displayed;
    Mass resolution = Mass::from_si(0.001);
    Time acquired_at, observed_at;
    ScaleStatus status = ScaleStatus::valid;
    std::string instrument_id = "bench-scale";

    void validate() const {
        for (const Mass value : {physical, gross, tare, displayed, resolution})
            if (!std::isfinite(value.si_value()))
                throw std::invalid_argument("Scale masses must be finite");
        if (resolution.si_value() <= 0 || instrument_id.empty() ||
            !std::isfinite(acquired_at.si_value()) || !std::isfinite(observed_at.si_value()) ||
            acquired_at.si_value() < 0 || observed_at < acquired_at)
            throw std::invalid_argument("Invalid scale resolution, identity or reading times");
    }
    bool operator==(const ScaleReading&) const = default;
};

struct ScaleEvent {
    ScaleEventKind kind;
    ScaleReading reading;
    std::string note{};
    bool operator==(const ScaleEvent&) const = default;
};

struct SampleRecord {
    SampleId id;
    StepKey source;
    Time time;
    SampleRegion region;
    std::vector<MaterialRevisionId> materials;
    Volume occupied_volume;
    std::optional<double> mean, standard_deviation;
    std::optional<BatchRevisionId> batch_revision{};
    std::string field = "tracer";
    std::string units = "1";
    std::string missing_reason{};

    void validate() const {
        region.validate();
        if (!std::isfinite(time.si_value()) || time.si_value() < 0 ||
            !std::isfinite(occupied_volume.si_value()) || occupied_volume.si_value() < 0 ||
            field.empty() || units.empty())
            throw std::invalid_argument("Invalid sample metadata or occupied volume");
        if (occupied_volume.si_value() == 0) {
            if (mean || standard_deviation || missing_reason.empty())
                throw std::invalid_argument("An empty sample needs a reason and no statistics");
        } else if (!mean || !standard_deviation || !std::isfinite(*mean) ||
                   !std::isfinite(*standard_deviation) || *standard_deviation < 0 ||
                   !missing_reason.empty()) {
            throw std::invalid_argument("An occupied sample needs finite statistics");
        }
    }
    bool operator==(const SampleRecord&) const = default;
};
} // namespace wb::model
