#pragma once

#include "display_cache.hpp"

#include <wb/model/study.hpp>

#include <QString>
#include <QWidget>

#include <array>
#include <functional>
#include <memory>
#include <optional>

namespace wb::ui {

class SceneView final : public QWidget {
  public:
    explicit SceneView(QString title, QWidget* parent = nullptr);
    ~SceneView() override;

    // With a preview, display its field while all region queries reference the precise source.
    void apply_snapshot(model::AcceptedSnapshot snapshot, PreviewHandle preview = {});
    [[nodiscard]] model::AcceptedSnapshot snapshot() const;
    [[nodiscard]] model::ViewState view_state() const;
    // A report restores each side independently. Interactive changes propagate to its peer.
    void restore_view(const model::ViewState& state);
    void synchronize_with(SceneView& peer);
    void set_field(model::FieldKind field, std::array<double, 2> range);
    void set_camera(const model::CameraState& camera);
    void set_section(const model::SectionPlane& section);
    // Radius counts cells on each side of the occupied hit; bounds are in the named grid frame.
    [[nodiscard]] std::optional<model::SampleRegion> region_at(model::Vec3 world,
                                                               std::size_t radius = 0) const;
    using PickHandler = std::function<void(const model::StepKey&, const model::SampleRegion&)>;
    void on_pick(PickHandler handler);
    void mark_region(const model::StepKey&, const model::SampleRegion&);
    void clear_region();
    [[nodiscard]] QString displayed_unit() const;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace wb::ui
