#include "../lib/storage/src/schema.hpp"
#include <array>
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

void queue_scale_history(session::RunSession& worker) {
    using enum model::ScaleEventKind;
    const std::array commands{acquire, freeze, recover, reference_check, freeze};
    for (auto kind : commands)
        worker.instrument(kind);
    const auto reading = worker.progress().latest;
    require(reading->scale_history.size() == commands.size() + 1,
            "unconsumed preview lost an event");
    for (std::size_t i = 0; i < commands.size(); ++i)
        require(reading->scale_history[i + 1].kind == commands[i], "command ordering changed");
    require(reading->scale_history[4].note == "Within resolution" &&
                reading->scale->status == model::ScaleStatus::stale,
            "reference result or frozen scale missing");
}

void check_worker_recovery() {
    using session::RunState;
    StudyFile reference_file, interrupted_file;
    const auto primary = model::make_optical_run(model::RunId{"primary"}, "recovery-check");
    const auto companion = model::make_optical_run(model::RunId{"peer"}, "recovery-check",
                                                   model::OpticalPreset::development);
    session::StudySession reference(reference_file.path);
    auto control = reference.start_run(primary, true);
    queue_scale_history(*control);
    control->resume();
    control->wait();
    require(control->progress().state == RunState::completed, "uninterrupted run failed");
    const auto expected = reference.timeline(primary.id);
    const auto final_key = expected.back().key;
    const model::StepKey last_good{primary.id, 10};
    model::AcceptedSnapshot peer_final;
    {
        session::StudySession interrupted(interrupted_file.path);
        auto worker = interrupted.start_run(primary, true);
        auto peer = interrupted.start_run(companion, true);
        const auto held_preview = worker->take_preview();
        queue_scale_history(*worker);
        auto fault = storage::open_schema(interrupted_file.path);
        storage::execute(fault.get(),
                         "CREATE TRIGGER partial_write BEFORE INSERT ON chunks WHEN "
                         "NEW.run_id='primary' AND NEW.step='11' AND NEW.name='tracer' "
                         "BEGIN SELECT RAISE(ABORT,'injected tracer write failure'); END");
        peer->resume();
        worker->resume();
        worker->wait();
        peer->wait();
        const auto finish = worker->progress();
        require(finish.state == RunState::failed &&
                    finish.error.find("injected tracer write failure") != std::string::npos &&
                    finish.latest->key == last_good,
                "failed save published an uncommitted snapshot");
        const auto preview = worker->take_preview();
        require(preview && preview->key == last_good && !worker->take_preview() && held_preview &&
                    held_preview->key.accepted_step == 0 &&
                    held_preview->scale_history.size() == 1 && preview->scale_history.size() == 6,
                "preview replacement affected retained evidence");
        require(interrupted.timeline(primary.id).size() == 11 &&
                    *interrupted.resolve(last_good) == *reference.resolve(last_good),
                "partial save escaped the database transaction");
        require(peer->progress().state == RunState::completed &&
                    peer->progress().latest->scale_history.size() == 1,
                "paired run adopted the failure or the primary instrument events");
        peer_final = peer->progress().latest;
        storage::execute(fault.get(), "DROP TRIGGER partial_write");
    }
    {
        session::StudySession paused(interrupted_file.path);
        auto worker = paused.start_run(paused.run(primary.id), true, last_good);
        require(worker->progress().state == RunState::paused &&
                    *worker->progress().latest == *reference.resolve(last_good),
                "new session failed to reopen saved scientific state");
        worker->cancel();
        worker->wait();
        require(worker->progress().state == RunState::cancelled &&
                    paused.timeline(primary.id).size() == 11,
                "cancellation changed the last valid commit");
    }
    {
        session::StudySession retry(interrupted_file.path);
        auto worker = retry.start_run(retry.run(primary.id), false, last_good);
        worker->wait();
        require(worker->progress().state == RunState::completed &&
                    retry.timeline(primary.id).size() == expected.size(),
                "retry produced a different number of accepted records");
        for (const auto& step : expected)
            require(*reference.resolve(step.key) == *retry.resolve(step.key),
                    "retry changed fields, inventory, observations or instrument history");
        const auto early = retry.resolve(last_good);
        const auto final = retry.resolve(final_key);
        retry.save_report(
            {"isolation",
             "Recovery study",
             {{"earlier", "Preceding valid field", "", "",
               model::paired_bookmark(*early, *peer_final)},
              {"later", "Final fields", "", "", model::paired_bookmark(*final, *peer_final)}}});
    }
    {
        auto fault = storage::open_schema(interrupted_file.path);
        const auto statement = "UPDATE chunks SET data=CAST(substr(data,1,length(data)-1) || "
                               "CASE hex(substr(data,-1)) WHEN 'FF' THEN x'00' ELSE x'FF' END "
                               "AS BLOB) WHERE run_id='primary' AND step='" +
                               std::to_string(final_key.accepted_step) + "' AND name='tracer'";
        storage::execute(fault.get(), statement.c_str());
        require(sqlite3_changes(fault.get()) == 1, "test failed to change exactly one chunk");
    }
    session::StudySession reopened(interrupted_file.path);
    std::string diagnostic;
    try {
        reopened.reopen_observation("isolation", "later");
    } catch (const std::exception& e) {
        diagnostic = e.what();
    }
    require(diagnostic.find("isolation / primary / step " +
                            std::to_string(final_key.accepted_step)) != std::string::npos &&
                diagnostic.find("checksum mismatch") != std::string::npos,
            "corrupt pinned field lacked a scoped diagnostic");
    auto safe = reopened.reopen_observation("isolation", "earlier");
    require(*safe.left == *reference.resolve(last_good) && *safe.right == *peer_final &&
                *reopened.resolve(expected[expected.size() - 2].key) ==
                    *reference.resolve(expected[expected.size() - 2].key),
            "corrupt field hid adjacent evidence or another run");
    std::cout << "recovery_equal_steps=" << expected.size()
              << " last_good_step=" << last_good.accepted_step
              << " last_good_time_s=" << safe.left->time.si_value()
              << " scale_events=" << safe.left->scale_history.size()
              << " corrupt_diagnostic=" << diagnostic << '\n';
}
} // namespace
int main() {
    try {
        paired_sample();
        check_worker_recovery();
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
