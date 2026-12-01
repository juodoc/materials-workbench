#include "comparison_panel.hpp"
#include "main_window.hpp"
#include "scene_view.hpp"

#include <QApplication>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QHBoxLayout>
#include <QImage>
#include <QLabel>
#include <QMouseEvent>
#include <QSlider>
#include <QSurfaceFormat>
#include <QTemporaryDir>
#include <QThread>
#include <QToolButton>
#include <QVTKOpenGLNativeWidget.h>

#include <vtkActor.h>
#include <vtkActorCollection.h>
#include <vtkCamera.h>
#include <vtkDataSet.h>
#include <vtkDataSetMapper.h>
#include <vtkLookupTable.h>
#include <vtkRenderWindow.h>
#include <vtkRenderer.h>
#include <vtkRendererCollection.h>

#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>

namespace {
using namespace wb::model;
using wb::ui::SceneView;

void require(bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}
void near(double actual, double expected, const char* message) {
    require(std::abs(actual - expected) < 1e-10, message);
}
void near(const Vec3& actual, const Vec3& expected, const char* message) {
    for (std::size_t i = 0; i < 3; ++i)
        near(actual[i], expected[i], message);
}

AcceptedSnapshot make_scene(const char* name, double bias) {
    GridGeometry grid{GeometryId{"optical-grid"},
                      {24, 18, 12},
                      {0.004, 0.004, 0.004},
                      {0.1, 0.2, 0.3},
                      {{{0, 1, 0}, {-1, 0, 0}, {0, 0, 1}}}};
    FieldBlock fields;
    for (std::size_t z = 0; z < 12; ++z)
        for (std::size_t y = 0; y < 18; ++y)
            for (std::size_t x = 0; x < 24; ++x) {
                const double u = (static_cast<double>(x) + 0.5) / 24;
                const double v = (static_cast<double>(y) + 0.5) / 18;
                fields.occupancy.push_back(
                    (x == 0 && y == 0) || z > 8 + 2 * std::sin(3.14 * u) ? 0. : 1.);
                fields.tracer.push_back(
                    std::clamp(0.5 + 0.38 * std::sin(8 * u + 3 * v) + bias, 0., 1.));
                fields.attenuation.push_back(10 + 30 * fields.tracer.back());
            }
    return publish_snapshot({{RunId{name}, 7}, Time::from_si(2.5), grid, std::move(fields)});
}

QVTKOpenGLNativeWidget& canvas(SceneView& view) {
    auto* widget = view.findChild<QVTKOpenGLNativeWidget*>();
    require(widget != nullptr, "scene lacks a VTK widget");
    return *widget;
}
vtkRenderer* renderer(SceneView& view) {
    return canvas(view).renderWindow()->GetRenderers()->GetFirstRenderer();
}
vtkDataSetMapper* mapper(SceneView& view) {
    auto* actors = renderer(view)->GetActors();
    actors->InitTraversal();
    while (auto* actor = actors->GetNextActor()) {
        if (auto* field_mapper = vtkDataSetMapper::SafeDownCast(actor->GetMapper()))
            return field_mapper;
    }
    throw std::runtime_error("scene lacks its scientific field mapper");
}

// The grid is turned +90 degrees around world Z: X = 0.1-localY and Y = 0.2+localX.
void check_picked(const SampleRegion& region, const GridGeometry& grid) {
    require(region.frame == grid.id, "pick lost the coordinate frame");
    near(region.lower, {0.028, 0.020, 0.008}, "wrong lower local corner of cell (7,5,2)");
    near(region.upper, {0.032, 0.024, 0.012}, "wrong upper local corner of cell (7,5,2)");
    near(grid.world(region.lower), {0.080, 0.228, 0.308}, "wrong first world corner");
    near(grid.world(region.upper), {0.076, 0.232, 0.312}, "wrong opposite world corner");
}

void check_contract(SceneView& left, SceneView& right) {
    const auto bookmark = left.view_state();
    left.set_field(FieldKind::attenuation, {10, 40});
    require(left.displayed_unit() == "m^-1" && right.displayed_unit() == "m^-1",
            "missing shared units");
    auto* a = mapper(left);
    auto* b = mapper(right);
    for (auto* mapping : {a, b}) {
        near(mapping->GetScalarRange()[0], 10, "mapper lower bound");
        near(mapping->GetScalarRange()[1], 40, "mapper upper bound");
        mapping->Update();
        const auto* bounds = mapping->GetInput()->GetBounds();
        const double expected[]{0.028, 0.1, 0.2, 0.296, 0.3, 0.34};
        for (int i = 0; i < 6; ++i)
            near(bounds[i], expected[i], "rotated occupied world extent");
    }
    for (int i = 0; i < 256; ++i) {
        double rgba_a[4], rgba_b[4];
        vtkLookupTable::SafeDownCast(a->GetLookupTable())->GetTableValue(i, rgba_a);
        vtkLookupTable::SafeDownCast(b->GetLookupTable())->GetTableValue(i, rgba_b);
        require(std::equal(rgba_a, rgba_a + 4, rgba_b), "different field color tables");
    }
    auto sample = left.region_at({0.078, 0.230, 0.310});
    require(sample.has_value(), "missing known occupied cell");
    check_picked(*sample, left.snapshot()->grid);
    const auto broad = right.region_at({0.078, 0.230, 0.310}, 100);
    require(broad.has_value(), "missing wide region");
    near(broad->lower, {0, 0, 0}, "region did not clip to lower boundary");
    near(broad->upper, {0.096, 0.072, 0.048}, "region did not clip to upper boundary");
    require(!left.region_at({0.098, 0.202, 0.302}) && !right.region_at({1, 1, 1}),
            "empty material or exterior produced a sample");

    auto camera = left.view_state().camera;
    camera.parallel_scale *= 0.85;
    right.set_camera(camera);
    require(left.view_state().camera == right.view_state().camera, "camera sync failed");
    renderer(left)->GetActiveCamera()->Azimuth(12);
    require(left.view_state().camera == right.view_state().camera,
            "native camera interaction failed to sync");
    right.set_field(FieldKind::tracer, {0, 1});
    auto* section_button = right.findChild<QToolButton*>();
    auto* section_depth = right.findChild<QDoubleSpinBox*>();
    require(section_button && section_depth, "missing native section controls");
    section_button->click();
    require(left.view_state().section.enabled && right.view_state().section.enabled,
            "section control did not enable both views");
    section_depth->setValue(0.010);
    near(left.view_state().section.origin[2], 0.310, "section depth control didn't move the plane");
    left.set_section({{0, 0, 0.310}, {0, 0, 1}, true});
    require(left.view_state().section == right.view_state().section,
            "world section failed to sync");
    a->Update();
    const auto* bounds = a->GetInput()->GetBounds();
    require(std::abs(bounds[4] - 0.310) < 1e-6 && std::abs(bounds[5] - 0.310) < 1e-6,
            "cut geometry is not on the requested world plane");
    left.restore_view(bookmark);
    require(left.view_state() == bookmark, "saved scene failed to restore");
    auto wrong = bookmark;
    wrong.step = right.snapshot()->key;
    try {
        left.restore_view(wrong);
        throw std::runtime_error("accepted a bookmark from a different run");
    } catch (const std::invalid_argument&) {
    }
}

QImage framebuffer(SceneView& view) {
    auto& widget = canvas(view);
    (void)widget.grabFramebuffer();
    require(widget.isValid(), "native OpenGL widget context unavailable");
    widget.renderWindow()->Render();
    auto frame = widget.grabFramebuffer();
    require(!frame.isNull(), "Qt returned an empty native framebuffer");
    std::size_t colored{};
    for (int y = 0; y < frame.height(); y += 2)
        for (int x = 0; x < frame.width(); x += 2) {
            auto c = frame.pixelColor(x, y);
            if (std::max({c.red(), c.green(), c.blue()}) -
                    std::min({c.red(), c.green(), c.blue()}) >
                40)
                ++colored;
        }
    require(colored > 1000, "native framebuffer contains no substantial mapped field");
    return frame;
}

void rendered_checks(QWidget& host, SceneView& left, SceneView& right, const QString& file) {
    // Create real graphics contexts and compose into an unmapped native widget.
    host.setAttribute(Qt::WA_DontShowOnScreen);
    host.resize(1080, 550);
    host.show();
    QApplication::processEvents();
    const auto overview = left.view_state();
    CameraState top;
    top.focal_point = {0.064, 0.248, 0.310};
    top.position = {0.064, 0.248, 0.60};
    top.up = {0, 1, 0};
    top.parallel_scale = 0.06;
    left.set_camera(top);
    left.set_section({{0, 0, 0.310}, {0, 0, 1}, true});
    framebuffer(left);
    auto& widget = canvas(left);
    auto* ren = renderer(left);
    ren->SetWorldPoint(0.078, 0.230, 0.310, 1);
    ren->WorldToDisplay();
    const auto* display = ren->GetDisplayPoint();
    const auto* size = widget.renderWindow()->GetSize();
    const QPointF local(display[0] * widget.width() / size[0],
                        (size[1] - 1 - display[1]) * widget.height() / size[1]);
    bool picked = false;
    left.on_pick([&](const StepKey& key, const SampleRegion& region) {
        require(key == left.snapshot()->key, "picked wrong accepted step");
        check_picked(region, left.snapshot()->grid);
        picked = true;
    });
    QMouseEvent click(QEvent::MouseButtonDblClick, local, widget.mapToGlobal(local.toPoint()),
                      Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&widget, &click);
    left.on_pick({});
    require(picked, "native double-click failed to pick the known section cell");
    left.set_section(overview.section);
    left.set_camera(overview.camera);
    QApplication::processEvents();
    const auto left_image = framebuffer(left);
    const auto right_image = framebuffer(right);
    std::size_t different_samples{};
    for (int y = 0; y < left_image.height(); y += 4) {
        for (int x = 0; x < left_image.width(); x += 4) {
            const auto baseline = left_image.pixelColor(x, y);
            const auto development =
                right_image.pixelColor(x * right_image.width() / left_image.width(),
                                       y * right_image.height() / left_image.height());
            if (std::abs(baseline.green() - development.green()) > 20)
                ++different_samples;
        }
    }
    require(different_samples > 500,
            "paired native images did not distinguish the two tracer fields");
    if (!file.isEmpty()) {
        auto screenshot = host.grab().toImage();
        require(!screenshot.isNull() && screenshot.save(file),
                "could not save paired view screenshot");
        const QImage saved(file);
        require(saved.size() == screenshot.size(), "saved paired image could not be decoded");
    }
    std::cout << "Native paired framebuffers " << left_image.width() << " x " << left_image.height()
              << ", " << different_samples
              << " distinct color samples, double-click cell (7,5,2), screenshot "
              << file.toStdString() << '\n';
}
void wait_for_events(int ms) {
    QElapsedTimer clock;
    clock.start();
    while (clock.elapsed() < ms) {
        QApplication::processEvents(QEventLoop::AllEvents, 10);
        QThread::msleep(3);
    }
}

void workbench_checks(bool native, const QString& file) {
    QTemporaryDir dir;
    require(dir.isValid(), "temporary study directory unavailable");
    wb::ui::MainWindow window(std::filesystem::path(dir.filePath("test.wbstudy").toStdWString()));
    auto& panel = window.comparison();
    auto& left = window.left_view();
    auto& right = window.right_view();
    require(left.snapshot() && right.snapshot(),
            "normal launch did not populate both scientific views");
    require(left.snapshot()->key.run_id == RunId{"baseline"} &&
                right.snapshot()->key.run_id == RunId{"development"},
            "normal launch opened wrong runs");
    if (native) {
        window.setAttribute(Qt::WA_DontShowOnScreen);
        window.resize(1440, 900);
        window.show();
        wait_for_events(100);
        framebuffer(left);
        framebuffer(right);
    }
    auto l = make_optical_run(RunId{"short-baseline"}, "ui-oracle");
    auto r = make_optical_run(RunId{"long-development"}, "ui-oracle", OpticalPreset::development);
    l.solver.duration = Time::from_si(.2);
    r.solver.duration = Time::from_si(.4);
    panel.open_pair(l, r);
    panel.worker(l.id)->wait();
    panel.worker(r.id)->wait();
    wait_for_events(550);
    auto* mode = panel.findChild<QComboBox*>("clockMode");
    auto* times = panel.findChild<QLabel*>("comparisonTimes");
    auto* rates = panel.findChild<QLabel*>("comparisonRates");
    auto* plot = panel.findChild<QWidget*>("comparisonPlot");
    require(mode && times && rates && plot, "comparison controls missing");
    mode->setCurrentIndex(1);
    wait_for_events(60);
    require(times->text().contains("event 0.2 s") && times->text().contains("event 0.4 s"),
            "different physical event times not visible");
    require(rates->text().contains("sim s/wall s") && rates->text().contains("fps") &&
                rates->text().contains("Playback 1×"),
            "solver, viewport, playback rates absent");
    // The aligned time range is [-0.2,0]. Click the baseline data point at -0.05 s.
    const auto expected = window.study().snap_to_time(l.id, Time::from_si(.15));
    const auto spread = wb::analysis::batch_statistics(*expected).standard_deviation.value();
    if (!native)
        plot->resize(720, 140);
    const QRectF graph = QRectF(plot->rect()).adjusted(52, 25, -18, -25);
    const QPointF at(graph.left() + .75 * graph.width(),
                     graph.bottom() - spread / .5 * graph.height());
    QMouseEvent click(QEvent::MouseButtonPress, at, plot->mapToGlobal(at.toPoint()), Qt::LeftButton,
                      Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(plot, &click);
    require(left.snapshot()->key == expected->key &&
                right.snapshot()->key == window.study().snap_to_time(r.id, Time::from_si(.35))->key,
            "plot click did not select expected scientific steps at 0.15 / 0.35 s");
    const auto bookmark = panel.bookmark();
    auto* speed = panel.findChild<QComboBox*>("playbackRate");
    require(speed, "missing playback-rate selector");
    const auto rates_before = rates->text().section("Playback", 0, 0);
    speed->setCurrentIndex(speed->findData(4.));
    require(rates->text().contains("Playback 4×") && rates->text().startsWith(rates_before) &&
                panel.bookmark() == bookmark,
            "playback rate changed simulation evidence or throughput");
    speed->setCurrentIndex(speed->findData(1.));
    panel.set_playhead(Time::from_si(-.15));
    panel.apply_bookmark(bookmark);
    require(panel.bookmark() == bookmark, "exact paired bookmark or plot failed to restore");
    const auto* slider = panel.findChild<QSlider*>("pairedPlayhead");
    require(slider && slider->value() == 7500, "restored slider disagreed with the plotted cursor");
    renderer(right)->GetActiveCamera()->Azimuth(5.);
    require(left.view_state().camera == right.view_state().camera,
            "native camera propagation diverged");
    if (native && !file.isEmpty()) {
        wait_for_events(80);
        (void)framebuffer(left);
        (void)framebuffer(right);
        require(window.grab().save(file), "could not save native workbench image");
    }
    auto* models = window.findChild<QComboBox*>("experimentSelector");
    models->setCurrentIndex(1);
    require(left.snapshot()->grid.id == GeometryId{"water-channel-v1"} &&
                right.snapshot()->fields.velocity.has_value() && left.displayed_unit() == "1",
            "fixed water runs failed to open");
    std::cout << "Paired plot click selected 0.15 / 0.35 s; event origins 0.2 / 0.4 s; "
              << "exact bookmark and native water selection passed.\n";
}
} // namespace

int main(int argc, char** argv) {
    QSurfaceFormat::setDefaultFormat(QVTKOpenGLNativeWidget::defaultFormat());
    QApplication app(argc, argv);
    try {
        const auto args = app.arguments();
        require(args.size() == 1 || (args.size() == 3 && (args[1] == "--screenshot" ||
                                                          args[1] == "--workbench-screenshot")),
                "invalid desktop smoke arguments");
        QWidget host;
        QHBoxLayout pair(&host);
        pair.setSpacing(1);
        pair.setContentsMargins(0, 0, 0, 0);
        SceneView left("Baseline", &host), right("Development", &host);
        pair.addWidget(&left, 1);
        pair.addWidget(&right, 1);
        left.synchronize_with(right);
        const auto baseline = make_scene("baseline", 0),
                   development = make_scene("development", 0.16);
        const Snapshot saved_left = *baseline, saved_right = *development;
        left.apply_snapshot(baseline);
        right.apply_snapshot(development);
        check_contract(left, right);
        const bool native = app.platformName() != "offscreen" && app.platformName() != "minimal";
        if (native || args.value(1) == "--screenshot")
            rendered_checks(host, left, right,
                            args.value(1) == "--screenshot" ? args[2] : QString{});
        workbench_checks(native || args.value(1) == "--workbench-screenshot",
                         args.value(1) == "--workbench-screenshot" ? args[2] : QString{});
        require(left.snapshot() == baseline && right.snapshot() == development &&
                    saved_left == *left.snapshot() && saved_right == *right.snapshot(),
                "view interaction mutated the accepted scientific evidence");
        std::cout << "Paired world extents, scalar maps, bounded sample, camera, section, and "
                     "snapshot integrity passed.\n";
        return EXIT_SUCCESS;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return EXIT_FAILURE;
    }
}
