#pragma once
#include <QMainWindow>
#include <filesystem>
#include <memory>
#include <wb/model/study.hpp>

class QLabel;
class QTabWidget;
class QComboBox;
namespace wb::model {
struct RunSpec;
}
namespace wb::session {
class StudySession;
}
namespace wb::ui {
class BatchEditor;
class ComparisonPanel;
class InstrumentPanel;
class ElasticPanel;
class ReportPanel;
class SceneView;
class MainWindow final : public QMainWindow {
  public:
    explicit MainWindow(QWidget* parent = nullptr);
    explicit MainWindow(const std::filesystem::path& path, QWidget* parent = nullptr,
                        bool start_default = true);
    ~MainWindow() override;
    BatchEditor& editor() const {
        return *editor_;
    }
    session::StudySession& study() const {
        return *study_;
    }
    SceneView& left_view() const {
        return *left_;
    }
    SceneView& right_view() const {
        return *right_;
    }
    ComparisonPanel& comparison() const {
        return *comparison_;
    }
    void add_panel(QString title, QWidget* panel);
    InstrumentPanel& instruments() const {
        return *instruments_;
    }
    ElasticPanel& elasticity() const {
        return *elasticity_;
    }
    void set_status(QString message);
    ReportPanel& reports() const {
        return *reports_;
    }
    void show_report_context(const model::RunSpec& baseline, const model::RunSpec& development);

  private:
    std::unique_ptr<session::StudySession> study_;
    BatchEditor* editor_;
    SceneView *left_, *right_;
    ComparisonPanel* comparison_;
    InstrumentPanel* instruments_;
    ElasticPanel* elasticity_;
    ReportPanel* reports_;
    QComboBox* experiment_;
    QLabel* status_;
    QTabWidget* tools_;
};
} // namespace wb::ui
