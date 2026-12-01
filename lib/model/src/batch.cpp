#include "wb/model/batch.hpp"

#include <algorithm>
#include <cmath>
#include <set>
#include <stdexcept>
#include <utility>

namespace wb::model {

BatchRevision::BatchRevision(BatchRevisionId id, std::vector<ComponentMass> components, Mass total)
    : id_(std::move(id)), components_(std::move(components)), total_(total) {}

double BatchRevision::mass_fraction(std::size_t index) const {
    return components_.at(index).mass / total_;
}

BatchRevision from_masses(BatchRevisionId id, std::vector<ComponentMass> components) {
    std::set<MaterialRevisionId> seen;
    Mass total{};
    for (const auto& component : components) {
        const double mass = component.mass.si_value();
        if (!std::isfinite(mass) || mass < 0.0) {
            throw std::invalid_argument("Component mass must be finite and nonnegative: " +
                                        component.material_id.value());
        }
        if (!seen.insert(component.material_id).second) {
            throw std::invalid_argument("Duplicate material revision: " +
                                        component.material_id.value());
        }
        total = total + component.mass;
    }
    if (!std::isfinite(total.si_value()) || total.si_value() <= 0.0) {
        throw std::invalid_argument("Total batch mass must be positive and finite");
    }
    return BatchRevision(std::move(id), std::move(components), total);
}

BatchRevision from_ratios(BatchRevisionId id, Mass total, std::vector<ComponentRatio> ratios) {
    if (!std::isfinite(total.si_value()) || total.si_value() <= 0.0) {
        throw std::invalid_argument("Target batch mass must be positive and finite");
    }
    double largest = 0.0;
    for (const auto& ratio : ratios) {
        if (!std::isfinite(ratio.parts) || ratio.parts < 0.0) {
            throw std::invalid_argument("Component ratio must be finite and nonnegative: " +
                                        ratio.material_id.value());
        }
        largest = std::max(largest, ratio.parts);
    }
    if (largest == 0.0) {
        throw std::invalid_argument("At least one component ratio must be positive");
    }
    // Scaling first keeps e.g. two maximum finite ratios equivalent to 1:1.
    double scaled_sum = 0.0;
    for (const auto& ratio : ratios) {
        scaled_sum += ratio.parts / largest;
    }
    std::vector<ComponentMass> components;
    components.reserve(ratios.size());
    int total_exponent = 0;
    int largest_exponent = 0;
    const double total_significand = std::frexp(total.si_value(), &total_exponent);
    const double largest_significand = std::frexp(largest, &largest_exponent);
    for (auto& ratio : ratios) {
        // A tiny ratio can still yield a representable mass when the target is large.
        int ratio_exponent = 0;
        const double ratio_significand = std::frexp(ratio.parts, &ratio_exponent);
        const double significand =
            total_significand * ratio_significand / largest_significand / scaled_sum;
        const Mass mass = Mass::from_si(
            std::scalbn(significand, total_exponent + ratio_exponent - largest_exponent));
        if (ratio.parts > 0.0 && mass.si_value() == 0.0) {
            throw std::invalid_argument("Positive component mass has insufficient precision: " +
                                        ratio.material_id.value());
        }
        components.push_back({std::move(ratio.material_id), mass});
    }
    auto batch = from_masses(std::move(id), std::move(components));
    if (std::fpclassify(total.si_value()) == FP_SUBNORMAL && batch.total_mass() != total) {
        throw std::invalid_argument(
            "Target mass cannot be represented by the allocated component masses");
    }
    return batch;
}

BatchRevision fork_batch(const BatchRevision& parent, BatchRevision edited) {
    if (parent.id_ == edited.id_ || edited.parent_id_) {
        throw std::invalid_argument(
            "A fork needs a fresh batch revision ID and an unparented revision");
    }
    edited.parent_id_ = parent.id_;
    return edited;
}

BatchRevision restore_batch(BatchRevisionId id, std::optional<BatchRevisionId> parent,
                            std::vector<ComponentMass> components) {
    if (parent && *parent == id)
        throw std::invalid_argument("A batch cannot be its own parent");
    auto batch = from_masses(std::move(id), std::move(components));
    batch.parent_id_ = std::move(parent);
    return batch;
}

} // namespace wb::model
