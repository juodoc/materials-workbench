#include "../lib/session/src/snapshot_mailbox.hpp"
#include <chrono>
#include <future>
#include <iostream>
#include <stdexcept>
using namespace wb;
using namespace std::chrono_literals;
namespace {
void require(bool pass, const char* message) {
    if (!pass)
        throw std::runtime_error(message);
}
model::AcceptedSnapshot demo(std::uint64_t i) {
    return model::publish_snapshot({{model::RunId{"mailbox"}, i},
                                    model::Time::from_si(static_cast<double>(i)),
                                    {model::GeometryId{"unit"}, {1, 1, 1}, {1, 1, 1}},
                                    {{1.0}, {0.25}, {10.0}}});
}
void check_mailbox() {
    session::SnapshotMailbox box;
    auto held = demo(0);
    box.publish(held);
    std::weak_ptr<const model::Snapshot> reclaimed;
    for (std::uint64_t i = 1; i <= 200; ++i) {
        auto next = demo(i);
        require(box.publish(next), "unexpected close");
        require(reclaimed.expired(), "old preview retained");
        reclaimed = next;
    }
    require(held->key.accepted_step == 0 && held->fields.tracer[0] == 0.25,
            "retained snapshot changed");
    require(box.take_latest()->key.accepted_step == 200 && !box.take_latest(),
            "preview mailbox not bounded");
    std::stop_source cancel;
    auto waiting = std::async(std::launch::async, [&] { return box.wait(cancel.get_token()); });
    cancel.request_stop();
    if (waiting.wait_for(2s) != std::future_status::ready) {
        box.close();
        throw std::runtime_error("wait not cancelled");
    }
    require(!waiting.get(), "cancel returned a value");
    {
        auto last = demo(202);
        reclaimed = last;
        box.publish(std::move(last));
    }
    box.close();
    require(reclaimed.expired() && !box.wait() && !box.publish(demo(203)), "shutdown ownership");
}
} // namespace
int main() {
    try {
        check_mailbox();
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
