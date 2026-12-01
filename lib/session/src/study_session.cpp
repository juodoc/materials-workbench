#include <algorithm>
#include <cmath>
#include <map>
#include <mutex>
#include <stdexcept>
#include <wb/session/study_session.hpp>
#include <wb/storage/study_store.hpp>

namespace wb::session {
using namespace wb::model;
struct StudySession::Impl {
    std::shared_ptr<storage::StudyStore> store;
    mutable std::mutex lock;
    std::map<RunId, std::weak_ptr<RunSession>> workers;
    explicit Impl(const std::filesystem::path& p)
        : store(std::make_shared<storage::StudyStore>(p)) {}
};
StudySession::StudySession(const std::filesystem::path& path)
    : impl_(std::make_unique<Impl>(path)) {}
StudySession::~StudySession() = default;
std::shared_ptr<RunSession> StudySession::start_run(RunSpec r, bool paused,
                                                    std::optional<StepKey> resume_from) {
    std::optional<RestartImage> restart;
    if (resume_from) {
        if (resume_from->run_id != r.id)
            throw std::invalid_argument("Restart belongs to another run");
        restart = impl_->store->load_restart(*resume_from);
        if (!restart)
            throw std::out_of_range("Checkpoint unavailable");
    }
    const std::lock_guard lock(impl_->lock);
    auto& slot = impl_->workers[r.id];
    if (auto previous = slot.lock()) {
        const auto state = previous->progress().state;
        if (state == RunState::running || state == RunState::paused || state == RunState::ready)
            throw std::logic_error("This run already has an active worker");
    }
    auto worker = std::make_shared<RunSession>(std::move(r), impl_->store, std::move(restart));
    worker->start(paused);
    slot = worker;
    return worker;
}
RunSpec StudySession::fork_run(const RunSpec& parent, RunId child, BatchRevision draft) const {
    if (parent.id == child)
        throw std::invalid_argument("New run needs a distinct identity");
    auto result = parent;
    result.id = std::move(child);
    result.batch = fork_batch(parent.batch, std::move(draft));
    validate_run(result);
    return result;
}
RunSpec StudySession::run(const RunId& id) const {
    return impl_->store->load_run(id);
}
std::vector<RunId> StudySession::runs() const {
    return impl_->store->run_ids();
}
std::vector<TimedStep> StudySession::timeline(const RunId& id) const {
    std::vector<TimedStep> result;
    for (auto& [k, t] : impl_->store->time_index(id))
        result.push_back({t, std::move(k)});
    return result;
}
AcceptedSnapshot StudySession::resolve(const StepKey& key) const {
    try {
        return impl_->store->load_step(key);
    } catch (const std::exception& e) {
        throw std::runtime_error("Evidence for " + key.run_id.value() + " / step " +
                                 std::to_string(key.accepted_step) + ": " + e.what());
    }
}
AcceptedSnapshot StudySession::snap_to_time(const RunId& id, Time t) const {
    if (!std::isfinite(t.si_value()))
        throw std::invalid_argument("Playhead time must be finite");
    const auto stamps = timeline(id);
    if (stamps.empty())
        throw std::out_of_range("No accepted steps in this run");
    const auto selected =
        std::min_element(stamps.begin(), stamps.end(), [t](const TimedStep& a, const TimedStep& b) {
            const double da = std::abs((a.time - t).si_value()),
                         db = std::abs((b.time - t).si_value());
            if (da != db)
                return da < db;
            if (a.time != b.time)
                return a.time < b.time;
            return a.key.accepted_step > b.key.accepted_step;
        });
    return resolve(selected->key);
}
SampleRecord StudySession::take_sample(AcceptedSnapshot s, SampleId id, const SampleRegion& r,
                                       FieldKind field) {
    if (!s)
        throw std::invalid_argument("Select a full-precision accepted step");
    auto sample = analysis::sample_region(*s, std::move(id), r, field);
    impl_->store->save_sample(sample, *s);
    return sample;
}
SampleRecord StudySession::sample(const SampleId& id) const {
    return impl_->store->load_sample(id);
}

analysis::CavityMeasurement StudySession::inspect_cast(const StepKey& k, double threshold) const {
    return analysis::measure_cavities(*resolve(k), threshold);
}
analysis::OpticalMeasurement StudySession::inspect_ray(const StepKey& k, Vec3 from, Vec3 to) const {
    return analysis::optical_transmission(*resolve(k), from, to);
}
analysis::ElasticResult StudySession::elastic_test(const StepKey& k, Length extension,
                                                   double factor) const {
    try {
        return analysis::evaluate_elasticity(elastic_specimen(k, extension, factor));
    } catch (const std::invalid_argument& e) {
        return {analysis::ElasticStatus::invalid_input, e.what(), {}};
    }
}
analysis::ElasticTestSpec StudySession::elastic_specimen(const StepKey& k, Length extension,
                                                         double factor) const {
    auto source = resolve(k);
    auto manifest = run(k.run_id);
    if (manifest.model != ModelKind::optical_cast || !(factor > 0) || !std::isfinite(factor))
        throw std::invalid_argument(
            "Choose an optical specimen and a positive stiffness multiplier");
    auto material = manifest.materials.front();
    if (factor != 1) {
        material.id =
            MaterialRevisionId{material.id.value() + "-load-frame-" + std::to_string(factor)};
        material.young_modulus.value = material.young_modulus.value * factor;
        material.young_modulus.source =
            "Assigned load-frame modulus multiplier " + std::to_string(factor);
    }
    return {source->grid, source->fields.occupancy, std::move(material), {}, extension, .5, k};
}
analysis::FieldDifference StudySession::compare(const StepKey& a, const StepKey& b,
                                                FieldKind field) const {
    return analysis::compare_fields(*resolve(a), field, *resolve(b), field);
}
void StudySession::save_report(const DevelopmentReport& r, std::span<const AcceptedSnapshot> live) {
    impl_->store->save_report(r, live);
}
DevelopmentReport StudySession::report(const std::string& id) const {
    return impl_->store->load_report(id);
}
std::vector<std::string> StudySession::reports() const {
    return impl_->store->report_ids();
}
RestoredObservation StudySession::reopen_observation(const std::string& id,
                                                     const std::string& observation_id) const {
    auto r = report(id);
    const auto it = std::find_if(r.observations.begin(), r.observations.end(),
                                 [&](const Observation& o) { return o.id == observation_id; });
    if (it == r.observations.end())
        throw std::out_of_range("Report observation unavailable");
    const auto& b = it->bookmark;
    auto pinned = [&](const StepKey& k) { return impl_->store->load_pinned_step(id, k); };
    RestoredObservation restored{*it, pinned(b.left.step), pinned(b.right.step), {}, {}, {}};
    if (b.sample) {
        try {
            restored.sample = sample(*b.sample);
        } catch (const std::exception& e) {
            throw std::runtime_error("Report " + id + " / sample " + b.sample->value() + ": " +
                                     e.what());
        }
    }
    for (const auto& k : b.plot.left_steps)
        restored.left_plot.push_back(k == b.left.step ? restored.left : pinned(k));
    for (const auto& k : b.plot.right_steps)
        restored.right_plot.push_back(k == b.right.step ? restored.right : pinned(k));
    return restored;
}
} // namespace wb::session
