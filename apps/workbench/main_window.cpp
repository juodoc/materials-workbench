#include "main_window.hpp"
#include "batch_editor.hpp"
#include "comparison_panel.hpp"
#include "elastic_panel.hpp"
#include "instrument_panel.hpp"
#include "report_panel.hpp"
#include "scene_view.hpp"
#include <QComboBox>
#include <QDir>
#include <QFileDialog>
#include <QLabel>
#include <QMenuBar>
#include <QSignalBlocker>
#include <QSplitter>
#include <QStandardPaths>
#include <QTabWidget>
#include <QVBoxLayout>
namespace wb::ui {
namespace {
std::filesystem::path default_path() {
    const QDir dir(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation));
    if (!dir.mkpath("."))
        throw std::runtime_error("Cannot create the local study directory");
    return std::filesystem::path(dir.filePath("optical.wbstudy").toStdWString());
}
} // namespace
MainWindow::MainWindow(QWidget* parent) : MainWindow(default_path(), parent) {}
MainWindow::MainWindow(const std::filesystem::path& path, QWidget* parent, bool start_default)
    : QMainWindow(parent), study_(std::make_unique<session::StudySession>(path)) {
    setWindowTitle(tr("Materials Workbench"));
    auto* file = menuBar()->addMenu(tr("&File"));
    auto* create = file->addAction(tr("&New study…"));
    auto* existing = file->addAction(tr("&Open study…"));
    create->setShortcut(QKeySequence::New);
    existing->setShortcut(QKeySequence::Open);
    auto choose = [this](bool fresh) {
        const auto name = fresh ? QFileDialog::getSaveFileName(this, tr("New study"), QString(),
                                                               tr("Workbench study (*.wbstudy)"))
                                : QFileDialog::getOpenFileName(this, tr("Open study"), QString(),
                                                               tr("Workbench study (*.wbstudy)"));
        if (name.isEmpty())
            return;
        try {
            const std::filesystem::path dest(name.toStdWString());
            if (fresh && std::filesystem::exists(dest))
                throw std::invalid_argument("Choose a new file name for the study.");
            auto* child = new MainWindow(dest);
            child->setAttribute(Qt::WA_DeleteOnClose);
            child->show();
        } catch (const std::exception& e) {
            set_status(QString::fromUtf8(e.what()));
        }
    };
    connect(create, &QAction::triggered, this, [choose] { choose(true); });
    connect(existing, &QAction::triggered, this, [choose] { choose(false); });
    resize(1440, 900);
    auto* central = new QWidget(this);
    setCentralWidget(central);
    auto* page = new QVBoxLayout(central);
    page->setContentsMargins(0, 0, 0, 0);
    page->setSpacing(0);
    auto* header = new QWidget(this);
    header->setObjectName("studyHeader");
    auto* h = new QHBoxLayout(header);
    h->setContentsMargins(24, 16, 24, 16);
    auto* title = new QLabel(tr("Materials Workbench"), header);
    title->setObjectName("studyTitle");
    h->addWidget(title);
    auto* experiment = new QComboBox(header);
    experiment_ = experiment;
    experiment->addItems({"Optical casting", "Water channel"});
    experiment->setObjectName("experimentSelector");
    experiment->setAccessibleName("Experiment");
    h->addWidget(experiment);
    h->addStretch();
    status_ = new QLabel(tr("Study ready"), header);
    status_->setObjectName("studyStatus");
    h->addWidget(status_);
    page->addWidget(header);
    auto* split = new QSplitter(Qt::Horizontal, central);
    page->addWidget(split, 1);
    tools_ = new QTabWidget(split);
    tools_->setDocumentMode(true);
    tools_->setMinimumWidth(230);
    auto saved = [&](model::RunSpec run) {
        const auto ids = study_->runs();
        return std::ranges::find(ids, run.id) != ids.end() ? study_->run(run.id) : run;
    };
    editor_ = new BatchEditor(
        saved(model::make_optical_run(model::RunId{"baseline"}, WB_BUILD_FINGERPRINT)),
        saved(model::make_optical_run(model::RunId{"development"}, WB_BUILD_FINGERPRINT,
                                      model::OpticalPreset::development)),
        tools_);
    tools_->addTab(editor_, tr("Composition"));
    split->addWidget(tools_);
    auto* science = new QWidget(split);
    auto* workspace = new QVBoxLayout(science);
    workspace->setContentsMargins(0, 0, 0, 0);
    workspace->setSpacing(1);
    auto* views = new QSplitter(Qt::Horizontal, science);
    left_ = new SceneView(tr("Baseline"), views);
    right_ = new SceneView(tr("Development"), views);
    views->addWidget(left_);
    views->addWidget(right_);
    views->setChildrenCollapsible(false);
    views->setSizes({500, 500});
    left_->synchronize_with(*right_);
    workspace->addWidget(views, 1);
    comparison_ = new ComparisonPanel(*study_, *left_, *right_, science);
    workspace->addWidget(comparison_);
    split->addWidget(science);
    split->setStretchFactor(1, 1);
    split->setSizes({280, 1110});
    setStyleSheet(
        "QMainWindow,QTabWidget::pane {background:#edf1f2;} "
        "#studyHeader{background:#f8faf9;border-bottom:1px solid #b9c5c7;} "
        "#studyTitle{font-size:22px;font-weight:600;color:#182f34;} #studyStatus{color:#34565c;} "
        "#panelTitle{font-weight:600;font-size:15px;color:#263f45;} "
        "#primaryButton{background:#195e68;color:white;padding:7px 10px;border-radius:3px;} "
        "#batchError{color:#973818;} QLineEdit{padding:4px;} "
        "QSplitter::handle{background:#aab9ba;}");
    comparison_->on_status([this](QString message) { set_status(std::move(message)); });
    instruments_ = new InstrumentPanel(*study_, *comparison_, *left_, *right_, tools_);
    add_panel(tr("Instruments"), instruments_);
    elasticity_ = new ElasticPanel(*study_, *left_, *right_, tools_);
    add_panel(tr("Elasticity"), elasticity_);
    reports_ = new ReportPanel(*this, tools_);
    add_panel(tr("Report"), reports_);
    const auto open = [this, experiment](int choice) {
        try {
            if (choice == 0) {
                editor_->setEnabled(true);
                comparison_->open_pair(editor_->baseline(), editor_->development());
                set_status("Fictional optical media · equal density");
            } else {
                editor_->setEnabled(false);
                const auto water = [this](const char* name, double viscosity) {
                    model::RunId id{name};
                    const auto ids = study_->runs();
                    if (std::ranges::find(ids, id) != ids.end())
                        return study_->run(id);
                    return model::make_water_run(id, WB_BUILD_FINGERPRINT,
                                                 model::Viscosity::from_si(viscosity));
                };
                comparison_->open_pair(water("water-baseline", .001),
                                       water("water-development", .003));
                set_status("Water channel · assigned 1 / 3 mPa·s · held-out arrival target missed");
            }
        } catch (const std::exception& e) {
            set_status(QString::fromUtf8(e.what()));
        }
    };
    QObject::connect(experiment, &QComboBox::currentIndexChanged, this, open);
    editor_->on_applied([this](const model::RunSpec& child) {
        comparison_->open_pair(editor_->baseline(), child, true);
        set_status("Revision paused at step 0 · inspect instruments or resume solver");
    });
    if (start_default) {
        const auto archive = study_->reports();
        if (!archive.empty()) {
            try {
                const auto saved = study_->report(archive.front());
                if (!saved.observations.empty()) {
                    reports_->open_observation(saved.id, saved.observations.front().id);
                    return;
                }
            } catch (const std::exception& e) {
                set_status(QString::fromUtf8(e.what()));
                return;
            }
        }
        const auto runs = study_->runs();
        if (runs.size() >= 2) {
            const auto first = study_->run(runs.front());
            for (size_t i = 1; i < runs.size(); ++i) {
                const auto next = study_->run(runs[i]);
                if (next.model != first.model)
                    continue;
                show_report_context(first, next);
                tools_->setCurrentWidget(editor_);
                comparison_->open_pair(first, next);
                return;
            }
        }
        open(0);
    }
}
MainWindow::~MainWindow() {
    // Destroy child panels, their VTK observers and workers while the session is still alive.
    delete comparison_;
    delete takeCentralWidget();
}
void MainWindow::add_panel(QString title, QWidget* panel) {
    tools_->addTab(panel, std::move(title));
}
void MainWindow::set_status(QString message) {
    status_->setText(std::move(message));
}
void MainWindow::show_report_context(const model::RunSpec& baseline,
                                     const model::RunSpec& development) {
    const bool optical = baseline.model == model::ModelKind::optical_cast;
    const QSignalBlocker block(experiment_);
    experiment_->setCurrentIndex(optical ? 0 : 1);
    if (optical &&
        (editor_->baseline().id != baseline.id || editor_->development().id != development.id)) {
        const int index = tools_->indexOf(editor_);
        auto* replacement = new BatchEditor(baseline, development, tools_);
        replacement->on_applied([this](const model::RunSpec& child) {
            comparison_->open_pair(editor_->baseline(), child, true);
            set_status("Revision paused at step 0 · inspect instruments or resume solver");
        });
        tools_->removeTab(index);
        editor_->deleteLater();
        editor_ = replacement;
        tools_->insertTab(index, editor_, tr("Composition"));
    }
    editor_->setEnabled(optical);
    tools_->setCurrentWidget(reports_);
}
} // namespace wb::ui
