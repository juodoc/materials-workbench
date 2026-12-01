#include "comparison_panel.hpp"
#include "elastic_panel.hpp"
#include "instrument_panel.hpp"
#include "main_window.hpp"
#include "scene_view.hpp"
#include <QApplication>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QFile>
#include <QLabel>
#include <QPushButton>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QThread>
#include <iostream>
using namespace wb;
namespace {
void require(bool v, const char* message) {
    if (!v)
        throw std::runtime_error(message);
}
template <class T> T* control(QWidget& owner, const char* name) {
    auto* found = owner.findChild<T*>(name);
    require(found, "Missing instrument control");
    return found;
}
QByteArray contents(const QString& f) {
    QFile file(f);
    require(file.open(QIODevice::ReadOnly), "Could not read curve export");
    return file.readAll();
}
void load_test(ui::ElasticPanel& p, int index) {
    control<QComboBox>(p, "elasticFixture")->setCurrentIndex(index);
    auto* start = control<QPushButton>(p, "runElastic");
    start->click();
    QElapsedTimer t;
    t.start();
    while (!start->isEnabled() && t.elapsed() < 30000) {
        QApplication::processEvents();
        QThread::msleep(4);
    }
    require(p.result() != nullptr, "Missing load-frame solution or diagnostic");
}
void run() {
    QTemporaryDir temp;
    require(temp.isValid(), "Temporary study directory");
    auto path = std::filesystem::path(temp.filePath("instruments.wbstudy").toStdWString());
    model::AcceptedSnapshot first, frozen, last, part;
    {
        session::StudySession study(path);
        auto spec = model::make_optical_run(model::RunId{"baseline"}, "instrument-integration");
        auto w = study.start_run(spec, true);
        first = w->progress().latest;
        w->instrument(model::ScaleEventKind::freeze);
        frozen = w->progress().latest;
        w->resume();
        w->wait();
        last = w->progress().latest;
        part = study.snap_to_time(spec.id, model::Time::from_si(.65));
        require(last && frozen && first && last->scale->physical < frozen->scale->physical &&
                    last->scale->acquired_at == frozen->scale->acquired_at,
                "Freeze did not preserve acquisition while vessel emptied");
    }
    ui::MainWindow window(path);
    auto& panel = window.instruments();
    auto& view = window.left_view();
    view.apply_snapshot(last);
    panel.refresh();
    control<QPushButton>(panel, "openInventory")->click();
    const auto* ledger = control<QTableWidget>(panel, "componentLedger");
    require(ledger->rowCount() == 2 && ledger->item(0, 1)->text().toDouble() == 0 &&
                std::abs(ledger->item(0, 3)->text().toDouble() -
                         last->inventory.components[0].mold.si_value()) < 1e-9,
            "Equipment ledger diverged from component inventory");
    const auto reading = control<QLabel>(panel, "scaleReading")->text();
    require(reading.contains("Stale") && reading.contains("Physical 0 kg") &&
                reading.contains("Acquired 0 s") && reading.contains("observed 1 s"),
            "Frozen instrument display disagrees with accepted step");
    auto button = [&](const QString& text) {
        for (auto* b : panel.findChildren<QPushButton*>())
            if (b->text() == text)
                return b;
        throw std::runtime_error("Missing scale operation");
    };
    button("Recover")->click();
    require(control<QLabel>(panel, "scaleReading")->text().contains("Valid") &&
                control<QLabel>(panel, "instrumentFeedback")->text().contains("recorded"),
            "Recover control did not commit or show the new reading");
    view.apply_snapshot(first);
    panel.refresh();
    const auto& g = first->grid;
    auto region = model::SampleRegion{g.id, {.05, .05, .02}, {.06, .06, .03}};
    panel.select_region(first->key, region);
    control<QPushButton>(panel, "takeSample")->click();
    auto stored = panel.selected_sample();
    require(stored && stored->mean && window.study().sample(stored->id) == *stored &&
                stored->region == region,
            "Displayed and saved sample differ");
    require(control<QLabel>(panel, "sampleReading")
                ->text()
                .contains(QString::fromStdString(stored->id.value())),
            "UI lost sample ID");
    control<QPushButton>(panel, "readRay")->click();
    require(control<QLabel>(panel, "opticalReading")->text().contains("Transmission"),
            "Missing optical measurement");
    view.apply_snapshot(part);
    panel.refresh();
    auto it = std::find(part->fields.occupancy.begin(), part->fields.occupancy.end(), 0.);
    require(it != part->fields.occupancy.end(), "Need an actual empty cast cell");
    const auto off = static_cast<size_t>(it - part->fields.occupancy.begin());
    model::CellIndex at{off % g.shape[0], (off / g.shape[0]) % g.shape[1],
                        off / (g.shape[0] * g.shape[1])};
    for (size_t i = 0; i < 3; ++i) {
        region.lower[i] = (at[i] + .1) * g.spacing[i];
        region.upper[i] = (at[i] + .9) * g.spacing[i];
    }
    panel.select_region(part->key, region);
    control<QPushButton>(panel, "takeSample")->click();
    const auto empty = panel.selected_sample();
    require(empty && !empty->mean && empty->occupied_volume.si_value() == 0 &&
                window.study().sample(empty->id) == *empty &&
                control<QLabel>(panel, "sampleReading")->text().contains("No occupied material"),
            "Empty region needs explicit missing indication");
    auto& elastic = window.elasticity();
    load_test(elastic, 0);
    auto oracle = analysis::evaluate_elasticity(analysis::reference_bar());
    auto& solved = *elastic.result()->solution;
    require(oracle.solution &&
                std::abs(solved.right_reaction.si_value() -
                         oracle.solution->right_reaction.si_value()) < 1e-10 &&
                std::abs(solved.right_reaction.si_value() - 1.) < 1e-7,
            "Desktop reference differs from MFEM oracle");
    auto a = temp.filePath("a.csv"), b = temp.filePath("b.csv");
    elastic.export_curve(a);
    control<QDoubleSpinBox>(elastic, "deformationMagnification")->setValue(95);
    elastic.export_curve(b);
    require(contents(a) == contents(b) && contents(a).contains("right_reaction_N"),
            "Display magnification changed physical export");
    std::cout << "right_N=" << solved.right_reaction.si_value()
              << " stiffness_N_m=" << *solved.axial_stiffness_n_per_m
              << " csv_bytes=" << contents(b).size()
              << " sample_m3=" << stored->occupied_volume.si_value()
              << " frozen_display=" << reading.toStdString() << '\n';
    load_test(elastic, 1);
    require(elastic.result()->solution &&
                std::abs(elastic.result()->solution->right_reaction.si_value()) < 1e-7,
            "Spurious rigid translation reaction");
    load_test(elastic, 2);
    require(elastic.result()->status == analysis::ElasticStatus::underconstrained &&
                control<QLabel>(elastic, "elasticReading")->text().contains("rigid-body modes"),
            "Detached specimen diagnostic lost");
    view.apply_snapshot(last);
    load_test(elastic, 3);
    require(elastic.result()->solution &&
                elastic.result()->solution->inputs.source_step == last->key,
            "Cast test lost its step provenance");
}
} // namespace
int main(int argc, char** argv) {
    QApplication app(argc, argv);
    try {
        run();
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
