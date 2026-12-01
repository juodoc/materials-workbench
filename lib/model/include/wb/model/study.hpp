#pragma once

#include <wb/model/snapshot.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace wb::model {

struct CameraState {
    Vec3 position{0, 0, 1}, focal_point{}, up{0, 1, 0};
    bool parallel_projection = true;
    double parallel_scale = 1;
    double view_angle_degrees = 30;
    std::array<double, 2> clipping_range{0.001, 1000.0};
    bool operator==(const CameraState&) const = default;
};
struct SectionPlane {
    Vec3 origin{}, normal{0, 0, 1};
    bool enabled = false;
    bool operator==(const SectionPlane&) const = default;
};
struct ViewState {
    StepKey step;
    GeometryId frame;
    FieldKind field = FieldKind::tracer;
    CameraState camera{};
    SectionPlane section{};
    std::array<double, 2> color_range{0, 1};
    bool operator==(const ViewState&) const = default;
};

enum class ClockAlignment { elapsed, event };
struct PlotBookmark {
    std::string quantity = "tracer";
    std::string units = "1";
    std::vector<StepKey> left_steps{}, right_steps{};
    Time left_cursor{}, right_cursor{};
    std::optional<std::array<double, 2>> x_range{}, y_range{};
    bool operator==(const PlotBookmark&) const = default;
};
struct ViewBookmark {
    ViewState left, right;
    PlotBookmark plot;
    std::optional<SampleId> sample{};
    ClockAlignment alignment = ClockAlignment::elapsed;
    std::string event_name{};

    void validate() const {
        auto finite = [](const Vec3& v) {
            return std::ranges::all_of(v, [](double x) { return std::isfinite(x); });
        };
        auto increasing = [](const std::array<double, 2>& v) {
            return std::isfinite(v[0]) && std::isfinite(v[1]) && v[0] < v[1];
        };
        for (const auto* view : {&left, &right}) {
            const auto& camera = view->camera;
            if (!finite(camera.position) || !finite(camera.focal_point) || !finite(camera.up) ||
                !finite(view->section.origin) || !finite(view->section.normal) ||
                dot(view->section.normal, view->section.normal) <= 0 ||
                !increasing(view->color_range) || !increasing(camera.clipping_range) ||
                camera.clipping_range[0] <= 0 || !std::isfinite(camera.parallel_scale) ||
                camera.parallel_scale <= 0 ||
                !(camera.view_angle_degrees > 0 && camera.view_angle_degrees < 180))
                throw std::invalid_argument("Bookmark contains invalid view settings");
            Vec3 d{};
            for (std::size_t i = 0; i < 3; ++i)
                d[i] = camera.focal_point[i] - camera.position[i];
            const Vec3 cross{d[1] * camera.up[2] - d[2] * camera.up[1],
                             d[2] * camera.up[0] - d[0] * camera.up[2],
                             d[0] * camera.up[1] - d[1] * camera.up[0]};
            if (!finite(cross) || dot(cross, cross) <= 0)
                throw std::invalid_argument("Camera direction and up must define a frame");
        }
        auto same_run = [](const std::vector<StepKey>& steps, const RunId& run) {
            return !steps.empty() && std::ranges::all_of(steps, [&](const StepKey& step) {
                return step.run_id == run;
            });
        };
        if (plot.quantity.empty() || plot.units.empty() ||
            !same_run(plot.left_steps, left.step.run_id) ||
            !same_run(plot.right_steps, right.step.run_id) ||
            !std::isfinite(plot.left_cursor.si_value()) || plot.left_cursor.si_value() < 0 ||
            !std::isfinite(plot.right_cursor.si_value()) || plot.right_cursor.si_value() < 0 ||
            (plot.x_range && !increasing(*plot.x_range)) ||
            (plot.y_range && !increasing(*plot.y_range)) ||
            (alignment == ClockAlignment::event && event_name.empty()))
            throw std::invalid_argument("Bookmark contains incomplete plot or event provenance");
    }
    bool operator==(const ViewBookmark&) const = default;
};

inline ViewBookmark paired_bookmark(const Snapshot& left, const Snapshot& right) {
    PlotBookmark plot;
    plot.left_steps = {left.key};
    plot.right_steps = {right.key};
    plot.left_cursor = left.time;
    plot.right_cursor = right.time;
    return {{left.key, left.grid.id}, {right.key, right.grid.id}, std::move(plot)};
}

struct Observation {
    std::string id, observed, interpretation, next_check;
    ViewBookmark bookmark;
    bool operator==(const Observation&) const = default;
};
struct DevelopmentReport {
    std::string id, title;
    std::vector<Observation> observations{};
    bool operator==(const DevelopmentReport&) const = default;
};
struct Study {
    std::string id, title;
    std::vector<RunId> runs{};
    std::vector<SampleRecord> samples{};
    std::vector<DevelopmentReport> reports{};
    bool operator==(const Study&) const = default;
};
} // namespace wb::model
