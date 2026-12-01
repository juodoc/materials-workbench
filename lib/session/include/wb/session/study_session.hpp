#pragma once
#include <filesystem>
#include <wb/analysis/comparison.hpp>
#include <wb/analysis/elastic_test.hpp>
#include <wb/analysis/inspection.hpp>
#include <wb/analysis/sampling.hpp>
#include <wb/model/study.hpp>
#include <wb/session/run_session.hpp>

namespace wb::session {
struct RestoredObservation {
    model::Observation observation;
    model::AcceptedSnapshot left, right;
    std::optional<model::SampleRecord> sample;
    std::vector<model::AcceptedSnapshot> left_plot, right_plot;
};
struct TimedStep {
    model::Time time;
    model::StepKey key;
};
class StudySession {
  public:
    explicit StudySession(const std::filesystem::path& study);
    ~StudySession();
    StudySession(const StudySession&) = delete;
    StudySession& operator=(const StudySession&) = delete;
    std::shared_ptr<RunSession> start_run(model::RunSpec run, bool paused = false,
                                          std::optional<model::StepKey> resume_from = {});
    model::RunSpec fork_run(const model::RunSpec& parent, model::RunId child,
                            model::BatchRevision edited) const;
    model::RunSpec run(const model::RunId& id) const;
    std::vector<model::RunId> runs() const;
    std::vector<TimedStep> timeline(const model::RunId& id) const;
    model::AcceptedSnapshot resolve(const model::StepKey& key) const;
    model::AcceptedSnapshot snap_to_time(const model::RunId& id, model::Time time) const;
    model::SampleRecord take_sample(model::AcceptedSnapshot source, model::SampleId id,
                                    const model::SampleRegion& region,
                                    model::FieldKind field = model::FieldKind::tracer);
    model::SampleRecord sample(const model::SampleId& id) const;
    analysis::CavityMeasurement inspect_cast(const model::StepKey& key,
                                             double threshold = .5) const;
    analysis::OpticalMeasurement inspect_ray(const model::StepKey& key, model::Vec3 from,
                                             model::Vec3 to) const;
    analysis::ElasticResult elastic_test(const model::StepKey& key, model::Length extension,
                                         double modulus_factor = 1) const;
    analysis::ElasticTestSpec elastic_specimen(const model::StepKey& key, model::Length extension,
                                               double modulus_factor = 1) const;
    analysis::FieldDifference compare(const model::StepKey& left, const model::StepKey& right,
                                      model::FieldKind field) const;
    void save_report(const model::DevelopmentReport& report,
                     std::span<const model::AcceptedSnapshot> live = {});
    model::DevelopmentReport report(const std::string& id) const;
    std::vector<std::string> reports() const;
    RestoredObservation reopen_observation(const std::string& report_id,
                                           const std::string& observation_id) const;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace wb::session
