#include "../lib/storage/src/schema.hpp"
#include <algorithm>
#include <chrono>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <wb/storage/reference_io.hpp>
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
void reference_readers() {
    namespace fs = std::filesystem;
    const fs::path cases{WB_CASES_DIR};
    const auto fixture =
        storage::load_case(cases / "reference_cases.json", "steady-newtonian-plate-shear");
    check(fixture.definition.inputs.at("gap_m") == model::ReferenceQuantity{.01, "m"} &&
              fixture.definition.expected.at("shear_magnitudes_pa[1]") ==
                  model::ReferenceQuantity{.48, "Pa"} &&
              fixture.definition.provenance.sha256.size() == 64,
          "typed analytical fixture");
    const auto manifest = cases / "nist_training" / "crop.json";
    const auto labels = storage::read_reference_volume(manifest, "labels");
    const auto mask = storage::read_reference_volume(manifest, "binary");
    const auto scan = storage::read_reference_volume(manifest, "scan");
    storage::require_aligned(mask, scan);
    storage::require_aligned(labels, scan);
    check(mask.origin_index == model::CellIndex{512, 96, 500} &&
              mask.shape == model::CellIndex{32, 32, 1} && !mask.spacing_m &&
              std::count(mask.values.begin(), mask.values.end(), 1) == 354 &&
              *std::max_element(scan.values.begin(), scan.values.end()) > 255,
          "NIST native training crop");
    for (std::size_t i = 0; i < labels.values.size(); ++i)
        check((labels.values[i] > 0 && labels.values[i] < 31) == (mask.values[i] == 1),
              "label/mask pixel registration");
    auto shifted = mask;
    ++shifted.origin_index[0];
    check(fails([&] { storage::require_aligned(mask, shifted); }), "shifted native crop rejected");
    shifted = mask;
    shifted.shape = {16, 64, 1};
    check(fails([&] { storage::require_aligned(mask, shifted); }),
          "same-size incompatible dimensions rejected");
    const auto binary = manifest.parent_path() / "training-binary.u8";
    constexpr auto expected = "415f8f414580795f2e484bc412a8f199fece7fb172f236b43ac626926817fe0e";
    check(storage::verify_reference_file(binary, 1024, expected).status ==
              storage::ReferenceFileStatus::ready,
          "public-source crop digest");
    check(storage::verify_reference_file(binary, 1024, std::string(64, '0')).status ==
              storage::ReferenceFileStatus::invalid,
          "incorrect SHA-256");
    TempStudy unused, corrupt, csv, companion;
    fs::copy_file(binary, corrupt.path);
    {
        std::fstream file(corrupt.path, std::ios::binary | std::ios::in | std::ios::out);
        const auto byte = file.get();
        file.seekp(0);
        file.put(static_cast<char>(byte ^ 1));
    }
    check(storage::verify_reference_file(corrupt.path, 1024, expected).status ==
              storage::ReferenceFileStatus::invalid,
          "a mutated byte with unchanged file length must fail the pinned digest");
    const auto missing = storage::verify_reference_file(unused.path, 1024, expected);
    check(missing.status == storage::ReferenceFileStatus::missing && !missing.reason.empty(),
          "missing source is an explicit result");
    std::ofstream(csv.path, std::ios::binary)
        << "time_s,value,lower,upper\n0,1,0.8,1.1\n0.1,2,1.9,2.2\n";
    std::string metadata =
        R"({"schema_version":1,"dataset_id":"reader-test","reference_role":"synthetic","release_id":"fixture","observable":"front_position","frame_id":"gate","independent_unit":"s","value_unit":"m","csv_sha256":"84ff922f632949983422539eb1fa16d4cd3a9235635f20bbe9141885dcea5859","value_method":"point_estimate","extractor_revision":"reader-test","time_zero":"fixture start","spatial_calibration":"explicit coordinates","uncertainty_method":"synthetic enclosing interval","conditions":{"temperature_K":null},"source_files":[{"id":"reader-test","sha256":"84ff922f632949983422539eb1fa16d4cd3a9235635f20bbe9141885dcea5859"}]})";
    std::ofstream(companion.path, std::ios::binary) << metadata;
    auto series = storage::read_measurements(csv.path, companion.path);
    check(series.provenance.role == model::ReferenceRole::synthetic && series.rows.size() == 2 &&
              series.rows[1].independent == .1 && series.rows[1].lower == 1.9 &&
              series.rows[1].upper == 2.2,
          "native asymmetric measurement bounds");
    metadata.replace(metadata.find("\"value_unit\":\"m\""), 16, "\"value_unit\":\"s\"");
    std::ofstream(companion.path, std::ios::binary) << metadata;
    check(fails([&] { (void)storage::read_measurements(csv.path, companion.path); }),
          "incompatible measurement units rejected");
}
} // namespace
int main() {
    try {
        verify();
        reference_readers();
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
