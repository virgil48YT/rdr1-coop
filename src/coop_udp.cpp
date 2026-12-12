#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
#include <bcrypt.h>
#include "coop_transport.hpp"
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

    PlaybackClock clock;
    u32 stream{};
    u64 nextNameAt{};
    RetryQueue<NpcHit> npcHitOutbox;
    OrderedInbox<NpcHit> npcHitOrder;
    std::vector<NpcHit> npcHitInbox;
    u32 nextNpcHitId{};
    RetryQueue<ChatMessage> chatOutbox;
    OrderedInbox<ChatMessage> chatOrder;
    std::vector<ChatMessage> chatInbox;
    u32 nextChatId{};
    RetryQueue<DoorDelta> doorOutbox;
    OrderedInbox<DoorDelta> doorOrder;
    std::vector<DoorDelta> doorInbox;
    u32 nextDoorId{};
    RetryQueue<Event> outbox;
    OrderedInbox<Event> eventOrder;
    std::vector<Event> inbox;
    u32 nextEventId{}, nextShotId{};
    ShotWindow shots;
    RetryQueue<Event> shotOutbox;
    std::vector<NpcSnapshot> pendingNpcs;
    std::vector<ReceivedNpc> npcInbox;
    u32 npcSerial{}, rosterSerial{}, rosterTick{};
    std::optional<NpcRoster> roster;
    bool rosterPending{};
    SnapshotWindow npcWindow;
    std::vector<PropSnapshot> pendingProps;
    std::vector<ReceivedProp> propInbox;
    u32 propSerial{};
    SnapshotWindow propWindow;
    std::array<char, PlayerNameBytes> localName{'P','l','a','y','e','r',0};
    std::array<char, PlayerNameBytes> remoteName{'P','l','a','y','e','r',' ','2',0};
    bool nameDirty{true};
    void clearPeer(bool keepGuest = true) {
        const auto previousGuest = guest;
        peer = configured;
        connected = false;
        worldAuthority = mode == Mode::Host;
        joinStarted.reset();
        guest = mode == Mode::Guest
            ? (keepGuest && previousGuest ? previousGuest : randomNonce()) : 0;
        host = stream = 0;
        lastPacket = nextHello = nextHeartbeatAt = receiveTime = nextStateAt = 0;
        resetStream();
    }

    void resetStream() {
        nextStateAt = receiveTime = 0;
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
        clock = {};
        nextNameAt = 0;
        pendingNpcs.clear();
        npcInbox.clear();
        npcSerial = rosterSerial = rosterTick = 0;
        roster.reset();
        rosterPending = false;
        npcWindow = {};
        pendingProps.clear();
        propInbox.clear();
        propSerial = 0;
        propWindow = {};
        remoteName = {'P','l','a','y','e','r',' ','2',0};
        nameDirty = true;
        outbox.items.clear();
        eventOrder = {};
        inbox.clear();
        nextEventId = nextShotId = 0;
        shotOutbox.items.clear();
        shots = {};
        doorOutbox.items.clear();
        doorOrder = {};
        doorInbox.clear();
        nextDoorId = 0;
        chatOutbox.items.clear();
        chatOrder = {};
        chatInbox.clear();
        nextChatId = 0;
        npcHitOutbox.items.clear();
        npcHitOrder = {};
        npcHitInbox.clear();
        nextNpcHitId = 0;
        ++generation;
    }

    void send(const sockaddr_in& address, MessageData data) {
        data.stream = stream;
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
            if (!host) stream = data.stream;
            if (stream != data.stream) return;
            host = data.host;
            worldAuthority = data.serial == 1;
            lastPacket = now;
            if (!connected) send(peer, {Message::Spawn, guest, host, 0, 0, {}, 0, {}});
            connected = true;
            return;
        }
        if (!host || host != data.host) return;
        if (data.stream != stream) {
            if (mode != Mode::Guest || !newer(data.stream, stream)) return;
            stream = data.stream;
            resetStream();
        }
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
            doorOrder.receive(data.door, now, doorInbox);
            lastPacket = now;
            return;
        }
        if (data.kind == Message::Roster) {
            if (worldAuthority || (rosterSerial && !newer(data.serial, rosterSerial))) return;
            rosterSerial = data.serial;
            roster = data.roster;
            lastPacket = now;
            return;
        }
        if (data.kind == Message::Npc) {
            if (worldAuthority) return;
            for (u8 i = 0; i < data.npcCount; ++i) {
                const auto& sample = data.npcs[i];
                if (npcWindow.accept(data.serial, sample.id))
                    npcInbox.push_back({sample, now});
            }
            lastPacket = now;
            return;
        }
        if (data.kind == Message::Prop) {
            if (worldAuthority) return;
            for (u8 i = 0; i < data.propCount; ++i) {
                const auto& sample = data.props[i];
                if (propWindow.accept(data.serial, sample.id))
                    propInbox.push_back({sample, now});
            }
            lastPacket = now;
            return;
        }
        if (data.kind == Message::State) {
            if (!data.count) return;
            const Entity expected = mode == Mode::Host ? 2 : 1;
            if (data.samples[0].pose.id != expected) return;
            const auto newest = data.samples[data.count - 1].tick;
            if (seen && !newer(newest, latest)) {
                lastPacket = now; // duplicate or reordered, keep the peer alive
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
            if (!seen) nameDirty = true;
            remote = data.samples[data.count - 1];
            seen = true;
            receiveTime = lastPacket = now;
            connected = true;
            const auto retire = [](auto& queue, u32 ack, u32 sent) {
                if (!ack || newer(ack, sent)) return;
                std::erase_if(queue.items, [ack](const auto& p) { return acked(p.value.id, ack); });
            };
            retire(outbox, data.ackEvent, nextEventId);
            retire(doorOutbox, data.delivery.door, nextDoorId);
            retire(chatOutbox, data.delivery.chat, nextChatId);
            retire(npcHitOutbox, data.delivery.hit, nextNpcHitId);
            std::erase_if(shotOutbox.items, [&](const auto& p) {
                return data.delivery.shots.contains(p.value.id);
            });
            clock.observe(latest, now);
            return;
        }
        if (data.kind == Message::Event) {
            if (data.event.kind == EventKind::ShotFired) {
                if (data.event.source && worldAuthority) return;
                if (shots.insert(data.event.id)) inbox.push_back(data.event);
            } else {
                eventOrder.receive(data.event, now, inbox);
            }
            lastPacket = now;
            return;
        }
        if (data.kind == Message::Chat) {
            chatOrder.receive(data.chat, now, chatInbox);
            lastPacket = now;
            return;
        }
        if (data.kind == Message::NpcHit) {
            npcHitOrder.receive(data.npcHit, now, npcHitInbox);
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
    for (unsigned budget = 256; budget; --budget) {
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
                state.ackEvent = s.eventOrder.ack();
                state.delivery = {s.shots, s.doorOrder.ack(), s.chatOrder.ack(), s.npcHitOrder.ack()};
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
        if (s.rosterPending && now >= s.nextNpcAt) {
            s.rosterPending = false;
            MessageData roster{Message::Roster, s.guest, s.host};
            roster.serial = s.rosterSerial = nextId(s.rosterSerial);
            roster.roster.tick = s.rosterTick;
            roster.roster.count = static_cast<u8>(s.pendingNpcs.size());
            for (u8 i = 0; i < roster.roster.count; ++i)
                roster.roster.ids[i] = s.pendingNpcs[i].id;
            s.send(s.peer, roster);
            s.nextNpcAt = now + NpcSendIntervalMs;
            for (std::size_t offset = 0; offset < s.pendingNpcs.size();
                 offset += NpcsPerPacket) {
                MessageData npcs{};
                npcs.kind = Message::Npc;
                npcs.guest = s.guest;
                npcs.host = s.host;
                npcs.serial = s.npcSerial = nextId(s.npcSerial);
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
                props.serial = s.propSerial = nextId(s.propSerial);
                props.propCount = static_cast<u8>(std::min<std::size_t>(
                    PropsPerPacket, s.pendingProps.size() - offset));
                for (u8 i = 0; i < props.propCount; ++i)
                    props.props[i] = s.pendingProps[offset + i];
                s.send(s.peer, props);
            }
            s.pendingProps.clear();
        }
        s.eventOrder.flush(now, s.inbox);
        const auto sendEvent = [&](const Event& value) {
            MessageData msg{Message::Event, s.guest, s.host};
            msg.event = value;
            s.send(s.peer, msg);
        };
        s.outbox.pump(now, sendEvent);
        s.shotOutbox.pump(now, sendEvent);
        s.doorOrder.flush(now, s.doorInbox);
        s.doorOutbox.pump(now, [&](const DoorDelta& value) {
            MessageData msg{Message::Door, s.guest, s.host};
            msg.door = value;
            s.send(s.peer, msg);
        });
        s.chatOrder.flush(now, s.chatInbox);
        s.chatOutbox.pump(now, [&](const ChatMessage& value) {
            MessageData msg{Message::Chat, s.guest, s.host};
            msg.chat = value;
            s.send(s.peer, msg);
        });
        s.npcHitOrder.flush(now, s.npcHitInbox);
        s.npcHitOutbox.pump(now, [&](const NpcHit& value) {
            MessageData msg{Message::NpcHit, s.guest, s.host};
            msg.npcHit = value;
            s.send(s.peer, msg);
        });
        if (s.nameDirty || now >= s.nextNameAt) {
            s.nextNameAt = now + 2000;
            s.nameDirty = false;
            MessageData nameMsg{};
            nameMsg.kind = Message::PlayerName;
            nameMsg.guest = s.guest;
            nameMsg.host = s.host;
            nameMsg.playerName = s.localName;
            s.send(s.peer, nameMsg);
        }
    }
}

bool UdpSession::queueEvent(EventKind kind, i16 first, i16 second, Entity source, Vec target) {
    auto& s = *state_;
    if (s.mode == Mode::Offline || !s.host) return false;
    const bool shot = kind == EventKind::ShotFired;
    auto& sequence = shot ? s.nextShotId : s.nextEventId;
    auto& queue = shot ? s.shotOutbox : s.outbox;
    Event event{nextId(sequence), kind, first, second, s.outTick, source, target};
    if (shot && source && !s.worldAuthority) return false;
    if (!validEvent(event)) return false;
    sequence = event.id;
    queue.items.push_back({event, 0, EventAttempts});
    return true;
}

std::vector<Event> UdpSession::takeEvents() {
    auto& s = *state_;
    std::vector<Event> events;
    events.swap(s.inbox);
    return events;
}

unsigned UdpSession::pendingEvents() const { return static_cast<unsigned>(state_->outbox.items.size() + state_->shotOutbox.items.size()); }

bool UdpSession::queueDoor(const DoorDelta& source) {
    auto& s = *state_;
    if (s.mode == Mode::Offline || !s.host) return false;
    DoorDelta door = source;
    door.id = s.nextDoorId = nextId(s.nextDoorId);
    s.doorOutbox.items.push_back({door, 0, DoorAttempts});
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
    const auto count = std::min(samples.size(), MaxNearbyNpcs);
    s.pendingNpcs.assign(samples.begin(), samples.begin() + count);
    for (auto& sample : s.pendingNpcs) sample.tick = s.outTick;
    s.rosterTick = s.outTick;
    s.rosterPending = true;
}

std::optional<NpcRoster> UdpSession::takeRoster() {
    auto result = state_->roster;
    state_->roster.reset();
    return result;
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
    chat.id = s.nextChatId = nextId(s.nextChatId);
    chat.sender = s.localName;
    const auto len = std::min(text.size(), ChatTextBytes - 1);
    for (std::size_t i = 0; i < len; ++i) {
        const unsigned char ch = static_cast<unsigned char>(text[i]);
        chat.text[i] = ch >= 32 ? static_cast<char>(ch) : ' ';
    }
    if (!chat.text[0]) return false;
    s.chatOutbox.items.push_back({chat, 0, DoorAttempts});
    return true;
}

std::vector<ChatMessage> UdpSession::takeChats() {
    std::vector<ChatMessage> chats;
    chats.swap(state_->chatInbox);
    return chats;
}

bool UdpSession::queueNpcHit(Entity npcId, u16 healthPermille, bool dead, bool fallen) {
    auto& s = *state_;
    if (s.mode == Mode::Offline || !s.host || !npcId || healthPermille > 1000) return false;
    NpcHit hit{s.nextNpcHitId = nextId(s.nextNpcHitId), npcId, healthPermille, static_cast<u8>((dead ? NpcDead : 0) | (fallen ? NpcFallen : 0))};
    s.npcHitOutbox.items.push_back({hit, 0, DoorAttempts});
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

double UdpSession::playout(u64 now) const { return state_->clock.position(now); }

u32 UdpSession::playoutTick(u64 now) const {
    return static_cast<u32>(static_cast<u64>(playout(now)));
}

float UdpSession::playoutFraction(u64 now) const {
    const double tick = playout(now);
    return std::min(static_cast<float>(tick - std::floor(tick)), std::nextafter(1.f, 0.f));
}

unsigned UdpSession::bufferMs() const { return state_->clock.delayMs(); }
unsigned UdpSession::jitterMs() const { return state_->clock.jitterMs(); }
unsigned UdpSession::clockDriftTicks() const { return state_->clock.drift(); }
} // namespace coop::live
