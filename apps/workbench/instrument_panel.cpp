#include "instrument_panel.hpp"
#include "comparison_panel.hpp"
#include "inventory_view.hpp"
#include "scene_view.hpp"
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QLabel>
#include <QListWidget>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QUuid>
#include <QVBoxLayout>
#include <wb/session/study_session.hpp>

namespace wb::ui {
using namespace model;
namespace {
QString num(double x) {
    return QString::number(x, 'g', 9);
}
QString s(const std::string& x) {
    return QString::fromStdString(x);
}
QString point(Vec3 v) {
    return QString("(%1, %2, %3)").arg(num(v[0]), num(v[1]), num(v[2]));
}
QString kind(ScaleEventKind k) {
    switch (k) {
    case ScaleEventKind::acquire:
        return "Acquire";
    case ScaleEventKind::tare:
        return "Tare";
    case ScaleEventKind::freeze:
        return "Freeze";
    case ScaleEventKind::recover:
        return "Recover";
    case ScaleEventKind::reference_check:
        return "Reference check";
    }
    return {};
}
QLabel* label(QBoxLayout* layout, const char* name) {
    auto* value = new QLabel;
    value->setObjectName(name);
    value->setWordWrap(true);
    value->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(value);
    return value;
}
} // namespace
struct InstrumentPanel::Impl {
    session::StudySession& study;
    ComparisonPanel& comparison;
    std::array<SceneView*, 2> views;
    QComboBox *side{}, *field{};
    QLabel *scale{}, *sample{}, *optical{}, *feedback{};
    InventoryView* inventory{};
    QListWidget* history{};
    QDoubleSpinBox* reference{};
    std::array<QSpinBox*, 3> cell{};
    QSpinBox* radius{};
    std::optional<SampleRecord> selected;
    std::optional<StepKey> selected_source;
    std::optional<SampleRegion> region;
    Impl(session::StudySession& st, ComparisonPanel& comp, SceneView& left, SceneView& right)
        : study(st), comparison(comp), views{&left, &right} {}
    AcceptedSnapshot source() const {
        return views.at(side->currentIndex())->snapshot();
    }
    void show_sample() {
        for (auto* view : views) {
            if (selected)
                view->mark_region(selected->source, selected->region);
            else
                view->clear_region();
        }
        if (!selected) {
            sample->setText("No sample saved in this view.");
            return;
        }
        const auto& v = *selected;
        auto msg = QString("Sample %1 · %2 / step %3 · %4 s\n%5 to %6 m\nOccupied volume %7 m³")
                       .arg(s(v.id.value()), s(v.source.run_id.value()))
                       .arg(v.source.accepted_step)
                       .arg(num(v.time.si_value()), point(v.region.lower), point(v.region.upper),
                            num(v.occupied_volume.si_value()));
        const auto data = study.resolve(v.source);
        if (v.mean) {
            const auto stats = analysis::batch_statistics(
                *data, v.field == "tracer" ? FieldKind::tracer : FieldKind::attenuation);
            msg += QString("\n%1 mean %2 %3 · SD %4\nBatch mean %5 %3")
                       .arg(s(v.field), num(*v.mean), s(v.units), num(*v.standard_deviation),
                            stats.mean ? num(*stats.mean) : "—");
        } else
            msg += "\n" + s(v.missing_reason);
        if (v.batch_revision)
            msg += "\nBatch " + s(v.batch_revision->value());
        for (const auto& m : v.materials)
            msg += "\n" + s(m.value());
        sample->setText(msg);
    }
    void read_scale(const Snapshot& data) {
        history->clear();
        if (!data.scale) {
            scale->setText("No scale reading for this step.");
            return;
        }
        const auto& r = *data.scale;
        const auto status = r.status == ScaleStatus::valid   ? "Valid"
                            : r.status == ScaleStatus::stale ? "Stale"
                                                             : "Unavailable";
        scale->setText(QString("%1 kg · %2\nPhysical %3 kg · gross %4 kg\nTare %5 kg · resolution "
                               "%6 kg\nAcquired %7 s · observed %8 s\n%9")
                           .arg(num(r.displayed.si_value()), status, num(r.physical.si_value()),
                                num(r.gross.si_value()), num(r.tare.si_value()),
                                num(r.resolution.si_value()), num(r.acquired_at.si_value()),
                                num(r.observed_at.si_value()), s(r.instrument_id)));
        for (auto it = data.scale_history.rbegin(); it != data.scale_history.rend(); ++it)
            history->addItem(QString("%1 s   %2   %3 kg   %4")
                                 .arg(num(it->reading.observed_at.si_value()), kind(it->kind),
                                      num(it->reading.displayed.si_value()), s(it->note)));
    }
    void command(ScaleEventKind event) {
        const auto data = source();
        if (!data)
            throw std::runtime_error("Select an accepted step.");
        auto worker = comparison.resume_for_instrument(data->key);
        worker->instrument(event, event == ScaleEventKind::reference_check
                                      ? std::optional{Mass::from_si(reference->value())}
                                      : std::nullopt);
        const auto committed = worker->progress().latest;
        if (!committed)
            throw std::runtime_error("No committed instrument event.");
        read_scale(*committed);
        feedback->setText(
            QString("%1 recorded at step %2.").arg(kind(event)).arg(committed->key.accepted_step));
    }
    SampleRegion cell_region(const GridGeometry& g) const {
        SampleRegion r{g.id, {}, {}};
        for (size_t a = 0; a < 3; ++a) {
            const int i = cell[a]->value(), rad = radius->value();
            r.lower[a] = std::max(0, i - rad) * g.spacing[a];
            r.upper[a] = std::min<int>(static_cast<int>(g.shape[a]), i + rad + 1) * g.spacing[a];
        }
        return r;
    }
    void take() {
        const auto data = source();
        if (!data)
            throw std::runtime_error("Select an accepted step.");
        const auto bounds =
            selected_source == data->key && region ? *region : cell_region(data->grid);
        auto id = SampleId{QUuid::createUuid().toString(QUuid::WithoutBraces).toStdString()};
        selected =
            study.take_sample(data, std::move(id), bounds,
                              field->currentIndex() ? FieldKind::attenuation : FieldKind::tracer);
        show_sample();
        feedback->setText("Sample saved with its source step.");
    }
    void inspect() {
        const auto data = source();
        if (!data)
            throw std::runtime_error("Select an accepted step.");
        if (study.run(data->key.run_id).model != ModelKind::optical_cast)
            throw std::runtime_error("Choose an optical cast to inspect transmission.");
        const auto& g = data->grid;
        const auto r = cell_region(g);
        Vec3 a{}, b{};
        for (size_t d = 1; d < 3; ++d)
            a[d] = b[d] = .5 * (r.lower[d] + r.upper[d]);
        b[0] = g.shape[0] * g.spacing[0];
        const auto ray = study.inspect_ray(data->key, g.world(a), g.world(b));
        const auto mask = study.inspect_cast(data->key);
        optical->setText(QString("Transmission %1% · optical depth %2\nRay %3 to %4 m\nEnclosed "
                                 "cavity %5 m³ · %6 cells\n%7 / step %8")
                             .arg(num(100 * ray.transmission), num(ray.optical_depth),
                                  point(ray.entry_world_m), point(ray.exit_world_m),
                                  num(mask.enclosed_volume.si_value()))
                             .arg(mask.enclosed_cells)
                             .arg(s(data->key.run_id.value()))
                             .arg(data->key.accepted_step));
        feedback->clear();
    }
    template <class F> void guard(F f) {
        try {
            f();
        } catch (const std::exception& e) {
            feedback->setText(QString::fromUtf8(e.what()));
        }
    }
};
InstrumentPanel::InstrumentPanel(session::StudySession& study, ComparisonPanel& comparison,
                                 SceneView& left, SceneView& right, QWidget* parent)
    : QWidget(parent), impl_(std::make_unique<Impl>(study, comparison, left, right)) {
    auto& p = *impl_;
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    auto* scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    outer->addWidget(scroll);
    auto* body = new QWidget;
    scroll->setWidget(body);
    auto* layout = new QVBoxLayout(body);
    p.side = new QComboBox;
    p.side->setObjectName("instrumentSide");
    p.side->addItems({"Baseline", "Development"});
    auto* equipment = new QPushButton("Equipment inventory");
    equipment->setObjectName("openInventory");
    p.inventory = new InventoryView(this);
    connect(equipment, &QPushButton::clicked, this, [&p] {
        if (auto source = p.source()) {
            p.inventory->display(*source);
            p.inventory->show();
            p.inventory->raise();
        }
    });
    layout->addWidget(equipment);
    layout->addWidget(p.side);
    auto* heading = label(layout, "panelTitle");
    heading->setText("Scale diagnostics");
    p.scale = label(layout, "scaleReading");
    p.reference = new QDoubleSpinBox;
    p.reference->setDecimals(4);
    p.reference->setRange(0, 10000);
    p.reference->setValue(1);
    p.reference->setSuffix(" kg");
    auto* form = new QFormLayout;
    form->addRow("Reference mass", p.reference);
    layout->addLayout(form);
    auto* buttons = new QGridLayout;
    layout->addLayout(buttons);
    int n = 0;
    for (auto e : {ScaleEventKind::tare, ScaleEventKind::freeze, ScaleEventKind::recover,
                   ScaleEventKind::reference_check}) {
        auto* b = new QPushButton(kind(e));
        buttons->addWidget(b, n / 2, n % 2);
        ++n;
        connect(b, &QPushButton::clicked, this, [&p, e] { p.guard([&] { p.command(e); }); });
    }
    p.history = new QListWidget;
    p.history->setObjectName("scaleHistory");
    p.history->setMaximumHeight(84);
    layout->addWidget(p.history);
    label(layout, "panelTitle")->setText("Virtual sample");
    p.field = new QComboBox;
    p.field->addItems({"Tracer fraction", "Optical attenuation"});
    layout->addWidget(p.field);
    auto* coords = new QHBoxLayout;
    layout->addLayout(coords);
    for (size_t a = 0; a < 3; ++a) {
        p.cell[a] = new QSpinBox;
        p.cell[a]->setPrefix(QString("xyz"[a]) + " ");
        p.cell[a]->setObjectName(QString("cell%1").arg(a));
        coords->addWidget(p.cell[a]);
        connect(p.cell[a], &QSpinBox::valueChanged, this, [&p] { p.region.reset(); });
    }
    p.radius = new QSpinBox;
    p.radius->setRange(0, 64);
    auto* rad = new QFormLayout;
    rad->addRow("Radius (cells)", p.radius);
    layout->addLayout(rad);
    connect(p.radius, &QSpinBox::valueChanged, this, [&p] { p.region.reset(); });
    auto* take = new QPushButton("Save region sample");
    take->setObjectName("takeSample");
    layout->addWidget(take);
    p.sample = label(layout, "sampleReading");
    p.show_sample();
    connect(take, &QPushButton::clicked, this, [&p] { p.guard([&] { p.take(); }); });
    auto* ray = new QPushButton("Inspect optical ray and cavities");
    ray->setObjectName("readRay");
    layout->addWidget(ray);
    p.optical = label(layout, "opticalReading");
    connect(ray, &QPushButton::clicked, this, [&p] { p.guard([&] { p.inspect(); }); });
    p.feedback = label(layout, "instrumentFeedback");
    layout->addStretch();
    connect(p.side, &QComboBox::currentIndexChanged, this, [this] {
        impl_->region.reset();
        refresh();
    });
    QPointer<InstrumentPanel> self(this);
    for (auto* view : p.views)
        view->on_pick([self](const StepKey& k, const SampleRegion& r) {
            if (self)
                self->select_region(k, r);
        });
    comparison.on_selection([self] {
        if (self)
            self->refresh();
    });
    refresh();
}
InstrumentPanel::~InstrumentPanel() = default;
std::optional<SampleRecord> InstrumentPanel::selected_sample() const {
    return impl_->selected;
}
void InstrumentPanel::restore_sample(std::optional<SampleRecord> v) {
    impl_->selected = std::move(v);
    impl_->show_sample();
}
void InstrumentPanel::select_region(const StepKey& k, const SampleRegion& r) {
    auto& p = *impl_;
    for (int i = 0; i < 2; ++i) {
        auto data = p.views[i]->snapshot();
        if (!data || data->key != k)
            continue;
        p.side->setCurrentIndex(i);
        for (size_t a = 0; a < 3; ++a) {
            const QSignalBlocker blocker(p.cell[a]);
            p.cell[a]->setValue(static_cast<int>(
                std::floor((r.lower[a] + r.upper[a]) / (2 * data->grid.spacing[a]))));
        }
        p.selected_source = k;
        p.region = p.radius->value() ? p.cell_region(data->grid) : r;
        for (auto* view : p.views)
            view->mark_region(k, *p.region);
        p.feedback->setText("Region selected. Save to retain its measurement.");
        return;
    }
}
void InstrumentPanel::refresh() {
    auto& p = *impl_;
    auto d = p.source();
    if (!d) {
        p.scale->setText("Waiting for an accepted step.");
        return;
    }
    p.read_scale(*d);
    if (p.inventory->isVisible())
        p.inventory->display(*d);
    for (size_t a = 0; a < 3; ++a)
        p.cell[a]->setMaximum(static_cast<int>(d->grid.shape[a] - 1));
}
} // namespace wb::ui
