#include "inventory_view.hpp"
#include <QHeaderView>
#include <QLabel>
#include <QProgressBar>
#include <QTableWidget>
#include <QVBoxLayout>
namespace wb::ui {
InventoryView::InventoryView(QWidget* parent) : QDialog(parent) {
    setWindowTitle("Equipment inventory");
    resize(690, 340);
    auto* layout = new QVBoxLayout(this);
    source_ = new QLabel;
    source_->setObjectName("inventorySource");
    layout->addWidget(source_);
    const QStringList titles{"Vessel", "In transfer", "Mold", "Remainder"};
    auto* grid = new QGridLayout;
    layout->addLayout(grid);
    for (int i = 0; i < 4; ++i) {
        grid->addWidget(new QLabel(titles[i]), 0, i);
        levels_[i] = new QProgressBar;
        levels_[i]->setRange(0, 1000);
        levels_[i]->setAccessibleName(titles[i]);
        grid->addWidget(levels_[i], 1, i);
    }
    ledger_ = new QTableWidget;
    ledger_->setObjectName("componentLedger");
    ledger_->setColumnCount(5);
    ledger_->setHorizontalHeaderLabels(
        {"Component", "Vessel (kg)", "In transfer (kg)", "Mold (kg)", "Remainder (kg)"});
    ledger_->verticalHeader()->hide();
    ledger_->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    ledger_->horizontalHeader()->setStretchLastSection(true);
    ledger_->setSelectionMode(QAbstractItemView::NoSelection);
    ledger_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    layout->addWidget(ledger_);
    setStyleSheet("QProgressBar{min-height:22px;text-align:center;} "
                  "QProgressBar::chunk{background:#85bdbb;}");
}
void InventoryView::display(const model::Snapshot& s) {
    source_->setText(QString("%1  ·  Step %2  ·  %3 s")
                         .arg(QString::fromStdString(s.key.run_id.value()))
                         .arg(s.key.accepted_step)
                         .arg(s.time.si_value(), 0, 'g', 6));
    std::array<double, 4> totals{};
    double initial = 0;
    const auto& rows = s.inventory.components;
    ledger_->setRowCount(static_cast<int>(rows.size()));
    auto cell = [&](int row, int col, const QString& text) {
        auto* item = ledger_->item(row, col);
        if (!item) {
            item = new QTableWidgetItem;
            ledger_->setItem(row, col, item);
        }
        item->setText(text);
    };
    for (size_t r = 0; r < rows.size(); ++r) {
        const auto& entry = rows[r];
        initial += entry.initial.si_value();
        cell(static_cast<int>(r), 0, QString::fromStdString(entry.material.value()));
        std::array m{entry.vessel, entry.in_transit, entry.mold, entry.remainder};
        for (size_t i = 0; i < 4; ++i) {
            totals[i] += m[i].si_value();
            cell(static_cast<int>(r), static_cast<int>(i + 1),
                 QString::number(m[i].si_value(), 'g', 9));
        }
    }
    for (size_t i = 0; i < 4; ++i) {
        levels_[i]->setValue(initial > 0 ? static_cast<int>(std::lround(1000 * totals[i] / initial))
                                         : 0);
        levels_[i]->setFormat(QString("%1 kg").arg(totals[i], 0, 'g', 6));
    }
}
} // namespace wb::ui
