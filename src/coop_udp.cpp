#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
#include <bcrypt.h>
#include "coop_live.hpp"
#include <cmath>

namespace coop::live {
namespace {
bool sameEndpoint(const sockaddr_in& a, const sockaddr_in& b) {
    return a.sin_addr.s_addr == b.sin_addr.s_addr && a.sin_port == b.sin_port;
}

bool privateAddress(const sockaddr_in& address) {
    const auto ip = ntohl(address.sin_addr.s_addr);
    return (ip >> 24) == 127 || (ip >> 24) == 10 || (ip >> 24) == 26 ||
           (ip >> 20) == 0xac1 || (ip >> 16) == 0xc0a8 ||
           (ip >> 16) == 0xa9fe;
}

u64 randomNonce() {
    u64 value{};
    if (BCryptGenRandom(nullptr, reinterpret_cast<PUCHAR>(&value), sizeof(value),
                       BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0) return 0;
    return value;
}

// Playout stays behind the peer tick to absorb arrival jitter.
constexpr float TicksPerMs = 1.f / static_cast<float>(StateSendIntervalMs);
constexpr float PlayoutLagTicks = static_cast<float>(PlayoutDelayMs) * TicksPerMs;

bool acked(u32 id, u32 ack) { return id == ack || newer(ack, id); }
}

bool validSessionAddress(const char* address) {
    sockaddr_in ipv4{};
    return address && InetPtonA(AF_INET, address, &ipv4.sin_addr) == 1 && privateAddress(ipv4);
}

struct UdpSession::State {
    SOCKET socket{INVALID_SOCKET};
    Mode mode{Mode::Offline};
    sockaddr_in peer{}, configured{};
    bool winsock{}, connected{}, timedOut{}, worldAuthority{};
    int error{};
    u64 guest{}, host{}, lastPacket{}, nextHello{}, nextHeartbeatAt{}, receiveTime{};
    u64 nextStateAt{};
    u64 nextWorldAt{}, worldAt{};
    u64 nextNpcAt{};
    u64 nextPropAt{};
    std::optional<WorldState> pendingWorld, world;
    std::optional<u64> stateEpoch, lastStateSentAt;
    std::optional<u64> joinStarted;
    u32 serial{}, generation{};

    // Outgoing snapshots: three most recent, oldest first.
    std::array<Sample, SnapshotsPerPacket> outgoing{};
    u8 outgoingCount{};
    u32 outTick{};
    bool hasOutTick{};

    // Incoming batch and the newest sample.
    std::array<Sample, SnapshotsPerPacket> batch{};
    u8 batchCount{};
    std::optional<Sample> remote;
    std::vector<ReceivedSample> received;
    u32 latest{};
    bool seen{};

    // Playout anchor: anchorTick was the newest peer tick at anchorAt.
    bool anchored{};
    u64 anchorAt{};
    double anchorTick{};

    // Reliable events.
    struct Pending { Event event; u64 nextAt; unsigned attempts; };
    std::vector<Pending> outbox;
    std::vector<Event> inbox;
    u32 nextEventId{};
    u32 lastEventId{};
    u32 ackEvent{};
    u32 peerAck{};
    struct PendingDoor { DoorDelta door; u64 nextAt; unsigned attempts; };
    std::vector<PendingDoor> doorOutbox;
    std::vector<DoorDelta> doorInbox;
    u32 nextDoorId{}, lastDoorId{};
    bool seenDoor{};
    std::vector<NpcSnapshot> pendingNpcs;
    std::vector<ReceivedNpc> npcInbox;
    u32 npcSerial{}, lastNpcSerial{};
    bool seenNpcSerial{};
    std::vector<PropSnapshot> pendingProps;
    std::vector<ReceivedProp> propInbox;
    u32 propSerial{}, lastPropSerial{};
    bool seenPropSerial{};
    std::array<char, PlayerNameBytes> localName{'P','l','a','y','e','r',0};
    std::array<char, PlayerNameBytes> remoteName{'P','l','a','y','e','r',' ','2',0};
    bool nameDirty{true};
    struct PendingChat { ChatMessage chat; u64 nextAt; unsigned attempts; };
    std::vector<PendingChat> chatOutbox;
    std::vector<ChatMessage> chatInbox;
    u32 nextChatId{}, lastChatId{};
    bool seenChat{};
    struct PendingNpcHit { NpcHit hit; u64 nextAt; unsigned attempts; };
    std::vector<PendingNpcHit> npcHitOutbox;
    std::vector<NpcHit> npcHitInbox;
    u32 nextNpcHitId{}, lastNpcHitId{};
    bool seenNpcHit{};

    void clearPeer(bool keepGuest = true) {
        const auto previousGuest = guest;
        peer = configured;
        connected = false;
        worldAuthority = mode == Mode::Host;
        joinStarted.reset();
        guest = mode == Mode::Guest
            ? (keepGuest && previousGuest ? previousGuest : randomNonce()) : 0;
        host = 0;
        lastPacket = nextHello = nextHeartbeatAt = receiveTime = nextStateAt = 0;
        stateEpoch.reset();
        lastStateSentAt.reset();
        nextWorldAt = worldAt = 0;
        nextNpcAt = 0;
        nextPropAt = 0;
        pendingWorld.reset();
        world.reset();
        serial = outTick = 0;
        hasOutTick = false;
        outgoingCount = batchCount = 0;
        outgoing = {};
        batch = {};
        remote.reset();
        received.clear();
        latest = 0;
        seen = false;
        anchored = false;
        anchorAt = 0;
        anchorTick = 0;
        outbox.clear();
        inbox.clear();
        nextEventId = lastEventId = ackEvent = peerAck = 0;
        doorOutbox.clear();
        doorInbox.clear();
        nextDoorId = lastDoorId = 0;
        seenDoor = false;
        pendingNpcs.clear();
        npcInbox.clear();
        npcSerial = lastNpcSerial = 0;
        seenNpcSerial = false;
        pendingProps.clear();
        propInbox.clear();
        propSerial = lastPropSerial = 0;
        seenPropSerial = false;
        remoteName = {'P','l','a','y','e','r',' ','2',0};
        nameDirty = true;
        chatOutbox.clear();
        chatInbox.clear();
        nextChatId = lastChatId = 0;
        seenChat = false;
        npcHitOutbox.clear();
        npcHitInbox.clear();
        nextNpcHitId = lastNpcHitId = 0;
        seenNpcHit = false;
        ++generation;
    }

    void send(const sockaddr_in& address, const MessageData& data) {
        const auto packet = encode(data);
        if (!packet) return;
        const auto result = sendto(socket, reinterpret_cast<const char*>(packet->bytes.data()),
            static_cast<int>(packet->size), 0, reinterpret_cast<const sockaddr*>(&address),
            sizeof(address));
        if (result == SOCKET_ERROR) {
            const int why = WSAGetLastError();
            if (why != WSAEWOULDBLOCK) error = why;
        }
    }

    double tickAt(u64 now) const {
        return anchorTick + double(now - anchorAt) * TicksPerMs;
    }

    // Apply bounded clock correction so arrival jitter does not become
    // playback jitter.
    void updateClock(u64 now) {
        if (!anchored) {
            anchored = true;
            anchorAt = now;
            anchorTick = latest;
            return;
        }
        const double estimate = tickAt(now);
        const double error = double(latest) - estimate;
        anchorTick += std::clamp(error * 0.05, -0.25, 0.25);
    }

    void accept(const sockaddr_in& sender, const MessageData& data, u64 now) {
        if (!privateAddress(sender)) return;
        if (mode == Mode::Host && data.kind == Message::Hello) {
            if (guest && (!sameEndpoint(peer, sender) || guest != data.guest)) return;
            if (!guest) {
                host = randomNonce();
                if (!host) return;
                peer = sender;
                guest = data.guest;
                lastPacket = now;
            }
            send(peer, {Message::Welcome, guest, host, 0, 0, {}, 0, {}});
            return;
        }
        if (!sameEndpoint(peer, sender) || !guest || guest != data.guest) return;
        if (mode == Mode::Guest && data.kind == Message::Welcome) {
            if (host && host != data.host) return;
            host = data.host;
            worldAuthority = data.serial == 1;
            lastPacket = now;
            if (!connected) send(peer, {Message::Spawn, guest, host, 0, 0, {}, 0, {}});
            connected = true;
            return;
        }
        if (!host || host != data.host) return;
        if (data.kind == Message::Heartbeat) {
            if (connected) lastPacket = now;
            return;
        }
        if (data.kind == Message::Spawn) {
            if (mode == Mode::Host || connected) {
                lastPacket = now;
                connected = true;
            }
            return;
        }
        if (data.kind == Message::World) {
            world = data.world;
            worldAt = now;
            lastPacket = now;
            return;
        }
        if (data.kind == Message::Door) {
            if (!seenDoor || newer(data.door.id, lastDoorId)) {
                lastDoorId = data.door.id;
                seenDoor = true;
                doorInbox.push_back(data.door);
            }
            lastPacket = now;
            return;
        }
        if (data.kind == Message::Npc) {
            if (worldAuthority ||
                (seenNpcSerial && !newer(data.serial, lastNpcSerial))) return;
            lastNpcSerial = data.serial;
            seenNpcSerial = true;
            for (u8 i = 0; i < data.npcCount; ++i)
                npcInbox.push_back({data.npcs[i], now});
            lastPacket = now;
            return;
        }
        if (data.kind == Message::Prop) {
            if (worldAuthority ||
                (seenPropSerial && !newer(data.serial, lastPropSerial))) return;
            lastPropSerial = data.serial;
            seenPropSerial = true;
            for (u8 i = 0; i < data.propCount; ++i)
                propInbox.push_back({data.props[i], now});
            lastPacket = now;
            return;
        }
        if (data.kind == Message::State) {
            if (!data.count) return;
            const Entity expected = mode == Mode::Host ? 2 : 1;
            if (data.samples[0].pose.id != expected) return;
            const auto newest = data.samples[data.count - 1].tick;
            if (seen && !newer(newest, latest)) {
                receiveTime = lastPacket = now; // duplicate or reordered, keep the peer alive
                return;
            }
            batch = data.samples;
            batchCount = data.count;
            for (u8 i = 0; i < data.count; ++i) {
                const auto& sample = data.samples[i];
                if (!seen || newer(sample.tick, latest)) {
                    received.push_back({sample, now});
                    latest = sample.tick;
                }
            }
            remote = data.samples[data.count - 1];
            seen = true;
            receiveTime = lastPacket = now;
            connected = true;
            peerAck = data.ackEvent;
            for (auto it = outbox.begin(); it != outbox.end();)
                it = acked(it->event.id, peerAck) ? outbox.erase(it) : it + 1;
            updateClock(now);
            return;
        }
        if (data.kind == Message::Event) {
            if (acked(data.event.id, lastEventId)) {
                if (newer(data.event.id, ackEvent)) ackEvent = data.event.id;
                return;
            }
            lastEventId = data.event.id;
            ackEvent = data.event.id;
            inbox.push_back(data.event);
            lastPacket = now;
            return;
        }
        if (data.kind == Message::Chat) {
            if (!seenChat || newer(data.chat.id, lastChatId)) {
                lastChatId = data.chat.id;
                seenChat = true;
                chatInbox.push_back(data.chat);
            }
            lastPacket = now;
            return;
        }
        if (data.kind == Message::NpcHit) {
            if (!seenNpcHit || newer(data.npcHit.id, lastNpcHitId)) {
                lastNpcHitId = data.npcHit.id;
                seenNpcHit = true;
                npcHitInbox.push_back(data.npcHit);
            }
            lastPacket = now;
            return;
        }
        if (data.kind == Message::PlayerName) {
            remoteName = data.playerName;
            lastPacket = now;
        }
    }
};

UdpSession::UdpSession() : state_(new State) {}
UdpSession::~UdpSession() { close(); delete state_; }

bool UdpSession::open(Mode mode, const char* ipv4, u16 port) {
    close();
    auto& s = *state_;
    s.error = 0;
    s.timedOut = false;
    if (mode == Mode::Offline || !ipv4 || !port) return false;
    WSADATA data{};
    s.error = WSAStartup(MAKEWORD(2, 2), &data);
    if (s.error) return false;
    s.winsock = true;
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(port);
    if (InetPtonA(AF_INET, ipv4, &address.sin_addr) != 1 || !privateAddress(address)) {
        s.error = WSAEINVAL;
        close();
        return false;
    }
    s.socket = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s.socket == INVALID_SOCKET) {
        s.error = WSAGetLastError();
        close();
        return false;
    }
    u_long nonBlocking = 1;
    const BOOL exclusive = TRUE;
    if (ioctlsocket(s.socket, FIONBIO, &nonBlocking) == SOCKET_ERROR ||
        setsockopt(s.socket, SOL_SOCKET, SO_EXCLUSIVEADDRUSE,
                   reinterpret_cast<const char*>(&exclusive), sizeof(exclusive)) == SOCKET_ERROR ||
        (mode == Mode::Host && bind(s.socket, reinterpret_cast<const sockaddr*>(&address),
                                    sizeof(address)) == SOCKET_ERROR)) {
        s.error = WSAGetLastError();
        close();
        return false;
    }
    // A guest may start before the host. Ignore ICMP port-unreachable notifications.
    constexpr DWORD udpConnReset = _WSAIOW(IOC_VENDOR, 12);
    BOOL reset = FALSE;
    DWORD returned{};
    WSAIoctl(s.socket, udpConnReset, &reset, sizeof(reset), nullptr, 0,
             &returned, nullptr, nullptr);
    s.mode = mode;
    s.configured = mode == Mode::Guest ? address : sockaddr_in{};
    s.clearPeer();
    if (mode == Mode::Guest && !s.guest) {
        s.error = WSAEFAULT;
        close();
        return false;
    }
    return true;
}

void UdpSession::close() {
    auto& s = *state_;
    const auto guest = s.guest;
    if (s.socket != INVALID_SOCKET) closesocket(s.socket);
    if (s.winsock) WSACleanup();
    s.socket = INVALID_SOCKET;
    s.winsock = false;
    s.mode = Mode::Offline;
    s.timedOut = false;
    s.configured = {};
    s.clearPeer(false);
    s.guest = guest;
}

void UdpSession::poll(u64 now, const std::optional<Sample>& local) {
    auto& s = *state_;
    if (s.mode == Mode::Offline) return;
    if (s.host && now - s.lastPacket > 5000) s.clearPeer();
    for (;;) {
        std::array<u8, 512> bytes{};
        sockaddr_in from{};
        int count = sizeof(from);
        const int length = recvfrom(s.socket, reinterpret_cast<char*>(bytes.data()),
                                    static_cast<int>(bytes.size()), 0,
                                    reinterpret_cast<sockaddr*>(&from), &count);
        if (length == SOCKET_ERROR) {
            const auto code = WSAGetLastError();
            if (code == WSAEMSGSIZE || code == WSAECONNRESET) continue;
            if (code != WSAEWOULDBLOCK) s.error = code;
            break;
        }
        if (from.sin_family == AF_INET) {
            if (auto packet = decode({bytes.data(), static_cast<std::size_t>(length)}))
                s.accept(from, *packet, now);
        }
    }
    if (s.mode == Mode::Guest && !s.connected) {
        if (!s.joinStarted) s.joinStarted = now;
        if (now - *s.joinStarted >= ConnectTimeoutMs) {
            close();
            s.timedOut = true;
            return;
        }
    }
    if (s.mode == Mode::Guest && (!s.connected || !local) && now >= s.nextHello && s.guest) {
        s.nextHello = now + 250;
        s.send(s.peer, {Message::Hello, s.guest, 0, 0, 0, {}, 0, {}});
    }
    if (s.connected) {
        if (now >= s.nextHeartbeatAt) {
            s.send(s.peer, {Message::Heartbeat, s.guest, s.host, 0, 0, {}, 0, {}});
            s.nextHeartbeatAt = now + HeartbeatIntervalMs;
        }
        if (local && now >= s.nextStateAt) {
            if (!s.stateEpoch) s.stateEpoch = now;
            const u64 elapsedTicks = (now - *s.stateEpoch) / StateSendIntervalMs;
            const u32 tick = static_cast<u32>(elapsedTicks);
            if (!s.hasOutTick || newer(tick, s.outTick)) {
                Sample stamped = *local;
                stamped.tick = tick;
                s.outTick = tick;
                s.hasOutTick = true;
                if (s.outgoingCount < SnapshotsPerPacket) ++s.outgoingCount;
                for (u8 i = 0; i + 1 < SnapshotsPerPacket; ++i)
                    s.outgoing[i] = s.outgoing[i + 1];
                s.outgoing[SnapshotsPerPacket - 1] = stamped;
                MessageData state{};
                state.kind = Message::State;
                state.guest = s.guest;
                state.host = s.host;
                state.serial = ++s.serial;
                state.ackEvent = s.ackEvent;
                state.count = s.outgoingCount;
                for (u8 i = 0; i < s.outgoingCount; ++i)
                    state.samples[i] = s.outgoing[SnapshotsPerPacket - s.outgoingCount + i];
                s.send(s.peer, state);
                const bool resumedAfterPause = s.lastStateSentAt &&
                    now - *s.lastStateSentAt > 2 * StateSendIntervalMs;
                s.lastStateSentAt = now;
                s.nextStateAt = resumedAfterPause
                    ? now + StateSendIntervalMs
                    : *s.stateEpoch + (elapsedTicks + 1) * StateSendIntervalMs;
            }
        } else if (!local && s.mode == Mode::Host && now >= s.nextHello) {
            s.nextHello = now + 250;
            s.send(s.peer, {Message::Spawn, s.guest, s.host, 0, 0, {}, 0, {}});
        }
        if (s.pendingWorld && now >= s.nextWorldAt) {
            s.nextWorldAt = now + WorldSendIntervalMs;
            MessageData world{};
            world.kind = Message::World;
            world.guest = s.guest;
            world.host = s.host;
            world.world = *s.pendingWorld;
            s.send(s.peer, world);
        }
        if (!s.pendingNpcs.empty() && now >= s.nextNpcAt) {
            s.nextNpcAt = now + NpcSendIntervalMs;
            for (std::size_t offset = 0; offset < s.pendingNpcs.size();
                 offset += NpcsPerPacket) {
                MessageData npcs{};
                npcs.kind = Message::Npc;
                npcs.guest = s.guest;
                npcs.host = s.host;
                npcs.serial = ++s.npcSerial;
                npcs.npcCount = static_cast<u8>(std::min<std::size_t>(
                    NpcsPerPacket, s.pendingNpcs.size() - offset));
                for (u8 i = 0; i < npcs.npcCount; ++i)
                    npcs.npcs[i] = s.pendingNpcs[offset + i];
                s.send(s.peer, npcs);
            }
            s.pendingNpcs.clear();
        }
        if (!s.pendingProps.empty() && now >= s.nextPropAt) {
            s.nextPropAt = now + PropSendIntervalMs;
            for (std::size_t offset = 0; offset < s.pendingProps.size();
                 offset += PropsPerPacket) {
                MessageData props{};
                props.kind = Message::Prop;
                props.guest = s.guest;
                props.host = s.host;
                props.serial = ++s.propSerial;
                props.propCount = static_cast<u8>(std::min<std::size_t>(
                    PropsPerPacket, s.pendingProps.size() - offset));
                for (u8 i = 0; i < props.propCount; ++i)
                    props.props[i] = s.pendingProps[offset + i];
                s.send(s.peer, props);
            }
            s.pendingProps.clear();
        }
        for (auto it = s.outbox.begin(); it != s.outbox.end();) {
            if (now >= it->nextAt) {
                if (it->attempts == 0) {
                    it = s.outbox.erase(it);
                    continue;
                }
                --it->attempts;
                it->nextAt = now + ResendEventMs;
                s.send(s.peer, {Message::Event, s.guest, s.host, 0, 0, {}, 0, it->event});
            }
            ++it;
        }
        for (auto it = s.doorOutbox.begin(); it != s.doorOutbox.end();) {
            if (now >= it->nextAt) {
                if (!it->attempts) {
                    it = s.doorOutbox.erase(it);
                    continue;
                }
                --it->attempts;
                it->nextAt = now + ResendEventMs;
                MessageData door{};
                door.kind = Message::Door;
                door.guest = s.guest;
                door.host = s.host;
                door.door = it->door;
                s.send(s.peer, door);
            }
            ++it;
        }
        if (s.connected && s.nameDirty) {
            s.nameDirty = false;
            MessageData nameMsg{};
            nameMsg.kind = Message::PlayerName;
            nameMsg.guest = s.guest;
            nameMsg.host = s.host;
            nameMsg.playerName = s.localName;
            s.send(s.peer, nameMsg);
        }
        for (auto it = s.chatOutbox.begin(); it != s.chatOutbox.end();) {
            if (now >= it->nextAt) {
                if (!it->attempts) {
                    it = s.chatOutbox.erase(it);
                    continue;
                }
                --it->attempts;
                it->nextAt = now + ResendEventMs;
                MessageData msg{};
                msg.kind = Message::Chat;
                msg.guest = s.guest;
                msg.host = s.host;
                msg.chat = it->chat;
                s.send(s.peer, msg);
            }
            ++it;
        }
        for (auto it = s.npcHitOutbox.begin(); it != s.npcHitOutbox.end();) {
            if (now >= it->nextAt) {
                if (!it->attempts) {
                    it = s.npcHitOutbox.erase(it);
                    continue;
                }
                --it->attempts;
                it->nextAt = now + ResendEventMs;
                MessageData msg{};
                msg.kind = Message::NpcHit;
                msg.guest = s.guest;
                msg.host = s.host;
                msg.npcHit = it->hit;
                s.send(s.peer, msg);
            }
            ++it;
        }
    }
}

bool UdpSession::queueEvent(EventKind kind, i16 first, i16 second) {
    auto& s = *state_;
    if (s.mode == Mode::Offline || !s.host) return false;
    Event event{++s.nextEventId, kind, first, second};
    s.outbox.push_back({event, 0, EventAttempts});
    return true;
}

std::vector<Event> UdpSession::takeEvents() {
    auto& s = *state_;
    std::vector<Event> events;
    events.swap(s.inbox);
    return events;
}

unsigned UdpSession::pendingEvents() const { return static_cast<unsigned>(state_->outbox.size()); }

bool UdpSession::queueDoor(const DoorDelta& source) {
    auto& s = *state_;
    if (s.mode == Mode::Offline || !s.host) return false;
    DoorDelta door = source;
    door.id = ++s.nextDoorId;
    s.doorOutbox.push_back({door, 0, DoorAttempts});
    return true;
}

std::vector<DoorDelta> UdpSession::takeDoors() {
    auto& s = *state_;
    std::vector<DoorDelta> doors;
    doors.swap(s.doorInbox);
    return doors;
}

void UdpSession::submitNpcs(std::span<const NpcSnapshot> samples) {
    auto& s = *state_;
    if (!s.worldAuthority || !s.connected) return;
    const auto count = std::min<std::size_t>(samples.size(), 24);
    s.pendingNpcs.assign(samples.begin(), samples.begin() + count);
}

std::vector<ReceivedNpc> UdpSession::takeNpcs() {
    auto& s = *state_;
    std::vector<ReceivedNpc> samples;
    samples.swap(s.npcInbox);
    return samples;
}

void UdpSession::submitProps(std::span<const PropSnapshot> samples) {
    auto& s = *state_;
    if (!s.worldAuthority || !s.connected) return;
    const auto count = std::min<std::size_t>(samples.size(), 24);
    s.pendingProps.assign(samples.begin(), samples.begin() + count);
}

std::vector<ReceivedProp> UdpSession::takeProps() {
    auto& s = *state_;
    std::vector<ReceivedProp> samples;
    samples.swap(s.propInbox);
    return samples;
}

void UdpSession::submitWorld(const WorldState& state) {
    auto& s = *state_;
    if (s.mode == Mode::Offline) return;
    s.pendingWorld = state;
    s.nextWorldAt = 0; // publish on the next poll
}

const std::optional<WorldState>& UdpSession::world() const { return state_->world; }
u64 UdpSession::worldReceivedAt() const { return state_->worldAt; }

void UdpSession::setLocalName(std::string_view name) {
    auto& s = *state_;
    s.localName.fill(0);
    const auto len = std::min(name.size(), PlayerNameBytes - 1);
    for (std::size_t i = 0; i < len; ++i) {
        const unsigned char ch = static_cast<unsigned char>(name[i]);
        s.localName[i] = ch >= 32 ? static_cast<char>(ch) : ' ';
    }
    if (!s.localName[0]) {
        const char* fallback = "Player";
        for (std::size_t i = 0; fallback[i]; ++i) s.localName[i] = fallback[i];
    }
    s.nameDirty = true;
}

std::string UdpSession::remoteName() const {
    return std::string(state_->remoteName.data());
}

bool UdpSession::sendChat(std::string_view text) {
    auto& s = *state_;
    if (s.mode == Mode::Offline || !s.host || text.empty()) return false;
    ChatMessage chat{};
    chat.id = ++s.nextChatId;
    chat.sender = s.localName;
    const auto len = std::min(text.size(), ChatTextBytes - 1);
    for (std::size_t i = 0; i < len; ++i) {
        const unsigned char ch = static_cast<unsigned char>(text[i]);
        chat.text[i] = ch >= 32 ? static_cast<char>(ch) : ' ';
    }
    if (!chat.text[0]) return false;
    s.chatOutbox.push_back({chat, 0, DoorAttempts});
    return true;
}

std::vector<ChatMessage> UdpSession::takeChats() {
    std::vector<ChatMessage> chats;
    chats.swap(state_->chatInbox);
    return chats;
}

bool UdpSession::queueNpcHit(Entity npcId, u16 healthPermille, bool dead) {
    auto& s = *state_;
    if (s.mode == Mode::Offline || !s.host || !npcId || healthPermille > 1000) return false;
    NpcHit hit{++s.nextNpcHitId, npcId, healthPermille, static_cast<u8>(dead ? 1 : 0)};
    s.npcHitOutbox.push_back({hit, 0, DoorAttempts});
    return true;
}

std::vector<NpcHit> UdpSession::takeNpcHits() {
    std::vector<NpcHit> hits;
    hits.swap(state_->npcHitInbox);
    return hits;
}

Mode UdpSession::mode() const { return state_->mode; }
bool UdpSession::connected() const { return state_->connected; }
bool UdpSession::worldAuthority() const { return state_->worldAuthority; }
bool UdpSession::timedOut() const { return state_->timedOut; }
int UdpSession::error() const { return state_->error; }
u32 UdpSession::generation() const { return state_->generation; }
u32 UdpSession::receivedSerial() const { return state_->serial; }
u64 UdpSession::receivedAt() const { return state_->receiveTime; }
const std::optional<Sample>& UdpSession::remote() const { return state_->remote; }
std::vector<ReceivedSample> UdpSession::takeReceived() {
    std::vector<ReceivedSample> samples;
    samples.swap(state_->received);
    return samples;
}
std::span<const Sample> UdpSession::batch() const {
    return {state_->batch.data(), state_->batchCount};
}
u32 UdpSession::latestTick() const { return state_->latest; }
u32 UdpSession::sentTick() const { return state_->outTick; }

// Playback position in peer ticks, clamped to the data actually received: the
// interpolator extrapolates a fraction of a tick, never across a whole gap.
float UdpSession::playout(u64 now) const {
    const auto& s = *state_;
    if (!s.anchored || !s.seen) return 0.f;
    float tick = static_cast<float>(s.tickAt(now) - PlayoutLagTicks);
    if (tick < 0.f) tick = 0.f;
    if (s.latest) {
        const float ceiling = float(s.latest) - 0.05f;
        if (tick > ceiling) tick = ceiling;
        if (tick + 30.f < float(s.latest)) tick = float(s.latest) - 30.f;
    }
    return tick;
}

u32 UdpSession::playoutTick(u64 now) const {
    return static_cast<u32>(playout(now));
}

float UdpSession::playoutFraction(u64 now) const {
    const float tick = playout(now);
    return tick - std::floor(tick);
}

unsigned UdpSession::clockDriftTicks() const {
    const auto& s = *state_;
    if (!s.anchored || !s.seen) return 0;
    const double delta = double(s.latest) - s.tickAt(s.receiveTime);
    return delta <= 0.0 ? 0u : static_cast<unsigned>(delta);
}
} // namespace coop::live
