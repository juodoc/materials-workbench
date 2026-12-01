#pragma once

#include <wb/model/batch.hpp>
#include <wb/model/geometry.hpp>
#include <wb/model/material.hpp>

#include <cstdint>
#include <string>
#include <vector>

namespace wb::model {

enum class ModelKind { optical_cast };
enum class OpticalPreset { baseline, development };

struct SolverSettings {
    Time maximum_step;
    Time output_interval;
    Time duration;
    Time circulation_period;
};

struct InitialPlacement {
    std::uint64_t seed;
    std::string generator_revision;
    Vec3 tag_center_fraction; // Coordinates in the vessel frame, normalized to its extents.
};

struct RunSpec {
    RunId id;
    ModelKind model;
    BatchRevision batch;
    std::vector<MaterialRevision> materials;
    GridGeometry geometry;
    SolverSettings solver;
    InitialPlacement initial;
    std::string build_fingerprint;
};

struct RunDifference {
    std::string field;
    std::string before;
    std::string after;
    bool derived;
};

[[nodiscard]] RunSpec make_optical_run(RunId id, std::string build_fingerprint,
                                       OpticalPreset preset = OpticalPreset::baseline);
void validate_run(const RunSpec& run);
// Compares scientific input and derived quantities. Run and batch identities remain on the
// manifest.
[[nodiscard]] std::vector<RunDifference> diff_runs(const RunSpec& left, const RunSpec& right);

} // namespace wb::model
