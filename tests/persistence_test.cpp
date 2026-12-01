#include "../lib/storage/src/schema.hpp"
#include <chrono>
#include <iostream>
#include <stdexcept>
#include <wb/storage/study_store.hpp>
using namespace wb;
namespace {
void check(bool ok, const char* msg) {
    if (!ok)
        throw std::runtime_error(msg);
}
template <class F> bool fails(F f) {
    try {
        f();
    } catch (const std::exception&) {
        return true;
    }
    return false;
}
struct TempStudy {
    std::filesystem::path path =
        std::filesystem::temp_directory_path() /
        ("wb-persistence-" +
         std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".wbstudy");
    ~TempStudy() {
        for (const auto* ext : {"", "-wal", "-shm"}) {
            auto file = path;
            file += ext;
            std::error_code error;
            std::filesystem::remove(file, error);
        }
    }
};
void verify() {
    TempStudy temp;
    storage::StudyStore writer(temp.path), reader(temp.path);
    const auto run = model::make_optical_run(model::RunId{"saved"}, "test");
    writer.save_run(run);
    writer.save_run(run);
    check(reader.load_run(run.id).batch.id() == run.batch.id(), "manifest");
    const model::GridGeometry grid{model::GeometryId{"probe"}, {2, 1, 1}, {.1, .1, .1}};
    model::Snapshot s{{run.id, 1}, model::Time::from_si(.1), grid, {{1, 1}, {0, 1}, {10, 40}}};
    s.batch_revision = run.batch.id();
    model::RestartImage restart{s.key, s.time, "optical", 1, {std::byte{1}, std::byte{2}}};
    writer.save_step(s, &restart);
    writer.save_step(s, &restart);
    check(reader.load_restart(s.key) == restart && *reader.load_step(s.key) == s,
          "step or restart round trip");
    auto changed = s;
    changed.fields.tracer[0] = .9;
    check(fails([&] { writer.save_step(changed); }) && *reader.load_step(s.key) == s,
          "changed retry overwrote original");
    auto fixture = storage::open_schema(temp.path);
    storage::execute(fixture.get(),
                     "CREATE TRIGGER simulate_full BEFORE INSERT ON chunks WHEN NEW.step='2' AND "
                     "NEW.name='tracer' BEGIN SELECT RAISE(ABORT,'simulated full disk'); END");
    auto later = s;
    later.key.accepted_step = 2;
    later.time = model::Time::from_si(.2);
    check(fails([&] { writer.save_step(later); }) && reader.steps(run.id).size() == 1 &&
              *reader.load_step(s.key) == s,
          "partial failed save");
    storage::execute(fixture.get(), "DROP TRIGGER simulate_full");
    {
        storage::Transaction incomplete(fixture.get());
        storage::execute(fixture.get(), "INSERT INTO steps VALUES('saved','2','uncommitted')");
        check(reader.steps(run.id).size() == 1 && fails([&] { reader.load_step(later.key); }),
              "reader saw uncommitted index");
    }
    writer.save_step(later);
    check(reader.steps(run.id).size() == 2 && *reader.load_step(later.key) == later,
          "complete index invisible");
    model::SampleRecord sample{model::SampleId{"pin"},
                               later.key,
                               later.time,
                               {grid.id, {0, 0, 0}, {.1, .1, .1}},
                               {run.materials[0].id},
                               model::Volume::from_si(.001),
                               0.0,
                               0.0,
                               run.batch.id()};
    writer.save_sample(sample, later);
    check(!writer.erase_unpinned(later.key) && reader.load_sample(sample.id) == sample &&
              *reader.load_step(later.key) == later,
          "pinned sample lost field");
    auto discard = later;
    discard.key.accepted_step = 3;
    writer.save_step(discard);
    check(writer.erase_unpinned(discard.key), "unpinned step retained");
    auto bookmark = model::paired_bookmark(s, later);
    bookmark.sample = sample.id;
    const model::DevelopmentReport report{
        "report", "Evidence", {{"observation", "Endpoints differed", "", "", bookmark}}};
    writer.save_report(report);
    check(reader.load_report("report") == report && reader.report_ids().size() == 1,
          "paired report");
}
} // namespace
int main() {
    try {
        verify();
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
