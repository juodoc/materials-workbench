#include <chrono>
#include <iostream>
#include <stdexcept>
#include <wb/session/study_session.hpp>
using namespace wb;
namespace {
void require(bool ok, const char* message) {
    if (!ok)
        throw std::runtime_error(message);
}
struct StudyFile {
    std::filesystem::path path =
        std::filesystem::temp_directory_path() /
        ("wb-replay-" +
         std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".wbstudy");
    ~StudyFile() {
        for (auto* ext : {"", "-wal", "-shm"}) {
            auto f = path;
            f += ext;
            std::error_code error;
            std::filesystem::remove(f, error);
        }
    }
};
void paired_sample() {
    StudyFile file;
    const auto baseline = model::make_optical_run(model::RunId{"base"}, "release-test");
    std::optional<model::SampleRecord> saved;
    std::optional<model::ViewBookmark> saved_view;
    {
        session::StudySession session(file.path);
        auto draft = model::from_masses(model::BatchRevisionId{"changed"},
                                        {{baseline.materials[0].id, model::Mass::from_si(2)},
                                         {baseline.materials[1].id, model::Mass::from_si(2)}});
        auto development = session.fork_run(baseline, model::RunId{"dev"}, std::move(draft));
        auto left = session.start_run(baseline, true), right = session.start_run(development, true);
        require(left->progress().latest && right->progress().latest, "missing initial pair");
        auto original = left->progress().latest, changed = right->progress().latest;
        require(session.run(original->key.run_id).batch.components()[1].mass.si_value() == 1 &&
                    session.run(changed->key.run_id).batch.parent_id() == baseline.batch.id(),
                "baseline mutated by fork");
        model::SampleRegion region{changed->grid.id, {.05, .05, .02}, {.06, .06, .03}};
        saved = session.take_sample(changed, model::SampleId{"changed-band"}, region);
        require(saved->mean && std::abs(*saved->mean - 1.) < 1e-12 &&
                    saved->materials.size() == 2 && saved->batch_revision == development.batch.id(),
                "untraced known sample");
        left->resume();
        right->resume();
        left->wait();
        right->wait();
        auto view = model::paired_bookmark(*original, *changed);
        view.sample = saved->id;
        view.left.camera.position = {4, 2, 3};
        view.right.section.enabled = true;
        view.right.section.origin = {.04, .06, .02};
        view.plot.right_cursor = model::Time::from_si(.05);
        view.plot.right_steps.push_back(
            session.snap_to_time(development.id, view.plot.right_cursor)->key);
        saved_view = view;
        session.save_report({"report",
                             "Optical comparison",
                             {{"sample-observation", "Local tag changed", "Shared sample support",
                               "Inspect the neighboring region", view}}});
        auto broken = view;
        broken.plot.left_steps.push_back({baseline.id, 999999});
        bool rejected = false;
        try {
            session.save_report(
                {"broken", "Unavailable evidence", {{"bad", "Missing", "", "", broken}}});
        } catch (const std::exception&) {
            rejected = true;
        }
        require(rejected && session.reports() == std::vector<std::string>{"report"},
                "interrupted report leaked metadata");
        original.reset();
        changed.reset();
        auto selected = session.snap_to_time(development.id, model::Time::from_si(.074));
        require(selected->time == model::Time::from_si(.05) &&
                    session.resolve(selected->key)->time == selected->time,
                "scientific time snap");
    }
    session::StudySession reopened(file.path);
    const auto evidence = reopened.reopen_observation("report", "sample-observation");
    require(evidence.observation.bookmark == *saved_view && evidence.sample == saved &&
                evidence.left->key == saved_view->left.step &&
                evidence.right->key == saved_view->right.step && evidence.right_plot.size() == 2 &&
                evidence.right_plot.back()->time == saved_view->plot.right_cursor &&
                evidence.left->fields.tracer != evidence.right->fields.tracer,
            "exact report restore failed");
    require(reopened.sample(model::SampleId{"changed-band"}) == *saved &&
                reopened.resolve(saved->source)->grid.id == saved->region.frame,
            "reopened evidence changed");
}
} // namespace
int main() {
    try {
        paired_sample();
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
