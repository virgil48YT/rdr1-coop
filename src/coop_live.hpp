#pragma once
#include "coop_motion.hpp"
#include <array>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace coop::live {
inline constexpr u16 Port = 27015;
inline constexpr u64 ConnectTimeoutMs = 8000;
inline constexpr u32 TargetBuild = 49788435;
inline constexpr u32 Magic = 0x31434452;
// v7 adds moved-prop state to v6 NPC snapshots.
// v6 adds host-authoritative nearby NPC snapshots to v5 door sync.
// v5 adds reliable door-state deltas to v4 mount and host-world sync.
// v4 adds mount state and host World messages to v3 state batches.
// v3 adds challenge-bound heartbeats and reliable health/damage events to v2.
inline constexpr u16 Version = 7;
inline constexpr u8 SnapshotsPerPacket = 3;
inline constexpr u8 NpcsPerPacket = 8;
inline constexpr u64 NpcSendIntervalMs = 200;
inline constexpr u8 PropsPerPacket = 3;
inline constexpr u8 PropModelNameBytes = 96;
inline constexpr u64 PropSendIntervalMs = 500;
inline constexpr u64 StateSendIntervalMs = SenderTickIntervalMs; // 34 ms, about 29.4 Hz
inline constexpr u64 HeartbeatIntervalMs = 1000;
// Four snapshots behind (133 ms at 30 Hz). 100 ms survived a clean LAN, but
// jitter or a single loss pushed playback into the ceiling clamp, which read as
// choppy motion. 133 ms still feels immediate.
inline constexpr u64 PlayoutDelayMs = 20;
inline constexpr u64 ResendEventMs = 120;
inline constexpr unsigned DoorAttempts = 6;
// World state changes slowly (engine clock, weather), so one message a second
// is enough and leaves the snapshot channel untouched.
inline constexpr u64 WorldSendIntervalMs = 1000;
inline constexpr unsigned EventAttempts = 6;
enum class Message : u8 {
    Hello = 1, Welcome, Spawn, State, Event, Heartbeat, World, Door, Npc, Prop,
    Chat, NpcHit, PlayerName
};
enum class Mode { Offline, Host, Guest };
struct Character {
    const char* name;
    int model, outfit;
};
inline constexpr std::array Characters{
    Character{"John Marston", 0, 0},
    Character{"Jack Marston", 1, 0},
    Character{"Bonnie MacFarlane", 551, 0},
    Character{"Landon Ricketts", 558, 0},
    Character{"Irish", 548, 0},
    Character{"Uncle", 646, 0},
    Character{"John - Elegant Suit", 0, 1},
    Character{"John - Rancher", 0, 10},
    Character{"Jack - Duster Coat", 1, 16},
    Character{"Multiplayer - US Marshal", 837, 0},
};
inline constexpr u16 NoCharacter = 0xffff;
inline constexpr i16 NoWeapon = -1;
inline constexpr u16 Aiming = 1, GoldWeapon = 2, Frozen = 4, TestPartner = 8;
inline constexpr u16 LivePoseFlags = Aiming | GoldWeapon | Frozen | TestPartner;
// Activity bits travel beside the pose so the replica can be driven by the same
// task the peer is in instead of guessing from velocity.
inline constexpr u16 Crouched = 1, Drawn = 2, Sprinting = 4, Mounted = 8,
                     Airborne = 16, Jumping = 32;
inline constexpr u16 LiveActivity = Crouched | Drawn | Sprinting | Mounted |
                                    Airborne | Jumping;
inline constexpr i16 NoMount = -1;
inline constexpr u8 NpcDead = 1;

enum class EventKind : u8 {
    ShotFired = 1, Died = 2, Reloaded = 3, Whistled = 4, Health = 5, Damage = 6
};
struct Event {
    u32 id{};
    EventKind kind{};
    i16 first{NoWeapon}, second{};
    bool operator==(const Event&) const = default;
};

struct Sample {
    Pose pose{};
    u32 tick{};
    i16 model{0};
    i16 variation{0};
    u16 activity{0};
    i16 weapon{NoWeapon};
    i16 mountModel{NoMount};
    Entity mountId{};
    Pose mountPose{};
};
struct ReceivedSample {
    Sample sample{};
    u64 receivedAt{};
};
// Host world state. This is the script-layer stand-in for RAGE's host data
// sync: both games then run the same deterministic population schedule, so
// ambient peds, shop hours and patrols line up without streaming any actor.
struct WorldState {
    u32 timeOfDay{}; // the engine's own Time handle, applied verbatim
    u8 weather{};
    bool operator==(const WorldState&) const = default;
};
struct DoorDelta {
    u32 id{};
    Vec probe{};
    bool locked{}, open{};
    bool operator==(const DoorDelta&) const = default;
};
struct NpcSnapshot {
    Entity id{};
    i16 model{-1}, variation{};
    u16 healthPermille{1000};
    u8 flags{}; // bit 0: dead
    Pose pose{};
};
struct ReceivedNpc {
    NpcSnapshot sample{};
    u64 receivedAt{};
};
inline constexpr std::size_t PlayerNameBytes = 24;
inline constexpr std::size_t ChatTextBytes = 128;

struct PropSnapshot {
    Entity id{};
    std::array<char, PropModelNameBytes> model{};
    Vec origin{}, position{}, orientation{}, velocity{};
    u8 flags{}; // bit 0: moved from origin
};
struct ReceivedProp {
    PropSnapshot sample{};
    u64 receivedAt{};
};
struct ChatMessage {
    u32 id{};
    std::array<char, PlayerNameBytes> sender{};
    std::array<char, ChatTextBytes> text{};
};
struct NpcHit {
    u32 id{};
    Entity npcId{};
    u16 healthPermille{1000};
    u8 flags{}; // bit 0: dead
};
struct MessageData {
    Message kind{};
    u64 guest{}, host{};
    u32 serial{};
    u32 ackEvent{};
    std::array<Sample, SnapshotsPerPacket> samples{};
    u8 count{};
    Event event{};
    WorldState world{};
    DoorDelta door{};
    std::array<NpcSnapshot, NpcsPerPacket> npcs{};
    u8 npcCount{};
    std::array<PropSnapshot, PropsPerPacket> props{};
    u8 propCount{};
    ChatMessage chat{};
    NpcHit npcHit{};
    std::array<char, PlayerNameBytes> playerName{};
};

inline bool knownWeapon(i16 value) {
    return value >= NoWeapon && value <= 37 && !(value >= 26 && value <= 28);
}
inline bool knownModel(i16 value) { return value >= 0 && value < 2048; }
inline bool knownVariation(i16 value) { return value >= 0 && value <= 63; }
inline u16 characterIndex(i16 model, i16 variation) {
    for (u16 i = 0; i < Characters.size(); ++i)
        if (Characters[i].model == model && Characters[i].outfit == variation) return i;
    return NoCharacter;
}
inline const char* characterLabel(i16 model, i16 variation) {
    const auto index = characterIndex(model, variation);
    return index != NoCharacter ? Characters[index].name : "Player 2";
}

inline constexpr std::size_t StampedSampleBytes =
    4 + 2 + 2 + 2 + 2 + PoseBytes + 2 + 4 + PoseBytes;

template<std::size_t N>
inline bool validCString(const std::array<char, N>& text, bool allowEmpty = false) {
    bool terminated{};
    for (char character : text) {
        if (!character) terminated = true;
        else if (terminated || static_cast<unsigned char>(character) < 32) return false;
    }
    return terminated && (allowEmpty || text[0] != 0);
}
inline std::optional<Datagram> encode(const MessageData& data) {
    Writer writer;
    writer.put(Magic, 4); writer.put(Version, 2); writer.put(TargetBuild, 4);
    writer.put(static_cast<u8>(data.kind), 1);
    writer.put(data.guest, 8); writer.put(data.host, 8);
    writer.put(data.serial, 4);
    if (data.kind == Message::State) {
        if (!data.count || data.count > SnapshotsPerPacket) return {};
        writer.put(data.count, 1);
        for (u8 i = 0; i < data.count; ++i) {
            const auto& sample = data.samples[i];
            const bool mounted = (sample.activity & Mounted) != 0;
            if (!knownModel(sample.model) || !knownVariation(sample.variation) ||
                (sample.activity & ~LiveActivity) || !knownWeapon(sample.weapon) ||
                sample.pose.parent || (sample.pose.flags & ~LivePoseFlags) ||
                (mounted != (sample.pose.attachmentRevision != 0)) ||
                (mounted && (!knownModel(sample.mountModel) || sample.mountPose.parent ||
                    sample.mountPose.id != sample.pose.id ||
                    sample.mountPose.attachmentRevision != sample.pose.attachmentRevision)) ||
                (!mounted && sample.mountModel != NoMount) ||
                (i && sample.tick - data.samples[i - 1].tick >= 0x80000000u)) return {};
            const auto snapshot = encodeSnapshot(0, sample.pose.id, {&sample.pose, 1});
            if (!snapshot) return {};
            const auto mountSnapshot = encodeSnapshot(0, sample.pose.id,
                {mounted ? &sample.mountPose : &sample.pose, 1});
            if (!mountSnapshot) return {};
            writer.put(sample.tick, 4);
            writer.put(static_cast<u16>(sample.model), 2);
            writer.put(static_cast<u16>(sample.variation), 2);
            writer.put(sample.activity, 2);
            writer.put(static_cast<u16>(sample.weapon), 2);
            for (auto byte : snapshot->view().subspan(HeaderBytes + 1)) writer.put(byte, 1);
            writer.put(static_cast<u16>(mounted ? sample.mountModel : NoMount), 2);
            writer.put(mounted ? sample.mountId : 0u, 4);
            for (auto byte : mountSnapshot->view().subspan(HeaderBytes + 1)) writer.put(byte, 1);
        }
        writer.put(data.ackEvent, 4);
    } else if (data.kind == Message::Event) {
        if (!data.event.id || data.event.kind < EventKind::ShotFired ||
            data.event.kind > EventKind::Damage) return {};
        if ((data.event.kind == EventKind::Health || data.event.kind == EventKind::Damage) &&
            (data.event.first < 0 || data.event.first > 1000 || data.event.second)) return {};
        writer.put(data.event.id, 4);
        writer.put(static_cast<u8>(data.event.kind), 1);
        writer.put(static_cast<u16>(data.event.first), 2);
        writer.put(static_cast<u16>(data.event.second), 2);
    } else if (data.kind == Message::Heartbeat) {
        if (!data.guest || !data.host || data.serial) return {};
    } else if (data.kind == Message::World) {
        if (!data.guest || !data.host || data.serial ||
            !data.world.timeOfDay || data.world.weather >= 6) return {};
        writer.put(data.world.timeOfDay, 4);
        writer.put(data.world.weather, 1);
    } else if (data.kind == Message::Door) {
        if (!data.guest || !data.host || data.serial || !data.door.id) return {};
        for (const auto coordinate : data.door.probe) {
            if (!std::isfinite(coordinate) || std::abs(coordinate) > 1048600.f) return {};
            writer.put(std::bit_cast<u32>(coordinate), 4);
        }
        writer.put((data.door.locked ? 1u : 0u) | (data.door.open ? 2u : 0u), 1);
        writer.put(data.door.id, 4);
    } else if (data.kind == Message::Npc) {
        if (!data.guest || !data.host || !data.serial || !data.npcCount ||
            data.npcCount > NpcsPerPacket) return {};
        writer.put(data.npcCount, 1);
        for (u8 i = 0; i < data.npcCount; ++i) {
            const auto& npc = data.npcs[i];
            if (!npc.id || npc.pose.id != npc.id || !knownModel(npc.model) ||
                !knownVariation(npc.variation) || npc.healthPermille > 1000 ||
                (npc.flags & ~1u) || npc.pose.parent || npc.pose.attachmentRevision ||
                npc.pose.flags) return {};
            for (u8 previous = 0; previous < i; ++previous)
                if (data.npcs[previous].id == npc.id) return {};
            const auto snapshot = encodeSnapshot(0, npc.id, {&npc.pose, 1});
            if (!snapshot) return {};
            writer.put(npc.id, 4);
            writer.put(static_cast<u16>(npc.model), 2);
            writer.put(static_cast<u16>(npc.variation), 2);
            writer.put(npc.healthPermille, 2);
            writer.put(npc.flags, 1);
            for (auto byte : snapshot->view().subspan(HeaderBytes + 1)) writer.put(byte, 1);
        }
    } else if (data.kind == Message::Prop) {
        if (!data.guest || !data.host || !data.serial || !data.propCount ||
            data.propCount > PropsPerPacket) return {};
        writer.put(data.propCount, 1);
        for (u8 i = 0; i < data.propCount; ++i) {
            const auto& prop = data.props[i];
            bool terminated{};
            for (char character : prop.model) {
                if (!character) terminated = true;
                else if (terminated || static_cast<unsigned char>(character) < 32) return {};
            }
            if (!prop.id || !terminated || !prop.model[0] || (prop.flags & ~1u)) return {};
            for (u8 previous = 0; previous < i; ++previous)
                if (data.props[previous].id == prop.id) return {};
            for (const auto* vector : {&prop.origin, &prop.position, &prop.orientation, &prop.velocity}) {
                for (const auto coordinate : *vector) {
                    if (!std::isfinite(coordinate) || std::abs(coordinate) > 1048600.f) return {};
                    writer.put(std::bit_cast<u32>(coordinate), 4);
                }
            }
            writer.put(prop.id, 4);
            for (const auto character : prop.model) writer.put(static_cast<u8>(character), 1);
            writer.put(prop.flags, 1);
        }
    } else if (data.kind == Message::Chat) {
        if (!data.guest || !data.host || data.serial || !data.chat.id ||
            !validCString(data.chat.sender) || !validCString(data.chat.text)) return {};
        writer.put(data.chat.id, 4);
        for (const auto c : data.chat.sender) writer.put(static_cast<u8>(c), 1);
        for (const auto c : data.chat.text) writer.put(static_cast<u8>(c), 1);
    } else if (data.kind == Message::NpcHit) {
        if (!data.guest || !data.host || data.serial || !data.npcHit.id ||
            !data.npcHit.npcId || data.npcHit.healthPermille > 1000 ||
            (data.npcHit.flags & ~1u)) return {};
        writer.put(data.npcHit.id, 4);
        writer.put(data.npcHit.npcId, 4);
        writer.put(data.npcHit.healthPermille, 2);
        writer.put(data.npcHit.flags, 1);
    } else if (data.kind == Message::PlayerName) {
        if (!data.guest || !data.host || data.serial || !validCString(data.playerName)) return {};
        for (const auto c : data.playerName) writer.put(static_cast<u8>(c), 1);
    }
    return writer.packet;
}

inline std::optional<MessageData> decode(std::span<const u8> bytes) {
    constexpr std::size_t Header = 31;
    if (bytes.size() < Header) return {};
    Reader reader{bytes};
    if (reader.get(4) != Magic || reader.get(2) != Version || reader.get(4) != TargetBuild) return {};
    MessageData data{};
    data.kind = static_cast<Message>(reader.get(1));
    data.guest = reader.get(8); data.host = reader.get(8);
    data.serial = reader.scalar<u32>();
    if (!data.guest) return {};
    switch (data.kind) {
        case Message::Hello:
            if (data.host || data.serial || !reader.bytes.empty()) return {};
            break;
        case Message::Welcome:
            if (!data.host || data.serial > 1 || !reader.bytes.empty()) return {};
            break;
        case Message::Spawn:
            if (!data.host || data.serial || !reader.bytes.empty()) return {};
            break;
        case Message::State: {
            if (!data.host) return {};
            if (reader.bytes.empty()) return {};
            const auto count = reader.scalar<u8>();
            if (!count || count > SnapshotsPerPacket ||
                reader.bytes.size() != std::size_t(count) * StampedSampleBytes + 4) return {};
            for (u8 i = 0; i < count; ++i) {
                Sample sample{};
                sample.tick = reader.scalar<u32>();
                sample.model = static_cast<i16>(reader.get(2));
                sample.variation = static_cast<i16>(reader.get(2));
                sample.activity = reader.scalar<u16>();
                sample.weapon = static_cast<i16>(reader.get(2));
                sample.mountModel = NoMount;
                const bool mounted = (sample.activity & Mounted) != 0;
                if (!knownModel(sample.model) || !knownVariation(sample.variation) ||
                    (sample.activity & ~LiveActivity) || !knownWeapon(sample.weapon)) return {};
                std::array<u8, 1 + PoseBytes> payload{};
                payload[0] = 1;
                for (std::size_t b = 0; b < PoseBytes; ++b) payload[b + 1] = reader.bytes[b];
                reader.bytes = reader.bytes.subspan(PoseBytes);
                if (!decodeSnapshot(Reader{payload}, {&sample.pose, 1}) || sample.pose.parent ||
                    (sample.pose.flags & ~LivePoseFlags) ||
                    (mounted != (sample.pose.attachmentRevision != 0))) return {};
                sample.mountModel = reader.scalar<i16>();
                sample.mountId = reader.scalar<u32>();
                for (std::size_t b = 0; b < PoseBytes; ++b) payload[b + 1] = reader.bytes[b];
                reader.bytes = reader.bytes.subspan(PoseBytes);
                if (!decodeSnapshot(Reader{payload}, {&sample.mountPose, 1}) ||
                    sample.mountPose.parent ||
                    (mounted && (!knownModel(sample.mountModel) ||
                        sample.mountPose.id != sample.pose.id ||
                        sample.mountPose.attachmentRevision != sample.pose.attachmentRevision)) ||
                    (!mounted && sample.mountModel != NoMount)) return {};
                if (i && sample.pose.id != data.samples[0].pose.id) return {};
                if (i && sample.tick - data.samples[i - 1].tick >= 0x80000000u) return {};
                data.samples[i] = sample;
            }
            data.ackEvent = reader.scalar<u32>();
            data.count = count;
            break;
        }
        case Message::World: {
            if (!data.host || reader.bytes.size() != 5) return {};
            data.world.timeOfDay = reader.scalar<u32>();
            data.world.weather = reader.scalar<u8>();
            if (!data.world.timeOfDay || data.world.weather >= 6) return {};
            break;
        }
        case Message::Door: {
            if (!data.host || data.serial || reader.bytes.size() != 17) return {};
            for (auto& coordinate : data.door.probe) {
                coordinate = reader.scalar<float>();
                if (!std::isfinite(coordinate) || std::abs(coordinate) > 1048600.f) return {};
            }
            const auto flags = reader.scalar<u8>();
            data.door.locked = (flags & 1u) != 0;
            data.door.open = (flags & 2u) != 0;
            data.door.id = reader.scalar<u32>();
            if ((flags & ~3u) || !data.door.id) return {};
            break;
        }
        case Message::Npc: {
            if (!data.host || !data.serial || reader.bytes.empty()) return {};
            const auto count = reader.scalar<u8>();
            constexpr std::size_t NpcBytes = 4 + 2 + 2 + 2 + 1 + PoseBytes;
            if (!count || count > NpcsPerPacket ||
                reader.bytes.size() != std::size_t(count) * NpcBytes) return {};
            std::array<u8, 1 + PoseBytes> payload{};
            payload[0] = 1;
            for (u8 i = 0; i < count; ++i) {
                auto& npc = data.npcs[i];
                npc.id = reader.scalar<u32>();
                npc.model = reader.scalar<i16>();
                npc.variation = reader.scalar<i16>();
                npc.healthPermille = reader.scalar<u16>();
                npc.flags = reader.scalar<u8>();
                if (!npc.id || !knownModel(npc.model) || !knownVariation(npc.variation) ||
                    npc.healthPermille > 1000 || (npc.flags & ~1u)) return {};
                for (std::size_t b = 0; b < PoseBytes; ++b) payload[b + 1] = reader.bytes[b];
                reader.bytes = reader.bytes.subspan(PoseBytes);
                if (!decodeSnapshot(Reader{payload}, {&npc.pose, 1}) || npc.pose.id != npc.id ||
                    npc.pose.parent || npc.pose.attachmentRevision || npc.pose.flags) return {};
                for (u8 previous = 0; previous < i; ++previous)
                    if (data.npcs[previous].id == npc.id) return {};
            }
            data.npcCount = count;
            break;
        }
        case Message::Prop: {
            if (!data.host || !data.serial || reader.bytes.empty()) return {};
            const auto count = reader.scalar<u8>();
            constexpr std::size_t PropBytes = 4 + PropModelNameBytes + 4 * 3 * 4 + 1;
            if (!count || count > PropsPerPacket ||
                reader.bytes.size() != std::size_t(count) * PropBytes) return {};
            for (u8 i = 0; i < count; ++i) {
                auto& prop = data.props[i];
                for (auto* vector : {&prop.origin, &prop.position, &prop.orientation, &prop.velocity}) {
                    for (auto& coordinate : *vector) {
                        coordinate = reader.scalar<float>();
                        if (!std::isfinite(coordinate) || std::abs(coordinate) > 1048600.f)
                            return {};
                    }
                }
                prop.id = reader.scalar<u32>();
                bool terminated{};
                for (auto& character : prop.model) {
                    character = reader.scalar<char>();
                    if (!character) terminated = true;
                    else if (terminated || static_cast<unsigned char>(character) < 32)
                        return {};
                }
                prop.flags = reader.scalar<u8>();
                if (!prop.id || !prop.model[0] || !terminated || (prop.flags & ~1u)) return {};
                for (u8 previous = 0; previous < i; ++previous)
                    if (data.props[previous].id == prop.id) return {};
            }
            data.propCount = count;
            break;
        }
        case Message::Event: {
            if (!data.host || reader.bytes.size() != 9) return {};
            data.event.id = reader.scalar<u32>();
            const auto kind = reader.scalar<u8>();
            if (!data.event.id || kind < u8(EventKind::ShotFired) || kind > u8(EventKind::Damage))
                return {};
            data.event.kind = static_cast<EventKind>(kind);
            data.event.first = static_cast<i16>(reader.get(2));
            data.event.second = static_cast<i16>(reader.get(2));
            if (data.event.kind == EventKind::ShotFired && !knownWeapon(data.event.first)) return {};
            if ((data.event.kind == EventKind::Health || data.event.kind == EventKind::Damage) &&
                (data.event.first < 0 || data.event.first > 1000 || data.event.second)) return {};
            break;
        }
        case Message::Heartbeat:
            if (!data.host || data.serial || !reader.bytes.empty()) return {};
            break;
        case Message::Chat: {
            if (!data.host || data.serial ||
                reader.bytes.size() != 4 + PlayerNameBytes + ChatTextBytes) return {};
            data.chat.id = reader.scalar<u32>();
            for (auto& c : data.chat.sender) c = reader.scalar<char>();
            for (auto& c : data.chat.text) c = reader.scalar<char>();
            if (!data.chat.id || !validCString(data.chat.sender) ||
                !validCString(data.chat.text)) return {};
            break;
        }
        case Message::NpcHit: {
            if (!data.host || data.serial || reader.bytes.size() != 11) return {};
            data.npcHit.id = reader.scalar<u32>();
            data.npcHit.npcId = reader.scalar<u32>();
            data.npcHit.healthPermille = reader.scalar<u16>();
            data.npcHit.flags = reader.scalar<u8>();
            if (!data.npcHit.id || !data.npcHit.npcId ||
                data.npcHit.healthPermille > 1000 || (data.npcHit.flags & ~1u)) return {};
            break;
        }
        case Message::PlayerName: {
            if (!data.host || data.serial || reader.bytes.size() != PlayerNameBytes) return {};
            for (auto& c : data.playerName) c = reader.scalar<char>();
            if (!validCString(data.playerName)) return {};
            break;
        }
        default: return {};
    }
    return data;
}

class UdpSession {
public:
    UdpSession();
    ~UdpSession();
    UdpSession(const UdpSession&) = delete;
    UdpSession& operator=(const UdpSession&) = delete;
    bool open(Mode mode, const char* ipv4, u16 port = Port);
    void close();
    // Poll each frame to drain input; outgoing snapshots use a fixed cadence.
    void poll(u64 milliseconds, const std::optional<Sample>& local);
    Mode mode() const;
    bool connected() const;
    bool worldAuthority() const;
    bool timedOut() const;
    int error() const;
    u32 generation() const;
    u32 receivedSerial() const;
    u64 receivedAt() const;
    const std::optional<Sample>& remote() const;
    std::vector<ReceivedSample> takeReceived();
    // Every snapshot from the most recent datagram, oldest first.
    std::span<const Sample> batch() const;
    // Playout clock: render a configurable delay behind the sender tick.
    u32 playoutTick(u64 now) const;
    float playoutFraction(u64 now) const;
    u32 latestTick() const;
    // Monotonic sender tick of the latest state sample; this is not a packet count.
    u32 sentTick() const;
    unsigned clockDriftTicks() const;
    // Reliable one-shot events. Queue on the sender, drain on the receiver.
    bool queueEvent(EventKind kind, i16 first = 0, i16 second = 0);
    std::vector<Event> takeEvents();
    unsigned pendingEvents() const;
    bool queueDoor(const DoorDelta& door);
    std::vector<DoorDelta> takeDoors();
    void submitNpcs(std::span<const NpcSnapshot> samples);
    std::vector<ReceivedNpc> takeNpcs();
    void submitProps(std::span<const PropSnapshot> samples);
    std::vector<ReceivedProp> takeProps();
    // Host world state. Publish is throttled to one message a second by the
    // transport; the receiver keeps the newest one it decoded.
    void submitWorld(const WorldState& state);
    const std::optional<WorldState>& world() const;
    u64 worldReceivedAt() const;
    void setLocalName(std::string_view name);
    std::string remoteName() const;
    bool sendChat(std::string_view text);
    std::vector<ChatMessage> takeChats();
    bool queueNpcHit(Entity npcId, u16 healthPermille, bool dead);
    std::vector<NpcHit> takeNpcHits();
private:
    struct State;
    float playout(u64 now) const;
    State* state_;
};
bool validSessionAddress(const char* address);
} // namespace coop::live
