#include "../lib/storage/src/schema.hpp"
#include <chrono>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <wb/session/run_session.hpp>
#include <wb/storage/study_store.hpp>
using namespace wb;
namespace {
void expect(bool ok, const char* message) {
    if (!ok)
        throw std::runtime_error(message);
}
struct Fixture {
    std::filesystem::path path =
        std::filesystem::temp_directory_path() /
        ("wb-worker-" +
         std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".wbstudy");
    ~Fixture() {
        for (const auto* ext : {"", "-wal", "-shm"}) {
            auto file = path;
            file += ext;
            std::error_code e;
            std::filesystem::remove(file, e);
        }
    }
};
void run_checks() {
    Fixture fixture;
    auto store = std::make_shared<storage::StudyStore>(fixture.path);
    auto a = model::make_optical_run(model::RunId{"a"}, "test"),
         b = model::make_optical_run(model::RunId{"b"}, "test");
    session::RunSession left(a, store), right(b, store);
    left.start(true);
    right.start(true);
    expect(left.progress().state == session::RunState::paused &&
               left.progress().latest->key.accepted_step == 0,
           "pause boundary");
    left.instrument(model::ScaleEventKind::freeze);
    expect(left.progress().latest->scale->status == model::ScaleStatus::stale &&
               right.progress().latest->scale->status == model::ScaleStatus::valid,
           "commands crossed runs");
    const auto final_key = left.progress().latest->key;
    left.cancel();
    left.wait();
    expect(left.progress().state == session::RunState::cancelled &&
               store->load_restart(final_key).has_value() &&
               store->load_step(final_key)->key == final_key,
           "cancel lost checkpoint");
    auto injector = storage::open_schema(fixture.path);
    storage::execute(injector.get(),
                     "CREATE TRIGGER fail_step BEFORE INSERT ON steps WHEN NEW.run_id='b' AND "
                     "NEW.step!='0' BEGIN SELECT RAISE(ABORT,'simulated disk failure'); END");
    right.resume();
    right.wait();
    expect(right.progress().state == session::RunState::failed &&
               right.progress().error.find("simulated disk failure") != std::string::npos,
           "write fault hidden");
    expect(store->steps(b.id).size() == 1 && right.progress().latest->key.accepted_step == 0,
           "published incomplete step");
    storage::execute(injector.get(), "DROP TRIGGER fail_step");
    auto saved = store->load_restart(right.progress().latest->key);
    session::RunSession continued(b, store, saved);
    continued.start();
    continued.wait();
    expect(continued.progress().state == session::RunState::completed &&
               continued.progress().latest->time == b.solver.duration,
           "restart lifecycle failed");
}
} // namespace
int main() {
    try {
        run_checks();
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
