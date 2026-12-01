#include "snapshot_mailbox.hpp"
#include <stdexcept>
#include <utility>

namespace wb::session {
bool SnapshotMailbox::publish(model::AcceptedSnapshot snapshot) {
    if (!snapshot)
        throw std::invalid_argument("An empty snapshot cannot be published");
    {
        const std::lock_guard lock(mutex_);
        if (closed_)
            return false;
        latest_.swap(snapshot);
    }
    ready_.notify_one();
    return true;
}
model::AcceptedSnapshot SnapshotMailbox::take_latest() {
    const std::lock_guard lock(mutex_);
    return std::exchange(latest_, {});
}
model::AcceptedSnapshot SnapshotMailbox::wait(std::stop_token stop) {
    std::unique_lock lock(mutex_);
    ready_.wait(lock, stop, [&] { return closed_ || latest_; });
    if (stop.stop_requested())
        return {};
    return std::exchange(latest_, {});
}
void SnapshotMailbox::close() {
    model::AcceptedSnapshot dropped;
    {
        const std::lock_guard lock(mutex_);
        closed_ = true;
        dropped.swap(latest_);
    }
    ready_.notify_all();
}
} // namespace wb::session
