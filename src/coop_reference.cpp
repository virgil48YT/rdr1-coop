#include "coop_motion.hpp"
#if defined(COOP_CHECK_GNS)
#include "coop_gns.hpp"
#endif
#include "coop_session.hpp"
#include <algorithm>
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

    MotionHistory motion;
    Pose first{};
    first.id = 12;
    first.rotation = *packRotation({0.f, 0.f, 0.f, 1.f});
    Pose second = first;
    require(quantizePosition({0.f, 0.f, 0.f}, first.cell, first.positionCm),
            "initial motion point");
    require(quantizePosition({2.f, 0.f, 0.f}, second.cell, second.positionCm),
            "final motion point");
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



