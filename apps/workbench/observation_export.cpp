#include "observation_export.hpp"
#include "comparison_panel.hpp"
#include "instrument_panel.hpp"
#include "main_window.hpp"
#include "scene_view.hpp"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>

namespace wb::ui {
namespace {
using namespace model;
QString str(const std::string& x) {
    return QString::fromStdString(x);
}
template <size_t N> QJsonArray array(const std::array<double, N>& v) {
    QJsonArray a;
    for (auto x : v)
        a.append(x);
    return a;
}
QJsonValue maybe(std::optional<double> x) {
    return x ? QJsonValue(*x) : QJsonValue(QJsonValue::Null);
}
QJsonObject key(const StepKey& k) {
    return {{"run_id", str(k.run_id.value())}, {"step", static_cast<qint64>(k.accepted_step)}};
}
QJsonObject view(const SceneView& scene) {
    const auto v = scene.view_state();
    auto j = key(v.step);
    const auto& c = v.camera;
    j["time_s"] = scene.snapshot()->time.si_value();
    j["frame"] = str(v.frame.value());
    j["field"] = std::array{"occupancy", "tracer", "attenuation", "velocity"}.at(
        static_cast<size_t>(v.field));
    j["units"] = QString::fromStdString(std::string(field_unit(v.field)));
    j["color_range"] = array(v.color_range);
    j["camera"] = QJsonObject{{"position", array(c.position)},
                              {"focal_point", array(c.focal_point)},
                              {"up", array(c.up)},
                              {"parallel", c.parallel_projection},
                              {"parallel_scale", c.parallel_scale},
                              {"view_angle_degrees", c.view_angle_degrees},
                              {"clipping_range", array(c.clipping_range)}};
    j["section"] = QJsonObject{{"origin_m", array(v.section.origin)},
                               {"normal", array(v.section.normal)},
                               {"enabled", v.section.enabled}};
    return j;
}
QJsonArray points(const std::vector<PlotReading>& readings) {
    QJsonArray a;
    for (const auto& r : readings) {
        auto pt = key(r.key);
        pt["time_s"] = r.time;
        pt["value"] = maybe(r.value);
        a.append(pt);
    }
    return a;
}
} // namespace
void export_displayed_observation(MainWindow& w, const QString& path) {
    const auto b = w.comparison().bookmark();
    const auto& p = b.plot;
    const auto& series = w.comparison().plotted_readings();
    QJsonObject plot{{"quantity", str(p.quantity)},
                     {"units", str(p.units)},
                     {"left_cursor_s", p.left_cursor.si_value()},
                     {"right_cursor_s", p.right_cursor.si_value()},
                     {"left", points(series[0])},
                     {"right", points(series[1])},
                     {"alignment", b.alignment == ClockAlignment::elapsed ? "elapsed" : "event"},
                     {"event_name", str(b.event_name)}};
    plot["x_range"] = p.x_range ? QJsonValue(array(*p.x_range)) : QJsonValue::Null;
    plot["y_range"] = p.y_range ? QJsonValue(array(*p.y_range)) : QJsonValue::Null;
    QJsonObject out{{"left", view(w.left_view())},
                    {"right", view(w.right_view())},
                    {"plot", plot},
                    {"sample", QJsonValue::Null}};
    if (auto sample = w.instruments().selected_sample()) {
        auto j = key(sample->source);
        j["id"] = str(sample->id.value());
        j["time_s"] = sample->time.si_value();
        j["mean"] = maybe(sample->mean);
        j["support_m3"] = sample->occupied_volume.si_value();
        j["units"] = str(sample->units);
        j["frame"] = str(sample->region.frame.value());
        j["lower_m"] = array(sample->region.lower);
        j["upper_m"] = array(sample->region.upper);
        j["population_sd"] = maybe(sample->standard_deviation);
        j["field"] = str(sample->field);
        j["missing_reason"] = str(sample->missing_reason);
        j["batch_revision"] = sample->batch_revision
                                  ? QJsonValue(str(sample->batch_revision->value()))
                                  : QJsonValue::Null;
        QJsonArray revisions;
        for (const auto& m : sample->materials)
            revisions.append(str(m.value()));
        j["materials"] = revisions;
        out["sample"] = j;
    }
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        throw std::runtime_error(file.errorString().toStdString());
    const auto data = QJsonDocument(out).toJson();
    if (file.write(data) != data.size() || !file.commit())
        throw std::runtime_error(file.errorString().toStdString());
}
} // namespace wb::ui
