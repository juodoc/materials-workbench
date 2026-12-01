#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <wb/analysis/sampling.hpp>

namespace wb::analysis {
using namespace wb::model;
namespace {
const std::vector<double>& field_array(const FieldBlock& block, FieldKind kind) {
    switch (kind) {
    case FieldKind::tracer:
        return block.tracer;
    case FieldKind::attenuation:
        return block.attenuation;
    default:
        throw std::invalid_argument("Select tracer fraction or optical attenuation for sampling");
    }
}
SampleStatistics measure(const Snapshot& s, const SampleRegion& r, FieldKind field) {
    if (r.frame != s.grid.id)
        throw std::invalid_argument("Sample frame does not match the displayed grid");
    r.validate();
    const auto& values = field_array(s.fields, field);
    const auto& g = s.grid;
    if (values.size() != g.cell_count() || s.fields.occupancy.size() != values.size())
        throw std::invalid_argument("Sample field shape disagrees with grid");
    CellIndex lo{}, hi{};
    for (std::size_t a = 0; a < 3; ++a) {
        const double n = static_cast<double>(g.shape[a]);
        lo[a] = static_cast<std::size_t>(std::clamp(std::floor(r.lower[a] / g.spacing[a]), 0., n));
        hi[a] = static_cast<std::size_t>(std::clamp(std::ceil(r.upper[a] / g.spacing[a]), 0., n));
    }
    const auto overlap = [&](std::size_t i, std::size_t a) {
        return std::max(0., std::min(r.upper[a], static_cast<double>(i + 1) * g.spacing[a]) -
                                std::max(r.lower[a], static_cast<double>(i) * g.spacing[a]));
    };
    double support = 0, mean = 0, m2 = 0;
    for (auto k = lo[2]; k < hi[2]; ++k)
        for (auto j = lo[1]; j < hi[1]; ++j) {
            const double area = overlap(k, 2) * overlap(j, 1);
            for (auto i = lo[0]; i < hi[0]; ++i) {
                const auto index = g.offset({i, j, k});
                const double weight = area * overlap(i, 0) * s.fields.occupancy[index];
                if (weight <= 0)
                    continue;
                const double delta = values[index] - mean;
                support += weight;
                mean += weight / support * delta;
                m2 += weight * delta * (values[index] - mean);
            }
        }
    if (support == 0)
        return {Volume{}, std::nullopt, std::nullopt};
    return {Volume::from_si(support), mean, std::sqrt(std::max(0.0, m2 / support))};
}
} // namespace
SampleStatistics batch_statistics(const Snapshot& s, FieldKind kind) {
    Vec3 maximum{};
    for (std::size_t i = 0; i < 3; ++i)
        maximum[i] = static_cast<double>(s.grid.shape[i]) * s.grid.spacing[i];
    return measure(s, {s.grid.id, {}, maximum}, kind);
}
SampleRecord sample_region(const Snapshot& s, SampleId id, const SampleRegion& r, FieldKind kind) {
    const auto stat = measure(s, r, kind);
    std::vector<MaterialRevisionId> revisions;
    for (const auto& c : s.inventory.components)
        revisions.push_back(c.material);
    SampleRecord result{std::move(id),
                        s.key,
                        s.time,
                        r,
                        std::move(revisions),
                        stat.occupied_volume,
                        stat.mean,
                        stat.standard_deviation,
                        s.batch_revision,
                        kind == FieldKind::tracer ? "tracer" : "attenuation",
                        std::string(field_unit(kind)),
                        stat.mean ? "" : "No occupied material in the selected region"};
    result.validate();
    return result;
}
} // namespace wb::analysis
