#include "elastic_panel.hpp"
#include "main_window.hpp"
#include "observation_export.hpp"
#include "report_panel.hpp"
#include <QApplication>
#include <QCommandLineParser>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QSurfaceFormat>
#include <QTemporaryDir>
#include <QTimer>
#include <QVTKOpenGLNativeWidget.h>
#include <iostream>
namespace {
int verify_reference(QApplication& app, const QString& output) {
    QTemporaryDir dir;
    if (!dir.isValid())
        throw std::runtime_error("Cannot create a temporary workbench study.");
    wb::ui::MainWindow window(
        std::filesystem::path(dir.filePath("verification.wbstudy").toStdWString()), nullptr, false);
    auto& frame = window.elasticity();
    frame.start_reference_test();
    QTimer poll;
    QObject::connect(&poll, &QTimer::timeout, &window, [&] {
        const auto* result = frame.result();
        if (!result)
            return;
        poll.stop();
        if (!result->solution) {
            std::cerr << result->diagnostic << '\n';
            app.exit(3);
            return;
        }
        const auto& s = *result->solution;
        const bool pass = std::abs(s.left_reaction.si_value() + 1.) <= 1e-7 &&
                          std::abs(s.right_reaction.si_value() - 1.) <= 1e-7;
        QJsonObject json{{"passed", pass},
                         {"backend", QString::fromStdString(s.backend_version)},
                         {"left_reaction_N", s.left_reaction.si_value()},
                         {"right_reaction_N", s.right_reaction.si_value()},
                         {"dofs", s.degrees_of_freedom}};
        QSaveFile file(output);
        auto data = QJsonDocument(json).toJson();
        if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit()) {
            std::cerr << file.errorString().toStdString() << '\n';
            app.exit(2);
            return;
        }
        app.exit(pass ? 0 : 3);
    });
    poll.start(20);
    QTimer::singleShot(30000, &window, [&] {
        std::cerr << "Desktop elastic verification timed out\n";
        app.exit(3);
    });
    return app.exec();
}
} // namespace
int main(int argc, char** argv) {
    QSurfaceFormat::setDefaultFormat(QVTKOpenGLNativeWidget::defaultFormat());
    QApplication app(argc, argv);
    QApplication::setApplicationName("Materials Workbench");
    QCommandLineParser options;
    options.setApplicationDescription(
        "Paired nonreactive materials experiments and evidence replay");
    options.addHelpOption();
    options.addOptions(
        {{{"s", "study"}, "Open a saved study or create one at this path.", "path"},
         {"report", "Open a saved report.", "id"},
         {"observation", "Restore the observation within the selected report.", "id"},
         {"export-observation", "Write the displayed scientific evidence to JSON and exit.",
          "path"},
         {"verify-elastic", "Solve the reference bar in the desktop load frame and write JSON.",
          "path"},
         {"capture", "Save a native image of the restored window and exit.", "png"}});
    options.process(app);
    try {
        if (options.isSet("verify-elastic"))
            return verify_reference(app, options.value("verify-elastic"));
        const bool replay = options.isSet("report");
        if (replay != options.isSet("observation") ||
            ((replay || options.isSet("export-observation")) && !options.isSet("study")) ||
            (options.isSet("export-observation") && !replay))
            throw std::invalid_argument(
                "Select --study, --report and --observation together for evidence replay.");
        const auto path = options.value("study");
        for (const auto& opt : {"capture", "export-observation"})
            if (options.isSet(opt) && !path.isEmpty() &&
                QFileInfo(path).absoluteFilePath() ==
                    QFileInfo(options.value(opt)).absoluteFilePath())
                throw std::invalid_argument("Choose an output file distinct from the saved study.");
        if (replay && !QFileInfo(path).isFile())
            throw std::invalid_argument("The selected study file is missing.");
        auto window = path.isEmpty()
                          ? std::make_unique<wb::ui::MainWindow>()
                          : std::make_unique<wb::ui::MainWindow>(
                                std::filesystem::path(path.toStdWString()), nullptr, !replay);
        if (replay)
            window->reports().open_observation(options.value("report").toStdString(),
                                               options.value("observation").toStdString());
        if (options.isSet("export-observation")) {
            wb::ui::export_displayed_observation(*window, options.value("export-observation"));
            if (!options.isSet("capture"))
                return 0;
        }
        if (options.isSet("capture")) {
            window->setAttribute(Qt::WA_DontShowOnScreen);
            QTimer::singleShot(300, window.get(), [&] {
                app.exit(window->grab().save(options.value("capture"), "PNG") ? 0 : 2);
            });
        }
        window->show();
        return app.exec();
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 2;
    }
}
