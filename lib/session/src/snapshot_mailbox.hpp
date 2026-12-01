#pragma once
#include <wb/model/snapshot.hpp>

#include <condition_variable>
#include <mutex>
#include <stop_token>

namespace wb::session {
// The latest accepted preview replaces the previous one. Scientific writes stay on the worker's
// lossless path. Its caller may retain a published snapshot across subsequent deliveries.
class SnapshotMailbox {
  public:
    bool publish(model::AcceptedSnapshot snapshot);
    model::AcceptedSnapshot take_latest();
    model::AcceptedSnapshot wait(std::stop_token stop = {});
    void close();

  private:
    std::mutex mutex_;
    std::condition_variable_any ready_;
    model::AcceptedSnapshot latest_;
    bool closed_ = false;
};
} // namespace wb::session
