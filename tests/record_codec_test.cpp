#include "../lib/storage/src/record_codec.hpp"
#include <iostream>
#include <stdexcept>
using namespace wb;
namespace {
void check(bool q, const char* message) {
    if (!q)
        throw std::runtime_error(message);
}
} // namespace
int main() {
    try {
        auto run = model::make_optical_run(model::RunId{"child"}, "build-abcd",
                                           model::OpticalPreset::development);
        run.geometry.origin = {2.5, -0.25, 3};
        run.initial.seed = 9007199254740993ULL;
        const auto encoded = storage::encode_record(run);
        auto copy = storage::decode_run(encoded);
        check(storage::encode_record(copy) == encoded &&
                  copy.batch.parent_id() == run.batch.parent_id(),
              "run provenance");
        const model::StepKey key{run.id, 9007199254740993ULL};
        model::SampleRecord sample{model::SampleId{"point"},
                                   key,
                                   model::Time::from_si(.25),
                                   {run.geometry.id, {.01, .02, .03}, {.04, .05, .06}},
                                   {run.materials[0].id},
                                   model::Volume::from_si(1e-6),
                                   0.125,
                                   0.004,
                                   run.batch.id(),
                                   "absorption",
                                   "cm^-1"};
        check(storage::decode_sample(storage::encode_record(sample)) == sample,
              "sample units or coordinates");
        const auto water = model::make_water_run(model::RunId{"gate"}, "build-abcd",
                                                 model::Viscosity::from_si(.012));
        const auto wet = storage::decode_run(storage::encode_record(water));
        check(wet.model == model::ModelKind::water_release &&
                  wet.reference_viscosity == water.reference_viscosity &&
                  model::diff_runs(water, wet).empty(),
              "water fixture manifest");
        auto broken = storage::encode_record(sample);
        broken.replace(broken.find("\"units\""), 7, "\"oops\"");
        bool contextual = false;
        try {
            storage::decode_sample(broken);
        } catch (const std::runtime_error& e) {
            const std::string text = e.what();
            contextual = text.find("sample") != text.npos && text.find("units") != text.npos;
        }
        check(contextual, "missing unit without context");
        model::ViewBookmark book{{key, run.geometry.id}, {key, run.geometry.id}, {}};
        book.plot.left_steps = {key};
        book.plot.right_steps = {key};
        book.sample = sample.id;
        book.plot.units = "mm";
        book.left.camera.position = {4., 1., 3.};
        book.right.section.enabled = true;
        check(storage::decode_bookmark(storage::encode_record(book)) == book, "bookmark");
        auto legacy = storage::encode_record(book);
        legacy.replace(legacy.find("\"version\":2"), 11, "\"version\":1");
        legacy.erase(legacy.find("\"alignment\":0,"), 14);
        legacy.erase(legacy.find("\"event\":\"\","), 11);
        check(storage::decode_bookmark(legacy) == book, "old record defaults");
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
