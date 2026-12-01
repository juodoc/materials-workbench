#pragma once
#include <QDialog>
#include <wb/model/snapshot.hpp>
class QLabel;
class QProgressBar;
class QTableWidget;
namespace wb::ui {
class InventoryView final : public QDialog {
  public:
    explicit InventoryView(QWidget* parent);
    void display(const model::Snapshot&);

  private:
    QLabel* source_;
    std::array<QProgressBar*, 4> levels_;
    QTableWidget* ledger_;
};
} // namespace wb::ui
