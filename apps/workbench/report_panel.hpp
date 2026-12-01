#pragma once
#include <QWidget>
#include <memory>
#include <string>

namespace wb::ui {
class MainWindow;
class ReportPanel final : public QWidget {
  public:
    ReportPanel(MainWindow& window, QWidget* parent = nullptr);
    ~ReportPanel() override;
    // Throws before changing the selected scientific evidence if a required pin cannot be loaded.
    void open_observation(const std::string& report_id, const std::string& observation_id);

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace wb::ui
