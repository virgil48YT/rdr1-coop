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
// v11 replaces the redundant NPC ID with a mount link and adds intoxication.
// v10 adds mount health and ride-scoped impacts.
// v9 carries timed reactions, shot targets and NPC activity.
// v8 adds a relay stream generation to the common header.
// v7 adds moved-prop state to v6 NPC snapshots.
// v6 adds host-authoritative nearby NPC snapshots to v5 door sync.
// v5 adds reliable door-state deltas to v4 mount and host-world sync.
// v4 adds mount state and host World messages to v3 state batches.
// v3 adds challenge-bound heartbeats and reliable health/damage events to v2.
inline constexpr u16 Version = 11;
inline constexpr std::size_t LiveHeaderBytes = 35;
inline constexpr u8 SnapshotsPerPacket = 3;
inline constexpr u8 NpcsPerPacket = 8;
inline constexpr std::size_t MaxNearbyNpcs = 48;
inline constexpr float InterestMeters = 85.f;
static_assert(LiveHeaderBytes + 1 + NpcsPerPacket * (17 + PoseBytes) <= 512);
inline constexpr u64 NpcSendIntervalMs = 100;
inline constexpr u8 PropsPerPacket = 3;
inline constexpr u8 PropModelNameBytes = 96;
inline constexpr u64 PropSendIntervalMs = 250;
inline constexpr u64 StateSendIntervalMs = SenderTickIntervalMs; // 34 ms, about 29.4 Hz
inline constexpr u64 HeartbeatIntervalMs = 1000;
inline constexpr u64 ResendEventMs = 120;
inline constexpr unsigned DoorAttempts = 6;
// World state changes slowly (engine clock, weather), so one message a second
// is enough and leaves the snapshot channel untouched.
inline constexpr u64 WorldSendIntervalMs = 1000;
inline constexpr unsigned EventAttempts = 6;
enum class Message : u8 {
    Hello = 1, Welcome, Spawn, State, Event, Heartbeat, World, Door, Npc, Prop,
    Chat, NpcHit, PlayerName, Roster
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
                     Airborne = 16, Jumping = 32, Fallen = 64, Reloading = 128,
                     DoorKick = 256, HatIdle = 512, Drunk = 1024;
inline constexpr u16 LiveActivity = Crouched | Drawn | Sprinting | Mounted |
                                    Airborne | Jumping | Fallen | Reloading | DoorKick | HatIdle | Drunk;
inline constexpr i16 NoMount = -1;
inline constexpr u8 NpcDead = 1, NpcCrouched = 2, NpcDrawn = 4, NpcFallen = 8,
                    NpcReloading = 16, NpcHuman = 32, NpcDrunk = 64;
inline constexpr u8 NpcFlags = NpcDead | NpcCrouched | NpcDrawn | NpcFallen | NpcReloading | NpcHuman | NpcDrunk;

enum class EventKind : u8 {
    ShotFired = 1, Died = 2, Reloaded = 3, Whistled = 4, Health = 5, Damage = 6, Knockdown = 7,
    MountHit = 8, MountLost = 9, RiderThrown = 10
};
struct Event {
    u32 id{};
    EventKind kind{};
    i16 first{NoWeapon}, second{};
    u32 tick{};
    Entity source{}; // shot origin or rider-scoped mount ID, never a local handle
    Vec target{};
    bool operator==(const Event&) const = default;
};

inline bool knownWeapon(i16 value) {
    return value >= NoWeapon && value <= 37 && !(value >= 26 && value <= 28);
}
inline bool rideEvent(EventKind kind) {
    return kind == EventKind::MountHit || kind == EventKind::MountLost ||
           kind == EventKind::RiderThrown;
}

struct Ride {
    Entity id{};
    u16 revision{};
    bool operator==(const Ride&) const = default;
    bool matches(const Event& e) const {
        return id && revision && id == e.source && revision == static_cast<u16>(e.second);
    }
    i16 token() const { return std::bit_cast<i16>(revision); }
};

inline bool validEvent(const Event& event) {
    if (!event.id || event.kind < EventKind::ShotFired || event.kind > EventKind::RiderThrown)
        return false;
    if (event.kind == EventKind::ShotFired) {
        for (auto v : event.target)
            if (!std::isfinite(v) || std::abs(v) > 1048600.f) return false;
        return event.first >= 0 && knownWeapon(event.first) && !event.second;
    }
    if (rideEvent(event.kind))
        return event.source && event.second && event.target == Vec{} && event.first >= 0 &&
               event.first <= (event.kind == EventKind::MountHit ? 1000 : 0);
    if (event.source || event.target != Vec{}) return false;
    if (event.kind == EventKind::Knockdown) return !event.first && !event.second;
    if (event.kind == EventKind::Health || event.kind == EventKind::Damage)
        return event.first >= 0 && event.first <= 1000 && !event.second;
    return true;
}

struct Sample {
    Pose pose{};
    u32 tick{};
    i16 model{0};
    i16 variation{0};
    u16 activity{0};
    i16 weapon{NoWeapon};
    i16 mountModel{NoMount};
    Entity mountId{};
    Entity hostMount{}; // guest riding a horse from the host roster
    u16 mountHealth{1000};
    Pose mountPose{};
};
struct ReceivedSample {
    Sample sample{};
    u64 receivedAt{};
};
// Host clock and weather. NPCs have their own stream.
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
    Entity id{}, mountId{};
    i16 model{-1}, variation{};
    u16 healthPermille{1000};
    u8 flags{};
    Pose pose{};
    i16 weapon{NoWeapon};
    u32 tick{};
};
inline bool validNpcLinks(const NpcSnapshot& npc) {
    if (npc.mountId && (npc.mountId == npc.id || (npc.flags & NpcDead))) return false;
    return (npc.flags & NpcHuman) || (!npc.mountId && !(npc.flags & NpcDrunk));
}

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
    u8 flags{}; // NpcDead or NpcFallen
};
// Shots are independent. A missing shot never stalls newer actions.
struct ShotWindow {
    u32 latest{};
    u64 bits{};
    bool contains(u32 id) const {
        const auto age = latest - id;
        return id && latest && age < 64 && (bits & (u64{1} << age));
    }
    bool insert(u32 id) {
        if (!id || contains(id)) return false;
        if (!latest || newer(id, latest)) {
            const auto delta = id - latest;
            bits = delta >= 64 ? 1 : (bits << delta) | 1;
            latest = id;
        } else {
            const auto age = latest - id;
            if (age >= 64) return false;
            bits |= u64{1} << age;
        }
        return true;
    }
};

struct Delivery {
    ShotWindow shots;
    u32 door{}, chat{}, hit{};
};
inline constexpr std::size_t AckBytes = 4 + 4 + 8 + 4 + 4 + 4;

// Full host membership is independent of the delivery of individual chunks.
// An empty roster explicitly clears a previously populated area.
struct NpcRoster {
    u32 tick{};
    u8 count{};
    std::array<Entity, MaxNearbyNpcs> ids{};

    bool contains(Entity id) const {
        if (count > ids.size()) return false;
        return std::find(ids.begin(), ids.begin() + count, id) != ids.begin() + count;
    }
    bool valid() const {
        if (count > ids.size()) return false;
        for (u8 i = 0; i < count; ++i)
            if (!ids[i] || std::find(ids.begin(), ids.begin() + i, ids[i]) != ids.begin() + i)
                return false;
        return true;
    }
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
    u32 stream{};
    Delivery delivery{};
    NpcRoster roster{};
};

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
    4 + 2 + 2 + 2 + 2 + PoseBytes + 2 + 4 + 4 + 2 + PoseBytes;

static_assert(LiveHeaderBytes + 1 + SnapshotsPerPacket * StampedSampleBytes + AckBytes <= 512);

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
    writer.put(data.stream, 4);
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
                (mounted && (!sample.mountId || sample.mountHealth > 1000 || !knownModel(sample.mountModel) ||
                    sample.mountPose.parent ||
                    sample.mountPose.id != sample.pose.id ||
                    sample.mountPose.attachmentRevision != sample.pose.attachmentRevision)) ||
                (!mounted && (sample.mountModel != NoMount || sample.mountId ||
                        sample.hostMount || sample.mountHealth != 1000)) ||
                (i && !newer(sample.tick, data.samples[i - 1].tick))) return {};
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
            writer.put(sample.mountId, 4);
            writer.put(sample.hostMount, 4);
            writer.put(sample.mountHealth, 2);
            for (auto byte : mountSnapshot->view().subspan(HeaderBytes + 1)) writer.put(byte, 1);
        }
        writer.put(data.ackEvent, 4);
        writer.put(data.delivery.shots.latest, 4);
        writer.put(data.delivery.shots.bits, 8);
        writer.put(data.delivery.door, 4);
        writer.put(data.delivery.chat, 4);
        writer.put(data.delivery.hit, 4);
    } else if (data.kind == Message::Event) {
        if (!data.guest || !data.host || data.serial || !validEvent(data.event)) return {};
        writer.put(data.event.id, 4);
        writer.put(static_cast<u8>(data.event.kind), 1);
        writer.put(static_cast<u16>(data.event.first), 2);
        writer.put(static_cast<u16>(data.event.second), 2);
        writer.put(data.event.tick, 4);
        if (rideEvent(data.event.kind)) writer.put(data.event.source, 4);
        if (data.event.kind == EventKind::ShotFired) {
            writer.put(data.event.source, 4);
            for (float v : data.event.target) writer.put(std::bit_cast<u32>(v), 4);
        }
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
    } else if (data.kind == Message::Roster) {
        if (!data.guest || !data.host || !data.serial || !data.roster.valid()) return {};
        writer.put(data.roster.tick, 4);
        writer.put(data.roster.count, 1);
        for (u8 i = 0; i < data.roster.count; ++i) writer.put(data.roster.ids[i], 4);
    } else if (data.kind == Message::Npc) {
        if (!data.guest || !data.host || !data.serial || !data.npcCount ||
            data.npcCount > NpcsPerPacket) return {};
        writer.put(data.npcCount, 1);
        for (u8 i = 0; i < data.npcCount; ++i) {
            const auto& npc = data.npcs[i];
            if (!npc.id || !validNpcLinks(npc) || npc.pose.id != npc.id || !knownModel(npc.model) ||
                !knownVariation(npc.variation) || npc.healthPermille > 1000 ||
                (npc.flags & ~NpcFlags) || !knownWeapon(npc.weapon) || npc.pose.parent || npc.pose.attachmentRevision ||
                npc.pose.flags) return {};
            for (u8 previous = 0; previous < i; ++previous)
                if (data.npcs[previous].id == npc.id) return {};
            const auto snapshot = encodeSnapshot(0, npc.id, {&npc.pose, 1});
            if (!snapshot) return {};
            writer.put(npc.mountId, 4); // pose already contains the NPC ID
            writer.put(static_cast<u16>(npc.model), 2);
            writer.put(static_cast<u16>(npc.variation), 2);
            writer.put(npc.healthPermille, 2);
            writer.put(npc.flags, 1);
            writer.put(static_cast<u16>(npc.weapon), 2);
            writer.put(npc.tick, 4);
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
            (data.npcHit.flags & ~(NpcDead | NpcFallen))) return {};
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
    if (bytes.size() < LiveHeaderBytes) return {};
    Reader reader{bytes};
    if (reader.get(4) != Magic || reader.get(2) != Version || reader.get(4) != TargetBuild) return {};
    MessageData data{};
    data.kind = static_cast<Message>(reader.get(1));
    data.guest = reader.get(8); data.host = reader.get(8);
    data.serial = reader.scalar<u32>();
    data.stream = reader.scalar<u32>();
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
                reader.bytes.size() != std::size_t(count) * StampedSampleBytes + AckBytes) return {};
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
                sample.hostMount = reader.scalar<u32>();
                sample.mountHealth = reader.scalar<u16>();
                for (std::size_t b = 0; b < PoseBytes; ++b) payload[b + 1] = reader.bytes[b];
                reader.bytes = reader.bytes.subspan(PoseBytes);
                if (!decodeSnapshot(Reader{payload}, {&sample.mountPose, 1}) ||
                    sample.mountPose.parent ||
                    (mounted && (!sample.mountId || sample.mountHealth > 1000 || !knownModel(sample.mountModel) ||
                        sample.mountPose.id != sample.pose.id ||
                        sample.mountPose.attachmentRevision != sample.pose.attachmentRevision)) ||
                    (!mounted && (sample.mountModel != NoMount || sample.mountId ||
                        sample.hostMount || sample.mountHealth != 1000))) return {};
                if (i && sample.pose.id != data.samples[0].pose.id) return {};
                if (i && !newer(sample.tick, data.samples[i - 1].tick)) return {};
                data.samples[i] = sample;
            }
            data.ackEvent = reader.scalar<u32>();
            data.delivery.shots.latest = reader.scalar<u32>();
            data.delivery.shots.bits = reader.get(8);
            data.delivery.door = reader.scalar<u32>();
            data.delivery.chat = reader.scalar<u32>();
            data.delivery.hit = reader.scalar<u32>();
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
        case Message::Roster: {
            if (!data.host || !data.serial || reader.bytes.size() < 5) return {};
            data.roster.tick = reader.scalar<u32>();
            data.roster.count = reader.scalar<u8>();
            if (data.roster.count > MaxNearbyNpcs ||
                reader.bytes.size() != std::size_t(data.roster.count) * 4) return {};
            for (u8 i = 0; i < data.roster.count; ++i) data.roster.ids[i] = reader.scalar<u32>();
            if (!data.roster.valid()) return {};
            break;
        }
        case Message::Npc: {
            if (!data.host || !data.serial || reader.bytes.empty()) return {};
            const auto count = reader.scalar<u8>();
            constexpr std::size_t NpcBytes = 4 + 2 + 2 + 2 + 1 + 2 + 4 + PoseBytes;
            if (!count || count > NpcsPerPacket ||
                reader.bytes.size() != std::size_t(count) * NpcBytes) return {};
            std::array<u8, 1 + PoseBytes> payload{};
            payload[0] = 1;
            for (u8 i = 0; i < count; ++i) {
                auto& npc = data.npcs[i];
                npc.mountId = reader.scalar<u32>();
                npc.model = reader.scalar<i16>();
                npc.variation = reader.scalar<i16>();
                npc.healthPermille = reader.scalar<u16>();
                npc.flags = reader.scalar<u8>();
                npc.weapon = reader.scalar<i16>();
                npc.tick = reader.scalar<u32>();
                if (!knownModel(npc.model) || !knownVariation(npc.variation) ||
                    npc.healthPermille > 1000 || (npc.flags & ~NpcFlags) || !knownWeapon(npc.weapon)) return {};
                for (std::size_t b = 0; b < PoseBytes; ++b) payload[b + 1] = reader.bytes[b];
                reader.bytes = reader.bytes.subspan(PoseBytes);
                if (!decodeSnapshot(Reader{payload}, {&npc.pose, 1}) ||
                    npc.pose.parent || npc.pose.attachmentRevision || npc.pose.flags) return {};
                npc.id = npc.pose.id;
                if (!validNpcLinks(npc)) return {};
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
            if (!data.host || data.serial || reader.bytes.size() < 13) return {};
            data.event.id = reader.scalar<u32>();
            data.event.kind = static_cast<EventKind>(reader.scalar<u8>());
            data.event.first = static_cast<i16>(reader.get(2));
            data.event.second = static_cast<i16>(reader.get(2));
            data.event.tick = reader.scalar<u32>();
            if (rideEvent(data.event.kind)) {
                if (reader.bytes.size() != 4) return {};
                data.event.source = reader.scalar<u32>();
            } else if (data.event.kind == EventKind::ShotFired) {
                if (reader.bytes.size() != 16) return {};
                data.event.source = reader.scalar<u32>();
                for (auto& v : data.event.target) v = reader.scalar<float>();
            }
            if (!reader.bytes.empty() || !validEvent(data.event)) return {};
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
                data.npcHit.healthPermille > 1000 || (data.npcHit.flags & ~(NpcDead | NpcFallen))) return {};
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
    // Adaptive playout with at most 1.25 ticks of prediction.
    u32 playoutTick(u64 now) const;
    float playoutFraction(u64 now) const;
    u32 latestTick() const;
    // Monotonic sender tick of the latest state sample; this is not a packet count.
    u32 sentTick() const;
    unsigned bufferMs() const;
    unsigned jitterMs() const;
    unsigned clockDriftTicks() const;
    // Reliable one-shot events. Queue on the sender, drain on the receiver.
    bool queueEvent(EventKind kind, i16 first = 0, i16 second = 0, Entity source = 0, Vec target = {});
    std::vector<Event> takeEvents();
    unsigned pendingEvents() const;
    bool queueDoor(const DoorDelta& door);
    std::vector<DoorDelta> takeDoors();
    void submitNpcs(std::span<const NpcSnapshot> samples);
    std::vector<ReceivedNpc> takeNpcs();
    std::optional<NpcRoster> takeRoster();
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
    bool queueNpcHit(Entity npcId, u16 healthPermille, bool dead, bool fallen = false);
    std::vector<NpcHit> takeNpcHits();
private:
    struct State;
    double playout(u64 now) const;
    State* state_;
};
bool validSessionAddress(const char* address);
} // namespace coop::live
