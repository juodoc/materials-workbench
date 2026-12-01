#pragma once

#include "wb/model/identity.hpp"
#include "wb/model/units.hpp"

#include <cstddef>
#include <optional>
#include <vector>

namespace wb::model {

struct ComponentMass {
    MaterialRevisionId material_id;
    Mass mass;

    bool operator==(const ComponentMass&) const = default;
};

struct ComponentRatio {
    MaterialRevisionId material_id;
    double parts;
};

class BatchRevision {
  public:
    [[nodiscard]] const BatchRevisionId& id() const noexcept {
        return id_;
    }
    [[nodiscard]] const std::optional<BatchRevisionId>& parent_id() const noexcept {
        return parent_id_;
    }
    [[nodiscard]] const std::vector<ComponentMass>& components() const noexcept {
        return components_;
    }
    [[nodiscard]] Mass total_mass() const noexcept {
        return total_;
    }
    [[nodiscard]] double mass_fraction(std::size_t index) const;

  private:
    BatchRevision(BatchRevisionId id, std::vector<ComponentMass> components, Mass total);

    BatchRevisionId id_;
    std::optional<BatchRevisionId> parent_id_;
    std::vector<ComponentMass> components_;
    Mass total_;

    friend BatchRevision from_masses(BatchRevisionId, std::vector<ComponentMass>);
    friend BatchRevision fork_batch(const BatchRevision&, BatchRevision);
    friend BatchRevision restore_batch(BatchRevisionId, std::optional<BatchRevisionId>,
                                       std::vector<ComponentMass>);
};

[[nodiscard]] BatchRevision from_masses(BatchRevisionId id, std::vector<ComponentMass> components);
[[nodiscard]] BatchRevision from_ratios(BatchRevisionId id, Mass total,
                                        std::vector<ComponentRatio> ratios);
// Attach a fresh validated revision (from either input mode) to its parent.
[[nodiscard]] BatchRevision fork_batch(const BatchRevision& parent, BatchRevision edited);
[[nodiscard]] BatchRevision restore_batch(BatchRevisionId id, std::optional<BatchRevisionId> parent,
                                          std::vector<ComponentMass> components);

} // namespace wb::model
