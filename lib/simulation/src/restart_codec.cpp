#include "restart_codec.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <nlohmann/json.hpp>
#include <stdexcept>

namespace wb::simulation {
namespace {
using Json = nlohmann::json;
using namespace model;
constexpr std::uint32_t version = 1;
std::string solver_id(const RunSpec& run) {
    return run.model == ModelKind::water_release ? "wb.clear-water-release" : "wb.optical-cast";
}
// Model validation restricts the materials to the frozen catalog. Keep the
// revision IDs, complete grid, initial realization, ancestry and solver controls.
Json manifest(const RunSpec& run) {
    Json components = Json::array(), materials = Json::array();
    for (const auto& item : run.batch.components())
        components.push_back({item.material_id.value(), item.mass.si_value()});
    for (const auto& m : run.materials)
        materials.push_back(m.id.value());
    const auto& g = run.geometry;
    const auto& s = run.solver;
    return {
        {"run", run.id.value()},
        {"solver", solver_id(run)},
        {"build", run.build_fingerprint},
        {"batch", run.batch.id().value()},
        {"parent", run.batch.parent_id() ? Json(run.batch.parent_id()->value()) : Json(nullptr)},
        {"components", std::move(components)},
        {"materials", std::move(materials)},
        {"grid", {g.id.value(), g.shape, g.spacing, g.origin, g.axes}},
        {"settings",
         {s.maximum_step.si_value(), s.output_interval.si_value(), s.duration.si_value(),
          s.circulation_period.si_value()}},
        {"initial",
         {run.initial.seed, run.initial.generator_revision, run.initial.tag_center_fraction}},
        {"viscosity",
         run.reference_viscosity ? Json(run.reference_viscosity->si_value()) : Json(nullptr)}};
}
Json encode_reading(const ScaleReading& r) {
    return {r.physical.si_value(),    r.gross.si_value(),         r.tare.si_value(),
            r.displayed.si_value(),   r.resolution.si_value(),    r.acquired_at.si_value(),
            r.observed_at.si_value(), static_cast<int>(r.status), r.instrument_id};
}
ScaleReading decode_reading(const Json& j) {
    const int status = j.at(7).get<int>();
    if (status < static_cast<int>(ScaleStatus::valid) ||
        status > static_cast<int>(ScaleStatus::unavailable))
        throw std::invalid_argument("Unknown restart scale status");
    ScaleReading r{
        Mass::from_si(j.at(0)), Mass::from_si(j.at(1)),           Mass::from_si(j.at(2)),
        Mass::from_si(j.at(3)), Mass::from_si(j.at(4)),           Time::from_si(j.at(5)),
        Time::from_si(j.at(6)), static_cast<ScaleStatus>(status), j.at(8).get<std::string>()};
    r.validate();
    return r;
}
Json encode_scale(const VirtualScale& scale) {
    const auto& s = scale.state();
    Json history = Json::array();
    for (const auto& event : s.history)
        history.push_back(
            {static_cast<int>(event.kind), encode_reading(event.reading), event.note});
    return {{"tare", s.tare.si_value()},
            {"resolution", s.resolution.si_value()},
            {"frozen", s.frozen},
            {"last", encode_reading(s.last.value())},
            {"history", std::move(history)}};
}
VirtualScale decode_scale(const Json& j, Time now) {
    ScaleState s{Mass::from_si(j.at("tare")),
                 Mass::from_si(j.at("resolution")),
                 j.at("frozen").get<bool>(),
                 decode_reading(j.at("last")),
                 {}};
    if (s.last->observed_at != now || s.last->tare != s.tare ||
        s.last->resolution != s.resolution || s.frozen != (s.last->status == ScaleStatus::stale))
        throw std::invalid_argument(
            "Restart scale settings, acquisition and physical clock disagree");
    for (const auto& e : j.at("history")) {
        const int kind = e.at(0).get<int>();
        if (kind < static_cast<int>(ScaleEventKind::acquire) ||
            kind > static_cast<int>(ScaleEventKind::reference_check))
            throw std::invalid_argument("Unknown restart scale event");
        s.history.push_back({static_cast<ScaleEventKind>(kind), decode_reading(e.at(1)),
                             e.at(2).get<std::string>()});
    }
    return VirtualScale(std::move(s));
}
Json encode_fixture(const FieldBlock& f) {
    return {{"occupancy", f.occupancy},
            {"tracer", f.tracer},
            {"attenuation", f.attenuation},
            {"velocity", f.velocity ? Json(*f.velocity) : Json(nullptr)}};
}
FieldBlock decode_optical(const Json& j, const RunSpec& run) {
    const auto n = run.geometry.cell_count();
    for (const auto* name : {"occupancy", "tracer", "attenuation", "velocity"})
        if (j.at(name).size() != n)
            throw std::invalid_argument("Optical restart field extent disagrees with its grid");
    FieldBlock f{
        j.at("occupancy").get<std::vector<double>>(), j.at("tracer").get<std::vector<double>>(),
        j.at("attenuation").get<std::vector<double>>(), j.at("velocity").get<std::vector<Vec3>>()};
    f.validate(n);
    return f;
}
Json encode_fixture(const ReleaseExperiment& water) {
    Json fronts = Json::array(), crossings = Json::array();
    for (const auto& f : water.front_history)
        fronts.push_back(
            {f.time.si_value(), f.tank_x ? Json(f.tank_x->si_value()) : Json(nullptr),
             f.distance_from_gate ? Json(f.distance_from_gate->si_value()) : Json(nullptr)});
    for (const auto& c : water.arrivals)
        crossings.push_back(c ? Json{c->distance_from_gate.si_value(), c->last_before.si_value(),
                                     c->first_at_or_after.si_value(), c->interpolated.si_value()}
                              : Json(nullptr));
    return {{"depth", water.flow.depth_m},
            {"discharge", water.flow.discharge_m2_s},
            {"fraction", water.concentration},
            {"fronts", std::move(fronts)},
            {"arrivals", std::move(crossings)}};
}
ReleaseExperiment decode_water(const Json& j, const RunSpec& run, Time now) {
    const auto n = run.geometry.shape[0];
    for (const auto* field : {"depth", "discharge", "fraction"})
        if (j.at(field).size() != n)
            throw std::invalid_argument("Water restart field extent disagrees with the tank");
    ReferenceLiquid liquid;
    liquid.viscosity = run.reference_viscosity.value();
    ReleaseExperiment water{{liquid, now.si_value(), j.at("depth").get<std::vector<double>>(),
                             j.at("discharge").get<std::vector<double>>()},
                            j.at("fraction").get<std::vector<double>>(),
                            {},
                            {}};
    if (std::abs(measure_volume_m3(water.flow) - 0.1368) > 1e-9 ||
        !std::ranges::all_of(water.concentration, [](double c) { return c >= 0 && c <= 1; }))
        throw std::invalid_argument("Invalid water inventory or dye in the continuation state");
    for (const auto& f : j.at("fronts")) {
        FrontObservation p{Time::from_si(f.at(0)), {}, {}};
        if (f.at(1).is_null() != f.at(2).is_null())
            throw std::invalid_argument("Missing water front coordinates disagree");
        if (!f.at(1).is_null()) {
            p.tank_x = Length::from_si(f.at(1));
            p.distance_from_gate = Length::from_si(f.at(2));
            if (!(p.tank_x->si_value() >= 0.0 && p.tank_x->si_value() <= water.flow.length_m) ||
                !std::isfinite(p.distance_from_gate->si_value()) ||
                std::abs(p.tank_x->si_value() - water.flow.gate_x_m -
                         p.distance_from_gate->si_value()) > 1e-12)
                throw std::invalid_argument("Restart front uses incompatible coordinates");
        }
        if (!std::isfinite(p.time.si_value()) || p.time.si_value() < 0.0 || p.time > now ||
            (!water.front_history.empty() && p.time <= water.front_history.back().time))
            throw std::invalid_argument("Nonmonotonic restart front history");
        water.front_history.push_back(p);
    }
    if (water.front_history.empty() || water.front_history.front().time != Time{} ||
        water.front_history.back().time != now || j.at("arrivals").size() != water.arrivals.size())
        throw std::invalid_argument("Incomplete water observation history");
    for (std::size_t i = 0; i < water.arrivals.size(); ++i) {
        const auto& c = j.at("arrivals").at(i);
        if (!c.is_null()) {
            ArrivalCrossing p{Length::from_si(c.at(0)), Time::from_si(c.at(1)),
                              Time::from_si(c.at(2)), Time::from_si(c.at(3))};
            if (p.distance_from_gate.si_value() != water.station_distances_m[i] ||
                !(Time{} <= p.last_before && p.last_before <= p.interpolated &&
                  p.interpolated <= p.first_at_or_after && p.first_at_or_after <= now))
                throw std::invalid_argument("Invalid restart station crossing");
            water.arrivals[i] = p;
        }
    }
    return water;
}
Json encode_inventory(const Inventory& inventory) {
    Json result = Json::array();
    for (const auto& c : inventory.components)
        result.push_back({c.material.value(), c.initial.si_value(), c.vessel.si_value(),
                          c.in_transit.si_value(), c.mold.si_value(), c.remainder.si_value()});
    return result;
}
Inventory decode_inventory(const Json& j) {
    Inventory result;
    for (const auto& c : j)
        result.components.push_back({MaterialRevisionId{c.at(0).get<std::string>()},
                                     Mass::from_si(c.at(1)), Mass::from_si(c.at(2)),
                                     Mass::from_si(c.at(3)), Mass::from_si(c.at(4)),
                                     Mass::from_si(c.at(5))});
    result.validate();
    return result;
}
} // namespace

model::RestartImage encode_restart(const model::RunSpec& spec, const StepperState& state,
                                   const model::Inventory& inventory) {
    const Json data{
        {"version", version},
        {"manifest", manifest(spec)},
        {"key", state.accepted_step},
        {"time", state.time.si_value()},
        {"interval", state.last_interval.si_value()},
        {"scale", encode_scale(state.scale)},
        {"inventory", encode_inventory(inventory)},
        {"fixture", std::visit([](const auto& f) { return encode_fixture(f); }, state.fixture)}};
    const auto encoded = Json::to_cbor(data);
    std::vector<std::byte> bytes(encoded.size());
    std::memcpy(bytes.data(), encoded.data(), bytes.size());
    return {{spec.id, state.accepted_step}, state.time, solver_id(spec), version, std::move(bytes)};
}

DecodedRestart decode_restart(const model::RunSpec& expected, const model::RestartImage& image) {
    image.validate();
    if (image.key.run_id != expected.id || image.solver_id != solver_id(expected) ||
        image.solver_version != version || image.time > expected.solver.duration)
        throw std::invalid_argument("Restart envelope is incompatible with this worker");
    try {
        const auto* begin = reinterpret_cast<const std::uint8_t*>(image.payload.data());
        const auto data = Json::from_cbor(begin, begin + image.payload.size());
        if (data.at("version") != version || data.at("manifest") != manifest(expected) ||
            data.at("key") != image.key.accepted_step || data.at("time") != image.time.si_value())
            throw std::invalid_argument("Restart manifest, key, build or solver settings differ");
        const auto elapsed = Time::from_si(data.at("interval"));
        if (!(elapsed.si_value() >= 0 && elapsed <= image.time))
            throw std::invalid_argument("Invalid reported interval in restart");
        auto scale = decode_scale(data.at("scale"), image.time);
        auto inventory = decode_inventory(data.at("inventory"));
        if (expected.model == ModelKind::water_release)
            return {{decode_water(data.at("fixture"), expected, image.time), std::move(scale),
                     image.key.accepted_step, image.time, elapsed},
                    std::move(inventory)};
        return {{decode_optical(data.at("fixture"), expected), std::move(scale),
                 image.key.accepted_step, image.time, elapsed},
                std::move(inventory)};
    } catch (const Json::exception& error) {
        throw std::invalid_argument(std::string("Invalid binary restart payload: ") + error.what());
    }
}
} // namespace wb::simulation
