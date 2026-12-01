#pragma once
#include <QString>
namespace wb::ui {
class MainWindow;
void export_displayed_observation(MainWindow& window, const QString& filename);
} // namespace wb::ui
