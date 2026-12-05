#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include "coop_live.hpp"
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

int main() {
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
    // The playout clock must land inside the data we actually have.
    const auto tick = host.playoutTick(t + 33);
    if (!tick || tick > host.latestTick() || host.playoutFraction(t + 33) >= 1.f) {
        std::cerr << "Playout clock out of range: tick " << tick << " latest " << host.latestTick() << '\n';
        return 10;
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

    // Reject malformed tags before they can select a native actor enum.
    auto invalid = encode({Message::Hello, 1, 0, 0, 0, {}, 0, {}}).value();
    invalid.bytes[4] = 9; // wrong protocol version
    if (decode(invalid.view()) || decode(invalid.view().first(12))) return 4;
    MessageData wild{};
    wild.kind = Message::State;
    wild.guest = 7;
    wild.host = 9;
    wild.count = 1;
    wild.samples[0] = second;
    wild.samples[0].model = 3000; // unknown ped, must never reach the wire
    if (encode(wild)) return 14;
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
    std::cout << "Winsock loopback passed: ped, variation, activity, redundancy, playout, events\n";
}
