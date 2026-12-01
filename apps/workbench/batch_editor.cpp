#include "batch_editor.hpp"
#include <QComboBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QUuid>
#include <QVBoxLayout>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace wb::ui {
using namespace wb::model;
namespace {
QString stored(double x) {
    return QString::number(x, 'g', std::numeric_limits<double>::max_digits10);
}
double value(QLineEdit* input, const char* label) {
    bool ok = false;
    const auto v = input->text().trimmed().toDouble(&ok);
    if (!ok || !std::isfinite(v) || v < 0)
        throw std::invalid_argument(std::string(label) + " must be a finite, nonnegative number.");
    return v;
}
double mass_of(const RunSpec& run, const MaterialRevisionId& id) {
    for (const auto& c : run.batch.components())
        if (c.material_id == id)
            return c.mass.si_value();
    return 0;
}
} // namespace
BatchEditor::BatchEditor(RunSpec baseline, RunSpec development, QWidget* parent)
    : QWidget(parent), baseline_(std::move(baseline)), development_(std::move(development)) {
    auto* body = new QVBoxLayout(this);
    body->setContentsMargins(18, 18, 18, 18);
    body->setSpacing(12);
    auto* title = new QLabel(tr("Development batch"), this);
    title->setObjectName("panelTitle");
    body->addWidget(title);
    mode_ = new QComboBox(this);
    mode_->addItems({tr("Component masses"), tr("Ratio at fixed mass")});
    mode_->setAccessibleName(tr("Composition input mode"));
    body->addWidget(mode_);
    auto* form = new QFormLayout;
    form->setRowWrapPolicy(QFormLayout::WrapAllRows);
    form->setVerticalSpacing(8);
    clear_ = new QLineEdit(this);
    tag_ = new QLineEdit(this);
    total_ = new QLineEdit(this);
    clear_->setObjectName("clearInput");
    tag_->setObjectName("tagInput");
    total_->setObjectName("totalInput");
    clear_label_ = new QLabel(this);
    tag_label_ = new QLabel(this);
    clear_label_->setBuddy(clear_);
    tag_label_->setBuddy(tag_);
    form->addRow(clear_label_, clear_);
    form->addRow(tag_label_, tag_);
    form->addRow(tr("Total mass (kg)"), total_);
    body->addLayout(form);
    auto* apply = new QPushButton(tr("Apply batch revision"), this);
    apply->setObjectName("primaryButton");
    body->addWidget(apply);
    error_ = new QLabel(this);
    error_->setObjectName("batchError");
    error_->setWordWrap(true);
    body->addWidget(error_);
    auto* comparison = new QLabel(tr("Change from baseline"), this);
    comparison->setObjectName("panelTitle");
    body->addWidget(comparison);
    delta_ = new QLabel(this);
    delta_->setObjectName("batchDifference");
    delta_->setWordWrap(true);
    body->addWidget(delta_);
    body->addStretch();
    connect(apply, &QPushButton::clicked, this, [this] { apply_edits(); });
    connect(mode_, &QComboBox::currentIndexChanged, this, [this](int) { refresh(); });
    refresh();
}
void BatchEditor::set_ratio_mode(bool ratio) {
    mode_->setCurrentIndex(ratio ? 1 : 0);
}
void BatchEditor::refresh() {
    const bool ratio = mode_->currentIndex() == 1;
    const auto mass = development_.batch.total_mass().si_value();
    const double clear = mass_of(development_, development_.materials[0].id),
                 tag = mass_of(development_, development_.materials[1].id);
    clear_label_->setText(ratio ? tr("Clear medium (parts)") : tr("Clear medium (kg)"));
    tag_label_->setText(ratio ? tr("Tagged medium (parts)") : tr("Tagged medium (kg)"));
    clear_->setText(stored(ratio ? clear / mass : clear));
    tag_->setText(stored(ratio ? tag / mass : tag));
    total_->setText(stored(mass));
    total_->setReadOnly(!ratio);
    error_->clear();
    error_->hide();
    const auto base = mass_of(baseline_, baseline_.materials[1].id);
    delta_->setText(tr("Tagged mass    %1 → %2 kg\nTag fraction    %3% → %4%")
                        .arg(base, 0, 'g', 6)
                        .arg(tag, 0, 'g', 6)
                        .arg(100 * base / baseline_.batch.total_mass().si_value(), 0, 'g', 5)
                        .arg(100 * tag / mass, 0, 'g', 5));
}
bool BatchEditor::apply_edits() {
    try {
        auto draft = development_;
        const bool ratio = mode_->currentIndex() == 1;
        const auto a = value(clear_, "Clear medium"), b = value(tag_, "Tagged medium");
        if (a == 0 && b == 0)
            throw std::invalid_argument(
                "At least one component must have a positive mass or ratio.");
        const auto id =
            BatchRevisionId{QUuid::createUuid().toString(QUuid::WithoutBraces).toStdString()};
        const auto first = draft.materials[0].id, second = draft.materials[1].id;
        auto batch = ratio
                         ? from_ratios(id, Mass::from_si(value(total_, "Total mass")),
                                       {{first, a}, {second, b}})
                         : from_masses(id, {{first, Mass::from_si(a)}, {second, Mass::from_si(b)}});
        draft.batch = fork_batch(development_.batch, std::move(batch));
        validate_run(draft);
        if (!diff_runs(development_, draft).empty()) {
            draft.id = RunId{QUuid::createUuid().toString(QUuid::WithoutBraces).toStdString()};
            development_ = std::move(draft);
            if (changed_)
                changed_(development_);
        }
        refresh();
        return true;
    } catch (const std::exception& e) {
        error_->setText(QString::fromUtf8(e.what()));
        error_->show();
        return false;
    }
}
} // namespace wb::ui
