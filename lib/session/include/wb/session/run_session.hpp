#pragma once
#include <memory>
#include <string>
#include <wb/model/run_spec.hpp>
#include <wb/model/snapshot.hpp>

namespace wb::storage {
class StudyStore;
}
namespace wb::session {
enum class RunState { ready, running, paused, completed, cancelled, failed };
struct RunProgress {
    RunState state;
    model::AcceptedSnapshot latest;
    std::string error;
};
class RunSession {
  public:
    RunSession(model::RunSpec spec, std::shared_ptr<storage::StudyStore> store,
               std::optional<model::RestartImage> restart = {});
    ~RunSession();
    RunSession(const RunSession&) = delete;
    RunSession& operator=(const RunSession&) = delete;
    void start(bool paused = false);
    void pause();
    void resume();
    void cancel();
    void wait();
    void instrument(model::ScaleEventKind command, std::optional<model::Mass> expected = {});
    RunProgress progress() const;
    model::AcceptedSnapshot take_preview();
    const model::RunSpec& spec() const;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace wb::session
