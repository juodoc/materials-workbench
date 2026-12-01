#pragma once
#include <filesystem>
#include <memory>
#include <span>
#include <wb/model/run_spec.hpp>
#include <wb/model/study.hpp>

namespace wb::storage {
class StudyStore {
  public:
    explicit StudyStore(const std::filesystem::path& path);
    ~StudyStore();
    StudyStore(const StudyStore&) = delete;
    StudyStore& operator=(const StudyStore&) = delete;
    void save_run(const model::RunSpec& run);
    model::RunSpec load_run(const model::RunId& id) const;
    std::vector<model::RunId> run_ids() const;
    void save_step(const model::Snapshot& snapshot, const model::RestartImage* restart = nullptr);
    model::AcceptedSnapshot load_step(const model::StepKey& key) const;
    std::vector<model::StepKey> steps(const model::RunId& run) const;
    std::vector<std::pair<model::StepKey, model::Time>> time_index(const model::RunId& run) const;
    std::optional<model::RestartImage> load_restart(const model::StepKey& key) const;
    void save_sample(const model::SampleRecord& sample, const model::Snapshot& source);
    model::SampleRecord load_sample(const model::SampleId& id) const;
    void save_report(const model::DevelopmentReport& report,
                     std::span<const model::AcceptedSnapshot> live_sources = {});
    model::DevelopmentReport load_report(const std::string& id) const;
    model::AcceptedSnapshot load_pinned_step(const std::string& report,
                                             const model::StepKey& key) const;
    std::vector<std::string> report_ids() const;
    bool erase_unpinned(const model::StepKey& key);

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace wb::storage
