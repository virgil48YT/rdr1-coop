#pragma once
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace coop {
using u8 = std::uint8_t;
using u16 = std::uint16_t;
using u32 = std::uint32_t;
using u64 = std::uint64_t;
using i8 = std::int8_t;
using i16 = std::int16_t;
using i32 = std::int32_t;
using Entity = u32; // Zero is null. IDs are monotonic within one session epoch.
using Cell = std::array<i16, 3>;
using Vec = std::array<float, 3>;
using Quat = std::array<float, 4>; // x, y, z, w

enum class Kind : u8 {
    Snapshot = 1, Mission = 2, Input = 3,
    Hello = 4, Welcome, Ready, BaselineChunk, ClockProbe, Spawn, Lifecycle,
    InputAck, Animation, Attachment, MountState, MountIntent, Ragdoll, Traversal,
    Rope, TrainState, Fire, Projectile, Damage, ReviveIntent, PaintCommit, Burst,
    LedgerIntent, Ledger, Equipment, World, WorldEvent, Law, ObjectiveIntent,
    Cutscene, Activity, Resync
};
struct Header { Kind kind; u32 epoch, tick; };
struct Pose {
    Entity id, parent;
    u16 attachmentRevision, flags;
    Cell cell, positionCm, velocityCms;
    u64 rotation; // 47 bits, smallest three
    i16 aimYaw, aimPitch; // centidegrees
};
struct Mission {
    u32 instance, revision;
    u16 mission, checkpoint, stage;
    u64 objectives;
    bool operator==(const Mission&) const = default;
};
struct Input {
    u32 sequence;
    i8 moveX, moveY;
    i16 yaw, pitch;
    u16 held;
};

struct Hello {
    u16 protocol;
    u64 capabilities;
    std::array<u8, 32> executable, manifest;
    std::array<u8, 16> ticket;
};
struct Welcome { u32 epoch, baseline, tick; u8 slot; Entity actor; };
struct Ready { u32 baseline, lastJournalRevision; u8 stage; };
struct BaselineChunk { u32 baseline, baseJournalRevision; u16 index, total, bytes; };
struct ClockProbe { u32 serial, hostTick; u64 echoedLocalMicros; };
struct Spawn {
    Entity actor, owner;
    u16 model, outfit, generation; // generation is for the local handle binding
    u8 kind;
};
struct Animation {
    Entity actor;
    u32 startTick;
    u16 clip, phase, revision;
    i16 speed; // Q8.8
    u8 layer, action;
};
struct Attachment {
    Entity actor, parent;
    u32 startTick;
    u16 revision;
    u8 seat, mode;
};
struct MountState { Entity mount, owner; u16 stamina, revision; };
struct MountIntent { u32 request; Entity mount; u8 action, seat; };
struct Ragdoll { Entity actor; u32 startTick; Cell impulseCms; u16 revision; u8 cause; };
struct Traversal { Entity actor, anchor; u32 startTick; u16 revision; u8 mode; };
struct Rope { Entity from, to; u32 startTick; u16 revision, lengthCm; u8 state; };
struct Fire {
    u32 shot, inputSequence, estimatedHostTick;
    u16 weapon;
    i16 yaw, pitch;
};
struct Damage {
    Entity source, target;
    u32 event, shot, bleedUntil;
    u16 healthAfter;
    u8 limb, lifeState;
};
struct Paint {
    u32 request;
    Entity target;
    u8 limb;
};
struct Burst { Entity actor; u32 request, firstTick; u8 count, gapTicks; };
struct PaintCommit {
    u32 request;
    u8 count;
    std::array<Paint, 8> marks;
};
struct LedgerIntent { u64 request; Entity source; u32 expectedRevision; u16 item, count; u8 action; };
struct Ledger {
    u64 transaction, request;
    u32 revision;
    Entity actor;
    i32 moneyDelta;
    u16 item;
    i16 countDelta, honorDelta, fameDelta;
    u8 result;
};
struct World {
    u32 referenceTick, minuteQ16, weatherStart, weatherEnd, seed;
    u16 weatherFrom, weatherTo, populationPermille;
};
struct WorldEvent { u32 event, tick, seed; u16 recipe; Cell cell; u8 phase; };
struct Law {
    Entity actor, witness;
    u32 revision, bountyCents;
    u16 jurisdiction;
    u8 wanted, witnessState;
};
struct Cutscene {
    u32 instance, revision, startTick, exitTick;
    u16 scene, exitMarker;
    u8 phase; // prepare, ready, commit, exit
};
struct Activity {
    u32 instance, revision, deadline;
    Entity actor;
    u16 action, value;
    u8 kind, participantMask;
};
struct TrainState { Entity train; u32 tick; u16 route; i32 distanceCm; i16 speedCms; };
struct Lifecycle { Entity actor; u32 journalRevision, tick; u8 action; };
struct InputAck { u32 lastAppliedInput, authoritativeTick; Entity actor; };
struct Equipment { Entity actor, horse; u32 revision; u16 equipped, ammoInClip; u8 action; };
struct Projectile { Entity source, projectile; u32 shot, tick; u16 recipe; u8 phase; };
struct ReviveIntent { u32 request; Entity target; u8 action; };
struct ObjectiveIntent { u32 instance, request; Entity subject; u16 trigger; };
struct Resync { u32 baseline, lastJournalRevision; u8 reason; };

inline constexpr u16 Protocol = 1;
inline constexpr u16 Magic = 0x4352;
inline constexpr std::size_t HeaderBytes = 13;
inline constexpr std::size_t PoseBytes = 40;
inline constexpr std::size_t InputBytes = 12;
inline constexpr std::size_t MissionBytes = 22;
inline constexpr std::size_t MaxPoses = 28;
inline constexpr u16 PoseFlagMask = 0x003f;

struct Datagram {
    std::array<u8, 1134> bytes{};
    std::size_t size{};
    std::span<const u8> view() const { return {bytes.data(), size}; }
};

struct Writer {
    Datagram packet;
    void put(u64 value, unsigned bytes) {
        for (unsigned i = 0; i < bytes; ++i)
            packet.bytes[packet.size++] = static_cast<u8>(value >> (8 * i));
    }
    void vec(const Cell& value) {
        for (auto v : value) put(static_cast<u16>(v), 2);
    }
    void header(Header h) {
        put(Magic, 2); put(Protocol, 2); put(static_cast<u8>(h.kind), 1);
        put(h.epoch, 4); put(h.tick, 4);
    }
};
struct Reader {
    std::span<const u8> bytes;
    u64 get(unsigned count) {
        u64 value{};
        for (unsigned i = 0; i < count; ++i) value |= u64(bytes[i]) << (8 * i);
        bytes = bytes.subspan(count);
        return value;
    }
    template<class T> T scalar() {
        T value;
        if constexpr (sizeof(T) == 1) value = std::bit_cast<T>(u8(get(1)));
        else if constexpr (sizeof(T) == 2) value = std::bit_cast<T>(u16(get(2)));
        else if constexpr (sizeof(T) == 4) value = std::bit_cast<T>(u32(get(4)));
        else value = std::bit_cast<T>(u64(get(8)));
        return value;
    }
    Cell vec() { return {scalar<i16>(), scalar<i16>(), scalar<i16>()}; }
    std::optional<Header> header() {
        if (bytes.size() < HeaderBytes || get(2) != Magic || get(2) != Protocol)
            return {};
        const auto kind = static_cast<Kind>(get(1));
        return Header{kind, scalar<u32>(), scalar<u32>()};
    }
};

inline bool newer(u32 value, u32 previous) {
    const auto distance = value - previous;
    return distance != 0 && distance < 0x80000000u;
}

inline std::optional<u64> packRotation(Quat q) {
    double norm{};
    unsigned largest{};
    for (unsigned i = 0; i < q.size(); ++i) {
        if (std::abs(q[i]) > std::abs(q[largest])) largest = i;
        norm += double(q[i]) * q[i];
    }
    if (!std::isfinite(norm) || norm <= 0.0) return {};
    constexpr double scale = 16383.0 * 1.414213562373095;
    const auto factor = std::copysign(scale / std::sqrt(norm), q[largest]);
    u64 result = largest;
    unsigned shift = 2;
    for (unsigned i = 0; i < q.size(); ++i) {
        if (i == largest) continue;
        const auto s = std::lround(q[i] * factor);
        result |= (u64(s) & 0x7fff) << shift;
        shift += 15;
    }
    return result;
}

inline std::optional<Quat> unpackRotation(u64 bits) {
    if (bits >> 47) return {};
    const auto largest = bits & 3;
    bits >>= 2;
    Quat q{};
    double sum{};
    for (unsigned i = 0; i < q.size(); ++i) {
        if (i == largest) continue;
        const int raw = static_cast<int>(bits & 0x7fff);
        const int signedValue = raw < 0x4000 ? raw : raw - 0x8000;
        if (signedValue == -16384) return {};
        q[i] = static_cast<float>(signedValue / (16383.0 * 1.414213562373095));
        sum += double(q[i]) * q[i];
        bits >>= 15;
    }
    if (sum > 0.7501) return {};
    q[largest] = static_cast<float>(std::sqrt(1.0 - sum));
    for (float v : q) if (std::abs(v) > q[largest] + 0.00015f) return {};
    return q;
}

inline bool quantizePosition(Vec meters, Cell& cells, Cell& local) {
    for (unsigned i = 0; i < meters.size(); ++i) {
        if (!std::isfinite(meters[i]) || std::abs(meters[i]) > 1048600.0f) return false;
        const auto cm = std::llround(double(meters[i]) * 100.0);
        const auto cell = static_cast<i32>(std::floor(double(cm) / 3200.0));
        if (cell < -32768 || cell > 32767) return false;
        cells[i] = static_cast<i16>(cell);
        local[i] = static_cast<i16>(cm - std::int64_t(cell) * 3200);
    }
    return true;
}

inline bool validPose(const Pose& p) {
    if (!p.id || p.parent == p.id || (p.flags & ~PoseFlagMask) ||
        p.aimYaw < -18000 || p.aimYaw > 18000 ||
        p.aimPitch < -9000 || p.aimPitch > 9000 || !unpackRotation(p.rotation))
        return false;
    for (unsigned i = 0; i < 3; ++i) {
        if (p.parent) {
            if (p.cell[i] != 0) return false;
        } else if (p.positionCm[i] < 0 || p.positionCm[i] >= 3200) return false;
    }
    return true;
}

inline std::optional<Datagram> encodeSnapshot(u32 epoch, u32 tick, std::span<const Pose> poses) {
    if (poses.size() > MaxPoses) return {};
    Writer w;
    w.header({Kind::Snapshot, epoch, tick});
    w.put(poses.size(), 1);
    for (const auto& p : poses) {
        if (!validPose(p)) return {};
        w.put(p.id, 4); w.put(p.parent, 4);
        w.put(p.attachmentRevision, 2); w.put(p.flags, 2);
        w.vec(p.cell); w.vec(p.positionCm); w.vec(p.velocityCms);
        w.put(p.rotation, 6);
        w.put(static_cast<u16>(p.aimYaw), 2); w.put(static_cast<u16>(p.aimPitch), 2);
    }
    return w.packet;
}

inline std::optional<std::size_t> decodeSnapshot(Reader r, std::span<Pose> out) {
    if (r.bytes.empty()) return {};
    const auto count = r.scalar<u8>();
    if (count > MaxPoses || count > out.size() || r.bytes.size() != count * PoseBytes)
        return {};
    for (unsigned i = 0; i < count; ++i) {
        Pose p{};
        p.id = r.scalar<u32>(); p.parent = r.scalar<u32>();
        p.attachmentRevision = r.scalar<u16>(); p.flags = r.scalar<u16>();
        p.cell = r.vec(); p.positionCm = r.vec(); p.velocityCms = r.vec();
        p.rotation = r.get(6);
        p.aimYaw = r.scalar<i16>(); p.aimPitch = r.scalar<i16>();
        if (!validPose(p)) return {};
        for (unsigned j = 0; j < i; ++j) if (out[j].id == p.id) return {};
        out[i] = p;
    }
    return count;
}

inline Datagram encodeMission(u32 epoch, u32 tick, const Mission& m) {
    Writer w;
    w.header({Kind::Mission, epoch, tick});
    w.put(m.instance, 4); w.put(m.revision, 4);
    w.put(m.mission, 2); w.put(m.checkpoint, 2); w.put(m.stage, 2);
    w.put(m.objectives, 8);
    return w.packet;
}

inline std::optional<Mission> decodeMission(Reader r) {
    if (r.bytes.size() != MissionBytes) return {};
    Mission m{r.scalar<u32>(), r.scalar<u32>(), r.scalar<u16>(),
              r.scalar<u16>(), r.scalar<u16>(), r.scalar<u64>()};
    if (!m.revision) return {};
    return m;
}

inline Datagram encodeInput(u32 epoch, u32 tick, const Input& input) {
    Writer w;
    w.header({Kind::Input, epoch, tick});
    w.put(input.sequence, 4);
    w.put(static_cast<u8>(input.moveX), 1); w.put(static_cast<u8>(input.moveY), 1);
    w.put(static_cast<u16>(input.yaw), 2); w.put(static_cast<u16>(input.pitch), 2);
    w.put(input.held, 2);
    return w.packet;
}

inline std::optional<Input> decodeInput(Reader r) {
    if (r.bytes.size() != InputBytes) return {};
    Input i{r.scalar<u32>(), r.scalar<i8>(), r.scalar<i8>(),
            r.scalar<i16>(), r.scalar<i16>(), r.scalar<u16>()};
    if (i.moveX == -128 || i.moveY == -128 || std::abs(int(i.yaw)) > 18000 ||
        std::abs(int(i.pitch)) > 9000 || (i.held & 0xffc0)) return {};
    return i;
}
} // namespace coop

