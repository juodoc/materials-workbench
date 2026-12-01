#include <wb/model/run_spec.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <limits>
#include <map>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace wb::model {
namespace {

double component_mass(const BatchRevision& batch, const MaterialRevisionId& id) {
    for (const auto& entry : batch.components())
        if (entry.material_id == id)
            return entry.mass.si_value();
    return 0.0;
}

double occupied_volume(const RunSpec& run) {
    double volume = 0;
    for (const auto& material : run.materials)
        volume += component_mass(run.batch, material.id) / material.density.value.si_value();
    return volume;
}

std::string number(double value) {
    if (value == 0)
        return "0";
    std::array<char, 64> buffer{};
    const auto result = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value);
    if (result.ec != std::errc{})
        throw std::runtime_error("Cannot render scientific input");
    return {buffer.data(), result.ptr};
}

// Same keys for all valid optical runs, including pure samples with one absent component.
std::map<std::string, std::string> scientific_fields(const RunSpec& run) {
    std::map<std::string, std::string> values{
        {"model", run.model == ModelKind::optical_cast ? "optical_cast" : "water_release"},
        {"build_fingerprint", run.build_fingerprint},
        {"geometry.id", run.geometry.id.value()},
        {"solver.maximum_step_s", number(run.solver.maximum_step.si_value())},
        {"solver.output_interval_s", number(run.solver.output_interval.si_value())},
        {"solver.duration_s", number(run.solver.duration.si_value())},
        {"solver.circulation_period_s", number(run.solver.circulation_period.si_value())},
        {"initial.seed", std::to_string(run.initial.seed)},
        {"initial.generator_revision", run.initial.generator_revision},
        {"derived.total_mass_kg", number(run.batch.total_mass().si_value())},
        {"derived.occupied_volume_m3", number(occupied_volume(run))}};
    if (run.reference_viscosity) {
        values["liquid.viscosity_Pa_s"] = number(run.reference_viscosity->si_value());
        values["derived.occupied_volume_m3"] = number(1.52 * .3 * .3);
    }
    for (std::size_t axis = 0; axis < 3; ++axis) {
        const auto suffix = "." + std::to_string(axis);
        values["geometry.shape" + suffix] = std::to_string(run.geometry.shape[axis]);
        values["geometry.spacing_m" + suffix] = number(run.geometry.spacing[axis]);
        values["geometry.origin_m" + suffix] = number(run.geometry.origin[axis]);
        values["initial.tag_center_fraction" + suffix] =
            number(run.initial.tag_center_fraction[axis]);
        for (std::size_t j = 0; j < 3; ++j)
            values["geometry.axes" + suffix + "." + std::to_string(j)] =
                number(run.geometry.axes[axis][j]);
    }
    double mean_absorption = 0;
    for (const auto& material : run.materials) {
        const double mass = component_mass(run.batch, material.id);
        const double fraction = mass / run.batch.total_mass().si_value();
        values["batch." + material.id.value() + ".mass_kg"] = number(mass);
        values["derived." + material.id.value() + ".mass_fraction"] = number(fraction);
        mean_absorption += fraction * material.absorption.value.si_value();
    }
    values["derived.mean_absorption_per_m"] = number(mean_absorption);
    return values;
}
} // namespace

RunSpec make_optical_run(RunId id, std::string build_fingerprint, OpticalPreset preset) {
    auto clear = optical_medium(false);
    auto tag = optical_medium(true);
    auto batch = from_masses(BatchRevisionId{"optical-baseline-v1"},
                             {{clear.id, Mass::from_si(3)}, {tag.id, Mass::from_si(1)}});
    switch (preset) {
    case OpticalPreset::baseline:
        break;
    case OpticalPreset::development:
        batch = fork_batch(batch,
                           from_masses(BatchRevisionId{"optical-development-v1"},
                                       {{clear.id, Mass::from_si(2)}, {tag.id, Mass::from_si(2)}}));
        break;
    default:
        throw std::invalid_argument("Unknown optical preset");
    }
    RunSpec result{std::move(id),
                   ModelKind::optical_cast,
                   std::move(batch),
                   {std::move(clear), std::move(tag)},
                   {GeometryId{"optical-vessel-v1"}, {20, 20, 10}, {.01, .01, .01}},
                   {Time::from_si(.005), Time::from_si(.05), Time::from_si(1), Time::from_si(8)},
                   {42, "fixed-center-v1", {.5, .5, .5}},
                   std::move(build_fingerprint)};
    validate_run(result);
    return result;
}

RunSpec make_water_run(RunId id, std::string build, Viscosity viscosity, std::size_t columns) {
    if (columns < 8 || columns > 16384)
        throw std::invalid_argument("water.columns: supported resolution is 8 to 16384");
    const auto batch = from_masses(
        BatchRevisionId{"reference-water-release-v1"},
        {{MaterialRevisionId{"reference-water-v1"}, Mass::from_si(1.52 * .30 * .30 * 1000.)}});
    RunSpec run{std::move(id),
                ModelKind::water_release,
                batch,
                {},
                {GeometryId{"water-channel-v1"},
                 {columns, 1, 32},
                 {6. / static_cast<double>(columns), .30, .01}},
                {Time::from_si(.002), Time::from_si(.025), Time::from_si(2.), Time::from_si(1.)},
                {0, "water-gate-v1", {0, 0, 0}},
                std::move(build),
                viscosity};
    validate_run(run);
    return run;
}

void validate_run(const RunSpec& run) {
    if (run.model != ModelKind::optical_cast && run.model != ModelKind::water_release)
        throw std::invalid_argument("model: unknown optical model");
    if (run.build_fingerprint.empty())
        throw std::invalid_argument("build_fingerprint: missing revision");
    run.geometry.validate();
    if (run.model == ModelKind::water_release) {
        const auto nx = run.geometry.shape[0];
        if (!run.reference_viscosity || !std::isfinite(run.reference_viscosity->si_value()) ||
            run.reference_viscosity->si_value() <= 0 || nx < 8 || nx > 16384 ||
            run.geometry.shape != CellIndex{nx, 1, 32} ||
            run.geometry.id != GeometryId{"water-channel-v1"} || run.geometry.origin != Vec3{} ||
            run.geometry.axes != world_axes ||
            run.geometry.spacing != Vec3{6. / static_cast<double>(nx), .30, .01} ||
            !run.materials.empty() || run.batch.components().size() != 1 ||
            run.batch.components()[0].material_id != MaterialRevisionId{"reference-water-v1"} ||
            run.batch.total_mass() != Mass::from_si(1.52 * .30 * .30 * 1000.) ||
            run.initial.generator_revision != "water-gate-v1")
            throw std::invalid_argument("water: invalid fixed water-channel reference manifest");
    } else {
        if (run.reference_viscosity)
            throw std::invalid_argument("Unexpected water setting in optical run");
        if (run.materials.size() != 2 || run.materials[0] != optical_medium(false) ||
            run.materials[1] != optical_medium(true))
            throw std::invalid_argument(
                "materials: optical model requires the frozen clear/tag reference revisions");
        for (const auto& component : run.batch.components())
            if (component.material_id != run.materials[0].id &&
                component.material_id != run.materials[1].id)
                throw std::invalid_argument(
                    "batch.material_id: no matching optical catalog revision");
        const double capacity =
            run.geometry.cell_volume() * static_cast<double>(run.geometry.cell_count());
        const double volume = occupied_volume(run);
        if (!std::isfinite(capacity) || !(volume > 0) || !std::isfinite(volume) ||
            (volume > capacity &&
             volume - capacity > 8 * std::numeric_limits<double>::epsilon() * capacity))
            throw std::invalid_argument(
                "geometry.capacity: batch volume exceeds the finite vessel capacity");
    }
    for (const auto t : {run.solver.maximum_step, run.solver.duration, run.solver.output_interval,
                         run.solver.circulation_period})
        if (!std::isfinite(t.si_value()) || t.si_value() <= 0)
            throw std::invalid_argument(
                "solver: durations, output interval and maximum step must be positive and finite");
    if (run.solver.output_interval > run.solver.duration)
        throw std::invalid_argument("solver.output_interval: exceeds run duration");
    if (run.initial.generator_revision.empty())
        throw std::invalid_argument("initial.generator_revision: missing revision");
    for (const double x : run.initial.tag_center_fraction)
        if (!(x >= 0 && x <= 1))
            throw std::invalid_argument(
                "initial.tag_center_fraction: point outside normalized vessel");
}

std::vector<RunDifference> diff_runs(const RunSpec& left, const RunSpec& right) {
    validate_run(left);
    validate_run(right);
    if (left.model != right.model)
        throw std::invalid_argument("Cannot compare different experiment models");
    const auto before = scientific_fields(left);
    const auto after = scientific_fields(right);
    std::vector<RunDifference> differences;
    for (const auto& [field, value] : before)
        if (const auto& updated = after.at(field); value != updated)
            differences.push_back({field, value, updated, field.starts_with("derived.")});
    return differences;
}

} // namespace wb::model
