#include "comparison_panel.hpp"
#include "instrument_panel.hpp"
#include "main_window.hpp"
#include "scene_view.hpp"
#include <wb/simulation/run_stepper.hpp>
#include <wb/storage/study_store.hpp>

#include <QApplication>
#include <QOpenGLContext>
#include <QOpenGLFunctions>
#include <QSurfaceFormat>
#include <QVTKOpenGLNativeWidget.h>
#include <vtkCallbackCommand.h>
#include <vtkCommand.h>
#include <vtkRenderWindow.h>
#include <vtkVersion.h>

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <numbers>
#include <stdexcept>
#include <thread>

namespace {
using namespace wb;
using Clock = std::chrono::steady_clock;
using Path = std::filesystem::path;

void require(bool success, const char* message) {
    if (!success)
        throw std::runtime_error(message);
}
double ms(Clock::time_point begin, Clock::time_point end = Clock::now()) {
    return std::chrono::duration<double, std::milli>(end - begin).count();
}
double percentile(std::vector<double> values, double p) {
    if (values.empty() || !(p > 0 && p <= 1))
        throw std::invalid_argument("Invalid nearest-rank percentile");
    std::ranges::sort(values);
    const auto rank = static_cast<std::size_t>(std::ceil(p * static_cast<double>(values.size())));
    return values[rank - 1];
}

model::RunSpec benchmark_run(bool development, std::size_t grid) {
    auto run = model::make_optical_run(
        model::RunId{development ? "development" : "baseline"}, "q03-reference-v1",
        development ? model::OpticalPreset::development : model::OpticalPreset::baseline);
    const double n = static_cast<double>(grid);
    run.geometry.shape = {grid, grid, grid};
    run.geometry.spacing = {0.2 / n, 0.2 / n, 0.1 / n};
    // Thirty distinct accepted outputs per branch, spanning mixing and transfer.
    // Solver throughput is measured separately on the unmodified one-second preset.
    run.solver.duration = model::Time::from_si(0.03);
    run.solver.output_interval = model::Time::from_si(0.001);
    model::validate_run(run);
    return run;
}
void prepare(const Path& path, std::size_t grid) {
    if (std::filesystem::exists(path))
        throw std::invalid_argument("Study already exists; supply a new output path");
    storage::StudyStore store(path);
    for (bool dev : {false, true}) {
        auto run = benchmark_run(dev, grid);
        const int steps = grid == 64 ? 30 : 1;
        if (steps == 1) {
            run.solver.duration = model::Time::from_si(1e-6);
            run.solver.output_interval = run.solver.duration;
        }
        store.save_run(run);
        simulation::RunStepper worker(run);
        store.save_step(*worker.snapshot());
        for (int i = 1; i <= steps; ++i) {
            const auto target = i == steps ? run.solver.duration : model::Time::from_si(0.001 * i);
            store.save_step(*worker.advance(target - worker.snapshot()->time));
        }
        require(worker.finished(), "Prepared scientific fixture did not finish");
        std::cout << "prepared " << run.id.value() << " accepted=" << steps + 1 << " cells=" << grid
                  << "^3\n";
    }
}

struct Csv {
    std::ofstream file;
    explicit Csv(const Path& path) : file(path) {
        if (!file)
            throw std::runtime_error("Cannot create benchmark CSV");
        file << std::setprecision(17) << "phase,index,left_key,right_key,elapsed_ms,secondary_ms\n";
    }
    void row(const char* phase, int i, std::uint64_t left, std::uint64_t right, double elapsed,
             double other = 0.0) {
        file << phase << ',' << i << ',' << left << ',' << right << ',' << elapsed << ',' << other
             << '\n';
    }
};

class NativePane {
  public:
    explicit NativePane(ui::SceneView& view) : widget(view.findChild<QVTKOpenGLNativeWidget*>()) {
        require(widget && widget->isValid(), "Native VTK OpenGL pane unavailable");
        observer->SetClientData(this);
        observer->SetCallback([](vtkObject*, unsigned long, void* data, void*) {
            ++static_cast<NativePane*>(data)->renders;
        });
        tag = widget->renderWindow()->AddObserver(vtkCommand::EndEvent, observer);
    }
    ~NativePane() {
        widget->renderWindow()->RemoveObserver(tag);
    }
    void finish() {
        widget->makeCurrent();
        widget->context()->functions()->glFinish();
        widget->doneCurrent();
    }
    QVTKOpenGLNativeWidget* widget;
    unsigned long renders{};

  private:
    vtkNew<vtkCallbackCommand> observer;
    unsigned long tag{};
};

void completed(NativePane& a, NativePane& b, unsigned long previous_a, unsigned long previous_b) {
    const auto deadline = Clock::now() + std::chrono::seconds(15);
    while (a.renders == previous_a || b.renders == previous_b) {
        QApplication::processEvents();
        require(Clock::now() < deadline,
                "Wait for synchronized native render completion timed out");
    }
    a.finish();
    b.finish();
}
model::CameraState orbit(const model::CameraState& initial, int index) {
    auto camera = initial;
    const double x = initial.position[0] - initial.focal_point[0],
                 y = initial.position[1] - initial.focal_point[1];
    const double theta = 2.0 * std::numbers::pi * static_cast<double>(index) / 600.0;
    camera.position[0] = initial.focal_point[0] + x * std::cos(theta) - y * std::sin(theta);
    camera.position[1] = initial.focal_point[1] + x * std::sin(theta) + y * std::cos(theta);
    return camera;
}

void report(const char* metric, const std::vector<double>& samples) {
    std::cout << metric << " count=" << samples.size() << " p50_ms=" << percentile(samples, .50)
              << " p95_ms=" << percentile(samples, .95) << " max_ms=" << std::ranges::max(samples)
              << '\n';
}
void hash_probe(const ui::SceneView& view, std::uint64_t& digest) {
    const auto src = view.snapshot();
    const model::CellIndex cell{src->grid.shape[0] / 8, src->grid.shape[1] / 8, 0};
    const auto at = src->grid.offset(cell);
    const auto region = view.region_at(src->grid.center(cell));
    require(region.has_value() == (src->fields.occupancy[at] > 0),
            "Probe coverage differs from source");
    const auto add = [&digest](std::uint64_t v) {
        for (unsigned i = 0; i < 8; ++i) {
            digest = (digest ^ (v & 255U)) * 1099511628211ULL;
            v >>= 8;
        }
    };
    add(src->key.accepted_step);
    for (const auto v :
         {src->fields.occupancy[at], src->fields.tracer[at], src->fields.attenuation[at]})
        add(std::bit_cast<std::uint64_t>(v));
}
void solver(Csv& csv) {
    const auto spec = model::make_optical_run(model::RunId{"solver-reference"}, "q03-reference-v1");
    simulation::RunStepper run(spec);
    const auto begin = Clock::now();
    while (!run.finished())
        (void)run.advance(spec.solver.output_interval);
    const double wall = ms(begin);
    const auto final = run.snapshot();
    require(final->diagnostics.maximum_inventory_error.si_value() < 1e-8 &&
                final->time == spec.solver.duration,
            "Solver throughput case lost final correctness");
    csv.row("solver", 0, final->key.accepted_step, 0, wall, final->time.si_value() * 1000.0);
    std::cout << "solver_throughput=" << final->time.si_value() * 1000.0 / wall
              << " steps=" << final->key.accepted_step
              << " scientific_mesh=20x20x10 sim_s=" << final->time.si_value() << '\n';
}

void render_test(const Path& study, const Path& csv_path, int frames, int warmup) {
    Csv csv(csv_path);
    solver(csv);
    ui::MainWindow window(study);
    window.resize(1920, 1080);
    window.show();
    const auto deadline = Clock::now() + std::chrono::seconds(20);
    auto& left = window.left_view();
    auto& right = window.right_view();
    while (!left.snapshot() || !right.snapshot() ||
           !left.findChild<QVTKOpenGLNativeWidget*>()->isValid()) {
        QApplication::processEvents();
        require(Clock::now() < deadline, "Saved paired study was not presented");
    }
    NativePane a(left), b(right);
    window.comparison().set_playhead(model::Time::from_si(0));
    const auto frame = left.snapshot()->grid;
    const auto grid = frame.shape[0];
    require((grid == 64 || grid == 128 || grid == 256) &&
                frame.shape == model::CellIndex{grid, grid, grid},
            "Unexpected scientific mesh");
    left.set_section({frame.world({.1, .1, .05}), {1, 0, 0}, true});
    const auto probe = left.region_at(frame.center({grid / 8, grid / 8, 0}));
    require(probe.has_value(), "Active bounded probe lacks support");
    window.instruments().select_region(left.snapshot()->key, *probe);
    const auto initial = left.view_state().camera;
    a.widget->makeCurrent();
    const auto* renderer = a.widget->context()->functions()->glGetString(GL_RENDERER);
    const std::string renderer_name =
        renderer ? reinterpret_cast<const char*>(renderer) : "unknown";
    a.widget->doneCurrent();
    const auto* dims_a = a.widget->renderWindow()->GetSize();
    const auto* dims_b = b.widget->renderWindow()->GetSize();
    std::cout << "Qt=" << qVersion() << " VTK=" << vtkVersion::GetVTKVersion()
              << " GPU=" << renderer_name << " logical_client=" << window.width() << 'x'
              << window.height() << " dpr=" << window.devicePixelRatioF()
              << " viewport_a=" << dims_a[0] << 'x' << dims_a[1] << " viewport_b=" << dims_b[0]
              << 'x' << dims_b[1] << " swap_interval=" << a.widget->format().swapInterval()
              << " scientific_and_display_mesh=" << grid << "^3 measured=vtk_end_plus_glFinish\n";
    std::vector<double> orbit_ms;
    int late{};
    for (int i = -warmup; i < frames; ++i) {
        const auto step_a = left.snapshot()->key, step_b = right.snapshot()->key;
        require(step_a.accepted_step == 0 && step_b.accepted_step == 0,
                "Orbit advanced the frozen pair");
        const auto pa = a.renders, pb = b.renders;
        const auto begin = Clock::now();
        left.set_camera(orbit(initial, i));
        require(left.region_at(frame.center({grid / 8, grid / 8, 0})).has_value(),
                "Lost active probe");
        const auto submitted = Clock::now();
        completed(a, b, pa, pb);
        const double duration = ms(begin);
        if (i >= 0) {
            csv.row("paired_orbit", i, step_a.accepted_step, step_b.accepted_step, duration,
                    ms(begin, submitted));
            orbit_ms.push_back(duration);
            late += duration >= 33.0;
        }
    }
    report("paired_orbit", orbit_ms);
    std::cout << "late_at_33ms=" << late << " dropped_requests=0\n";
    if (grid != 64)
        return;
    std::uint64_t reference_digest{};
    for (int repeat = 0; repeat < 2; ++repeat) {
        const auto before = window.comparison().cache_statistics();
        std::uint64_t digest = 14695981039346656037ULL;
        std::vector<double> seeks;
        for (int i = 0; i < 30; ++i) {
            const int target = 1 + (i * 17) % 30;
            const auto pa = a.renders, pb = b.renders;
            const auto begin = Clock::now();
            window.comparison().set_playhead(model::Time::from_si(0.001 * target));
            completed(a, b, pa, pb);
            const double elapsed = ms(begin);
            require(left.snapshot()->key.accepted_step == static_cast<std::uint64_t>(target) &&
                        right.snapshot()->key.accepted_step == static_cast<std::uint64_t>(target),
                    "Seek presented a different accepted step pair");
            csv.row(repeat ? "seek_repeated" : "seek_first", i, left.snapshot()->key.accepted_step,
                    right.snapshot()->key.accepted_step, elapsed);
            seeks.push_back(elapsed);
            hash_probe(left, digest);
            hash_probe(right, digest);
        }
        report(repeat ? "seek_repeated" : "seek_first", seeks);
        const auto after = window.comparison().cache_statistics();
        std::cout << "cache_pass=" << repeat << " hits=" << after.hits - before.hits
                  << " builds=" << after.builds - before.builds
                  << " evictions=" << after.evictions - before.evictions
                  << " resident_bytes=" << after.buffer_bytes
                  << " reference_probe_digest=" << std::hex << digest << std::dec << '\n';
        if (repeat == 0)
            reference_digest = digest;
        else
            require(reference_digest == digest,
                    "Repeated seek changed exact scientific probe values");
    }
    // Timestamp actual acceptance on a common monotonic clock and carry the keys
    // through the native queued rendering path. Log each side of the pair.
    simulation::RunStepper live_a(
        model::make_optical_run(model::RunId{"lag-a"}, "q03-reference-v1"));
    simulation::RunStepper live_b(model::make_optical_run(model::RunId{"lag-b"}, "q03-reference-v1",
                                                          model::OpticalPreset::development));
    std::vector<double> lag;
    for (int i = 0; i < 20; ++i) {
        auto sa = live_a.advance(model::Time::from_si(0.05));
        const auto published_a = Clock::now();
        auto sb = live_b.advance(model::Time::from_si(0.05));
        const auto published_b = Clock::now();
        const auto pa = a.renders, pb = b.renders;
        left.apply_snapshot(sa);
        right.apply_snapshot(sb);
        completed(a, b, pa, pb);
        const auto end = Clock::now();
        require(left.snapshot()->key == sa->key && right.snapshot()->key == sb->key,
                "Display-lag key mismatch");
        csv.row("accepted_to_render", i, sa->key.accepted_step, sb->key.accepted_step,
                ms(published_a, end), ms(published_b, end));
        lag.push_back(ms(published_a, end));
        lag.push_back(ms(published_b, end));
    }
    report("accepted_to_render", lag);
}
} // namespace

int main(int argc, char** argv) {
    try {
        if (argc == 1) {
            require(percentile({4, 1, 3, 2}, .50) == 2 && percentile({4, 1, 3, 2}, .95) == 4,
                    "Nearest-rank timing summary failed");
            std::cout
                << "Timing summary self-test passed. Hardware qualification requires --native.\n";
            return 0;
        }
        if ((argc == 3 || argc == 4) && std::string_view(argv[1]) == "--prepare") {
            const auto grid = argc == 3 ? 64 : std::stoi(argv[3]);
            require(grid == 64 || grid == 128 || grid == 256, "Unsupported benchmark grid");
            prepare(argv[2], static_cast<std::size_t>(grid));
            return 0;
        }
        if (argc != 6 || std::string_view(argv[1]) != "--native")
            throw std::invalid_argument(
                "Usage: --prepare new-study | --native study csv frames warmup");
        const int frames = std::stoi(argv[4]), warmup = std::stoi(argv[5]);
        require(frames > 0 && warmup >= 0, "Invalid timing sample counts");
        QSurfaceFormat::setDefaultFormat(QVTKOpenGLNativeWidget::defaultFormat());
        QApplication app(argc, argv);
        require(app.platformName() != "offscreen" && app.platformName() != "minimal",
                "Native display required");
        render_test(argv[2], argv[3], frames, warmup);
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
    return 0;
}
