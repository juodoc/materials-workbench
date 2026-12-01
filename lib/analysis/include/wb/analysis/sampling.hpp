#pragma once
#include <wb/model/snapshot.hpp>

namespace wb::analysis {
struct SampleStatistics {
    model::Volume occupied_volume;
    std::optional<double> mean, standard_deviation;
};
SampleStatistics batch_statistics(const model::Snapshot& source,
                                  model::FieldKind field = model::FieldKind::tracer);
model::SampleRecord sample_region(const model::Snapshot& source, model::SampleId id,
                                  const model::SampleRegion& region,
                                  model::FieldKind field = model::FieldKind::tracer);
} // namespace wb::analysis
