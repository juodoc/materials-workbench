#include "snapshot_mailbox.hpp"
#include <condition_variable>
#include <deque>
#include <future>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <utility>
#include <wb/session/run_session.hpp>
#include <wb/simulation/run_stepper.hpp>
#include <wb/storage/study_store.hpp>

namespace wb::session {
using namespace wb::model;
namespace {
bool terminal(RunState s) {
    return s == RunState::completed || s == RunState::failed || s == RunState::cancelled;
}
struct Command {
    ScaleEventKind kind;
    std::optional<Mass> expected;
    std::promise<void> done;
};
} // namespace
struct RunSession::Impl {
    RunSpec spec;
    std::shared_ptr<storage::StudyStore> store;
    std::optional<RestartImage> restart;
    mutable std::mutex mutex;
    std::condition_variable wake;
    std::mutex join_mutex;
    bool should_pause = false, stop = false;
    RunProgress info{RunState::ready, {}, {}};
    std::deque<std::shared_ptr<Command>> commands;
    SnapshotMailbox mailbox;
    std::thread worker;
    Impl(RunSpec spec_, std::shared_ptr<storage::StudyStore> store_,
         std::optional<RestartImage> restart_)
        : spec(std::move(spec_)), store(std::move(store_)), restart(std::move(restart_)) {
        validate_run(spec);
        if (!store)
            throw std::invalid_argument("A session needs a durable study store");
    }
    void publish(simulation::RunStepper& stepper) {
        auto snapshot = stepper.snapshot();
        auto image = stepper.checkpoint();
        store->save_step(*snapshot, &image);
        {
            const std::lock_guard lock(mutex);
            info.latest = snapshot;
        }
        mailbox.publish(std::move(snapshot));
        wake.notify_all();
    }
    void end(RunState target, std::string error = {}) {
        const std::lock_guard lock(mutex);
        info.state = target;
        info.error = std::move(error);
        for (auto& c : commands)
            c->done.set_exception(std::make_exception_ptr(std::runtime_error("Run has stopped")));
        commands.clear();
        wake.notify_all();
    }
    void run() {
        try {
            simulation::RunStepper stepper(spec);
            if (restart)
                stepper.restore(*restart);
            store->save_run(spec);
            publish(stepper);
            for (;;) {
                std::shared_ptr<Command> command;
                {
                    std::unique_lock lock(mutex);
                    if (!stop && commands.empty() && should_pause) {
                        info.state = RunState::paused;
                        wake.notify_all();
                        wake.wait(lock, [&] { return stop || !should_pause || !commands.empty(); });
                    }
                    if (stop) {
                        lock.unlock();
                        end(RunState::cancelled);
                        return;
                    }
                    if (!commands.empty()) {
                        command = std::move(commands.front());
                        commands.pop_front();
                    }
                    info.state = should_pause ? RunState::paused : RunState::running;
                    wake.notify_all();
                }
                if (command) {
                    try {
                        stepper.apply_instrument_command(command->kind, command->expected);
                    } catch (...) {
                        command->done.set_exception(std::current_exception());
                        continue;
                    }
                    try {
                        publish(stepper);
                        command->done.set_value();
                    } catch (...) {
                        command->done.set_exception(std::current_exception());
                        throw;
                    }
                    continue;
                }
                if (stepper.finished()) {
                    end(RunState::completed);
                    return;
                }
                stepper.advance(spec.solver.output_interval);
                publish(stepper);
            }
        } catch (const std::exception& e) {
            end(RunState::failed, e.what());
        }
    }
};
RunSession::RunSession(RunSpec s, std::shared_ptr<storage::StudyStore> db,
                       std::optional<RestartImage> restart)
    : impl_(std::make_unique<Impl>(std::move(s), std::move(db), std::move(restart))) {}
RunSession::~RunSession() {
    cancel();
    wait();
    impl_->mailbox.close();
}
void RunSession::start(bool paused) {
    const std::lock_guard joining(impl_->join_mutex);
    std::unique_lock lock(impl_->mutex);
    if (impl_->info.state != RunState::ready)
        throw std::logic_error("Run already started");
    impl_->should_pause = paused;
    impl_->info.state = RunState::running;
    try {
        impl_->worker = std::thread([p = impl_.get()] { p->run(); });
    } catch (...) {
        impl_->info.state = RunState::ready;
        throw;
    }
    if (paused)
        impl_->wake.wait(lock, [&] {
            return !impl_->should_pause || impl_->info.state == RunState::paused ||
                   terminal(impl_->info.state);
        });
}
void RunSession::pause() {
    std::unique_lock lock(impl_->mutex);
    if (impl_->info.state == RunState::ready || terminal(impl_->info.state))
        return;
    impl_->should_pause = true;
    impl_->wake.notify_all();
    impl_->wake.wait(
        lock, [&] { return impl_->info.state == RunState::paused || terminal(impl_->info.state); });
}
void RunSession::resume() {
    const std::lock_guard lock(impl_->mutex);
    impl_->should_pause = false;
    impl_->wake.notify_all();
}
void RunSession::cancel() {
    const std::lock_guard lock(impl_->mutex);
    impl_->stop = true;
    if (impl_->info.state == RunState::ready)
        impl_->info.state = RunState::cancelled;
    impl_->wake.notify_all();
}
void RunSession::wait() {
    const std::lock_guard lock(impl_->join_mutex);
    if (impl_->worker.joinable())
        impl_->worker.join();
}
void RunSession::instrument(ScaleEventKind kind, std::optional<Mass> expected) {
    auto cmd = std::make_shared<Command>();
    cmd->kind = kind;
    cmd->expected = expected;
    auto done = cmd->done.get_future();
    {
        const std::lock_guard lock(impl_->mutex);
        if (impl_->info.state == RunState::ready || terminal(impl_->info.state) || impl_->stop)
            throw std::logic_error("Instrument requires an active run");
        impl_->commands.push_back(cmd);
    }
    impl_->wake.notify_all();
    done.get();
}
RunProgress RunSession::progress() const {
    const std::lock_guard lock(impl_->mutex);
    return impl_->info;
}
AcceptedSnapshot RunSession::take_preview() {
    return impl_->mailbox.take_latest();
}
const RunSpec& RunSession::spec() const {
    return impl_->spec;
}
} // namespace wb::session
