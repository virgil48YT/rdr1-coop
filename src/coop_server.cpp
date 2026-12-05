#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
#include <bcrypt.h>
#include "coop_live.hpp"
#include <iostream>
#include <numbers>
#include <string>

namespace {
using namespace coop;
using namespace coop::live;

struct Peer {
    sockaddr_in address{};
    u64 guest{}, challenge{}, lastSeen{}, poseAt{}, nextStateSend{}, senderTimeMs{};
    u32 inbound{};
    bool confirmed{};
    std::optional<Sample> pose;
    std::deque<ReceivedSample> pending;
};

struct TestPatrol {
    Vec center;
    float angle;
    u64 startedAt;
    u16 character;
};

bool same(const sockaddr_in& a, const sockaddr_in& b) {
    return a.sin_addr.s_addr == b.sin_addr.s_addr && a.sin_port == b.sin_port;
}

u64 challenge() {
    u64 seed{};
    if (BCryptGenRandom(nullptr, reinterpret_cast<PUCHAR>(&seed), sizeof(seed),
                       BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0) return 0;
    return seed;
}

std::optional<Sample> testPartner(const Sample& source, std::optional<TestPatrol>& patrol, u64 now) {
    constexpr float radians = std::numbers::pi_v<float> / 180.f;
    if (!patrol) {
        const auto& pose = source.pose;
        Vec center{};
        for (unsigned i = 0; i < 3; ++i)
            center[i] = pose.cell[i] * 32.f + pose.positionCm[i] * 0.01f;
        const auto angle = pose.aimYaw * 0.01f * radians;
        center[0] += std::cos(angle) * 3.7f;
        center[2] += std::sin(angle) * 3.7f;
        patrol = TestPatrol{center, angle, now, static_cast<u16>(source.character == 3 ? 2 : 3)};
    }

    auto pos = patrol->center;
    const float phase = ((now - patrol->startedAt) % 8000) * (2.f * std::numbers::pi_v<float> / 8000.f);
    const float x = -std::sin(patrol->angle), z = std::cos(patrol->angle);
    const float offset = 1.3f * std::sin(phase);
    pos[0] += x * offset;
    pos[2] += z * offset;
    Sample bot{};
    if (!quantizePosition(pos, bot.pose.cell, bot.pose.positionCm)) return {};
    const float speedCms = 1.3f * (2.f * std::numbers::pi_v<float> / 8.f) * 100.f * std::cos(phase);
    bot.pose.velocityCms = {static_cast<i16>(std::lround(x * speedCms)), 0,
                            static_cast<i16>(std::lround(z * speedCms))};
    bot.pose.rotation = packRotation({0.f, 0.f, 0.f, 1.f}).value();
    bot.pose.id = 1;
    bot.pose.flags = TestPartner;
    bot.character = patrol->character;
    bot.weapon = NoWeapon;
    return bot;
}

class Server {
public:
    ~Server() {
        if (socket_ != INVALID_SOCKET) closesocket(socket_);
        if (started_) WSACleanup();
    }
    bool open(const char* ip, u16 port, bool solo) {
        solo_ = solo;
        WSADATA data{};
        error_ = WSAStartup(MAKEWORD(2, 2), &data);
        if (error_) return false;
        started_ = true;
        if (!validSessionAddress(ip) || (solo && std::string_view(ip) != "127.0.0.1")) {
            error_ = WSAEINVAL;
            return false;
        }
        sockaddr_in bindTo{};
        bindTo.sin_family = AF_INET;
        bindTo.sin_port = htons(port);
        InetPtonA(AF_INET, ip, &bindTo.sin_addr);
        socket_ = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (socket_ == INVALID_SOCKET) {
            error_ = WSAGetLastError();
            return false;
        }
        const BOOL exclusive = TRUE;
        u_long nonBlocking = 1;
        if (setsockopt(socket_, SOL_SOCKET, SO_EXCLUSIVEADDRUSE,
                       reinterpret_cast<const char*>(&exclusive), sizeof(exclusive)) ||
            ioctlsocket(socket_, FIONBIO, &nonBlocking) ||
            bind(socket_, reinterpret_cast<const sockaddr*>(&bindTo), sizeof(bindTo))) {
            error_ = WSAGetLastError();
            return false;
        }
        int bytes = sizeof(bindTo);
        if (getsockname(socket_, reinterpret_cast<sockaddr*>(&bindTo), &bytes)) {
            error_ = WSAGetLastError();
            return false;
        }
        port_ = ntohs(bindTo.sin_port);
        return true;
    }
    u16 port() const { return port_; }
    int error() const { return error_; }

    void tick(u64 now) {
        for (auto& peer : peers_) {
            if (peer.guest && now - peer.lastSeen > 5000) {
                if (peer.confirmed) std::cout << "Player disconnected.\n";
                peer = {};
                if (solo_) patrol_.reset();
            }
        }
        for (;;) {
            std::array<u8, 128> bytes{};
            sockaddr_in from{};
            int addressSize = sizeof(from);
            const auto used = recvfrom(socket_, reinterpret_cast<char*>(bytes.data()),
                static_cast<int>(bytes.size()), 0, reinterpret_cast<sockaddr*>(&from), &addressSize);
            if (used == SOCKET_ERROR) {
                const auto code = WSAGetLastError();
                if (code == WSAECONNRESET || code == WSAEMSGSIZE) continue;
                break;
            }
            if (from.sin_family != AF_INET) continue;
            const auto data = decode({bytes.data(), static_cast<std::size_t>(used)});
            if (data) incoming(from, *data, now);
        }
        for (std::size_t i = 0; i < peers_.size(); ++i) {
            auto& peer = peers_[i];
            if (!peer.confirmed) continue;
            const auto& other = peers_[1 - i];
            const auto fresh = [now](const Peer& p) {
                return p.confirmed && p.pose && now - p.poseAt < 950;
            };
            if (solo_) {
                if (!fresh(peer) || now < peer.nextStateSend) continue;
                auto outgoing = testPartner(*peer.pose, patrol_, now);
                if (!outgoing) continue;
                outgoing->pose.id = 1;
                send(peer, {Message::State, peer.guest, peer.challenge,
                            static_cast<u32>(now / StateSendIntervalMs),
                            outgoing->character, outgoing, now});
                peer.nextStateSend = now + StateSendIntervalMs;
            } else {
                while (!other.pending.empty()) {
                    auto received = std::move(other.pending.front());
                    other.pending.pop_front();
                    received.sample.pose.id = 1;
                    send(peer, {Message::State, peer.guest, peer.challenge, received.serial,
                                received.sample.character, received.sample, received.senderTimeMs});
                }
            }
            if (now >= nextHeartbeat_) {
                send(peer, {Message::Spawn, peer.guest, peer.challenge, 0, NoCharacter, {}});
            }
        }
        if (now >= nextHeartbeat_) nextHeartbeat_ = now + 250;
    }

private:
    void incoming(const sockaddr_in& from, const MessageData& data, u64 now) {
        Peer* peer{};
        Peer* seat{};
        for (std::size_t i = 0; i < (solo_ ? 1u : peers_.size()); ++i) {
            auto& candidate = peers_[i];
            if (candidate.guest == data.guest && same(candidate.address, from)) peer = &candidate;
            if (!candidate.guest && !seat) seat = &candidate;
        }
        if (data.kind == Message::Hello) {
            if (!peer && seat) {
                const auto nonce = challenge();
                if (!nonce) return;
                *seat = {};
                seat->address = from;
                seat->guest = data.guest;
                seat->challenge = nonce;
                seat->lastSeen = now;
                peer = seat;
            }
            if (peer) {
                if (peer->confirmed) peer->lastSeen = now;
                send(*peer, {Message::Welcome, peer->guest, peer->challenge, 0, NoCharacter, {}});
            }
            return;
        }
        if (!peer || data.host != peer->challenge) return;
        if (data.kind == Message::Spawn || (data.kind == Message::State && data.sample &&
            data.sample->pose.id == 2 && (!peer->pose || newer(data.serial, peer->inbound)))) {
            if (!peer->confirmed) {
                char address[INET_ADDRSTRLEN]{};
                InetNtopA(AF_INET, &peer->address.sin_addr, address, sizeof(address));
                std::cout << "Player joined from " << address << ".\n";
            }
            peer->confirmed = true;
            peer->lastSeen = now;
            if (data.sample) {
                peer->pose = data.sample;
                peer->pose->pose.flags &= static_cast<u16>(~TestPartner);
                peer->poseAt = now;
                peer->inbound = data.serial;
                peer->senderTimeMs = data.senderTimeMs;
                if (!solo_)
                    peer->pending.push_back({data.serial, data.senderTimeMs, now, *peer->pose});
            }
        }
    }

    void send(const Peer& peer, const MessageData& message) {
        if (const auto bytes = encode(message))
            sendto(socket_, reinterpret_cast<const char*>(bytes->bytes.data()),
                   static_cast<int>(bytes->size), 0,
                   reinterpret_cast<const sockaddr*>(&peer.address), sizeof(peer.address));
    }

    SOCKET socket_{INVALID_SOCKET};
    bool started_{}, solo_{};
    u16 port_{};
    int error_{};
    u64 nextHeartbeat_{};
    std::array<Peer, 2> peers_{};
    std::optional<TestPatrol> patrol_;
};

int test(bool solo) {
    Server server;
    UdpSession first, second;
    if (!server.open("127.0.0.1", 0, solo) ||
        !first.open(Mode::Guest, "127.0.0.1", server.port()) ||
        !second.open(Mode::Guest, "127.0.0.1", server.port())) return 1;
    Sample left{}, right{};
    left.character = 2;
    left.weapon = 8;
    left.pose.id = 2;
    left.pose.rotation = packRotation({0.f, 0.f, 0.f, 1.f}).value();
    quantizePosition({-2171.f, 23.f, 2592.f}, left.pose.cell, left.pose.positionCm);
    left.pose.flags = TestPartner; // Flags from real players must never impersonate a test actor.
    right = left;
    right.character = 5;
    right.weapon = 4;
    for (u64 now = 0; now < 3000; now += 33) {
        if (solo && now >= 1500) {
            left.pose.aimYaw = 18000;
            left.character = 3;
            quantizePosition({-2164.f, 23.f, 2592.f}, left.pose.cell, left.pose.positionCm);
        }
        first.poll(now, left);
        second.poll(now, right);
        server.tick(now);
        Sleep(1);
    }
    if (!first.remote() || first.remote()->pose.id != 1) return 2;
    const auto& received = *first.remote();
    if (solo) {
        const auto x = received.pose.cell[0] * 32.f + received.pose.positionCm[0] * 0.01f;
        if (second.connected() || received.character != 3 || !(received.pose.flags & TestPartner) ||
            std::abs(x - (-2167.3f)) > 0.025f) return 3;
    } else {
        if (!second.remote() || received.character != right.character || received.weapon != right.weapon ||
            (received.pose.flags & TestPartner) || second.remote()->character != left.character ||
            second.remote()->weapon != left.weapon) return 4;
    }
    return 0;
}
}

int main(int argc, char** argv) {
    if (argc == 2 && std::string_view(argv[1]) == "--self-test") {
        if (!validSessionAddress("26.1.2.3") || !validSessionAddress("192.168.1.50") ||
            validSessionAddress("26.1.2.999") || validSessionAddress("0.0.0.0")) return 5;
        const int relay = test(false);
        const int solo = test(true);
        if (relay || solo) std::cerr << "Relay test " << relay << ", solo test " << solo << '\n';
        return relay || solo ? 1 : 0;
    }

    int lastFailure = 0;
    for (;;) {
        std::cout << "RDRCoop Server\n"
                     "1  Solo test partner (one game on this PC)\n"
                     "2  Multiplayer (two games on LAN or Radmin VPN)\n"
                     "Q  Quit\n"
                     "Choose [1/2/Q]: " << std::flush;
        std::string choice;
        if (!std::getline(std::cin, choice)) return lastFailure;
        if (choice == "q" || choice == "Q") return 0;
        if (choice != "1" && choice != "2") {
            std::cerr << "Enter 1, 2, or Q.\n\n";
            continue;
        }
        const bool solo = choice == "1";
        std::string address = "127.0.0.1";
        if (!solo) {
            std::cout << "Enter this PC's LAN or Radmin IPv4 address [127.0.0.1]: " << std::flush;
            std::string input;
            if (!std::getline(std::cin, input)) return lastFailure;
            if (!input.empty()) address = input;
        }

        Server server;
        if (!server.open(address.c_str(), Port, solo)) {
            std::cerr << "Could not listen on " << address << ':' << Port << " (Winsock "
                      << server.error() << ").\n";
            if (server.error() == WSAEADDRINUSE || server.error() == WSAEACCES)
                std::cerr << "UDP port " << Port << " may already be in use. Close the other "
                             "RDRCoop server if you started one, then retry.\n\n";
            else
                std::cerr << "Check that the IPv4 address is assigned to this PC, then retry.\n\n";
            lastFailure = 2;
            continue;
        }
        std::cout << "Listening on " << address << ':' << server.port()
                  << (solo ? " | Solo test partner\n" : " | Waiting for two players\n")
                  << "Open RDR yourself. F9 > Server IP > Join. Ctrl+C stops the server.\n" << std::flush;
        for (;;) {
            server.tick(GetTickCount64());
            Sleep(33);
        }
    }
}
