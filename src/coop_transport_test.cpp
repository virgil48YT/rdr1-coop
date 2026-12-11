#include "coop_transport.hpp"
#include <iostream>
#include <stdexcept>

using namespace coop;
using namespace coop::live;

void check(bool pass, const char* message) {
    if (!pass) throw std::runtime_error(message);
}

void delivery() {
    OrderedInbox<Event> inbox;
    std::vector<Event> ready;
    const Event first{1, EventKind::Health, 900};
    const Event second{2, EventKind::Health, 800};
    inbox.receive(second, 0, ready);
    inbox.receive(second, 10, ready);
    check(!inbox.ack() && ready.empty(), "premature cumulative ack");
    inbox.receive(first, 120, ready);
    inbox.receive(first, 121, ready);
    check(inbox.ack() == 2 && ready == std::vector<Event>{first, second}, "ordered retry");
    inbox.receive({4, EventKind::Died}, 200, ready);
    inbox.flush(919, ready);
    check(inbox.ack() == 2, "short gap timeout");
    inbox.flush(920, ready);
    inbox.receive({3, EventKind::Health, 400}, 921, ready);
    check(inbox.ack() == 4 && ready.size() == 3, "permanent loss recovery");
    check(nextId(UINT32_MAX) == 1, "zero is reserved");

    RetryQueue<Event> queue;
    queue.items.push_back({first, 0, EventAttempts});
    unsigned sent{};
    for (u64 now = 0; now <= 1000; ++now)
        queue.pump(now, [&](Event value) {
            check(value == first && now == sent * ResendEventMs, "retry cadence");
            ++sent;
        });
    check(sent == EventAttempts && queue.items.empty(), "retry expiry");
}

void playback() {
    PlaybackClock clock;
    for (u32 tick = 0; tick < 100; ++tick) {
        const u64 now = tick * SenderTickIntervalMs;
        clock.observe(tick, now);
        if (tick >= 2)
            check(std::abs(clock.position(now + 17) - (tick - 1.5)) < 1e-6, "steady playback");
    }
    check(clock.delayMs() == 68 && !clock.jitterMs(), "baseline buffer");
    double previous = clock.position(99 * 34);
    for (u32 tick = 100; tick < 200; ++tick) {
        if (tick % 7 == 0) continue;
        const u64 now = tick * 34 + (tick % 2) * 28;
        clock.observe(tick, now);
        check(clock.position(now) >= previous && clock.position(now) <= tick, "cursor range");
        previous = clock.position(now);
    }
    check(clock.delayMs() > 68 && clock.delayMs() <= 170, "jitter adaptation");
    check(clock.position(50000) == 199, "stall holds newest frame");
    clock.observe(1500, 51000);
    check(clock.position(51000) >= 1495, "resume after pause");
    PlaybackClock wrap;
    wrap.observe(UINT32_MAX, 0);
    wrap.observe(0, 34);
    wrap.observe(1, 68);
    check(wrap.position(85) == UINT32_MAX + 0.5, "clock rollover");
    MotionHistory poses;
    Pose pose{};
    pose.id = 1;
    pose.rotation = packRotation({0.f, 0.f, 0.f, 1.f}).value();
    check(poses.push(UINT32_MAX, pose), "pre-wrap pose");
    pose.positionCm[0] = 100;
    check(poses.push(0u, pose), "post-wrap pose");
    const auto mid = poses.sample(UINT32_MAX, 0.5f, 0.034f);
    check(mid && std::abs(mid->position[0] - 0.5f) < 0.001f, "rollover interpolation");
}

int main() try {
    delivery();
    playback();
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
