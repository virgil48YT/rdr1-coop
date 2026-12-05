#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include "coop_live.hpp"
#include <iostream>

using namespace coop;
using namespace coop::live;

Sample player(Entity id, u16 index, i16 weapon) {
    Sample sample{};
    sample.character = index;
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

    auto first = player(1, 2, 4), second = player(2, 3, 8);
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
        host.remote()->character != second.character || guest.remote()->character != first.character ||
        host.remote()->weapon != second.weapon || guest.remote()->weapon != first.weapon) {
        std::cerr << "UDP handshake or first appearance/weapon exchange failed\n";
        return 2;
    }
    for (u16 i = 0; i < Characters.size(); ++i, t += 66) {
        second.character = i;
        second.pose.positionCm[0] += 1;
        guest.poll(t, second);
        host.poll(t + 33, first);
        if (!host.remote() || host.remote()->character != i ||
            host.remote()->pose.positionCm != second.pose.positionCm ||
            !(host.remote()->pose.flags & Aiming)) {
            std::cerr << "UDP character cycle or pose update failed at " << i << '\n';
            return 3;
        }
    }

    // Reject malformed tags before they can select a native actor enum.
    auto invalid = encode({Message::Hello, 1, 0, 0, 64000, {}}).value();
    if (decode(invalid.view()) || decode(invalid.view().first(12))) return 4;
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
    std::cout << "Winsock loopback passed: two peers, appearance, pose, weapon, and join timeout\n";
}
