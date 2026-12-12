#include "coop_transport.hpp"
#include "coop_replication.hpp"
#include <iostream>
#include <map>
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
            check(std::abs(clock.position(now + 17) - (tick - 1.0)) < 1e-6, "steady playback");
    }
    check(clock.position(99 * 34 + 62) > 99 && clock.position(99 * 34 + 62) < 100,
          "one missing packet keeps moving");
    check(clock.delayMs() == 51 && !clock.jitterMs(), "baseline buffer");
    double previous = clock.position(99 * 34);
    for (u32 tick = 100; tick < 200; ++tick) {
        if (tick % 7 == 0) continue;
        const u64 now = tick * 34 + (tick % 2) * 28;
        clock.observe(tick, now);
        check(clock.position(now) >= previous && clock.position(now) <= tick, "cursor range");
        previous = clock.position(now);
    }
    check(clock.delayMs() > 51 && clock.delayMs() <= 170, "jitter adaptation");
    check(clock.position(50000) == 200.25, "bounded coasting on stall");
    clock.observe(1500, 51000);
    check(clock.position(51000) >= 1495, "resume after pause");
    PlaybackClock wrap;
    wrap.observe(UINT32_MAX, 0);
    wrap.observe(0, 34);
    wrap.observe(1, 68);
    check(wrap.position(85) == UINT32_MAX + 1.0, "clock rollover");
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

void motionCurve() {
    MotionHistory poses;
    Pose pose{};
    pose.id = 1;
    pose.rotation = packRotation({0.f, 0.f, 0.f, 1.f}).value();
    pose.velocityCms[0] = 900;
    check(poses.push(10u, pose), "start moving");
    pose.positionCm[0] = 10;
    pose.velocityCms[0] = -500;
    check(poses.push(11u, pose), "stop and turn");
    float previous{};
    for (unsigned i = 0; i < 100; ++i) {
        const auto frame = poses.sample(10u, i / 100.f, 0.034f);
        check(frame && frame->position[0] >= previous && frame->position[0] <= 0.1f,
              "no overshoot on a reversal");
        previous = frame->position[0];
    }
    check(poses.sample(10u, 0.5f, 0.034f)->position[0] > 0.06f, "velocity-aware turn");
}

void riderGroups() {
    check(tagProjection(0.5f, 0.4f, 0.52f, 0.5f), "head above torso");
    check(!tagProjection(NAN, 0.4f, 0.5f, 0.5f) &&
          !tagProjection(0.5f, 0.4f, 0.7f, 0.5f) &&
          !tagProjection(0.5f, 0.6f, 0.5f, 0.5f), "reject bad bone projection");
    NpcSnapshot rider{}, horse{}, walker{};
    rider.id = rider.pose.id = 1;
    horse.id = horse.pose.id = rider.mountId = 2;
    walker.id = walker.pose.id = 3;
    rider.flags = NpcHuman | NpcDrunk;
    walker.flags = NpcHuman;
    for (auto* npc : {&rider, &horse, &walker}) {
        npc->model = 101;
        npc->pose.rotation = packRotation({0.f, 0.f, 0.f, 1.f}).value();
    }
    std::array<std::pair<float, NpcSnapshot>, 3> sorted{{{1.f, rider}, {2.f, walker}, {3.f, horse}}};
    std::array<NpcSnapshot, 2> selected{};
    check(selectNpcs(sorted, selected) == 2 && selected[0].id == 2 && selected[1].id == 1,
          "rider brings horse across roster cutoff");
    check(selectNpcs(sorted, std::span(selected).first(1)) == 1 && selected[0].id == 3,
          "no orphan rider in last slot");
    std::swap(sorted[0], sorted[2]);
    std::array<NpcSnapshot, 3> all{};
    check(selectNpcs(sorted, all) == 3 && all[2].id == 1, "avoid duplicate horse");
    sorted[0].second.flags = NpcDead;
    check(selectNpcs(sorted, all) == 2, "dead horse cannot carry rider");
    MessageData batch{Message::Npc, 1, 2, 1};
    batch.npcCount = 1;
    batch.npcs[0] = rider;
    auto packet = encode(batch);
    check(packet && decode(packet->view()) && decode(packet->view())->npcs[0].mountId == 2 &&
          decode(packet->view())->npcs[0].flags == rider.flags, "rider in separate chunk");
    packet->bytes[LiveHeaderBytes + 1] = 1;
    check(!decode(packet->view()), "reject self mount on receive");
    batch.npcs[0].mountId = 1;
    check(!encode(batch), "reject self mount");
    batch.npcs[0].mountId = 2;
    batch.npcs[0].flags = 0;
    check(!encode(batch), "reject animal rider");
}

void gameplayTransitions() {
    MenuControl menu;
    check(menu.update(1, false, true) == ControlAction::None, "gameplay untouched");
    check(menu.update(1, true, true) == ControlAction::Block &&
          menu.update(1, true, false) == ControlAction::None &&
          menu.update(1, true, true) == ControlAction::Block, "menu retains control");
    check(menu.update(1, false, false) == ControlAction::Restore &&
          menu.update(1, false, true) == ControlAction::None, "restore once");
    check(menu.update(1, true, false) == ControlAction::None &&
          menu.update(1, false, false) == ControlAction::None, "respect existing control lock");
    menu.update(1, true, true);
    check(menu.update(0, false, false) == ControlAction::None &&
          menu.update(2, false, false) == ControlAction::None, "no restore during load");

    for (int fps : {30, 60, 144}) for (bool horse : {false, true}) {
        Stride path;
        const float speed = horse ? 9.f : 5.f;
        int tasks = 0;
        for (int i = 0; i < fps * 5; ++i) {
            const auto time = static_cast<u64>(i * 1000 / fps);
            const float x = speed * float(time) / 1000.f;
            const auto course = path.plan(time, x, 0, 0, 0, speed, i % 2 ? 0.06f : -0.06f,
                                          i > 0, horse, false);
            if (course.issue) {
                ++tasks;
                check(course.x > x + 2.f, "stride clears arrival radius");
            }
            check(course.gait == 3 && std::abs(course.speed - speed) < 0.01f, "stable pace");
        }
        check(tasks >= 9 && tasks <= 13, "bounded straight-line task restarts over five seconds");
        const auto turn = path.plan(5000, 0, 0, 0, 0, -speed, 0, true, horse, false);
        check(turn.issue && turn.x < 0, "immediate reversal");
        check(!path.plan(5010, 0, 0, 0, 0, 0, 0, true, horse, false).gait, "stop at rest");
    }

    const Ride ride{700, 65535};
    MessageData data{Message::Event, 1, 2};
    for (auto kind : {EventKind::MountHit, EventKind::MountLost, EventKind::RiderThrown}) {
        data.event = {1, kind, 0, ride.token(), 31, ride.id};
        const auto packet = encode(data);
        check(packet && decode(packet->view()) && decode(packet->view())->event == data.event,
              "ride impact round trip");
        check(!decode(packet->view().first(packet->size - 1)), "short impact");
        check(ride.matches(data.event) && !Ride{700, 1}.matches(data.event) &&
              !Ride{701, 65535}.matches(data.event), "reject late hit after horse change or remount");
        data.event.first = 1001;
        check(!encode(data), "invalid horse health");
        data.event.first = 0;
        data.event.second = 0;
        check(!encode(data), "missing ride revision");
    }
}

void replication() {
    check(reservedActor(12, 11, 12, 13) && reservedActor(13, 11, 12, 13) &&
          reservedActor(11, 11, 12, 13) && !reservedActor(14, 11, 12, 13), "NPC echo filter");
    SnapshotWindow chunks;
    check(chunks.accept(9, 100) && chunks.accept(8, 200) && chunks.accept(8, 300),
          "out of order scan chunks");
    check(!chunks.accept(9, 100) && !chunks.accept(7, 100) && chunks.accept(10, 100),
          "ignore duplicate and stale entity positions");
    check(chunks.accept(50, 100) && !chunks.accept(12, 400), "expired scan window");
    PlayerTimeline timeline;
    Sample sample{};
    sample.tick = UINT32_MAX;
    sample.activity = Crouched;
    timeline.push(sample);
    sample.tick = 0;
    sample.activity = Sprinting;
    timeline.push(sample);
    check(timeline.at(UINT32_MAX)->activity == Crouched && timeline.at(0)->activity == Sprinting &&
          !timeline.at(UINT32_MAX - 1), "pose and activity alignment");
    auto behind = steer(0.5f, 0, 4, 0, true, false, false);
    auto ahead = steer(-0.5f, 0, 4, 0, true, false, false);
    check(behind.speed > 4 && ahead.speed < 4 && behind.x < 1.f, "signed speed correction");
    check(!steer(0.1f, 0, 0, 0, true, false, false).moving, "idle jitter");
    check(!steer(2, 0, 5, 0, true, false, true).moving, "frozen pose");
    check(steer(0, 1, 0, 8, true, true, false).speed > 8, "mount catch up");
}

void roster() {
    MessageData roster{Message::Roster, 1, 2, 1};
    auto empty = encode(roster);
    check(empty && decode(empty->view())->roster.count == 0, "empty roster");
    roster.roster.count = MaxNearbyNpcs;
    for (u32 i = 0; i < MaxNearbyNpcs; ++i) roster.roster.ids[i] = i + 1;
    auto full = encode(roster);
    check(full && full->size < 512 && decode(full->view())->roster.contains(MaxNearbyNpcs),
          "full roster");
    roster.roster.ids[1] = 1;
    check(!encode(roster), "duplicate roster");
    full->bytes[LiveHeaderBytes + 5 + 4] = 1;
    check(!decode(full->view()), "duplicate roster on wire");
    Membership owner;
    owner.observe(50);
    owner.scan(49, false);
    check(!owner.expired(), "stale membership");
    owner.scan(51, false);
    check(!owner.expired(), "single omission tolerated");
    owner.scan(52, true);
    owner.scan(53, false);
    check(!owner.expired(), "reappearance resets omissions");
    owner.scan(54, false);
    check(owner.expired(), "despawn after two omissions");
}

void reactions() {
    FallMirror initiator, receiver;
    check(initiator.report(true, false, 0), "observed remote fall");
    check(!initiator.report(true, false, 1) && !initiator.apply(true, false, 150), "no fall echo");
    check(receiver.apply(true, false, 150), "replay incoming fall");
    check(!receiver.report(true, true, 250) && !receiver.report(true, false, 400), "no feedback");
    receiver.apply(false, false, 1800);
    receiver.report(false, false, 1800);
    check(receiver.report(true, false, 2200), "next independent fall");
    check(!visibleRecently(20, 19.8f) && !visibleRecently(1, NAN) &&
          !visibleRecently(0, 0) && visibleRecently(10, 9.97f), "screen freshness");
    ShotDetector detector;
    check(detector.observe(true, 8, 6, 100) && !detector.observe(true, 8, 6, 200) &&
          detector.observe(true, 8, 5, 250), "shot edge and ammo change");
    Pose a{}, b{};
    a.id = b.id = 1;
    a.positionCm[0] = 3190;
    b.cell[0] = 1;
    b.positionCm[0] = 10;
    auto reconciled = reconcileMotion(b, a, 1);
    check(reconciled.velocityCms[0] > 400 && reconciled.velocityCms[0] < 500,
          "velocity recovery across cell boundary");
    check(reconcileMotion(b, a, 5).velocityCms[0] == 0, "ignore stale chord");
}

void shotLoss() {
    ShotWindow window;
    for (u32 base = 1; base < 10000; base += 32) {
        for (u32 i = 32; i > 0; --i) {
            if (i % 3 == 0) continue;
            check(window.insert(base + i), "reordered shot");
        }
        for (u32 i = 1; i <= 32; ++i) {
            check(window.insert(base + i) == (i % 3 == 0), "selective retry");
            check(window.contains(base + i) && !window.insert(base + i), "duplicate shot");
        }
    }
    check(!window.insert(1), "stale shot");
    ShotWindow wrapped;
    check(wrapped.insert(UINT32_MAX) && wrapped.insert(1) &&
          wrapped.contains(UINT32_MAX) && !wrapped.insert(0), "shot rollover");

    MessageData data{Message::Event, 1, 2};
    data.event = {1, EventKind::ShotFired, 8, 0, 100, 8, {12.f, 1.f, -5.f}};
    auto packet = encode(data);
    check(packet && decode(packet->view()) && decode(packet->view())->event == data.event, "shot roundtrip");
    for (std::size_t n = 0; n < packet->size; ++n)
        check(!decode(packet->view().first(n)), "truncated shot");
    data.event.target[0] = NAN;
    check(!encode(data), "invalid shot position");
    data = {Message::Npc, 1, 2, 1};
    data.npcCount = NpcsPerPacket;
    for (u32 i = 0; i < data.npcCount; ++i) {
        auto& npc = data.npcs[i];
        npc.id = npc.pose.id = i + 1;
        npc.pose.rotation = packRotation({0.f, 0.f, 0.f, 1.f}).value();
        npc.flags = NpcHuman | NpcFallen;
        npc.model = 101;
        npc.tick = 123;
        npc.weapon = 8;
    }
    packet = encode(data);
    check(packet && packet->size <= 512 && decode(packet->view()) &&
          decode(packet->view())->npcs.back().tick == 123, "max NPC batch");
    data.npcs.back().weapon = 300;
    check(!encode(data), "invalid NPC weapon");
}

// Deterministic two-way transport simulation with a 260 ms nominal RTT.
// Deliver later IDs early, lose a first attempt, duplicate packets and lose
// acknowledgements. Both paths use the production codec and retry window.
void impairedLink() {
    struct Transit { bool ack; Datagram packet; };
    std::multimap<u64, Transit> wire;
    RetryQueue<Event> sender;
    ShotWindow received;
    constexpr u32 count = 600;
    std::array<unsigned, count + 1> plays{};
    unsigned attempts{}, dropped{}, duplicates{};
    u32 id{};
    MessageData state{Message::State, 1, 2};
    state.count = 1;
    auto& pose = state.samples[0].pose;
    pose.id = 1;
    pose.rotation = packRotation({0.f, 0.f, 0.f, 1.f}).value();
    for (u64 now = 0; now <= 32000; now += 5) {
        if (now % 50 == 0 && id < count) {
            ++id;
            sender.items.push_back({{id, EventKind::ShotFired, 8, 0, u32(now / 34),
                id % 2 ? 0u : 41u, {1.f, 2.f, 3.f}}, 0, EventAttempts});
        }
        sender.pump(now, [&](const Event& e) {
            ++attempts;
            if (e.id % 5 == 0 && now == (e.id - 1) * 50) { ++dropped; return; }
            MessageData msg{Message::Event, 1, 2};
            msg.event = e;
            auto packet = encode(msg);
            check(bool(packet), "stress encode");
            wire.emplace(now + 95 + (e.id * 37) % 70, Transit{false, *packet});
            if (e.id % 4 == 0) wire.emplace(now + 210, Transit{false, *packet});
        });
        if (now % 35 == 0 && now % 140 != 0) {
            state.samples[0].tick = static_cast<u32>(now / 35);
            state.delivery.shots = received;
            wire.emplace(now + 130, Transit{true, encode(state).value()});
        }
        while (!wire.empty() && wire.begin()->first <= now) {
            auto entry = wire.extract(wire.begin());
            auto msg = decode(entry.mapped().packet.view());
            check(bool(msg), "stress decode");
            if (entry.mapped().ack) {
                std::erase_if(sender.items, [&](const auto& p) {
                    return msg->delivery.shots.contains(p.value.id);
                });
            } else if (received.insert(msg->event.id)) {
                ++plays.at(msg->event.id);
            } else ++duplicates;
        }
    }
    for (u32 i = 1; i <= count; ++i) check(plays[i] == 1, "missed or duplicated event");
    check(dropped == 120 && duplicates && sender.items.empty(), "loss recovery");
    std::cout << count << " unique shots, " << attempts << " attempts, " << dropped
              << " initial drops, " << duplicates << " duplicates filtered\n";
}

int main(int argc, char** argv) try {
    if (argc == 2 && std::string_view(argv[1]) == "--impaired-link") {
        impairedLink();
        return 0;
    }
    roster();
    reactions();
    shotLoss();
    motionCurve();
    riderGroups();
    gameplayTransitions();
    replication();
    delivery();
    playback();
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
