#include "comparison_panel.hpp"
#include "display_cache.hpp"
#include "scene_view.hpp"

#include <QApplication>
#include <QComboBox>
#include <QElapsedTimer>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSlider>
#include <QStandardItemModel>
#include <QTimer>
#include <QVBoxLayout>
#include <QVTKOpenGLNativeWidget.h>

#include <vtkCommand.h>
#include <vtkRenderWindow.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <limits>

namespace wb::ui {
namespace {
using namespace model;
using namespace session;
using namespace std::chrono_literals;

QString number(double x) {
    return QString::number(x, 'g', 4);
}
using Reading = PlotReading;
using Series = PlotSeries;
class Plot final : public QWidget {
  public:
    using QWidget::QWidget;
    Series readings;
    std::array<double, 2> origins{}, x_range{0, 1}, y_range{0, .5};
    double cursor{};
    QString caption{"Tracer spread [1]"};
    std::function<void(int, const Reading&)> select;
    QRectF graph() const {
        return QRectF(rect()).adjusted(52, 25, -18, -25);
    }
    QPointF point(int side, const Reading& r) const {
        const auto g = graph();
        return {g.left() +
                    (r.time - origins[side] - x_range[0]) / (x_range[1] - x_range[0]) * g.width(),
                g.bottom() -
                    (r.value.value_or(0) - y_range[0]) / (y_range[1] - y_range[0]) * g.height()};
    }

  protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.fillRect(rect(), QColor("#f8faf9"));
        const auto g = graph();
        if (g.width() <= 0 || g.height() <= 0)
            return;
        p.setPen(QColor("#25454b"));
        p.drawText(QRectF(12, 1, width() - 24, 20), Qt::AlignVCenter, caption);
        const std::array<QColor, 2> colors{QColor("#186c76"), QColor("#985519")};
        for (int i = 0; i < 2; ++i) {
            p.setPen(colors[i]);
            p.drawText(QRectF(width() - 185 + i * 82, 1, 92, 20), Qt::AlignVCenter,
                       i == 0 ? "Baseline" : "Development");
        }
        p.setPen(QColor("#b6c4c6"));
        p.drawLine(g.bottomLeft(), g.bottomRight());
        p.drawLine(g.topLeft(), g.bottomLeft());
        p.setPen(QColor("#38565c"));
        p.drawText(QRectF(0, g.top() - 8, 45, 16), Qt::AlignRight, number(y_range[1]));
        p.drawText(QRectF(0, g.bottom() - 9, 45, 16), Qt::AlignRight, number(y_range[0]));
        p.drawText(QRectF(g.left(), g.bottom() + 4, 80, 18), Qt::AlignLeft,
                   number(x_range[0]) + " s");
        p.drawText(QRectF(g.right() - 80, g.bottom() + 4, 80, 18), Qt::AlignRight,
                   number(x_range[1]) + " s");
        p.setClipRect(g.adjusted(-3, -3, 3, 3));
        for (int i = 0; i < 2; ++i) {
            QPainterPath path;
            bool connected = false;
            QPen pen(colors[i], 2);
            if (i == 1)
                pen.setStyle(Qt::DashLine);
            p.setPen(pen);
            for (const auto& r : readings[i]) {
                if (!r.value) {
                    connected = false;
                    continue;
                }
                const auto pos = point(i, r);
                if (connected)
                    path.lineTo(pos);
                else
                    path.moveTo(pos);
                connected = true;
                p.drawEllipse(pos, 1.6, 1.6);
            }
            p.drawPath(path);
        }
        const auto x = g.left() + (cursor - x_range[0]) / (x_range[1] - x_range[0]) * g.width();
        p.setPen(QPen(QColor("#627e82"), 1, Qt::DotLine));
        p.drawLine(QPointF(x, g.top()), QPointF(x, g.bottom()));
    }
    void mousePressEvent(QMouseEvent* e) override {
        if (e->button() != Qt::LeftButton || !select)
            return;
        double distance = std::numeric_limits<double>::infinity();
        const Reading* nearest = nullptr;
        int side = 0;
        for (int i = 0; i < 2; ++i)
            for (const auto& r : readings[i]) {
                if (!r.value)
                    continue;
                const auto p = point(i, r) - e->position();
                const double d = p.x() * p.x() + p.y() * p.y();
                if (d < distance) {
                    distance = d;
                    nearest = &r;
                    side = i;
                }
            }
        if (nearest)
            select(side, *nearest);
    }
};
struct Side {
    SceneView* scene;
    std::optional<RunSpec> manifest;
    std::shared_ptr<RunSession> worker;
    std::vector<TimedStep> timeline;
    std::optional<double> event, live, rate;
    double measured_at{};
    std::size_t frames{};
    unsigned long observer{};
    vtkRenderWindow* window{};
    void rendered() {
        ++frames;
    }
};
const TimedStep& nearest(const std::vector<TimedStep>& timeline, double t) {
    return *std::min_element(timeline.begin(), timeline.end(), [t](const auto& a, const auto& b) {
        const auto da = std::abs(a.time.si_value() - t), db = std::abs(b.time.si_value() - t);
        if (da != db)
            return da < db;
        if (a.time != b.time)
            return a.time < b.time;
        return a.key.accepted_step > b.key.accepted_step;
    });
}
std::optional<double> ordinate(const Snapshot& s, const std::string& quantity) {
    if (quantity == "water_front") {
        if (s.observations.fronts.empty() || !s.observations.fronts.back().distance_from_gate)
            return {};
        return s.observations.fronts.back().distance_from_gate->si_value();
    }
    const auto statistics = analysis::batch_statistics(s);
    if (quantity == "tracer_spread")
        return statistics.standard_deviation;
    if (quantity == "tracer")
        return statistics.mean;
    throw std::invalid_argument("Unsupported plot quantity: " + quantity);
}
} // namespace

struct ComparisonPanel::Impl {
    ComparisonPanel* owner;
    StudySession& study;
    std::array<Side, 2> sides;
    // Retain both branches of thirty steps at 64 cubed with two float fields per preview.
    DisplayCache cache{128U * 1024 * 1024};
    std::array<AcceptedSnapshot, 2> requested;
    std::array<PreviewFuture, 2> previews;
    std::vector<std::function<void()>> changed;
    std::function<void(QString)> status;
    Plot* plot;
    QPushButton *play, *solver;
    QSlider* slider;
    QComboBox *speed, *clock_mode, *fields, *quality;
    QLabel *times, *rates;
    QElapsedTimer wall;
    QTimer timer;
    double cursor{}, last_tick{}, last_index{-1}, frame_time{};
    std::optional<double> fps;
    bool playing = true, restored{};
    std::string quantity = "tracer_spread", units = "1";
    std::optional<SampleId> saved_sample;
    std::optional<PlotBookmark> restored_plot;
    std::string event_name;
    std::optional<std::array<double, 2>> saved_x, saved_y;
    Impl(ComparisonPanel* widget, StudySession& session, SceneView& left, SceneView& right)
        : owner(widget), study(session), sides{{{&left}, {&right}}} {
        auto* layout = new QVBoxLayout(owner);
        layout->setContentsMargins(10, 6, 10, 8);
        layout->setSpacing(5);
        auto* controls = new QHBoxLayout;
        play = new QPushButton("Pause playback", owner);
        play->setObjectName("playbackToggle");
        solver = new QPushButton("Pause solver", owner);
        solver->setObjectName("solverToggle");
        speed = new QComboBox(owner);
        speed->setAccessibleName("Playback speed");
        speed->setObjectName("playbackRate");
        for (double v : {0.25, 0.5, 1., 2., 4.})
            speed->addItem(number(v) + "×", v);
        speed->setCurrentIndex(2);
        clock_mode = new QComboBox(owner);
        clock_mode->setObjectName("clockMode");
        clock_mode->setAccessibleName("Clock alignment");
        clock_mode->addItems({"Elapsed time", "Align event"});
        fields = new QComboBox(owner);
        fields->setAccessibleName("Displayed field");
        for (auto pair : {std::pair{"Tracer fraction [1]", FieldKind::tracer},
                          {"Occupancy [1]", FieldKind::occupancy},
                          {"Attenuation [m^-1]", FieldKind::attenuation},
                          {"Speed [m/s]", FieldKind::velocity}})
            fields->addItem(pair.first, static_cast<int>(pair.second));
        quality = new QComboBox(owner);
        quality->setAccessibleName("Display resolution");
        quality->addItems({"Full grid", "Half grid", "Quarter grid"});
        controls->addWidget(play);
        controls->addWidget(speed);
        controls->addWidget(clock_mode);
        controls->addWidget(fields);
        controls->addWidget(quality);
        controls->addStretch();
        controls->addWidget(solver);
        layout->addLayout(controls);
        slider = new QSlider(Qt::Horizontal, owner);
        slider->setRange(0, 10000);
        slider->setAccessibleName("Paired playhead");
        slider->setObjectName("pairedPlayhead");
        layout->addWidget(slider);
        plot = new Plot(owner);
        plot->setMinimumHeight(118);
        plot->setMaximumHeight(155);
        plot->setObjectName("comparisonPlot");
        plot->setAccessibleName("Paired scientific plot");
        layout->addWidget(plot);
        times = new QLabel(owner);
        times->setObjectName("comparisonTimes");
        layout->addWidget(times);
        rates = new QLabel(owner);
        rates->setObjectName("comparisonRates");
        layout->addWidget(rates);
        for (auto& s : sides) {
            s.window = s.scene->findChild<QVTKOpenGLNativeWidget*>()->renderWindow();
            s.observer = s.window->AddObserver(vtkCommand::EndEvent, &s, &Side::rendered);
        }
        QObject::connect(play, &QPushButton::clicked, owner, [this] {
            if (!playing && cursor >= limits()[1] - 1e-10)
                cursor = limits()[0];
            playing = !playing;
            if (restored) {
                restored_plot.reset();
                plot->readings = {};
                saved_sample.reset();
            }
            restored = false;
            update_play();
        });
        QObject::connect(solver, &QPushButton::clicked, owner, [this] {
            guard([&] {
                const bool pause = std::ranges::any_of(sides, [](const Side& s) {
                    return s.worker && s.worker->progress().state == RunState::running;
                });
                for (auto& s : sides)
                    if (s.worker) {
                        if (pause)
                            s.worker->pause();
                        else
                            s.worker->resume();
                    }
                if (status)
                    status(pause ? "Solver paused at an accepted step" : "Solver resumed");
            });
        });
        QObject::connect(slider, &QSlider::valueChanged, owner, [this](int v) {
            guard([&] {
                const auto range = limits();
                owner->set_playhead(Time::from_si(std::lerp(range[0], range[1], v / 10000.)));
            });
        });
        QObject::connect(clock_mode, &QComboBox::currentIndexChanged, owner, [this](int index) {
            guard([&] {
                if (index && (!sides[0].event || !sides[1].event)) {
                    QSignalBlocker block(clock_mode);
                    clock_mode->setCurrentIndex(0);
                    throw std::invalid_argument(
                        "Both runs need a recorded event for this alignment");
                }
                if (restored)
                    plot->readings = {};
                restored = false;
                saved_x.reset();
                restored_plot.reset();
                update_origins();
                owner->set_playhead(Time::from_si(0.));
            });
        });
        QObject::connect(fields, &QComboBox::currentIndexChanged, owner, [this] {
            guard([&] {
                configure_field();
                requested = {};
                seek(cursor, true);
            });
        });
        QObject::connect(quality, &QComboBox::currentIndexChanged, owner, [this] {
            guard([&] {
                requested = {};
                seek(cursor, true);
            });
        });
        plot->select = [this](int i, const Reading& r) {
            guard([&] {
                playing = false;
                restored_plot.reset();
                saved_sample.reset();
                update_play();
                cursor = r.time - plot->origins[i];
                seek(cursor, true, i, &r.key);
            });
        };
        wall.start();
        timer.setInterval(30);
        QObject::connect(&timer, &QTimer::timeout, owner, [this] { guard([&] { tick(); }); });
        timer.start();
        QObject::connect(speed, &QComboBox::currentIndexChanged, owner, [this] {
            if (sides[0].manifest && sides[1].manifest)
                update_status(wall.elapsed() / 1000.);
        });
    }
    ~Impl() {
        timer.stop();
        for (auto& s : sides)
            s.window->RemoveObserver(s.observer);
    }
    template <class F> void guard(F fn) {
        try {
            fn();
        } catch (const std::exception& e) {
            playing = false;
            update_play();
            if (status)
                status(QString::fromUtf8(e.what()));
        }
    }
    void update_play() {
        play->setText(playing ? "Pause playback" : "Play");
    }
    void configure_field() {
        const auto kind = static_cast<FieldKind>(fields->currentData().toInt());
        std::array<double, 2> range{0, 1};
        if (kind == FieldKind::attenuation && sides[0].manifest->materials.size() == 2) {
            range = {sides[0].manifest->materials[0].absorption.value.si_value(),
                     sides[0].manifest->materials[1].absorption.value.si_value()};
            if (range[0] > range[1])
                std::swap(range[0], range[1]);
        }
        if (kind == FieldKind::velocity)
            range = {0, 4};
        sides[0].scene->set_field(kind, range);
    }
    std::array<double, 2> limits() const {
        if (!sides[0].manifest || !sides[1].manifest)
            return {0, 1};
        return {std::max(-plot->origins[0], -plot->origins[1]),
                std::min(sides[0].manifest->solver.duration.si_value() - plot->origins[0],
                         sides[1].manifest->solver.duration.si_value() - plot->origins[1])};
    }
    void update_origins() {
        for (int i = 0; i < 2; ++i)
            plot->origins[i] = clock_mode->currentIndex() ? sides[i].event.value_or(0.) : 0.;
        plot->x_range = saved_x.value_or(limits());
        if (plot->x_range[1] <= plot->x_range[0])
            plot->x_range[1] = plot->x_range[0] + 1;
    }
    AcceptedSnapshot resolve(int i, const StepKey& key) const {
        const auto& s = sides[i];
        if (auto selected = s.scene->snapshot(); selected && selected->key == key)
            return selected;
        if (s.worker) {
            auto latest = s.worker->progress().latest;
            if (latest && latest->key == key)
                return latest;
        }
        return study.resolve(key);
    }
    void index(bool all) {
        for (int i = 0; i < 2; ++i) {
            auto& s = sides[i];
            s.timeline = study.timeline(s.manifest->id);
            if (s.timeline.empty())
                continue;
            if (s.manifest->model == ModelKind::optical_cast)
                s.event = s.manifest->solver.duration.si_value();
            auto& data = plot->readings[i];
            const auto n = all ? s.timeline.size() : std::min(s.timeline.size(), data.size() + 4);
            for (auto j = data.size(); j < n; ++j) {
                const auto& t = s.timeline[j];
                auto source = resolve(i, t.key);
                if (!s.event && !source->observations.crossings.empty())
                    s.event = source->observations.crossings.front().interpolated.si_value();
                data.push_back({t.key, t.time.si_value(), ordinate(*source, quantity)});
            }
        }
        update_origins();
        plot->update();
    }
    bool present(bool wait) {
        if (!previews[0].valid())
            return true;
        for (auto& p : previews)
            if (p.valid() && !wait && p.wait_for(0ms) != std::future_status::ready)
                return false;
        std::array<PreviewHandle, 2> handles;
        for (int i = 0; i < 2; ++i)
            if (previews[i].valid())
                handles[i] = previews[i].get();
        previews = {};
        for (int i = 0; i < 2; ++i)
            sides[i].scene->apply_snapshot(requested[i], handles[i]);
        for (auto& fn : changed)
            fn();
        return true;
    }
    void seek(double time, bool wait, int exact_side = -1, const StepKey* exact = nullptr) {
        if (sides[0].timeline.empty() || sides[1].timeline.empty())
            return;
        const auto range = limits();
        cursor = std::clamp(time, range[0], range[1]);
        std::array<StepKey, 2> keys{nearest(sides[0].timeline, cursor + plot->origins[0]).key,
                                    nearest(sides[1].timeline, cursor + plot->origins[1]).key};
        if (exact)
            keys[exact_side] = *exact;
        if (!requested[0] || requested[0]->key != keys[0] || requested[1]->key != keys[1]) {
            std::array<AcceptedSnapshot, 2> pair{resolve(0, keys[0]), resolve(1, keys[1])};
            std::array<PreviewFuture, 2> futures;
            const auto field = static_cast<FieldKind>(fields->currentData().toInt());
            for (int i = 0; i < 2; ++i) {
                const auto& source = pair[i];
                auto shape = source->grid.shape;
                const auto div = static_cast<std::size_t>(1U << quality->currentIndex());
                for (auto& n : shape)
                    n = std::max<std::size_t>(1, (n + div - 1) / div);
                futures[i] = cache.request_preview(source, field, shape);
            }
            requested = std::move(pair);
            previews = std::move(futures);
        }
        present(wait);
        update_cursor_controls();
    }
    void update_cursor_controls() {
        const auto range = limits();
        QSignalBlocker block(slider);
        slider->setValue(
            static_cast<int>(std::lround(10000 * (cursor - range[0]) / (range[1] - range[0]))));
        plot->cursor = cursor;
        plot->update();
    }
    void open(const RunSpec& left, const RunSpec& right, bool compute, bool start_paused = false) {
        saved_sample.reset();
        saved_x.reset();
        saved_y.reset();
        restored_plot.reset();
        restored = false;
        requested = {};
        previews = {};
        plot->readings = {};
        std::array<const RunSpec*, 2> specs{&left, &right};
        for (int i = 0; i < 2; ++i) {
            auto& s = sides[i];
            if (!s.manifest || s.manifest->id != specs[i]->id) {
                s.worker.reset();
                s.live.reset();
                s.rate.reset();
            }
            s.manifest = *specs[i];
            s.event.reset();
            auto stamps = study.timeline(s.manifest->id);
            if (compute && !s.worker &&
                (stamps.empty() || stamps.back().time < s.manifest->solver.duration)) {
                s.worker = study.start_run(
                    *s.manifest, true,
                    stamps.empty() ? std::nullopt : std::optional<StepKey>(stamps.back().key));
                if (s.worker->progress().state == RunState::failed)
                    throw std::runtime_error(s.worker->progress().error);
            }
        }
        const bool water = left.model == ModelKind::water_release;
        quantity = water ? "water_front" : "tracer_spread";
        units = water ? "m" : "1";
        plot->caption = water ? "Water front from gate [m]" : "Tracer spread [1]";
        plot->y_range = water ? std::array<double, 2>{0, 6} : std::array<double, 2>{0, .5};
        event_name = water ? "first-station-arrival" : "end-of-transfer";
        {
            QSignalBlocker a(clock_mode), b(fields);
            clock_mode->setCurrentIndex(0);
            clock_mode->setItemText(1, water ? "Align first station" : "Align end of transfer");
            fields->setCurrentIndex(water ? 1 : 0);
            auto* model = qobject_cast<QStandardItemModel*>(fields->model());
            if (model) {
                model->item(2)->setEnabled(!water);
                model->item(3)->setEnabled(water);
            }
        }
        configure_field();
        cursor = 0;
        if (compute) {
            index(false);
            const auto previous = sides[0].scene->snapshot();
            seek(0, true);
            if (previous && previous->grid.id != left.geometry.id)
                fit(left.geometry);
            for (auto& s : sides)
                if (s.worker) {
                    if (start_paused)
                        s.worker->pause();
                    else
                        s.worker->resume();
                }
        } else {
            for (auto& s : sides)
                s.timeline = study.timeline(s.manifest->id);
        }
        playing = compute && !start_paused;
        update_play();
        last_tick = wall.elapsed() / 1000.;
        last_index = last_tick;
        update_status(last_tick);
    }
    void fit(const GridGeometry& grid) {
        Vec3 midpoint{};
        for (int d = 0; d < 3; ++d)
            midpoint[d] = grid.shape[d] * grid.spacing[d] * .5;
        auto center = grid.world(midpoint);
        const auto span = 2 * *std::max_element(midpoint.begin(), midpoint.end());
        CameraState pose;
        pose.focal_point = center;
        pose.position = {center[0] + .6 * span, center[1] - 1.6 * span, center[2] + span};
        pose.up = {0, 0, 1};
        pose.parallel_scale = .65 * span;
        pose.clipping_range = {.01 * span, 5 * span};
        sides[0].scene->set_camera(pose);
    }
    void update_status(double now) {
        QStringList stamps, simulation;
        bool active = false, paused = false;
        for (int i = 0; i < 2; ++i) {
            auto& s = sides[i];
            QString live = "—", durable = "—";
            if (s.worker) {
                const auto p = s.worker->progress();
                if (p.state == RunState::failed && status)
                    status(QString::fromStdString(p.error));
                active |= p.state == RunState::running;
                paused |= p.state == RunState::paused;
                if (p.latest) {
                    const auto t = p.latest->time.si_value();
                    live = number(t);
                    if (!s.live || t != *s.live || p.state == RunState::paused) {
                        if (s.live && now > s.measured_at && t > *s.live)
                            s.rate = (t - *s.live) / (now - s.measured_at);
                        s.live = t;
                        s.measured_at = now;
                    }
                }
            }
            if (!s.timeline.empty())
                durable = number(s.timeline.back().time.si_value());
            QString name = i == 0 ? "Baseline" : "Development";
            stamps << QString("%1   live %2 s / saved %3 s").arg(name, live, durable);
            if (clock_mode->currentIndex() && s.event)
                stamps.back() += " / event " + number(*s.event) + " s";
            simulation << (s.rate ? number(*s.rate) : QString("—"));
        }
        if (now - frame_time >= .5) {
            const auto frames = (sides[0].frames + sides[1].frames) / 2.;
            fps = frames / (now - frame_time);
            frame_time = now;
            sides[0].frames = sides[1].frames = 0;
        }
        times->setText(stamps.join("     ·     "));
        rates->setText(
            QString(
                "Observed solver %1 / %2 sim s/wall s     ·     View %3 fps     ·     Playback %4×")
                .arg(simulation[0], simulation[1], fps ? number(*fps) : QString("—"),
                     number(speed->currentData().toDouble())));
        solver->setEnabled(active || paused);
        solver->setText(active ? "Pause solver" : "Resume solver");
    }
    void tick() {
        if (!sides[0].manifest || !sides[1].manifest)
            return;
        const auto now = wall.elapsed() / 1000.;
        const auto dt = now - last_tick;
        last_tick = now;
        if (!restored && now - last_index >= .12) {
            index(false);
            last_index = now;
        }
        present(false);
        if (playing && !sides[0].timeline.empty() && !sides[1].timeline.empty()) {
            const auto available =
                std::min(sides[0].timeline.back().time.si_value() - plot->origins[0],
                         sides[1].timeline.back().time.si_value() - plot->origins[1]);
            seek(std::min(cursor + dt * speed->currentData().toDouble(), available), false);
            if (cursor >= limits()[1] - 1e-10) {
                playing = false;
                update_play();
            }
        }
        update_status(now);
    }
};

ComparisonPanel::ComparisonPanel(StudySession& session, SceneView& left, SceneView& right,
                                 QWidget* parent)
    : QWidget(parent), impl_(std::make_unique<Impl>(this, session, left, right)) {}
ComparisonPanel::~ComparisonPanel() = default;
CacheStatistics ComparisonPanel::cache_statistics() const {
    return impl_->cache.statistics();
}
void ComparisonPanel::open_pair(const RunSpec& l, const RunSpec& r, bool start_paused) {
    impl_->open(l, r, true, start_paused);
}
void ComparisonPanel::set_playhead(Time aligned) {
    if (!std::isfinite(aligned.si_value()))
        throw std::invalid_argument("Nonfinite playhead");
    impl_->restored_plot.reset();
    impl_->saved_sample.reset();
    impl_->playing = false;
    impl_->update_play();
    impl_->seek(aligned.si_value(), true);
}
ViewBookmark ComparisonPanel::bookmark() const {
    const auto& a = impl_->sides[0];
    const auto& b = impl_->sides[1];
    if (!a.scene->snapshot() || !b.scene->snapshot())
        throw std::runtime_error("No paired scientific steps");
    auto result = paired_bookmark(*a.scene->snapshot(), *b.scene->snapshot());
    result.left = a.scene->view_state();
    result.right = b.scene->view_state();
    result.plot.quantity = impl_->quantity;
    result.plot.units = impl_->units;
    result.plot.left_steps.clear();
    result.plot.right_steps.clear();
    for (int i = 0; i < 2; ++i) {
        auto& keys = i ? result.plot.right_steps : result.plot.left_steps;
        for (const auto& r : impl_->plot->readings[i])
            keys.push_back(r.key);
        if (keys.empty())
            keys.push_back(impl_->sides[i].scene->snapshot()->key);
    }
    result.plot.x_range = impl_->plot->x_range;
    result.plot.y_range = impl_->plot->y_range;
    if (impl_->restored_plot)
        result.plot = *impl_->restored_plot;
    result.sample = impl_->saved_sample;
    if (impl_->clock_mode->currentIndex()) {
        result.alignment = ClockAlignment::event;
        result.event_name = impl_->event_name;
    }
    return result;
}
void ComparisonPanel::apply_bookmark(const ViewBookmark& value) {
    value.validate();
    std::array<AcceptedSnapshot, 2> selected{impl_->study.resolve(value.left.step),
                                             impl_->study.resolve(value.right.step)};
    if (selected[0]->grid.id != value.left.frame || selected[1]->grid.id != value.right.frame)
        throw std::invalid_argument("Saved view frame does not match its scientific step");
    Series restored;
    std::array<std::optional<double>, 2> origins;
    const auto read_event = [&](int i, const AcceptedSnapshot& s) {
        if (!s->observations.crossings.empty())
            origins[i] = s->observations.crossings.front().interpolated.si_value();
    };
    read_event(0, selected[0]);
    read_event(1, selected[1]);
    for (int i = 0; i < 2; ++i)
        for (const auto& key : i ? value.plot.right_steps : value.plot.left_steps) {
            auto s = impl_->study.resolve(key);
            read_event(i, s);
            restored[i].push_back({key, s->time.si_value(), ordinate(*s, value.plot.quantity)});
        }
    const auto l = impl_->study.run(value.left.step.run_id),
               r = impl_->study.run(value.right.step.run_id);
    if (l.model == ModelKind::optical_cast)
        origins[0] = l.solver.duration.si_value();
    if (r.model == ModelKind::optical_cast)
        origins[1] = r.solver.duration.si_value();
    if (value.alignment == ClockAlignment::event && (!origins[0] || !origins[1]))
        throw std::runtime_error("Saved plot or view lacks a recorded event origin");
    impl_->open(l, r, false);
    for (int i = 0; i < 2; ++i)
        impl_->sides[i].event = origins[i];
    impl_->saved_sample = value.sample;
    impl_->restored_plot = value.plot;
    impl_->quantity = value.plot.quantity;
    impl_->units = value.plot.units;
    const auto name = value.plot.quantity == "tracer_spread" ? "Tracer spread"
                      : value.plot.quantity == "water_front" ? "Water front from gate"
                                                             : "Mean tracer fraction";
    impl_->plot->caption = QString("%1 [%2]").arg(name, QString::fromStdString(value.plot.units));
    impl_->saved_x = value.plot.x_range;
    impl_->saved_y = value.plot.y_range;
    impl_->plot->readings = std::move(restored);
    if (value.plot.y_range)
        impl_->plot->y_range = *value.plot.y_range;
    {
        QSignalBlocker block(impl_->clock_mode);
        impl_->clock_mode->setCurrentIndex(value.alignment == ClockAlignment::event ? 1 : 0);
    }
    impl_->event_name = value.event_name;
    impl_->update_origins();
    for (int i = 0; i < 2; ++i) {
        impl_->sides[i].scene->apply_snapshot(selected[i]);
        impl_->sides[i].scene->restore_view(i ? value.right : value.left);
    }
    {
        QSignalBlocker block(impl_->fields);
        impl_->fields->setCurrentIndex(impl_->fields->findData(static_cast<int>(value.left.field)));
    }
    impl_->requested = selected;
    impl_->restored = true;
    impl_->cursor = value.plot.left_cursor.si_value() - impl_->plot->origins[0];
    impl_->update_cursor_controls();
    impl_->update_status(impl_->wall.elapsed() / 1000.);
    for (auto& fn : impl_->changed)
        fn();
}
std::shared_ptr<RunSession> ComparisonPanel::worker(const RunId& id) const {
    for (const auto& s : impl_->sides)
        if (s.manifest && s.manifest->id == id)
            return s.worker;
    return {};
}
std::shared_ptr<RunSession> ComparisonPanel::resume_for_instrument(const StepKey& step) {
    for (auto& s : impl_->sides)
        if (s.manifest && s.manifest->id == step.run_id) {
            const auto stamps = impl_->study.timeline(step.run_id);
            if (stamps.empty() || stamps.back().key != step)
                throw std::invalid_argument("Select the latest accepted step for a scale command");
            if (s.worker) {
                auto state = s.worker->progress().state;
                if (state == RunState::paused || state == RunState::running) {
                    s.worker->pause();
                    const auto at_boundary = s.worker->progress();
                    if (!at_boundary.latest || at_boundary.latest->key != step) {
                        if (state == RunState::running)
                            s.worker->resume();
                        throw std::invalid_argument(
                            "The solver advanced. Select its latest accepted step.");
                    }
                    return s.worker;
                }
            }
            s.worker = impl_->study.start_run(*s.manifest, true, step);
            return s.worker;
        }
    throw std::invalid_argument("Selected run is outside this comparison");
}
const PlotSeries& ComparisonPanel::plotted_readings() const {
    return impl_->plot->readings;
}
void ComparisonPanel::on_selection(std::function<void()> handler) {
    impl_->changed.push_back(std::move(handler));
}
void ComparisonPanel::on_status(std::function<void(QString)> handler) {
    impl_->status = std::move(handler);
}
} // namespace wb::ui
