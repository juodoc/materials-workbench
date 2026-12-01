#include "comparison_panel.hpp"
#include "instrument_panel.hpp"
#include "main_window.hpp"
#include "observation_export.hpp"
#include "report_panel.hpp"
#include "scene_view.hpp"

#include <QApplication>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QSurfaceFormat>
#include <QTemporaryDir>
#include <QTextBlock>
#include <QTextBrowser>
#include <QVTKOpenGLNativeWidget.h>
#include <cmath>
#include <iostream>
#include <sqlite3.h>

namespace {
using namespace wb::model;
using namespace wb::ui;
void require(bool value, const char* error) {
    if (!value)
        throw std::runtime_error(error);
}
QJsonObject object(const QByteArray& bytes) {
    QJsonParseError err;
    const auto doc = QJsonDocument::fromJson(bytes, &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject())
        throw std::runtime_error("Invalid evidence JSON: " + err.errorString().toStdString());
    return doc.object();
}
QJsonObject load(const QString& path) {
    QFile file(path);
    require(file.open(QIODevice::ReadOnly), "cannot read exported evidence");
    return object(file.readAll());
}
QByteArray run(const QString& executable, const QStringList& args) {
    QProcess child;
    child.start(executable, args);
    if (!child.waitForStarted(10000) || !child.waitForFinished(30000) ||
        child.exitStatus() != QProcess::NormalExit || child.exitCode() != 0)
        throw std::runtime_error("Evidence process failed: " +
                                 child.readAllStandardError().toStdString());
    return child.readAllStandardOutput();
}
void change_one_row(const QString& database, const char* sql,
                    const std::vector<std::string>& arguments) {
    sqlite3* raw = nullptr;
    require(sqlite3_open_v2(database.toUtf8().constData(), &raw, SQLITE_OPEN_READWRITE, nullptr) ==
                SQLITE_OK,
            "cannot open disposable study for evidence fault injection");
    std::unique_ptr<sqlite3, decltype(&sqlite3_close)> db(raw, sqlite3_close);
    sqlite3_stmt* stmt = nullptr;
    require(sqlite3_prepare_v2(db.get(), sql, -1, &stmt, nullptr) == SQLITE_OK,
            "cannot prepare evidence fault injection");
    std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)> q(stmt, sqlite3_finalize);
    for (std::size_t i = 0; i < arguments.size(); ++i)
        sqlite3_bind_text(q.get(), static_cast<int>(i + 1), arguments[i].c_str(), -1,
                          SQLITE_TRANSIENT);
    require(sqlite3_step(q.get()) == SQLITE_DONE && sqlite3_changes(db.get()) == 1,
            "did not change precisely one disposable evidence row");
}
void check_report() {
    QTemporaryDir temp;
    require(temp.isValid(), "temporary report test directory unavailable");
    const auto database = temp.filePath("study.wbstudy");
    const auto path = std::filesystem::path(database.toStdWString());
    const auto before = temp.filePath("original.json"), after = temp.filePath("restored.json");
    const QString observed = "The bounded section contains tagged material.";
    const QString interpretation = "The selected cells overlap the initial tagged band.";
    const QString next = "Move the same bounds into an adjacent band and repeat the reading.";
    std::string report_id, obs_id;
    std::optional<StepKey> unrelated;
    {
        MainWindow window(path);
        auto& comparison = window.comparison();
        const auto first = window.left_view().snapshot(), second = window.right_view().snapshot();
        require(first && second, "no selected scientific steps");
        comparison.worker(first->key.run_id)->wait();
        comparison.worker(second->key.run_id)->wait();
        comparison.set_playhead(Time::from_si(0));
        const auto source = window.right_view().snapshot();
        const auto pos =
            std::max_element(source->fields.tracer.begin(), source->fields.tracer.end());
        const auto offset = static_cast<std::size_t>(pos - source->fields.tracer.begin());
        const auto shape = source->grid.shape;
        const auto center = source->grid.center(
            {offset % shape[0], offset / shape[0] % shape[1], offset / (shape[0] * shape[1])});
        const auto region = window.right_view().region_at(center);
        require(region.has_value(), "could not select the occupied tagged cell");
        window.instruments().select_region(source->key, *region);
        window.instruments().findChild<QPushButton*>("takeSample")->click();
        const auto sample = window.instruments().selected_sample();
        require(sample && sample->mean && *sample->mean == *pos,
                "instrument diverged from full source");
        auto pose = window.left_view().view_state().camera;
        pose.parallel_scale *= .84;
        window.left_view().set_camera(pose);
        window.left_view().set_section({center, {0, 0, 1}, true});
        window.left_view().set_field(FieldKind::tracer, {0., .95});
        auto& reports = window.reports();
        reports.findChild<QLineEdit*>("reportTitle")->setText("Tagged-band inspection");
        reports.findChild<QPlainTextEdit*>("reportObservation")->setPlainText(observed);
        reports.findChild<QPlainTextEdit*>("reportExplanation")->setPlainText(interpretation);
        reports.findChild<QPlainTextEdit*>("reportNextCheck")->setPlainText(next);
        reports.findChild<QPushButton*>("appendObservation")->click();
        reports.findChild<QPushButton*>("saveReport")->click();
        const auto ids = window.study().reports();
        require(ids.size() == 1, "report form did not save one report");
        report_id = ids.front();
        const auto saved = window.study().report(report_id);
        require(saved.observations.size() == 1, "saved observation count");
        const auto& o = saved.observations.front();
        for (const auto& point : window.study().timeline(first->key.run_id))
            if (point.key != o.bookmark.left.step &&
                std::ranges::find(o.bookmark.plot.left_steps, point.key) ==
                    o.bookmark.plot.left_steps.end()) {
                unrelated = point.key;
                break;
            }
        require(unrelated.has_value(), "fixture needs an unpinned step outside the selected plot");
        obs_id = o.id;
        require(o.observed == observed.toStdString() &&
                    o.interpretation == interpretation.toStdString() &&
                    o.next_check == next.toStdString() && o.bookmark.sample == sample->id,
                "authored notes or sample identity changed during save");
        // Activate the native link emitted by the saved observations browser.
        window.left_view().set_section({});
        window.instruments().restore_sample({});
        auto* links = reports.findChild<QTextBrowser*>("savedObservationLinks");
        QUrl href;
        for (auto block = links->document()->begin(); block.isValid(); block = block.next())
            for (auto it = block.begin(); !it.atEnd(); ++it) {
                auto format = it.fragment().charFormat();
                if (format.isAnchor())
                    href = QUrl(format.anchorHref());
            }
        require(!href.isEmpty() &&
                    QMetaObject::invokeMethod(links, "anchorClicked", Qt::DirectConnection,
                                              Q_ARG(QUrl, href)),
                "saved observation link unavailable");
        require(comparison.bookmark() == o.bookmark &&
                    window.instruments().selected_sample() == sample,
                "native saved link did not restore the view and sample");
        require(reports.findChild<QTextBrowser*>("reportEvidence")->toPlainText().contains(next),
                "evidence panel lost the authored follow-up");
        export_displayed_observation(window, before);
    }
    const QString rid = QString::fromStdString(report_id), oid = QString::fromStdString(obs_id);
    change_one_row(database,
                   "UPDATE chunks SET data=x'00' WHERE rowid=(SELECT rowid FROM chunks WHERE "
                   "run_id=? AND step=? LIMIT 1)",
                   {unrelated->run_id.value(), std::to_string(unrelated->accepted_step)});
    {
        wb::session::StudySession damaged(path);
        bool invalid = false;
        try {
            (void)damaged.resolve(*unrelated);
        } catch (const std::exception&) {
            invalid = true;
        }
        require(invalid, "unrelated step should actually fail decoding before report replay");
    }
    run(WB_DESKTOP_PATH, {"--study", database, "--report", rid, "--observation", oid,
                          "--export-observation", after});
    const auto original = load(before), ui = load(after);
    require(ui == original, "fresh desktop process changed saved views, plot or selected sample");
    const auto cli =
        object(run(WB_RUNNER_PATH, {"replay", database, rid, oid}))["observation"].toObject();
    require(cli["observed"] == observed && cli["interpretation"] == interpretation &&
                cli["next_check"] == next,
            "CLI report notes differ from authored text");
    for (auto field : {"left", "right", "plot"})
        require(ui[field] == cli[field], "desktop and CLI view/plot evidence differ");
    const auto sample = ui["sample"].toObject(), headless = cli["sample"].toObject();
    for (auto field :
         {"id", "run_id", "step", "units", "time_s", "mean", "frame", "lower_m", "upper_m"})
        require(sample.contains(field) && sample[field] == headless[field],
                "desktop and CLI sample evidence differ");
    const auto volume =
        sample.contains("support_m3") ? sample["support_m3"] : sample["occupied_volume_m3"];
    require(volume.isDouble() && volume == headless["support_m3"],
            "sample support differs from CLI");
    MainWindow recovered(path, nullptr, false);
    recovered.reports().open_observation(report_id, obs_id);
    const auto kept = recovered.comparison().bookmark();
    const auto kept_sample = recovered.instruments().selected_sample();
    change_one_row(
        database, "DELETE FROM pins WHERE report_id=? AND run_id=? AND step=?",
        {report_id, kept.left.step.run_id.value(), std::to_string(kept.left.step.accepted_step)});
    std::string diagnostic;
    try {
        recovered.reports().open_observation(report_id, obs_id);
    } catch (const std::exception& e) {
        diagnostic = e.what();
    }
    require(diagnostic.find("pin") != std::string::npos &&
                diagnostic.find(kept.left.step.run_id.value()) != std::string::npos &&
                diagnostic.find(std::to_string(kept.left.step.accepted_step)) != std::string::npos,
            "missing pin diagnostic omitted the scientific source");
    require(recovered.comparison().bookmark() == kept &&
                recovered.instruments().selected_sample() == kept_sample,
            "failed report reopen changed valid evidence");
    std::cout << "Fresh desktop and CLI matched both views, plot, sample mean "
              << sample["mean"].toDouble() << " and support " << volume.toDouble()
              << " m3. Injected fault: " << diagnostic << '\n';
}
} // namespace
int main(int argc, char** argv) {
    QSurfaceFormat::setDefaultFormat(QVTKOpenGLNativeWidget::defaultFormat());
    QApplication app(argc, argv);
    try {
        check_report();
        return EXIT_SUCCESS;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return EXIT_FAILURE;
    }
}
