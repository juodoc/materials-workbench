#pragma once
#include <QWidget>
#include <memory>
#include <wb/model/instruments.hpp>

namespace wb::session {
class StudySession;
}
namespace wb::ui {
class ComparisonPanel;
class SceneView;
class InstrumentPanel final : public QWidget {
  public:
    InstrumentPanel(session::StudySession&, ComparisonPanel&, SceneView& left, SceneView& right,
                    QWidget* parent = nullptr);
    ~InstrumentPanel() override;
    std::optional<model::SampleRecord> selected_sample() const;
    void restore_sample(std::optional<model::SampleRecord>);
    void select_region(const model::StepKey&, const model::SampleRegion&);
    void refresh();

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace wb::ui
