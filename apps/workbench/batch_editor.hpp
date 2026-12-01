#pragma once
#include <QWidget>
#include <functional>
#include <wb/model/run_spec.hpp>
class QComboBox;
class QLineEdit;
class QLabel;
class QPushButton;
namespace wb::ui {
class BatchEditor final : public QWidget {
  public:
    BatchEditor(model::RunSpec baseline, model::RunSpec development, QWidget* parent = nullptr);
    const model::RunSpec& baseline() const noexcept {
        return baseline_;
    }
    const model::RunSpec& development() const noexcept {
        return development_;
    }
    using Changed = std::function<void(const model::RunSpec&)>;
    void on_applied(Changed handler) {
        changed_ = std::move(handler);
    }
    void set_ratio_mode(bool ratio);
    bool apply_edits();

  private:
    void refresh();
    model::RunSpec baseline_, development_;
    QComboBox* mode_;
    QLabel* clear_label_;
    QLabel* tag_label_;
    QLineEdit* clear_;
    QLineEdit* tag_;
    QLineEdit* total_;
    QLabel* error_;
    QLabel* delta_;
    Changed changed_;
};
} // namespace wb::ui
