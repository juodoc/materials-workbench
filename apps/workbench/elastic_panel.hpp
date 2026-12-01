#pragma once
#include <QWidget>
#include <memory>
#include <wb/analysis/elastic_test.hpp>
namespace wb::session {
class StudySession;
}
namespace wb::ui {
class SceneView;
class ElasticPanel final : public QWidget {
  public:
    ElasticPanel(session::StudySession&, SceneView&, SceneView&, QWidget* parent = nullptr);
    ~ElasticPanel() override;
    const analysis::ElasticResult* result() const;
    void export_curve(const QString& path) const;
    void start_reference_test();

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace wb::ui
