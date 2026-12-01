#include "commands.hpp"

#include <fstream>
#include <nlohmann/json.hpp>
#include <sstream>
#include <stdexcept>
#include <wb/analysis/verification.hpp>
#include <wb/session/study_session.hpp>
#include <wb/storage/reference_io.hpp>

#ifndef WB_BUILD_FINGERPRINT
#define WB_BUILD_FINGERPRINT "unversioned-local-build"
#endif
namespace wb::runner {
namespace {
using namespace model;
using J = nlohmann::json;
using Path = std::filesystem::path;
using session::StudySession;
J maybe(const std::optional<double>& value) {
    return value ? J(*value) : J(nullptr);
}
J key(const StepKey& k) {
    return {{"run_id", k.run_id.value()}, {"step", k.accepted_step}};
}
J view(const ViewState& v, const Snapshot& snapshot) {
    auto result = key(v.step);
    const auto& c = v.camera;
    result.update(J{{"time_s", snapshot.time.si_value()},
                    {"frame", v.frame.value()},
                    {"field", std::array{"occupancy", "tracer", "attenuation", "velocity"}.at(
                                  static_cast<std::size_t>(v.field))},
                    {"units", field_unit(v.field)},
                    {"color_range", v.color_range},
                    {"camera",
                     {{"position", c.position},
                      {"focal_point", c.focal_point},
                      {"up", c.up},
                      {"parallel", c.parallel_projection},
                      {"parallel_scale", c.parallel_scale},
                      {"view_angle_degrees", c.view_angle_degrees},
                      {"clipping_range", c.clipping_range}}},
                    {"section",
                     {{"origin_m", v.section.origin},
                      {"normal", v.section.normal},
                      {"enabled", v.section.enabled}}}});
    return result;
}
J plot_points(const std::vector<AcceptedSnapshot>& snapshots, std::string_view quantity) {
    J points = J::array();
    for (const auto& s : snapshots) {
        auto p = key(s->key);
        p["time_s"] = s->time.si_value();
        if (quantity == "tracer_spread" || quantity == "tracer") {
            auto stat = analysis::batch_statistics(*s);
            p["value"] = maybe(quantity == "tracer_spread" ? stat.standard_deviation : stat.mean);
        } else if (quantity == "water_front" && !s->observations.fronts.empty() &&
                   s->observations.fronts.back().distance_from_gate) {
            p["value"] = s->observations.fronts.back().distance_from_gate->si_value();
        } else
            p["value"] = nullptr;
        points.push_back(std::move(p));
    }
    return points;
}
J observation(StudySession& session, const std::string& rid, const std::string& oid) {
    const auto evidence = session.reopen_observation(rid, oid);
    const auto& o = evidence.observation;
    const auto& b = o.bookmark;
    J plot{{"quantity", b.plot.quantity},
           {"units", b.plot.units},
           {"left_cursor_s", b.plot.left_cursor.si_value()},
           {"right_cursor_s", b.plot.right_cursor.si_value()},
           {"left", plot_points(evidence.left_plot, b.plot.quantity)},
           {"right", plot_points(evidence.right_plot, b.plot.quantity)},
           {"alignment", b.alignment == ClockAlignment::elapsed ? "elapsed" : "event"},
           {"event_name", b.event_name}};
    plot["x_range"] = b.plot.x_range ? J(*b.plot.x_range) : J(nullptr);
    plot["y_range"] = b.plot.y_range ? J(*b.plot.y_range) : J(nullptr);
    J sample = nullptr;
    if (evidence.sample) {
        const auto& s = *evidence.sample;
        sample = key(s.source);
        sample.update(J{{"id", s.id.value()},
                        {"field", s.field},
                        {"units", s.units},
                        {"time_s", s.time.si_value()},
                        {"mean", maybe(s.mean)},
                        {"population_sd", maybe(s.standard_deviation)},
                        {"support_m3", s.occupied_volume.si_value()},
                        {"frame", s.region.frame.value()},
                        {"lower_m", s.region.lower},
                        {"upper_m", s.region.upper},
                        {"missing_reason", s.missing_reason}});
        sample["batch_revision"] = s.batch_revision ? J(s.batch_revision->value()) : J(nullptr);
        sample["materials"] = J::array();
        for (const auto& m : s.materials)
            sample["materials"].push_back(m.value());
    }
    return {{"id", o.id},
            {"observed", o.observed},
            {"interpretation", o.interpretation},
            {"next_check", o.next_check},
            {"left", view(b.left, *evidence.left)},
            {"right", view(b.right, *evidence.right)},
            {"plot", std::move(plot)},
            {"sample", std::move(sample)}};
}
J summary(StudySession& session, const RunId& id) {
    const auto run = session.run(id);
    const auto steps = session.timeline(id);
    if (steps.empty())
        throw std::runtime_error("Run has no saved steps");
    auto last = session.resolve(steps.back().key);
    auto j = key(last->key);
    j.update(J{{"time_s", last->time.si_value()},
               {"accepted_snapshots", steps.size()},
               {"build_fingerprint", run.build_fingerprint},
               {"model", run.model == ModelKind::optical_cast ? "optical_cast" : "water_release"},
               {"batch_revision", run.batch.id().value()},
               {"inventory", J::array()}});
    for (const auto& m : last->inventory.components)
        j["inventory"].push_back({{"material", m.material.value()},
                                  {"initial_kg", m.initial.si_value()},
                                  {"accounted_kg", m.accounted().si_value()}});
    if (run.reference_viscosity) {
        j["viscosity_Pa_s"] = run.reference_viscosity->si_value();
        j["station_crossings"] = J::array();
        for (const auto& c : last->observations.crossings)
            j["station_crossings"].push_back(
                {{"station_m", c.distance_from_gate.si_value()},
                 {"arrival_s", c.interpolated.si_value()},
                 {"last_before_s", c.last_before.si_value()},
                 {"first_at_or_after_s", c.first_at_or_after.si_value()}});
        const auto& front = last->observations.fronts;
        j["last_front_m"] = !front.empty() && front.back().distance_from_gate
                                ? J(front.back().distance_from_gate->si_value())
                                : J(nullptr);
    }
    return j;
}
void finish(const std::shared_ptr<session::RunSession>& worker) {
    worker->resume();
    worker->wait();
    const auto p = worker->progress();
    if (p.state != session::RunState::completed)
        throw std::runtime_error("Simulation stopped: " + p.error);
}
void new_target(const Path& p) {
    if (std::filesystem::exists(p))
        throw std::invalid_argument("Output study already exists: " + p.string());
}
J result(std::string command, const Path& path) {
    return {{"schema_version", 1},
            {"command", std::move(command)},
            {"status", "ok"},
            {"study", path.string()}};
}
RunSpec optical(const J& scene, std::size_t index) {
    const auto& r = scene.at("runs").at(index);
    auto preset = index == 0 ? OpticalPreset::baseline : OpticalPreset::development;
    auto run = make_optical_run(RunId{r.at("id")}, WB_BUILD_FINGERPRINT, preset);
    if (r.at("preset") != (index == 0 ? "baseline" : "development") ||
        r.at("batch_revision_id") != run.batch.id().value() ||
        r.at("masses_kg") != J::array({run.batch.components()[0].mass.si_value(),
                                       run.batch.components()[1].mass.si_value()}))
        throw std::invalid_argument("Declared batch disagrees with its named optical preset");
    const auto& g = scene.at("geometry");
    const auto& s = scene.at("solver");
    const auto& init = scene.at("initial");
    run.geometry = {GeometryId{g.at("id")}, g.at("shape_xyz").get<CellIndex>(),
                    g.at("spacing_m").get<Vec3>(), g.at("origin_m").get<Vec3>(),
                    g.at("axes").get<Basis3>()};
    run.solver = {Time::from_si(s.at("maximum_step_s")), Time::from_si(s.at("output_interval_s")),
                  Time::from_si(s.at("duration_s")), Time::from_si(s.at("circulation_period_s"))};
    run.initial = {init.at("seed").get<std::uint64_t>(), init.at("generator_revision"),
                   init.at("realized_tag_center_fraction").get<Vec3>()};
    validate_run(run);
    return run;
}
} // namespace

int run_study(const Path& path, const Path& fixture, std::ostream& out) {
    std::ifstream input(fixture);
    if (!input)
        throw std::invalid_argument("Missing optical paired scene");
    const J scene = J::parse(input);
    if (scene.at("schema_version") != 1 || scene.at("model") != "optical_cast" ||
        scene.at("runs").size() != 2 ||
        scene.at("material_revisions") != J::array({"optical-clear-v1", "optical-tag-v1"}))
        throw std::invalid_argument("Unsupported optical paired scene");
    auto left = optical(scene, 0), right = optical(scene, 1);
    if (left.id == right.id)
        throw std::invalid_argument("Paired run IDs must differ");
    const auto& replay = scene.at("replay");
    const auto sample_id = replay.at("sample_id").get<std::string>();
    const auto& samples = scene.at("samples");
    const auto found =
        std::ranges::find_if(samples, [&](const auto& s) { return s.at("id") == sample_id; });
    if (found == samples.end() || found->at("time_s") != 0 || found->at("field") != "tag_fraction")
        throw std::invalid_argument("Missing initial optical sample");
    SampleRegion region{GeometryId{found->at("frame")}, found->at("lower_m").get<Vec3>(),
                        found->at("upper_m").get<Vec3>()};
    region.validate();
    new_target(path);
    StudySession session(path);
    auto a = session.start_run(left, true), b = session.start_run(right, true);
    auto original = a->progress().latest, changed = b->progress().latest;
    const auto before_sample =
        session.take_sample(original, SampleId{sample_id + "-baseline"}, region);
    const auto sample = session.take_sample(changed, SampleId{sample_id}, region);
    auto bookmark = paired_bookmark(*original, *changed);
    bookmark.sample = sample.id;
    bookmark.plot.quantity = "tracer_spread";
    for (auto v : {&bookmark.left, &bookmark.right}) {
        v->camera.position = replay.at("camera_position_m").get<Vec3>();
        v->camera.focal_point = replay.at("camera_focus_m").get<Vec3>();
        v->camera.up = replay.at("camera_up").get<Vec3>();
        const auto& grid = left.geometry;
        double largest_extent{};
        for (std::size_t d = 0; d < 3; ++d)
            largest_extent =
                std::max(largest_extent, static_cast<double>(grid.shape[d]) * grid.spacing[d]);
        v->camera.parallel_scale = replay.value("camera_parallel_scale_m", 0.75 * largest_extent);
        v->section = {replay.at("section_origin_m").get<Vec3>(),
                      replay.at("section_normal").get<Vec3>(), true};
        v->color_range = replay.at("color_limits").get<std::array<double, 2>>();
    }
    bookmark.plot.x_range = replay.at("plot_range_s").get<std::array<double, 2>>();
    finish(a);
    finish(b);
    for (const auto& p : session.timeline(left.id))
        if (p.key != original->key)
            bookmark.plot.left_steps.push_back(p.key);
    for (const auto& p : session.timeline(right.id))
        if (p.key != changed->key)
            bookmark.plot.right_steps.push_back(p.key);
    const auto report_id = scene.at("study_id").get<std::string>();
    std::ostringstream observed;
    if (before_sample.mean && sample.mean)
        observed << "The selected volume measured dye fractions " << *before_sample.mean << " and "
                 << *sample.mean << " in baseline and development.";
    else
        observed
            << "The selected volume had incomplete material support in the paired observation.";
    session.save_report({report_id,
                         "Paired optical cast",
                         {{sample_id, observed.str(), "Fixed placement and equal density",
                           "Compare neighboring samples", bookmark}}});
    auto j = result("run", path);
    j["runs"] = {summary(session, left.id), summary(session, right.id)};
    j["report_id"] = report_id;
    j["observation_id"] = sample_id;
    j["sample_means"] = {{"baseline", maybe(before_sample.mean)},
                         {"development", maybe(sample.mean)},
                         {"unit", "1"}};
    out << j.dump() << '\n';
    return 0;
}
int run_water(const Path& path, std::ostream& out) {
    new_target(path);
    StudySession session(path);
    auto j = result("water", path);
    j["runs"] = J::array();
    for (const auto& [id, mu] :
         {std::pair{"water-baseline", .001}, std::pair{"water-viscosity-comparison", .002}}) {
        auto run = make_water_run(RunId{id}, WB_BUILD_FINGERPRINT, Viscosity::from_si(mu));
        auto worker = session.start_run(run, true);
        finish(worker);
        j["runs"].push_back(summary(session, run.id));
    }
    j["reference_status"] = "computed_fixed_fixture";
    auto l = session.timeline(RunId{"water-baseline"}),
         r = session.timeline(RunId{"water-viscosity-comparison"});
    const auto left = session.resolve(l.back().key), right = session.resolve(r.back().key);
    auto evidence = paired_bookmark(*left, *right);
    const auto& grid = left->grid;
    Vec3 midpoint{};
    for (std::size_t d = 0; d < 3; ++d)
        midpoint[d] = .5 * static_cast<double>(grid.shape[d]) * grid.spacing[d];
    const double length = 2 * midpoint[0];
    for (auto* view : {&evidence.left, &evidence.right}) {
        auto& camera = view->camera;
        camera.focal_point = grid.world(midpoint);
        camera.position = grid.world(
            {midpoint[0] + .20 * length, midpoint[1] - 1.5 * length, midpoint[2] + .45 * length});
        camera.up = grid.axes[2];
        camera.parallel_scale = .55 * length;
        camera.clipping_range = {.01 * length, 4 * length};
    }
    evidence.plot.quantity = "water_front";
    evidence.plot.units = "m";
    evidence.plot.left_steps.clear();
    evidence.plot.right_steps.clear();
    for (const auto& step : l)
        evidence.plot.left_steps.push_back(step.key);
    for (const auto& step : r)
        evidence.plot.right_steps.push_back(step.key);
    session.save_report({"water-comparison",
                         "Fixed water releases",
                         {{"front-history", "The front was tracked at the saved output times.",
                           "Two fixed viscosity inputs",
                           "Inspect the station crossings and numerical resolution", evidence}}});
    j["report_id"] = "water-comparison";
    j["observation_id"] = "front-history";
    out << j.dump() << '\n';
    return 0;
}
int replay_study(const Path& path, std::string_view rid, std::string_view oid, std::ostream& out) {
    if (!std::filesystem::is_regular_file(path) || std::filesystem::file_size(path) == 0)
        throw std::invalid_argument("Missing saved study");
    StudySession session(path);
    auto j = result("replay", path);
    if (!rid.empty()) {
        j["report_id"] = rid;
        j["observation"] = observation(session, std::string(rid), std::string(oid));
    } else {
        j["runs"] = J::array();
        for (const auto& id : session.runs())
            j["runs"].push_back(summary(session, id));
        j["reports"] = J::array();
        for (const auto& id : session.reports()) {
            const auto r = session.report(id);
            J ids = J::array();
            for (const auto& o : r.observations)
                ids.push_back(o.id);
            j["reports"].push_back(
                {{"id", id}, {"title", r.title}, {"observations", std::move(ids)}});
        }
    }
    out << j.dump() << '\n';
    return 0;
}

int verify_case(const Path& path, std::string_view id, std::ostream& out) {
    if (id != "affine-elastic-bar" || !std::filesystem::is_regular_file(path))
        throw std::invalid_argument(
            "Expected affine-elastic-bar and a readable reference manifest");
    const auto loaded = storage::load_case(path, id);
    const auto inputs = J::parse(loaded.inputs_json), expected = J::parse(loaded.expected_json),
               gates = J::parse(loaded.acceptance_json);
    const auto moduli = inputs.at("moduli_pa").get<std::vector<double>>();
    const auto areas = inputs.at("section_sides_m").get<std::array<double, 2>>();
    const double tolerance = gates.at("absolute_reaction_error_n"),
                 balance = gates.at("absolute_net_reaction_n"),
                 energy_tolerance = gates.at("relative_strain_energy_error");
    if (moduli.empty() || !(tolerance >= 0 && balance >= 0 && energy_tolerance >= 0))
        throw std::invalid_argument("Invalid elastic verification criteria");
    bool pass = true;
    J rows = J::array();
    for (std::size_t i = 0; i < moduli.size(); ++i) {
        auto bar = analysis::reference_bar();
        bar.grid.spacing = {inputs.at("length_m").get<double>() /
                                static_cast<double>(bar.grid.shape[0]),
                            areas[0] / static_cast<double>(bar.grid.shape[1]),
                            areas[1] / static_cast<double>(bar.grid.shape[2])};
        bar.material.young_modulus.value = Pressure::from_si(moduli[i]);
        bar.material.poisson_ratio = inputs.at("poisson_ratio");
        bar.right_displacement = Length::from_si(inputs.at("x_extension_m"));
        const auto solved = analysis::evaluate_elasticity(bar);
        if (!solved.solution)
            throw std::runtime_error("MFEM elastic verification could not solve: " +
                                     solved.diagnostic);
        const auto& s = *solved.solution;
        std::array<analysis::ReferenceInterval, 2> obs{};
        std::array<analysis::SampleValue, 2> pred{};
        for (std::size_t end = 0; end < 2; ++end) {
            const double x = static_cast<double>(end) * inputs.at("length_m").get<double>();
            const double target =
                expected.at(end == 0 ? "left_reactions_n" : "right_reactions_n").at(i);
            obs[end] = {x, target, target, target};
            pred[end] = {x, (end == 0 ? s.left_reaction : s.right_reaction).si_value()};
        }
        const auto errors = analysis::compare_reference(
            std::string(id), "support_reaction", "m", "N", loaded.definition.provenance, obs, pred);
        const double energy = expected.at("strain_energies_j").at(i);
        if (!(energy > 0))
            throw std::invalid_argument("Expected positive strain energy");
        const bool ok = errors.maximum_absolute_error <= tolerance &&
                        std::abs(pred[0].value + pred[1].value) <= balance &&
                        std::abs(s.strain_energy_joules - energy) <= energy_tolerance * energy;
        pass &= ok;
        rows.push_back({{"backend", s.backend_version},
                        {"modulus_Pa", moduli[i]},
                        {"left_reaction_N", pred[0].value},
                        {"right_reaction_N", pred[1].value},
                        {"max_reaction_error_N", errors.maximum_absolute_error},
                        {"strain_energy_J", s.strain_energy_joules},
                        {"degrees_of_freedom", s.degrees_of_freedom},
                        {"passed", ok}});
    }
    out << J{{"schema_version", 1},
             {"command", "verify"},
             {"status", pass ? "verified" : "verification_failed"},
             {"case_id", id},
             {"source_sha256", loaded.definition.provenance.sha256},
             {"measurements", std::move(rows)}}
               .dump()
        << '\n';
    return pass ? 0 : 3;
}
} // namespace wb::runner
