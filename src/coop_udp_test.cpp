#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include "coop_live.hpp"
#include <cmath>
#include <iostream>

using namespace coop;
using namespace coop::live;

Sample player(Entity id, i16 model, i16 variation, i16 weapon) {
    Sample sample{};
    sample.model = model;
    sample.variation = variation;
    sample.weapon = weapon;
    sample.pose.id = id;
    sample.pose.rotation = packRotation({0.f, 0.f, 0.f, 1.f}).value();
    if (!quantizePosition({-2171.f, 23.f, 2592.f}, sample.pose.cell, sample.pose.positionCm))
        std::abort();
    sample.pose.flags = Aiming;
    return sample;
}

bool motionHistoryTest() {
    MotionHistory history;
    Pose first{}, middle{}, last{};
    first.id = middle.id = last.id = 2;
    first.rotation = middle.rotation = last.rotation =
        packRotation({0.f, 0.f, 0.f, 1.f}).value();
    if (!quantizePosition({0.f, 0.f, 0.f}, first.cell, first.positionCm) ||
        !quantizePosition({2.f, 0.f, 0.f}, middle.cell, middle.positionCm) ||
        !quantizePosition({5.f, 0.f, 0.f}, last.cell, last.positionCm) ||
        !history.push(100u, first) || !history.push(102u, middle) ||
        !history.push(105u, last)) return false;
    const auto step = static_cast<float>(SenderTickIntervalMs) / 1000.f;
    const auto interpolated = history.sample(103, 0.5f, step);
    if (!interpolated || std::abs(interpolated->position[0] - 3.5f) > 0.01f ||
        history.push(104u, middle)) return false;

    Pose teleport = last;
    if (!quantizePosition({15.f, 0.f, 0.f}, teleport.cell, teleport.positionCm) ||
        !history.push(106u, teleport) || history.size() != 1) return false;
    Pose attached = teleport;
    attached.parent = 77;
    attached.attachmentRevision = 1;
    if (!history.push(107u, attached) || history.size() != 1) return false;
    const auto reset = history.sample(107, 0.f, step);
    if (!reset || reset->parent != 77 || std::abs(reset->position[0] - 15.f) >= 0.01f)
        return false;

    auto mounted = player(2, Characters[0].model, Characters[0].outfit, NoWeapon);
    mounted.activity = Mounted | Drunk;
    mounted.pose.attachmentRevision = 4;
    mounted.mountModel = 511;
    mounted.mountId = 431;
    mounted.mountHealth = 715;
    mounted.hostMount = 222;
    mounted.mountPose = mounted.pose;
    if (!quantizePosition({2.f, 0.f, 0.f}, mounted.mountPose.cell,
                          mounted.mountPose.positionCm)) return false;
    mounted.mountPose.velocityCms = {200, 0, 0};
    MessageData state{};
    state.kind = Message::State;
    state.guest = 1;
    state.host = 2;
    state.count = 1;
    state.samples[0] = mounted;
    const auto packet = encode(state);
    const auto decoded = packet ? decode(packet->view()) : std::nullopt;
    if (!decoded || decoded->samples[0].activity != (Mounted | Drunk) ||
        decoded->samples[0].mountModel != mounted.mountModel ||
        decoded->samples[0].mountId != 431 || decoded->samples[0].hostMount != 222 ||
        decoded->samples[0].mountHealth != 715 ||
        decoded->samples[0].mountPose.positionCm != mounted.mountPose.positionCm ||
        decoded->samples[0].pose.attachmentRevision != mounted.pose.attachmentRevision)
        return false;

    state.samples[0].mountHealth = 1001;
    if (encode(state)) return false;
    state.samples[0].mountHealth = 0;
    if (!encode(state)) return false;
    state.samples[0].mountId = 0;
    if (encode(state)) return false;
    state.samples[0] = mounted;
    state.samples[0].mountModel = NoMount;
    if (encode(state)) return false;

    MotionHistory mountHistory;
    Pose horseFirst = mounted.mountPose, horseLast = mounted.mountPose;
    if (!quantizePosition({4.f, 0.f, 0.f}, horseLast.cell, horseLast.positionCm) ||
        !mountHistory.push(200u, horseFirst, mounted.mountModel) ||
        !mountHistory.push(202u, horseLast, mounted.mountModel)) return false;
    const auto horse = mountHistory.sample(201, 0.f, step);
    return horse && horse->model == mounted.mountModel &&
           std::abs(horse->position[0] - 3.f) < 0.01f;
}

bool doorCodecTest() {
    MessageData message{};
    message.kind = Message::Door;
    message.guest = 11;
    message.host = 17;
    message.door = DoorDelta{3, {-125.5f, 4.f, 99.25f}, true, false};
    const auto packet = encode(message);
    const auto decoded = packet ? decode(packet->view()) : std::nullopt;
    if (!decoded || decoded->door != message.door) return false;
    message.door.probe[0] = NAN;
    if (encode(message)) return false;
    return true;
}

bool npcCodecTest() {
    MessageData message{};
    message.kind = Message::Npc;
    message.guest = 11;
    message.host = 17;
    message.serial = 1;
    message.npcCount = 1;
    auto& npc = message.npcs[0];
    npc.id = npc.pose.id = 42;
    npc.model = Characters[0].model;
    npc.variation = Characters[0].outfit;
    npc.healthPermille = 750;
    npc.pose.rotation = packRotation({0.f, 0.f, 0.f, 1.f}).value();
    if (!quantizePosition({-125.5f, 4.f, 99.25f}, npc.pose.cell, npc.pose.positionCm))
        return false;
    const auto packet = encode(message);
    const auto decoded = packet ? decode(packet->view()) : std::nullopt;
    if (!decoded || decoded->npcCount != 1 ||
        decoded->npcs[0].id != npc.id || decoded->npcs[0].model != npc.model ||
        decoded->npcs[0].healthPermille != npc.healthPermille ||
        decoded->npcs[0].pose.positionCm != npc.pose.positionCm) return false;
    npc.flags = 0x80;
    if (encode(message)) return false;
    npc.flags = 0;
    message.npcCount = 2;
    message.npcs[1] = npc;
    if (encode(message)) return false;
    message.npcCount = 1;
    message.serial = 0;
    return !encode(message);
}

bool propCodecTest() {
    MessageData message{};
    message.kind = Message::Prop;
    message.guest = 11;
    message.host = 17;
    message.serial = 1;
    message.propCount = 1;
    auto& prop = message.props[0];
    prop.id = 47;
    prop.model[0] = 'x';
    prop.origin = {-125.5f, 4.f, 99.25f};
    prop.position = {-124.5f, 4.f, 99.25f};
    prop.orientation = {0.f, 90.f, 0.f};
    prop.flags = 1;
    const auto packet = encode(message);
    const auto decoded = packet ? decode(packet->view()) : std::nullopt;
    if (!decoded || decoded->propCount != 1 || decoded->props[0].id != prop.id ||
        decoded->props[0].model != prop.model || decoded->props[0].origin != prop.origin ||
        decoded->props[0].position != prop.position ||
        decoded->props[0].orientation != prop.orientation ||
        decoded->props[0].flags != prop.flags)
        return false;
    prop.model.fill('x');
    return !encode(message);
}

int main() {
    if (!motionHistoryTest()) {
        std::cerr << "Motion history failed jitter, ordering, mount, teleport, or attachment checks\n";
        return 27;
    }
    if (!doorCodecTest()) {
        std::cerr << "Door message codec validation failed\n";
        return 28;
    }
    if (!npcCodecTest()) {
        std::cerr << "NPC message codec validation failed\n";
        return 31;
    }
    if (!propCodecTest()) {
        std::cerr << "Prop message codec validation failed\n";
        return 32;
    }

    UdpSession host, guest, extra;
    u16 port = 27015;
    for (; port < 27115; ++port) if (host.open(Mode::Host, "127.0.0.1", port)) break;
    if (port == 27115 || !guest.open(Mode::Guest, "127.0.0.1", port) ||
        !extra.open(Mode::Guest, "127.0.0.1", port)) {
        std::cerr << "Winsock start failed " << host.error() << ' ' << guest.error() << '\n';
        return 1;
    }

    auto first = player(1, Characters[0].model, Characters[0].outfit, 4);
    auto second = player(2, Characters[2].model, Characters[2].outfit, 8);
    second.activity = Crouched | Drawn;
    u64 t = 100;
    for (unsigned i = 0; i < 80; ++i, t += 33) {
        guest.poll(t, second);
        host.poll(t, first);
        if (host.connected() && guest.connected()) extra.poll(t, second);
        guest.poll(t, second);
        if (host.remote() && guest.remote() && i > 12) break;
        Sleep(1);
    }
    if (!host.connected() || !guest.connected() || extra.connected() ||
        !host.remote() || !guest.remote() ||
        host.remote()->model != second.model || guest.remote()->model != first.model ||
        host.remote()->weapon != second.weapon || guest.remote()->weapon != first.weapon) {
        std::cerr << "UDP handshake or first ped/weapon exchange failed\n";
        return 2;
    }
    // Every datagram carries three snapshots, so the first one received after
    // a quiet spell still has history to interpolate from.
    if (host.batch().size() < 2) {
        std::cerr << "Snapshot redundancy missing (" << host.batch().size() << " samples)\n";
        return 9;
    }
    host.takeReceived();
    const u64 burstStart = t + 1000;
    for (unsigned i = 0; i < 100; ++i) {
        ++second.pose.positionCm[0];
        guest.poll(burstStart + i, second);
    }
    host.poll(burstStart + 101, first);
    const auto burst = host.takeReceived();
    if (burst.size() < 2 || burst.size() > 3) {
        std::cerr << "Socket burst lost accepted samples: " << burst.size() << '\n';
        return 16;
    }
    for (std::size_t i = 1; i < burst.size(); ++i) {
        if (burst[i].sample.tick - burst[i - 1].sample.tick != 1) {
            std::cerr << "Socket burst did not preserve consecutive sender ticks\n";
            return 17;
        }
    }
    t = burstStart + 136;

    for (u16 i = 0; i < Characters.size(); ++i, t += 66) {
        second.model = static_cast<i16>(Characters[i].model);
        second.variation = static_cast<i16>(Characters[i].outfit);
        second.activity = i % 2 ? Crouched : u16(Drawn);
        second.pose.positionCm[0] += 1;
        guest.poll(t, second);
        host.poll(t + 33, first);
        if (!host.remote() || host.remote()->model != Characters[i].model ||
            host.remote()->variation != Characters[i].outfit ||
            host.remote()->activity != second.activity ||
            host.remote()->pose.positionCm != second.pose.positionCm ||
            !(host.remote()->pose.flags & Aiming)) {
            std::cerr << "UDP ped cycle or pose update failed at " << i << '\n';
            return 3;
        }
    }
    // At most one whole tick of prediction during late delivery.
    const auto tick = host.playoutTick(t + 33);
    if (!tick || newer(tick, host.latestTick() + 1) || host.playoutFraction(t + 33) >= 1.f) {
        std::cerr << "Playout clock out of range: tick " << tick << " latest " << host.latestTick() << '\n';
        return 10;
    }

    // Host world state: the joiner receives the clock and weather the host published.
    WorldState published{};
    published.timeOfDay = 43200;
    published.weather = 3;
    host.submitWorld(published);
    for (unsigned i = 0; i < 40 && !guest.world(); ++i, t += 33) {
        host.poll(t, first);
        guest.poll(t, second);
        Sleep(1);
    }
    if (!guest.world() || guest.world()->timeOfDay != published.timeOfDay ||
        guest.world()->weather != published.weather) {
        std::cerr << "World state not relayed\n";
        return 15;
    }

    DoorDelta door{0, {-2170.f, 23.f, 2592.f}, true, true};
    if (!guest.queueDoor(door)) return 29;
    bool doorDelivered{};
    for (unsigned i = 0; i < 40 && !doorDelivered; ++i, t += 33) {
        guest.poll(t, second);
        host.poll(t, first);
        for (const auto& received : host.takeDoors())
            if (received.probe == door.probe && received.locked && received.open)
                doorDelivered = true;
        Sleep(1);
    }
    if (!doorDelivered) {
        std::cerr << "Door state not delivered\n";
        return 30;
    }

    // Reliable events: queued on one side, delivered and acknowledged by the other.
    if (!guest.queueEvent(EventKind::ShotFired, 12, 0)) return 11;
    bool delivered{};
    for (unsigned i = 0; i < 40 && !delivered; ++i, t += 33) {
        guest.poll(t, second);
        host.poll(t, first);
        for (const auto& event : host.takeEvents())
            if (event.kind == EventKind::ShotFired && event.first == 12) delivered = true;
        Sleep(1);
    }
    if (!delivered) {
        std::cerr << "Reliable event not delivered\n";
        return 12;
    }
    for (unsigned i = 0; i < 4; ++i, t += 33) { guest.poll(t, second); host.poll(t, first); }
    if (guest.pendingEvents()) {
        std::cerr << "Event not acknowledged by the peer\n";
        return 13;
    }

    if (!guest.queueEvent(EventKind::Damage, 725, 0)) return 21;
    bool damageDelivered{};
    for (unsigned i = 0; i < 40 && !damageDelivered; ++i, t += 33) {
        guest.poll(t, second);
        host.poll(t, first);
        for (const auto& event : host.takeEvents())
            if (event.kind == EventKind::Damage && event.first == 725) damageDelivered = true;
        Sleep(1);
    }
    if (!damageDelivered) {
        std::cerr << "Damage event not delivered\n";
        return 22;
    }
    for (unsigned i = 0; i < 4; ++i, t += 33) { guest.poll(t, second); host.poll(t, first); }
    if (guest.pendingEvents()) return 23;

    if (!guest.queueEvent(EventKind::Health, 725, 0)) return 24;
    bool healthDelivered{};
    for (unsigned i = 0; i < 40 && !healthDelivered; ++i, t += 33) {
        guest.poll(t, second);
        host.poll(t, first);
        for (const auto& event : host.takeEvents())
            if (event.kind == EventKind::Health && event.first == 725) healthDelivered = true;
        Sleep(1);
    }
    if (!healthDelivered) {
        std::cerr << "Health event not delivered\n";
        return 25;
    }
    for (unsigned i = 0; i < 4; ++i, t += 33) { guest.poll(t, second); host.poll(t, first); }
    if (guest.pendingEvents()) return 26;

    // Reject malformed tags before they can select a native actor enum.
    auto invalid = encode({Message::Hello, 1, 0, 0, 0, {}, 0, {}}).value();
    invalid.bytes[4] = Version - 1; // wrong protocol version
    if (decode(invalid.view()) || decode(invalid.view().first(12))) return 4;
    MessageData wild{};
    wild.kind = Message::State;
    wild.guest = 7;
    wild.host = 9;
    wild.count = 1;
    wild.samples[0] = second;
    wild.samples[0].model = 3000; // unknown ped, must never reach the wire
    if (encode(wild)) return 14;
    wild.count = 2;
    wild.samples[0] = second;
    wild.samples[1] = second;
    wild.samples[0].tick = 8;
    wild.samples[1].tick = 7;
    if (encode(wild)) {
        std::cerr << "Out-of-order snapshots were encoded\n";
        return 18;
    }
    MessageData ordered{};
    ordered.kind = Message::State;
    ordered.guest = 7;
    ordered.host = 9;
    ordered.count = 2;
    ordered.samples[0] = second;
    ordered.samples[0].tick = 7;
    ordered.samples[1] = second;
    ordered.samples[1].tick = 8;
    auto reordered = encode(ordered);
    if (!reordered) return 19;
    reordered->bytes[LiveHeaderBytes + 1] = 8;
    reordered->bytes[LiveHeaderBytes + 1 + StampedSampleBytes] = 7;
    if (decode(reordered->view())) {
        std::cerr << "Out-of-order packet was accepted\n";
        return 20;
    }
    guest.close();
    host.poll(t + 6000, first);
    if (host.connected() || host.remote()) return 5;
    host.close();
    if (!guest.open(Mode::Guest, "127.0.0.1", port)) return 6;
    guest.poll(t, second);
    guest.poll(t + ConnectTimeoutMs - 1, second);
    if (guest.timedOut() || guest.mode() != Mode::Guest) return 7;
    guest.poll(t + ConnectTimeoutMs, second);
    if (!guest.timedOut() || guest.mode() != Mode::Offline || guest.connected()) return 8;
    std::cout << "Winsock loopback passed: cadence, burst drain, ordering, ped/mount sync, playout, world, doors, events\n";
}
