#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
#include <bcrypt.h>
#include "coop_live.hpp"
#include <charconv>
#include <iostream>
#include <numbers>
#include <string>

namespace {
using namespace coop;
using namespace coop::live;

struct Peer {
    sockaddr_in address{};
    u64 guest{}, challenge{}, lastSeen{}, poseAt{};
    u32 outbound{}, stream{};
    bool confirmed{}, hasState{};
    Sample latest{};
    std::optional<WorldState> world;
    u64 worldAt{}, worldSentAt{};
};

struct TestPatrol {
    Vec center;
    float angle;
    u64 startedAt;
    i16 model, variation;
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

std::optional<Sample> testPartner(const Sample& source, std::optional<TestPatrol>& patrol,
                                  u64 now, u32 tick) {
    constexpr float radians = std::numbers::pi_v<float> / 180.f;
    if (!patrol) {
        const auto& pose = source.pose;
        Vec center{};
        for (unsigned i = 0; i < 3; ++i)
            center[i] = pose.cell[i] * 32.f + pose.positionCm[i] * 0.01f;
        const auto angle = pose.aimYaw * 0.01f * radians;
        center[0] += std::cos(angle) * 3.7f;
        center[2] += std::sin(angle) * 3.7f;
        const auto index = source.model == 551 ? 3u : 2u;
        patrol = TestPatrol{center, angle, now, static_cast<i16>(Characters[index].model),
                            static_cast<i16>(Characters[index].outfit)};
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
    bot.tick = tick;
    bot.model = patrol->model;
    bot.variation = patrol->variation;
    bot.weapon = NoWeapon;
    return bot;
}

class Server {
public:
    ~Server() {
        if (socket_ != INVALID_SOCKET) closesocket(socket_);
        if (started_) WSACleanup();
    }
    bool open(const char* ip, u16 port, bool solo, bool verbose = true) {
        solo_ = solo;
        verbose_ = verbose;
        WSADATA data{};
        error_ = WSAStartup(MAKEWORD(2, 2), &data);
        if (error_) return false;
        started_ = true;
        const bool bindAll = ip && std::string_view(ip) == "0.0.0.0";
        if (!ip || (solo && (bindAll || std::string_view(ip) != "127.0.0.1")) ||
            (!solo && !bindAll && !validSessionAddress(ip))) {
            error_ = WSAEINVAL;
            return false;
        }
        sockaddr_in bindTo{};
        bindTo.sin_family = AF_INET;
        bindTo.sin_port = htons(port);
        if (bindAll) bindTo.sin_addr.s_addr = htonl(INADDR_ANY);
        else InetPtonA(AF_INET, ip, &bindTo.sin_addr);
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
        now_ = GetTickCount64();
        return true;
    }
    u16 port() const { return port_; }
    int error() const { return error_; }

    void run() {
        for (;;) {
            tick(GetTickCount64());
            // Wake on the first datagram, even between housekeeping ticks.
            fd_set readable{};
            FD_SET(socket_, &readable);
            timeval timeout{0, 33000};
            if (select(0, &readable, nullptr, nullptr, &timeout) == SOCKET_ERROR)
                Sleep(1);
        }
    }

    void tick(u64 now) {
        now_ = now;
        for (auto& peer : peers_) {
            if (peer.guest && now - peer.lastSeen > 5000) {
                if (peer.confirmed) std::cout << "Player disconnected." << std::endl;
                retire(peer);
                if (solo_) patrol_.reset();
            }
        }
        for (unsigned budget = 1024; budget; --budget) {
            std::array<u8, 512> bytes{};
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
            if (!data) continue;
            ++received_;
            inbound_ += used;
            incoming(from, *data, now);
        }
        for (std::size_t i = 0; i < peers_.size(); ++i) {
            auto& peer = peers_[i];
            if (solo_ && peer.confirmed && peer.hasState && now - peer.poseAt < 950 &&
                now >= nextSoloAt_) {
                nextSoloAt_ = now + StateSendIntervalMs;
                const auto bot = testPartner(peer.latest, patrol_, now, ++soloTick_);
                if (bot) forward(peer, {bot->pose.id, *bot});
            }
            if (!solo_ && i == 1 && peer.confirmed) {
                const auto& host = peers_[0];
                if (!host.world || now < host.worldAt || now - host.worldAt >= 3000 ||
                    now < peer.worldSentAt) continue;
                // Only the first joined player is the world host, so its clock
                // and weather are the ones that get relayed.
                peer.worldSentAt = now + 500;
                MessageData world{};
                world.kind = Message::World;
                world.guest = peer.guest;
                world.host = peer.challenge;
                world.world = *host.world;
                send(peer, world);
            }
        }
        if (verbose_ && now >= nextStats_) {
            nextStats_ = now + 5000;
            report();
        }
    }

    unsigned peers() const {
        unsigned count{};
        for (const auto& peer : peers_) count += peer.confirmed ? 1u : 0u;
        return count;
    }

private:
    void relayState(Peer& source, const MessageData& data) {
        const auto sourceIndex = static_cast<std::size_t>(&source - peers_.data());
        auto& target = peers_[1 - sourceIndex];
        if (!target.confirmed || target.guest == source.guest) return;
        MessageData state{};
        state.kind = Message::State;
        state.guest = target.guest;
        state.host = target.challenge;
        state.serial = ++target.outbound;
        state.ackEvent = data.ackEvent;
        state.delivery = data.delivery;
        state.count = data.count;
        for (u8 i = 0; i < data.count; ++i) {
            state.samples[i] = data.samples[i];
            state.samples[i].pose.id = 1;
            state.samples[i].mountPose.id = 1;
            state.samples[i].pose.flags &= static_cast<u16>(~TestPartner);
        }
        send(target, state);
    }

    void forward(Peer& peer, const std::pair<Entity, Sample>& bot) {
        MessageData state{};
        state.kind = Message::State;
        state.guest = peer.guest;
        state.host = peer.challenge;
        state.serial = ++peer.outbound;
        state.count = 1;
        state.samples[0] = bot.second;
        state.samples[0].pose.id = 1;
        send(peer, state);
    }

    void report() {
        std::cout << "peers " << peers() << " | in " << received_ << " pkts / " << inbound_
                  << " B | out " << sent_ << " pkts / " << outbound_ << " B" << std::endl;
    }

    // A replacement partner restarts all counters, including snapshot ticks.
    // Invalidate packets still in flight in both directions for the survivor.
    void retire(Peer& peer) {
        if (peer.confirmed && !solo_) {
            auto& survivor = peers_[&peer == peers_.data() ? 1 : 0];
            if (survivor.confirmed) {
                ++survivor.stream;
                survivor.hasState = false;
                send(survivor, {Message::Heartbeat, survivor.guest, survivor.challenge});
            }
        }
        peer = {};
    }

    void incoming(const sockaddr_in& from, const MessageData& data, u64 now) {
        Peer* peer{};
        Peer* sameGuest{};
        Peer* sameAddress{};
        Peer* seat{};
        for (std::size_t i = 0; i < (solo_ ? 1u : peers_.size()); ++i) {
            auto& candidate = peers_[i];
            if (candidate.guest == data.guest) {
                sameGuest = &candidate;
                if (same(candidate.address, from)) peer = &candidate;
            }
            if (candidate.guest && same(candidate.address, from)) sameAddress = &candidate;
            if (!candidate.guest && !seat) seat = &candidate;
        }
        if (data.kind == Message::Hello) {
            if (!peer) {
                peer = sameGuest ? sameGuest : sameAddress ? sameAddress : seat;
                if (!peer) return;
                const auto nonce = challenge();
                if (!nonce) return;
                retire(*peer);
                peer->address = from;
                peer->guest = data.guest;
                peer->challenge = nonce;
                peer->lastSeen = now;
            }
            if (peer) {
                if (peer->confirmed) peer->lastSeen = now;
                const auto authority = peer == peers_.data() ? 1u : 0u;
                send(*peer, {Message::Welcome, peer->guest, peer->challenge, authority, 0, {}, 0, {}});
            }
            return;
        }
        if (!peer || !same(peer->address, from) || data.host != peer->challenge) return;
        if (data.stream != peer->stream) {
            if (data.kind == Message::Heartbeat)
                send(*peer, {Message::Heartbeat, peer->guest, peer->challenge});
            return;
        }
        if (data.kind == Message::Heartbeat) {
            peer->lastSeen = now;
            send(*peer, {Message::Heartbeat, peer->guest, peer->challenge, 0, 0, {}, 0, {}});
            return;
        }
        if (data.kind == Message::Spawn) {
            confirm(*peer, now);
            return;
        }
        if (data.kind == Message::World) {
            confirm(*peer, now);
            peer->world = data.world;
            peer->worldAt = now;
            return;
        }
        if (data.kind == Message::State) {
            if (!data.count) return;
            if (peer->hasState && !newer(data.samples[data.count - 1].tick, peer->latest.tick)) {
                peer->lastSeen = now;
                return;
            }
            confirm(*peer, now);
            peer->hasState = true;
            peer->latest = data.samples[data.count - 1];
            peer->latest.pose.flags &= static_cast<u16>(~TestPartner);
            peer->poseAt = now;
            relayState(*peer, data);
            return;
        }
        if (data.kind == Message::Event && data.event.kind == EventKind::ShotFired &&
            data.event.source && peer != peers_.data()) return;
        if (data.kind == Message::NpcHit && peer == peers_.data()) return;
        switch (data.kind) {
            case Message::Roster:
            case Message::Npc:
            case Message::Prop:
                if (peer != peers_.data()) return;
                break;
            case Message::Door:
            case Message::Chat:
            case Message::Event:
            case Message::NpcHit:
            case Message::PlayerName:
                break;
            default: return;
        }
        confirm(*peer, now);
        auto& target = peers_[peer == peers_.data() ? 1 : 0];
        if (!target.confirmed || target.guest == peer->guest) return;
        auto relay = data;
        relay.guest = target.guest;
        relay.host = target.challenge;
        send(target, relay);
    }

    void confirm(Peer& peer, u64 now) {
        if (!peer.confirmed) {
            char address[INET_ADDRSTRLEN]{};
            InetNtopA(AF_INET, &peer.address.sin_addr, address, sizeof(address));
            std::cout << "Player joined from " << address << "." << std::endl;
        }
        peer.confirmed = true;
        peer.lastSeen = now;
    }

    void send(const Peer& peer, MessageData message) {
        message.stream = peer.stream;
        const auto bytes = encode(message);
        if (!bytes) return;
        ++sent_;
        outbound_ += bytes->size;
        sendto(socket_, reinterpret_cast<const char*>(bytes->bytes.data()),
               static_cast<int>(bytes->size), 0,
               reinterpret_cast<const sockaddr*>(&peer.address), sizeof(peer.address));
    }

    SOCKET socket_{INVALID_SOCKET};
    bool started_{}, solo_{}, verbose_{true};
    u16 port_{};
    int error_{};
    u64 nextStats_{}, nextSoloAt_{}, now_{};
    u32 soloTick_{};
    u64 received_{}, inbound_{}, sent_{}, outbound_{};
    std::array<Peer, 2> peers_{};
    std::optional<TestPatrol> patrol_;
};

int test(bool solo) {
    Server server;
    UdpSession first, second;
    if (!server.open(solo ? "127.0.0.1" : "0.0.0.0", 0, solo) ||
        !first.open(Mode::Guest, "127.0.0.1", server.port()) ||
        !second.open(Mode::Guest, "127.0.0.1", server.port())) return 1;
    Sample left{}, right{};
    left.model = 551;
    left.variation = 0;
    left.weapon = 8;
    left.pose.id = 2;
    left.pose.rotation = packRotation({0.f, 0.f, 0.f, 1.f}).value();
    quantizePosition({-2171.f, 23.f, 2592.f}, left.pose.cell, left.pose.positionCm);
    left.pose.flags = TestPartner; // Flags from real players must never impersonate a test actor.
    right = left;
    right.model = 646;
    right.weapon = 4;
    if (!solo) {
        first.submitWorld({43200, 3});
        right.activity = Mounted;
        right.mountModel = 511;
        right.mountId = 431;
        right.mountHealth = 715;
        right.pose.attachmentRevision = 3;
        right.mountPose = right.pose;
        right.mountPose.attachmentRevision = 3;
        if (!quantizePosition({-2170.f, 23.f, 2592.f},
                              right.mountPose.cell, right.mountPose.positionCm)) return 7;
    }
    for (u64 now = 0; now < 3000; now += 33) {
        if (solo && now >= 1500) {
            left.pose.aimYaw = 18000;
            left.model = 558;
            quantizePosition({-2164.f, 23.f, 2592.f}, left.pose.cell, left.pose.positionCm);
        }
        first.poll(now, left);
        second.poll(now, right);
        const auto firstTick = first.sentTick();
        const auto secondTick = second.sentTick();
        server.tick(now);
        first.poll(now + 1, left);
        second.poll(now + 1, right);
        if (!solo) {
            if (first.sentTick() == firstTick && first.remote() &&
                first.remote()->tick != secondTick) return 5;
            if (second.sentTick() == secondTick && second.remote() &&
                second.remote()->tick != firstTick) return 6;
        }
        Sleep(1);
    }
    if (!first.remote() || first.remote()->pose.id != 1) return 2;
    const auto& received = *first.remote();
    if (solo) {
        const auto x = received.pose.cell[0] * 32.f + received.pose.positionCm[0] * 0.01f;
        if (second.connected() || received.model != Characters[3].model ||
            !(received.pose.flags & TestPartner) || std::abs(x - (-2167.3f)) > 0.025f) return 3;
    } else {
        if (!first.worldAuthority() || second.worldAuthority() || !second.remote() ||
            received.model != right.model || received.weapon != right.weapon ||
            (received.pose.flags & TestPartner) || !(received.activity & Mounted) ||
            received.mountHealth != 715 || received.mountId != 431 ||
            received.mountModel != right.mountModel || received.mountPose.id != 1 ||
            received.mountPose.positionCm != right.mountPose.positionCm ||
            second.remote()->model != left.model ||
            second.remote()->weapon != left.weapon || !second.world() ||
            second.world()->timeOfDay != 43200 || second.world()->weather != 3) return 4;
        DoorDelta door{1, {-18.f, 1.f, 7.f}, true, true};
        if (!second.queueDoor(door)) return 8;
        bool doorRelayed{};
        for (u64 now = 3000; now < 3600 && !doorRelayed; now += 33) {
            first.poll(now, left);
            second.poll(now, right);
            server.tick(now);
            for (const auto& receivedDoor : first.takeDoors())
                if (receivedDoor.probe == door.probe && receivedDoor.locked &&
                    receivedDoor.open) doorRelayed = true;
            Sleep(1);
        }
        if (!doorRelayed) return 9;
        NpcSnapshot npc{};
        npc.id = 0x1240;
        npc.model = static_cast<i16>(Characters[0].model);
        npc.healthPermille = 800;
        npc.weapon = 8;
        npc.flags = NpcHuman | NpcDrawn | NpcDrunk;
        npc.mountId = 0x3001;
        npc.pose.id = npc.id;
        npc.pose.rotation = packRotation({0.f, 0.f, 0.f, 1.f}).value();
        if (!quantizePosition({-17.f, 1.f, 8.f}, npc.pose.cell, npc.pose.positionCm)) return 10;
        auto horse = npc;
        horse.id = horse.pose.id = npc.mountId;
        horse.model = 511;
        horse.flags = 0;
        horse.weapon = NoWeapon;
        horse.mountId = 0;
        const std::array pair{horse, npc};
        first.submitNpcs(pair);
        bool npcRelayed{}, rosterRelayed{};
        for (u64 now = 3600; now < 4200 && (!npcRelayed || !rosterRelayed); now += 33) {
            first.poll(now, left);
            second.poll(now, right);
            server.tick(now);
            if (const auto roster = second.takeRoster())
                rosterRelayed = roster->count == 2 && roster->contains(npc.id) && roster->contains(horse.id);
            for (const auto& receivedNpc : second.takeNpcs())
                if (receivedNpc.sample.id == npc.id &&
                    receivedNpc.sample.mountId == horse.id && receivedNpc.sample.model == npc.model &&
                    receivedNpc.sample.healthPermille == npc.healthPermille &&
                    receivedNpc.sample.flags == npc.flags && receivedNpc.sample.tick &&
                    receivedNpc.sample.weapon == npc.weapon &&
                    receivedNpc.sample.pose.positionCm == npc.pose.positionCm)
                    npcRelayed = true;
            Sleep(1);
        }
        if (!npcRelayed || !rosterRelayed) return 11;
        auto unauthorizedNpc = npc;
        unauthorizedNpc.id = unauthorizedNpc.pose.id = 0x1241;
        second.submitNpcs(std::span<const NpcSnapshot>(&unauthorizedNpc, 1));
        second.poll(4200, right);
        server.tick(4200);
        first.poll(4201, left);
        if (!first.takeNpcs().empty()) return 12;
        PropSnapshot prop{};
        prop.id = 0x2301;
        prop.model[0] = 'x';
        prop.origin = {-17.f, 1.f, 8.f};
        prop.position = {-16.5f, 1.f, 8.f};
        prop.orientation = {0.f, 90.f, 0.f};
        prop.flags = 1;
        first.submitProps(std::span<const PropSnapshot>(&prop, 1));
        bool propRelayed{};
        for (u64 now = 4300; now < 4900 && !propRelayed; now += 33) {
            first.poll(now, left);
            second.poll(now, right);
            server.tick(now);
            for (const auto& receivedProp : second.takeProps())
                if (receivedProp.sample.id == prop.id &&
                    receivedProp.sample.model == prop.model &&
                    receivedProp.sample.position == prop.position &&
                    receivedProp.sample.flags == prop.flags)
                    propRelayed = true;
            Sleep(1);
        }
        if (!propRelayed) return 13;

        // Interleave independent shot IDs, actor hits and reliable state.
        const Vec point{-11.f, 2.f, 30.f};
        if (!first.queueEvent(EventKind::ShotFired, 8, 0, npc.id, point) ||
            !first.queueEvent(EventKind::ShotFired, 8, 0, 0, point) ||
            second.queueEvent(EventKind::ShotFired, 8, 0, npc.id, point) ||
            !second.queueEvent(EventKind::Knockdown)) return 16;
        if (!second.queueEvent(EventKind::Health, 860, 0) ||
            !second.sendChat("on my way") || !second.queueNpcHit(23, 725, false, true)) return 14;
        for (u64 now = 4900; now < 5250; now += 20) {
            first.poll(now, left);
            second.poll(now, right);
            server.tick(now);
            Sleep(1);
        }
        auto events = first.takeEvents();
        auto chats = first.takeChats();
        auto hits = first.takeNpcHits();
        const auto shots = second.takeEvents();
        if (first.pendingEvents() || shots.size() != 2 || shots[0].target != point ||
            shots[1].target != point || shots[0].source + shots[1].source != npc.id ||
            shots[0].id == shots[1].id) return 17;
        if (second.pendingEvents() || events.size() != 2 || events.back().first != 860 ||
            events.front().kind != EventKind::Knockdown ||
            chats.size() != 1 || std::string_view(chats.front().text.data()) != "on my way" ||
            hits.size() != 1 || hits.front().npcId != 23 || hits.front().flags != NpcFallen) return 15;
        const Ride ride{431, 65535};
        for (int direction = 0; direction < 2; ++direction) {
            auto& observer = direction ? second : first;
            auto& rider = direction ? first : second;
            if (!observer.queueEvent(EventKind::MountHit, 480, ride.token(), ride.id) ||
                !observer.queueEvent(EventKind::RiderThrown, 0, ride.token(), ride.id) ||
                !observer.queueEvent(EventKind::MountHit, 0, ride.token(), ride.id) ||
                !rider.queueEvent(EventKind::MountLost, 0, ride.token(), ride.id)) return 18;
            const u64 start = 5250 + direction * 500;
            for (u64 now = start; now < start + 500; now += 20) {
                first.poll(now, left);
                second.poll(now, right);
                server.tick(now);
                Sleep(1);
            }
            const auto damage = rider.takeEvents(), lost = observer.takeEvents();
            if (damage.size() != 3 || lost.size() != 1 || !ride.matches(damage[0]) ||
                !ride.matches(damage[1]) || !ride.matches(damage[2]) || !ride.matches(lost[0]) ||
                damage[0].first != 480 || damage[1].kind != EventKind::RiderThrown || damage[2].first != 0 ||
                damage[2].kind != EventKind::MountHit || lost[0].kind != EventKind::MountLost ||
                first.pendingEvents() || second.pendingEvents()) return 19;
        }
    }
    return 0;
}

int reconnectTest() {
    Server server;
    UdpSession first, second;
    if (!server.open("127.0.0.1", 0, false, false) ||
        !first.open(Mode::Guest, "127.0.0.1", server.port())) return 21;

    Sample left{};
    left.model = static_cast<i16>(Characters[0].model);
    left.pose.id = 2;
    left.pose.rotation = packRotation({0.f, 0.f, 0.f, 1.f}).value();
    if (!quantizePosition({-20.f, 1.f, 7.f}, left.pose.cell, left.pose.positionCm)) return 22;
    for (u64 now = 0; now <= 6500; now += 33) {
        first.poll(now, left);
        server.tick(now);
        Sleep(1);
    }
    if (!first.connected() || first.remote() || server.peers() != 1) return 23;

    first.setLocalName("River");
    first.close();
    if (!first.open(Mode::Guest, "127.0.0.1", server.port())) return 24;
    for (u64 now = 6600; now <= 7300; now += 33) {
        first.poll(now, left);
        server.tick(now);
        Sleep(1);
    }
    if (!first.connected() || first.remote() || server.peers() != 1) return 25;

    if (!second.open(Mode::Guest, "127.0.0.1", server.port())) return 26;
    Sample right = left;
    right.model = static_cast<i16>(Characters[2].model);
    if (!quantizePosition({-18.f, 1.f, 7.f}, right.pose.cell, right.pose.positionCm)) return 27;
    for (u64 now = 7400; now <= 9000; now += 33) {
        first.poll(now, left);
        second.poll(now, right);
        server.tick(now);
        first.poll(now + 1, left);
        second.poll(now + 1, right);
        Sleep(1);
    }
    if (server.peers() != 2 || !first.remote() || !second.remote() ||
        first.remote()->model != right.model || second.remote()->model != left.model ||
        first.remote()->pose.positionCm == left.pose.positionCm) return 28;
    if (second.remoteName() != "River") return 29;

    const auto previous = first.generation();
    const auto oldTick = first.latestTick();
    second.close();
    if (!second.open(Mode::Guest, "127.0.0.1", server.port())) return 30;
    right.model = 646;
    for (u64 now = 9100; now < 9600; now += 20) {
        first.poll(now, left);
        second.poll(now, right);
        server.tick(now);
        Sleep(1);
    }
    if (first.generation() == previous || !first.remote() || !second.remote() ||
        first.latestTick() >= oldTick || first.remote()->model != right.model ||
        !first.worldAuthority() || second.worldAuthority()) return 31;
    return 0;
}
}

int main(int argc, char** argv) {
    std::string mode;
    std::string address;
    u16 port = Port;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (arg == "--self-test") {
            if (!validSessionAddress("26.1.2.3") || !validSessionAddress("192.168.1.50") ||
                validSessionAddress("26.1.2.999") || validSessionAddress("0.0.0.0")) return 5;
            const int relay = test(false);
            const int solo = test(true);
            const int reconnect = reconnectTest();
            if (relay || solo || reconnect)
                std::cerr << "Relay test " << relay << ", solo test " << solo
                          << ", reconnect test " << reconnect << '\n';
            return relay || solo || reconnect ? 1 : 0;
        } else if (arg == "--host" || arg == "--solo") {
            mode = std::string(arg);
            if (i + 1 < argc && argv[i + 1][0] != '-') address = argv[++i];
        } else if (arg == "--port" && i + 1 < argc) {
            const std::string_view value(argv[++i]);
            const auto end = value.data() + value.size();
            const auto parsed = std::from_chars(value.data(), end, port);
            if (parsed.ec != std::errc{} || parsed.ptr != end || !port) {
                std::cerr << "Port must be an integer from 1 to 65535.\n";
                return 6;
            }
        } else {
            std::cerr << "usage: RDRCoopServer [--host <ipv4> | --solo <ipv4>] [--port N] | --self-test\n";
            return 6;
        }
    }

    if (!mode.empty()) {
        Server server;
        const bool solo = mode == "--solo";
        if (address.empty()) address = solo ? "127.0.0.1" : "0.0.0.0";
        if (!server.open(address.c_str(), port, solo)) {
            std::cerr << "Could not listen on " << address << ':' << port << " (Winsock "
                      << server.error() << ")." << std::endl;
            return 2;
        }
        std::cout << "Listening on " << (address == "0.0.0.0" ? "all interfaces" : address)
                  << ':' << server.port()
                  << (solo ? " | Solo test partner" : " | Waiting for two players") << std::endl;
        if (!solo)
            std::cout << "Players connect using this PC's LAN/Radmin IPv4; allow inbound UDP "
                      << server.port() << " through the firewall." << std::endl;
        server.run();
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
        std::string selected = solo ? "127.0.0.1" : "0.0.0.0";
        if (!solo) {
            std::cout << "Bind IPv4 [0.0.0.0 = all interfaces]: " << std::flush;
            std::string input;
            if (!std::getline(std::cin, input)) return lastFailure;
            if (!input.empty()) selected = input;
        }

        Server server;
        if (!server.open(selected.c_str(), Port, solo)) {
            std::cerr << "Could not listen on " << selected << ':' << Port << " (Winsock "
                      << server.error() << ").\n";
            if (server.error() == WSAEADDRINUSE || server.error() == WSAEACCES)
                std::cerr << "UDP port " << Port << " may already be in use. Close the other "
                             "RDRCoop server if you started one, then retry.\n\n";
            else
                std::cerr << "Check that the IPv4 address is assigned to this PC, then retry.\n\n";
            lastFailure = 2;
            continue;
        }
        std::cout << "Listening on " << (selected == "0.0.0.0" ? "all interfaces" : selected)
                  << ':' << server.port()
                  << (solo ? " | Solo test partner\n" : " | Waiting for two players\n")
                  << "Open RDR yourself. F9 > Server IP > Join. Ctrl+C stops the server.\n" << std::flush;
        if (!solo)
            std::cout << "Remote players enter this PC's LAN/Radmin IPv4 in RDRCoop.ini or the "
                         "HUD and need UDP " << server.port() << " allowed through the firewall.\n";
        server.run();
    }
}
