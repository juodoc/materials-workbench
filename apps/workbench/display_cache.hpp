#pragma once

#include <wb/model/snapshot.hpp>

#include <cstddef>
#include <future>
#include <memory>
#include <stop_token>
#include <vector>

namespace wb::ui {

struct PreviewKey {
    model::StepKey step;
    model::FieldKind field;
    model::CellIndex resolution;
    bool operator==(const PreviewKey&) const = default;
};

// These arrays are for display. The full scientific source is resolved separately by step.
struct DisplayPreview {
    PreviewKey key;
    model::GridGeometry grid;
    std::vector<float> occupancy, values;
    [[nodiscard]] std::size_t buffer_bytes() const;
};
using PreviewHandle = std::shared_ptr<const DisplayPreview>;
using PreviewFuture = std::shared_future<PreviewHandle>;

struct CacheStatistics {
    std::size_t entries{}, buffer_bytes{}, hits{}, builds{}, evictions{}, superseded{};
};

class DisplayCache final {
  public:
    explicit DisplayCache(std::size_t byte_budget = 64U * 1024 * 1024);
    ~DisplayCache();
    DisplayCache(const DisplayCache&) = delete;
    DisplayCache& operator=(const DisplayCache&) = delete;

    // A superseded queued request returns a null handle. Oversized buffers are rejected up front.
    PreviewFuture request_preview(model::AcceptedSnapshot source, model::FieldKind field,
                                  model::CellIndex resolution);
    [[nodiscard]] CacheStatistics statistics() const;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace wb::ui
