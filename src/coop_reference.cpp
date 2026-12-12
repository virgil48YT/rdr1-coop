#include "coop_motion.hpp"
#if defined(COOP_CHECK_GNS)
#include "coop_gns.hpp"
#endif
#include "coop_live.hpp"
#include "coop_session.hpp"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <deque>
#include <iostream>

using namespace coop;

struct Loop final : Transport {
    explicit Loop(Peer slot) : slot(slot) {}
    Peer slot;
    Loop* remote{};
    bool refuseReliable{};
    std::deque<Received> inbox;

    std::optional<Received> poll() override {
        if (inbox.empty()) return {};
        auto message = inbox.front();
        inbox.pop_front();
        return message;
    }

    bool send(Peer peer, std::span<const u8> bytes, bool reliable) override {
        if (peer != remote->slot || (reliable && refuseReliable)) return false;
        Received message{};
        message.peer = slot;
        message.data.size = bytes.size();
        std::ranges::copy(bytes, message.data.bytes.begin());
        remote->inbox.push_back(message);
        return true;
    }
};

struct Fixture final : WorldAdapter {
    std::array<Pose, 1> poses{Pose{12}};
    MissionSample mission{1, 21, 2, 3, 5};
    std::optional<Mission> mirror;
    std::optional<Pose> receivedPose;
    unsigned inputs{}, mirrors{};
    void acceptInput(Peer, u32, const Input&) override { ++inputs; }
    void stepHost(u32) override {}
    std::span<const Pose> hostPoses(Peer) override { return poses; }
    std::optional<MissionSample> hostMission() override { return mission; }
    std::optional<Input> localInput() override { return Input{1, 64, 0, 0, 0, 0}; }
    void queuePose(u32, const Pose& pose) override { receivedPose = pose; }
    void mirrorMission(const Mission& m) override { mirror = m; ++mirrors; }
};

void require(bool result, const char* message) {
    if (!result) {
        std::cerr << message << '\n';
        std::exit(1);
    }
}

int main() {
    constexpr std::array<u8, 6> section{1, 2, 3, 4, 2, 3};
    constexpr std::array<PatternByte, 3> unique{{{2, 255}, {0, 0}, {4, 255}}};
    constexpr std::array<PatternByte, 2> ambiguous{{{2, 255}, {3, 255}}};
    require(findUnique(section, unique) == 1, "unique pattern");
    require(!findUnique(section, ambiguous), "ambiguous pattern");
    require(newer(1, 0xffffffffu) && !newer(0xffffffffu, 1), "serial wrap");

    coop::live::MessageData heartbeat{};
    heartbeat.kind = coop::live::Message::Heartbeat;
    heartbeat.guest = 17;
    heartbeat.host = 29;
    const auto heartbeatPacket = coop::live::encode(heartbeat);
    require(heartbeatPacket.has_value(), "heartbeat encoding");
    const auto decodedHeartbeat = coop::live::decode(heartbeatPacket->view());
    require(decodedHeartbeat && decodedHeartbeat->kind == coop::live::Message::Heartbeat &&
            decodedHeartbeat->guest == heartbeat.guest && decodedHeartbeat->host == heartbeat.host,
            "heartbeat round trip");
    heartbeat.host = 0;
    require(!coop::live::encode(heartbeat), "unauthenticated heartbeat rejected");
    coop::live::MessageData healthEvent{};
    healthEvent.kind = coop::live::Message::Event;
    healthEvent.guest = 17;
    healthEvent.host = 29;
    healthEvent.event = {1, coop::live::EventKind::Health, 725, 0};
    const auto healthPacket = coop::live::encode(healthEvent);
    require(healthPacket.has_value(), "health event encoding");
    const auto decodedHealth = coop::live::decode(healthPacket->view());
    require(decodedHealth && decodedHealth->event == healthEvent.event,
            "health event round trip");
    healthEvent.event.first = 1001;
    require(!coop::live::encode(healthEvent), "out-of-range health event rejected");

    MotionHistory motion;
    Pose first{};
    first.id = 12;
    first.rotation = *packRotation({0.f, 0.f, 0.f, 1.f});
    Pose second = first;
    require(quantizePosition({0.f, 0.f, 0.f}, first.cell, first.positionCm),
            "initial motion point");
    require(quantizePosition({2.f, 0.f, 0.f}, second.cell, second.positionCm),
            "final motion point");
    coop::live::MessageData mountState{};
    mountState.kind = coop::live::Message::State;
    mountState.guest = 17;
    mountState.host = 29;
    mountState.count = 1;
    auto& mountSample = mountState.samples[0];
    mountSample.pose = first;
    mountSample.pose.attachmentRevision = 1;
    mountSample.activity = coop::live::Mounted;
    mountSample.mountModel = 511;
    mountSample.mountId = 431;
    mountSample.mountHealth = 715;
    mountSample.mountPose = second;
    mountSample.mountPose.attachmentRevision = 1;
    const auto mountPacket = coop::live::encode(mountState);
    const auto decodedMount = mountPacket ? coop::live::decode(mountPacket->view()) : std::nullopt;
    require(decodedMount && decodedMount->samples[0].mountModel == mountSample.mountModel &&
            decodedMount->samples[0].mountPose.positionCm == mountSample.mountPose.positionCm,
            "mounted state round trip");
    mountSample.mountModel = coop::live::NoMount;
    require(!coop::live::encode(mountState), "mounted state requires a known mount archetype");

    coop::live::MessageData worldState{};
    worldState.kind = coop::live::Message::World;
    worldState.guest = 17;
    worldState.host = 29;
    worldState.world = {43200, 3};
    const auto worldPacket = coop::live::encode(worldState);
    const auto decodedWorld = worldPacket ? coop::live::decode(worldPacket->view()) : std::nullopt;
    require(decodedWorld && decodedWorld->world == worldState.world,
            "host world state round trip");
    worldState.world.weather = 6;
    require(!coop::live::encode(worldState), "invalid world weather rejected");

    require(motion.push(12.0, second) && motion.push(10.0, first), "reordered snapshots");
    const auto rendered = motion.sample(11.0, 125.0);
    require(rendered && rendered->position[0] == 1.f, "position interpolation");
    auto attached = second;
    attached.parent = 11;
    attached.attachmentRevision = 1;
    require(motion.push(14.0, attached), "attachment transition");
    const auto oldAttachment = motion.sample(13.0, 125.0);
    const auto newAttachment = motion.sample(14.0, 125.0);
    require(motion.size() == 1 && !oldAttachment && newAttachment &&
            newAttachment->parent == 11, "attachment history reset");
    MotionHistory jittered;
    Pose p0 = first, p2 = first, p5 = first;
    require(quantizePosition({0.f, 0.f, 0.f}, p0.cell, p0.positionCm) &&
            quantizePosition({2.f, 0.f, 0.f}, p2.cell, p2.positionCm) &&
            quantizePosition({5.f, 0.f, 0.f}, p5.cell, p5.positionCm),
            "jitter history points");
    require(jittered.push(100u, p0) && jittered.push(102u, p2) &&
            jittered.push(105u, p5), "jittered sender ticks");
    require(!jittered.push(104u, p2), "out-of-order sender tick rejection");
    const auto senderStep = static_cast<float>(SenderTickIntervalMs) / 1000.f;
    const auto jitterMidpoint = jittered.sample(103u, 0.5f, senderStep);
    require(jitterMidpoint && std::abs(jitterMidpoint->position[0] - 3.5f) < 0.01f,
            "interpolation across jitter and dropped ticks");
    Pose teleport = p5;
    require(quantizePosition({15.f, 0.f, 0.f}, teleport.cell, teleport.positionCm) &&
            jittered.push(106u, teleport) && jittered.size() == 1,
            "large teleport history reset");
    const auto afterTeleport = jittered.sample(106u, 0.f, senderStep);
    require(afterTeleport && std::abs(afterTeleport->position[0] - 15.f) < 0.01f,
            "large teleport sampled without stale interpolation");
    Loop hostWire(0), clientWire(1);
    hostWire.remote = &clientWire;
    clientWire.remote = &hostWire;
    Fixture host, client;
    auto& pose = host.poses.front();
    require(quantizePosition({-0.01f, 35.f, 3.f}, pose.cell, pose.positionCm),
            "coordinate quantization");
    require(pose.cell[0] == -1 && pose.positionCm[0] == 3199, "negative position");
    pose.rotation = *packRotation({0.5f, -0.5f, 0.5f, 0.5f});
    require(unpackRotation(pose.rotation).has_value(), "packed rotation");

    Session server(true, 101, hostWire, host), guest(false, 101, clientWire, client);
    server.activate(1);
    guest.activate(0);
    hostWire.refuseReliable = true;
    server.tick(1);
    guest.tick(1);
    require(!client.mirror && client.receivedPose && client.receivedPose->id == pose.id,
            "unreliable snapshot and failed reliable enqueue");

    hostWire.refuseReliable = false;
    server.tick(2);
    guest.tick(2);
    require(client.mirror && client.mirror->stage == 3 && host.inputs == 1,
            "mission retry and upstream input");

    ++host.mission.stage;
    server.tick(3);
    guest.tick(3);
    require(client.mirror->stage == 4 && host.inputs == 1, "revision and input dedupe");

    auto stale = encodeMission(101, 2, Mission{1, 1, 21, 2, 1, 0});
    auto foreign = encodeMission(102, 3, Mission{1, 9, 21, 2, 1, 0});
    hostWire.send(1, stale.view(), true);
    hostWire.send(1, foreign.view(), true);
    guest.tick(4);
    require(client.mirrors == 2, "stale and foreign mission rejection");

    auto snapshot = encodeSnapshot(101, 3, host.poses).value();
    Reader truncated{snapshot.view().first(snapshot.size - 1)};
    require(truncated.header().has_value(), "snapshot header");
    std::array<Pose, MaxPoses> decoded{};
    require(!decodeSnapshot(truncated, decoded), "truncated snapshot");

    std::array<Pose, MaxPoses> full{};
    for (u32 i = 0; i < full.size(); ++i) {
        full[i] = pose;
        full[i].id = i + 1;
    }
    const auto fullPacket = encodeSnapshot(101, 4, full).value();
    require(fullPacket.size == fullPacket.bytes.size(), "maximum packet length");
    Reader maxReader{fullPacket.view()};
    require(maxReader.header().has_value() && decodeSnapshot(maxReader, decoded) == MaxPoses,
            "maximum snapshot round trip");
    std::cout << "Reference wire and session checks passed\n";
}



