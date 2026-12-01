#include "record_codec.hpp"
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <utility>

namespace wb::storage {
using namespace wb::model;
namespace {
using J = nlohmann::json;
using Range = std::array<double, 2>;

template <class Seq, class Fn> J array_of(const Seq& sequence, Fn convert) {
    J a = J::array();
    for (const auto& value : sequence)
        a.push_back(convert(value));
    return a;
}
template <class T, class Fn> std::vector<T> list(const J& a, Fn convert) {
    if (!a.is_array())
        throw std::invalid_argument("Expected a record list");
    std::vector<T> result;
    result.reserve(a.size());
    for (const auto& value : a)
        result.push_back(convert(value));
    return result;
}
template <class T> J maybe(const std::optional<T>& v) {
    return v ? J(*v) : J(nullptr);
}
template <class T> std::optional<T> optional_value(const J& j) {
    if (j.is_null())
        return {};
    return j.get<T>();
}
template <class T> J optional_id(const std::optional<T>& v) {
    return v ? J(v->value()) : J(nullptr);
}
template <class T> std::optional<T> read_id(const J& j) {
    if (j.is_null())
        return {};
    return T{j.get<std::string>()};
}
std::uint64_t unsigned_value(const J& j) {
    if (!j.is_number_unsigned())
        throw std::invalid_argument("Expected unsigned integer");
    return j.get<std::uint64_t>();
}
template <class E> E enumeration(const J& j, E last) {
    auto n = unsigned_value(j);
    if (n > static_cast<unsigned>(last))
        throw std::invalid_argument("Invalid enumeration");
    return static_cast<E>(n);
}
template <class Q> Q quantity(const J& j, const char* key) {
    return Q::from_si(j.at(key).get<double>());
}
J key_json(const StepKey& k) {
    return {{"run", k.run_id.value()}, {"step", k.accepted_step}};
}
StepKey key_from(const J& j) {
    return {RunId{j.at("run").get<std::string>()}, unsigned_value(j.at("step"))};
}
J grid_json(const GridGeometry& g) {
    return {{"id", g.id.value()},
            {"shape", g.shape},
            {"spacing_m", g.spacing},
            {"origin_m", g.origin},
            {"axes", g.axes}};
}
GridGeometry grid_from(const J& j) {
    const auto& shape = j.at("shape");
    if (!shape.is_array() || shape.size() != 3)
        throw std::invalid_argument("Invalid grid shape");
    CellIndex cells{};
    for (std::size_t i = 0; i < 3; ++i) {
        const auto v = unsigned_value(shape.at(i));
        if (v > std::numeric_limits<std::size_t>::max())
            throw std::invalid_argument("Invalid grid extent");
        cells[i] = static_cast<std::size_t>(v);
    }
    GridGeometry result{GeometryId{j.at("id").get<std::string>()}, cells,
                        j.at("spacing_m").get<Vec3>(), j.at("origin_m").get<Vec3>(),
                        j.at("axes").get<Basis3>()};
    result.validate();
    return result;
}
std::string record(std::string_view type, J body) {
    return J{{"version", 2}, {"type", type}, {"body", std::move(body)}}.dump();
}
template <class Fn> auto parse(std::string_view text, std::string_view type, Fn read) {
    try {
        const auto j = J::parse(text);
        const auto version = unsigned_value(j.at("version"));
        if ((version != 1 && version != 2) || j.at("type").get<std::string>() != type)
            throw std::invalid_argument("Unsupported record type or version");
        return read(j.at("body"), version);
    } catch (const std::exception& e) {
        throw std::runtime_error(std::string(type) + " record: " + e.what());
    }
}

template <class Q> J property(const MaterialProperty<Q>& p, const char* unit) {
    return {{"si", p.value.si_value()},
            {"unit", unit},
            {"origin", p.origin == PropertyOrigin::assigned ? "assigned" : "measured"},
            {"phase", p.state == MaterialState::liquid ? "liquid" : "solid"},
            {"temperature_K", p.temperature.si_value()},
            {"source", p.source},
            {"uncertainty_si",
             p.standard_uncertainty ? J(p.standard_uncertainty->si_value()) : J(nullptr)}};
}
J material(const MaterialRevision& m) {
    return {{"id", m.id.value()},
            {"name", m.name},
            {"density", property(m.density, "kg/m3")},
            {"viscosity", property(m.viscosity, "Pa s")},
            {"diffusivity", property(m.diffusivity, "m2/s")},
            {"young_modulus", property(m.young_modulus, "Pa")},
            {"absorption", property(m.absorption, "1/m")},
            {"poisson_ratio", m.poisson_ratio}};
}
J view_json(const ViewState& v) {
    const auto& c = v.camera;
    return {{"step", key_json(v.step)},
            {"frame", v.frame.value()},
            {"field", static_cast<unsigned>(v.field)},
            {"camera",
             {{"position", c.position},
              {"focal", c.focal_point},
              {"up", c.up},
              {"parallel", c.parallel_projection},
              {"scale", c.parallel_scale},
              {"angle", c.view_angle_degrees},
              {"clip", c.clipping_range}}},
            {"section",
             {{"origin", v.section.origin},
              {"normal", v.section.normal},
              {"enabled", v.section.enabled}}},
            {"range", v.color_range}};
}
ViewState view_from(const J& j) {
    const auto& c = j.at("camera");
    const auto& s = j.at("section");
    return {key_from(j.at("step")),
            GeometryId{j.at("frame").get<std::string>()},
            enumeration(j.at("field"), FieldKind::velocity),
            {c.at("position").get<Vec3>(), c.at("focal").get<Vec3>(), c.at("up").get<Vec3>(),
             c.at("parallel").get<bool>(), c.at("scale").get<double>(), c.at("angle").get<double>(),
             c.at("clip").get<Range>()},
            {s.at("origin").get<Vec3>(), s.at("normal").get<Vec3>(), s.at("enabled").get<bool>()},
            j.at("range").get<Range>()};
}
J bookmark_json(const ViewBookmark& b) {
    b.validate();
    const auto& p = b.plot;
    return {{"left", view_json(b.left)},
            {"right", view_json(b.right)},
            {"plot",
             {{"quantity", p.quantity},
              {"units", p.units},
              {"left", array_of(p.left_steps, key_json)},
              {"right", array_of(p.right_steps, key_json)},
              {"left_cursor_s", p.left_cursor.si_value()},
              {"right_cursor_s", p.right_cursor.si_value()},
              {"x_range", maybe(p.x_range)},
              {"y_range", maybe(p.y_range)}}},
            {"sample", optional_id(b.sample)},
            {"alignment", static_cast<unsigned>(b.alignment)},
            {"event", b.event_name}};
}
ViewBookmark bookmark_from(const J& j, std::uint64_t version) {
    const auto& p = j.at("plot");
    ViewBookmark result{
        view_from(j.at("left")),
        view_from(j.at("right")),
        {p.at("quantity").get<std::string>(), p.at("units").get<std::string>(),
         list<StepKey>(p.at("left"), key_from), list<StepKey>(p.at("right"), key_from),
         quantity<Time>(p, "left_cursor_s"), quantity<Time>(p, "right_cursor_s"),
         optional_value<Range>(p.at("x_range")), optional_value<Range>(p.at("y_range"))},
        read_id<SampleId>(j.at("sample"))};
    if (version >= 2) {
        result.alignment = enumeration(j.at("alignment"), ClockAlignment::event);
        result.event_name = j.at("event").get<std::string>();
    }
    result.validate();
    return result;
}
J reading_json(const ScaleReading& r) {
    return {{"physical_kg", r.physical.si_value()},
            {"gross_kg", r.gross.si_value()},
            {"tare_kg", r.tare.si_value()},
            {"displayed_kg", r.displayed.si_value()},
            {"resolution_kg", r.resolution.si_value()},
            {"acquired_s", r.acquired_at.si_value()},
            {"observed_s", r.observed_at.si_value()},
            {"status", static_cast<unsigned>(r.status)},
            {"instrument", r.instrument_id}};
}
ScaleReading reading_from(const J& j) {
    ScaleReading r{
        quantity<Mass>(j, "physical_kg"),     quantity<Mass>(j, "gross_kg"),
        quantity<Mass>(j, "tare_kg"),         quantity<Mass>(j, "displayed_kg"),
        quantity<Mass>(j, "resolution_kg"),   quantity<Time>(j, "acquired_s"),
        quantity<Time>(j, "observed_s"),      enumeration(j.at("status"), ScaleStatus::unavailable),
        j.at("instrument").get<std::string>()};
    r.validate();
    return r;
}
} // namespace
std::string encode_record(const RunSpec& r) {
    validate_run(r);
    return record(
        "run",
        {{"id", r.id.value()},
         {"model", r.model == ModelKind::optical_cast ? "optical_cast" : "water_release"},
         {"water_Pa_s", r.reference_viscosity ? J(r.reference_viscosity->si_value()) : J(nullptr)},
         {"build", r.build_fingerprint},
         {"grid", grid_json(r.geometry)},
         {"materials", array_of(r.materials, material)},
         {"batch",
          {{"id", r.batch.id().value()},
           {"parent", optional_id(r.batch.parent_id())},
           {"components", array_of(r.batch.components(),
                                   [](const ComponentMass& m) {
                                       return J{{"id", m.material_id.value()},
                                                {"mass_kg", m.mass.si_value()}};
                                   })}}},
         {"solver",
          {{"step_s", r.solver.maximum_step.si_value()},
           {"output_s", r.solver.output_interval.si_value()},
           {"duration_s", r.solver.duration.si_value()},
           {"period_s", r.solver.circulation_period.si_value()}}},
         {"initial",
          {{"seed", r.initial.seed},
           {"generator", r.initial.generator_revision},
           {"center", r.initial.tag_center_fraction}}}});
}
RunSpec decode_run(std::string_view text) {
    return parse(text, "run", [](const J& j, std::uint64_t) {
        const bool water = j.at("model") == "water_release";
        if (!water && j.at("model") != "optical_cast")
            throw std::invalid_argument("Unknown model");
        std::vector<MaterialRevision> media;
        if (!water)
            media = {optical_medium(false), optical_medium(true)};
        if (j.at("materials") != array_of(media, material))
            throw std::invalid_argument(
                "Unsupported optical catalog revision or property evidence");
        const auto& b = j.at("batch");
        const auto& s = j.at("solver");
        const auto& i = j.at("initial");
        auto batch = restore_batch(BatchRevisionId{b.at("id").get<std::string>()},
                                   read_id<BatchRevisionId>(b.at("parent")),
                                   list<ComponentMass>(b.at("components"), [](const J& m) {
                                       return ComponentMass{
                                           MaterialRevisionId{m.at("id").get<std::string>()},
                                           quantity<Mass>(m, "mass_kg")};
                                   }));
        RunSpec run{RunId{j.at("id").get<std::string>()},
                    water ? ModelKind::water_release : ModelKind::optical_cast,
                    std::move(batch),
                    media,
                    grid_from(j.at("grid")),
                    {quantity<Time>(s, "step_s"), quantity<Time>(s, "output_s"),
                     quantity<Time>(s, "duration_s"), quantity<Time>(s, "period_s")},
                    {unsigned_value(i.at("seed")), i.at("generator").get<std::string>(),
                     i.at("center").get<Vec3>()},
                    j.at("build").get<std::string>()};
        if (water)
            run.reference_viscosity = quantity<Viscosity>(j, "water_Pa_s");
        validate_run(run);
        return run;
    });
}
std::string encode_record(const ViewBookmark& b) {
    return record("bookmark", bookmark_json(b));
}
ViewBookmark decode_bookmark(std::string_view text) {
    return parse(text, "bookmark", bookmark_from);
}
std::string encode_record(const DevelopmentReport& report) {
    return record("report",
                  {{"id", report.id},
                   {"title", report.title},
                   {"observations", array_of(report.observations, [](const Observation& o) {
                        return J{{"id", o.id},
                                 {"observed", o.observed},
                                 {"interpretation", o.interpretation},
                                 {"next_check", o.next_check},
                                 {"bookmark", bookmark_json(o.bookmark)}};
                    })}});
}
DevelopmentReport decode_report(std::string_view text) {
    return parse(text, "report", [](const J& j, std::uint64_t version) {
        return DevelopmentReport{j.at("id").get<std::string>(), j.at("title").get<std::string>(),
                                 list<Observation>(j.at("observations"), [version](const J& o) {
                                     return Observation{o.at("id").get<std::string>(),
                                                        o.at("observed").get<std::string>(),
                                                        o.at("interpretation").get<std::string>(),
                                                        o.at("next_check").get<std::string>(),
                                                        bookmark_from(o.at("bookmark"), version)};
                                 })};
    });
}
std::string encode_record(const SampleRecord& s) {
    s.validate();
    return record("sample",
                  {{"id", s.id.value()},
                   {"key", key_json(s.source)},
                   {"time_s", s.time.si_value()},
                   {"frame", s.region.frame.value()},
                   {"lower_m", s.region.lower},
                   {"upper_m", s.region.upper},
                   {"materials",
                    array_of(s.materials, [](const MaterialRevisionId& id) { return id.value(); })},
                   {"volume_m3", s.occupied_volume.si_value()},
                   {"mean", maybe(s.mean)},
                   {"sd", maybe(s.standard_deviation)},
                   {"batch", optional_id(s.batch_revision)},
                   {"field", s.field},
                   {"units", s.units},
                   {"missing", s.missing_reason}});
}
SampleRecord decode_sample(std::string_view text) {
    return parse(text, "sample", [](const J& j, std::uint64_t) {
        SampleRecord r{SampleId{j.at("id").get<std::string>()},
                       key_from(j.at("key")),
                       quantity<Time>(j, "time_s"),
                       {GeometryId{j.at("frame").get<std::string>()}, j.at("lower_m").get<Vec3>(),
                        j.at("upper_m").get<Vec3>()},
                       list<MaterialRevisionId>(
                           j.at("materials"),
                           [](const J& i) { return MaterialRevisionId{i.get<std::string>()}; }),
                       quantity<Volume>(j, "volume_m3"),
                       optional_value<double>(j.at("mean")),
                       optional_value<double>(j.at("sd")),
                       read_id<BatchRevisionId>(j.at("batch")),
                       j.at("field").get<std::string>(),
                       j.at("units").get<std::string>(),
                       j.at("missing").get<std::string>()};
        r.validate();
        return r;
    });
}
std::string encode_metadata(const Snapshot& s) {
    s.validate();
    return record("step",
                  {{"key", key_json(s.key)},
                   {"time_s", s.time.si_value()},
                   {"grid", grid_json(s.grid)},
                   {"batch", optional_id(s.batch_revision)},
                   {"inventory", array_of(s.inventory.components,
                                          [](const ComponentInventory& c) {
                                              return J{{"material", c.material.value()},
                                                       {"initial_kg", c.initial.si_value()},
                                                       {"vessel_kg", c.vessel.si_value()},
                                                       {"transit_kg", c.in_transit.si_value()},
                                                       {"mold_kg", c.mold.si_value()},
                                                       {"remainder_kg", c.remainder.si_value()}};
                                          })},
                   {"step_s", s.diagnostics.step_size.si_value()},
                   {"divergence_per_s", s.diagnostics.max_divergence_per_second},
                   {"inventory_error_kg", s.diagnostics.maximum_inventory_error.si_value()},
                   {"scale", s.scale ? reading_json(*s.scale) : J(nullptr)},
                   {"history", array_of(s.scale_history,
                                        [](const ScaleEvent& e) {
                                            return J{{"kind", static_cast<unsigned>(e.kind)},
                                                     {"reading", reading_json(e.reading)},
                                                     {"note", e.note}};
                                        })},
                   {"layers", array_of(s.observations.layers,
                                       [](const ArrivalLayer& v) {
                                           return J{{"layer", v.layer},
                                                    {"first_s", v.first.si_value()},
                                                    {"last_s", v.last.si_value()}};
                                       })},
                   {"fronts", array_of(s.observations.fronts,
                                       [](const WaterFront& v) {
                                           return J{
                                               {"time_s", v.time.si_value()},
                                               {"gate_m", v.distance_from_gate
                                                              ? J(v.distance_from_gate->si_value())
                                                              : J(nullptr)}};
                                       })},
                   {"crossings", array_of(s.observations.crossings,
                                          [](const StationCrossing& v) {
                                              return J{{"gate_m", v.distance_from_gate.si_value()},
                                                       {"before_s", v.last_before.si_value()},
                                                       {"after_s", v.first_at_or_after.si_value()},
                                                       {"at_s", v.interpolated.si_value()}};
                                          })},
                   {"velocity", s.fields.velocity.has_value()}});
}
Snapshot decode_metadata(std::string_view text) {
    return parse(text, "step", [](const J& j, std::uint64_t) {
        Snapshot s{key_from(j.at("key")), quantity<Time>(j, "time_s"), grid_from(j.at("grid")), {}};
        s.inventory.components = list<ComponentInventory>(j.at("inventory"), [](const J& c) {
            return ComponentInventory{MaterialRevisionId{c.at("material").get<std::string>()},
                                      quantity<Mass>(c, "initial_kg"),
                                      quantity<Mass>(c, "vessel_kg"),
                                      quantity<Mass>(c, "transit_kg"),
                                      quantity<Mass>(c, "mold_kg"),
                                      quantity<Mass>(c, "remainder_kg")};
        });
        s.diagnostics = {quantity<Time>(j, "step_s"), j.at("divergence_per_s").get<double>(),
                         quantity<Mass>(j, "inventory_error_kg")};
        if (!j.at("scale").is_null())
            s.scale = reading_from(j.at("scale"));
        s.scale_history = list<ScaleEvent>(j.at("history"), [](const J& e) {
            return ScaleEvent{enumeration(e.at("kind"), ScaleEventKind::reference_check),
                              reading_from(e.at("reading")), e.at("note").get<std::string>()};
        });
        s.batch_revision = read_id<BatchRevisionId>(j.at("batch"));
        if (j.contains("layers"))
            s.observations.layers = list<ArrivalLayer>(j.at("layers"), [](const J& v) {
                return ArrivalLayer{static_cast<std::size_t>(unsigned_value(v.at("layer"))),
                                    quantity<Time>(v, "first_s"), quantity<Time>(v, "last_s")};
            });
        if (j.contains("fronts"))
            s.observations.fronts = list<WaterFront>(j.at("fronts"), [](const J& v) {
                WaterFront front{quantity<Time>(v, "time_s"), {}};
                if (!v.at("gate_m").is_null())
                    front.distance_from_gate = quantity<Length>(v, "gate_m");
                return front;
            });
        if (j.contains("crossings"))
            s.observations.crossings = list<StationCrossing>(j.at("crossings"), [](const J& v) {
                return StationCrossing{quantity<Length>(v, "gate_m"), quantity<Time>(v, "before_s"),
                                       quantity<Time>(v, "after_s"), quantity<Time>(v, "at_s")};
            });
        if (j.at("velocity").get<bool>())
            s.fields.velocity.emplace();
        return s;
    });
}
} // namespace wb::storage
