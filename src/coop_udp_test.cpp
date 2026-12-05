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

bool motionChecks() {
    auto sample = player(2, 3, 8);
    ReceivedSamples received;
    if (!received.push(10, 1000, 1050, sample) ||
        received.push(9, 967, 1051, sample) ||
        !received.push(11, 1033, 1052, sample)) return false;
    const auto ordered = received.drain();
    if (ordered.size() != 2 || ordered[0].serial != 10 || ordered[1].serial != 11)
        return false;

    RemoteClock clock;
    MotionHistory history;
    std::array<double, 16> mapped{};
    for (unsigned i = 0; i < mapped.size(); ++i) {
        const auto senderTime = 5000u + i * 33u;
        const auto jitter = static_cast<int>(i % 3) * 5 - 5;
        const auto receiveTime = static_cast<u64>(static_cast<int>(senderTime + 250u) + jitter);
        clock.observe(senderTime, receiveTime);
        mapped[i] = clock.map(senderTime);
        auto point = player(2, 3, 8);
        if (!quantizePosition({-2171.f + i * 0.1f, 23.f, 2592.f},
                              point.pose.cell, point.pose.positionCm)) return false;
        point.pose.velocityCms[0] = 300;
        if (i % 5 != 0 && !history.push(mapped[i], point.pose)) return false;
    }

    const auto middle = history.sample((mapped[7] + mapped[9]) * 0.5, 125.0);
    if (!middle || std::abs(middle->position[0] - (-2170.2f)) > 0.02f) return false;

    const auto latest = mapped[14];
    const auto extrapolated = history.sample(latest + 100.0, 125.0);
    if (!extrapolated || std::abs(extrapolated->position[0] - (-2169.3f)) > 0.02f ||
        history.sample(latest + 126.0, 125.0)) return false;

    const auto oldTime = mapped[7];
    auto teleported = player(2, 3, 8);
    if (!quantizePosition({-2000.f, 23.f, 2592.f}, teleported.pose.cell,
                          teleported.pose.positionCm) ||
        !history.push(latest + 133.0, teleported.pose) || history.size() != 1 ||
        history.sample(oldTime, 125.0)) return false;
    teleported.pose.attachmentRevision = 1;
    if (!history.push(latest + 166.0, teleported.pose) || history.size() != 1)
        return false;
    return true;
}

int main() {
    if (!motionChecks()) {
        std::cerr << "Motion history, timing, ordering, or discontinuity checks failed\n";
        return 9;
    }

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

    const auto sentBefore = guest.sentSerial();
    const auto cadenceStart = t;
    for (unsigned i = 0; i < 200; ++i) {
        const auto now = cadenceStart + i * 5;
        guest.poll(now, second);
        host.poll(now, first);
    }
    const auto sentDuringPolls = guest.sentSerial() - sentBefore;
    if (sentDuringPolls < 28 || sentDuringPolls > 32) {
        std::cerr << "State send cadence followed poll rate: " << sentDuringPolls
                  << " sends in one second\n";
        return 10;
    }
    t = cadenceStart + 1000;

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

    host.takeReceived();
    constexpr unsigned BurstSize = 60;
    for (unsigned i = 0; i < BurstSize; ++i) {
        t += StateSendIntervalMs;
        second.pose.positionCm[0] = static_cast<i16>(second.pose.positionCm[0] + 5);
        guest.poll(t, second);
    }
    host.poll(t + 1, first);
    const auto burst = host.takeReceived();
    if (burst.size() != BurstSize) {
        std::cerr << "UDP burst lost accepted samples: " << burst.size()
                  << " of " << BurstSize << '\n';
        return 11;
    }
    MotionHistory burstHistory;
    RemoteClock burstClock;
    if (!burst.empty())
        burstClock.observe(burst.back().senderTimeMs, burst.back().receivedAt);
    for (const auto& entry : burst)
        if (!burstHistory.push(burstClock.map(entry.senderTimeMs),
                               entry.sample.pose)) return 12;
    if (burstHistory.size() != BurstSize) return 13;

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
