#include "batch_editor.hpp"
#include "main_window.hpp"
#include <QApplication>
#include <QLabel>
#include <QLineEdit>
#include <QTemporaryDir>
#include <iostream>
#include <stdexcept>
using namespace wb;
namespace {
void require(bool ok, const char* m) {
    if (!ok)
        throw std::runtime_error(m);
}
} // namespace
int main(int argc, char** argv) {
    QApplication app(argc, argv);
    try {
        QTemporaryDir dir;
        require(dir.isValid(), "Temporary editor study unavailable");
        ui::MainWindow window(std::filesystem::path(dir.filePath("editor.wbstudy").toStdWString()));
        auto& editor = window.editor();
        auto* clear = editor.findChild<QLineEdit*>("clearInput");
        auto* tag = editor.findChild<QLineEdit*>("tagInput");
        auto* error = editor.findChild<QLabel*>("batchError");
        require(clear && tag && error, "missing editor controls");
        const auto initial = editor.development();
        editor.set_ratio_mode(true);
        editor.set_ratio_mode(false);
        require(model::diff_runs(initial, editor.development()).empty() &&
                    initial.batch.id() == editor.development().batch.id(),
                "mode switching changed stored revision");
        clear->setText("incorrect");
        require(!editor.apply_edits() && error->text().contains("Clear medium"),
                "missing field error");
        require(editor.development().batch.id() == initial.batch.id(),
                "rejected draft mutated run");
        clear->setText("1.5");
        tag->setText("2.5");
        require(editor.apply_edits(), "valid draft rejected");
        require(editor.development().batch.parent_id() == initial.batch.id() &&
                    editor.baseline().batch.components()[1].mass.si_value() == 1 &&
                    editor.development().batch.components()[1].mass.si_value() == 2.5,
                "baseline and fork lineage");
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
