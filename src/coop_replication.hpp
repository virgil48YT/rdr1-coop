#pragma once
#include "coop_live.hpp"
#include <deque>

namespace coop::live {
// Gameplay flags must change at the same tick as the body they describe.
class PlayerTimeline {
    std::deque<Sample> states_;
public:
    void push(const Sample& sample) {
        if (!states_.empty() && !newer(sample.tick, states_.back().tick)) return;
        states_.push_back(sample);
        if (states_.size() > 64) states_.pop_front();
    }

    const Sample* at(u32 tick) const {
        for (auto it = states_.rbegin(); it != states_.rend(); ++it)
            if (!newer(it->tick, tick)) return &*it;
        return nullptr;
    }
};

class Membership {
    u32 tick_{};
    unsigned misses_{};
public:
    void observe(u32 tick) { tick_ = tick; misses_ = 0; }
    void scan(u32 tick, bool present) {
        if (newer(tick_, tick)) return;
        if (present) misses_ = 0;
        else ++misses_;
    }
    bool expired() const { return misses_ >= 2; }
};

// An observed fall has one origin. Keep a replay from looking like a new
// local impact while the other endpoint is receiving the same transition.
class FallMirror {
    bool observed_{}, reported_{};
    u64 quietUntil_{};
public:
    void replay(u64 now) { quietUntil_ = now + 1600; }
    bool report(bool down, bool peerDown, u64 now) {
        const bool edge = down && !observed_;
        observed_ = down;
        if (peerDown) replay(now);
        if (!edge || now < quietUntil_) return false;
        replay(now);
        return true;
    }
    bool apply(bool peerDown, bool down, u64 now) {
        const bool edge = peerDown && !reported_;
        reported_ = peerDown;
        if (!edge || down || now < quietUntil_) return false;
        replay(now);
        return true;
    }
};

struct ShotDetector {
    bool shooting{};
    i16 lastWeapon{NoWeapon};
    float ammo{};
    u64 nextAt{};
    bool observe(bool active, i16 weapon, float count, u64 now) {
        const bool fired = active && (!shooting || weapon != lastWeapon ||
            (std::isfinite(count) && count < ammo)) && now >= nextAt;
        shooting = active;
        lastWeapon = weapon;
        ammo = count;
        if (fired) nextAt = now + 45;
        return fired;
    }
};

inline bool visibleRecently(float gameTime, float onScreen) {
    return std::isfinite(gameTime) && std::isfinite(onScreen) && onScreen > 0.f &&
           gameTime >= onScreen && gameTime - onScreen <= 0.075f;
}

// Position deltas and native velocity are sampled on different game frames.
// Use a short chord to recover missing velocity and damp isolated spikes.
inline Pose reconcileMotion(const Pose& current, const Pose& previous, u32 ticks) {
    if (!ticks || ticks > 4 || current.id != previous.id ||
        current.attachmentRevision != previous.attachmentRevision) return current;
    Pose result = current;
    for (auto axis : {0, 2}) {
        const int cm = (current.cell[axis] - previous.cell[axis]) * 3200 +
                       current.positionCm[axis] - previous.positionCm[axis];
        const float measured = cm * (1000.f / (static_cast<float>(SenderTickIntervalMs) * ticks));
        const float reported = current.velocityCms[axis];
        if (std::abs(measured) > 2000.f) continue;
        const float weight = std::abs(reported - measured) > 180.f ? 0.75f : 0.3f;
        result.velocityCms[axis] = static_cast<i16>(std::lround(std::lerp(reported, measured, weight)));
    }
    return result;
}

struct Steering {
    float x, z, speed;
    bool moving;
};

// Correct along the direction of travel. Unsigned distance as a speed bonus
// makes an actor that has overtaken its target accelerate away from it.
inline Steering steer(float dx, float dz, float vx, float vz, bool moving,
                      bool mounted, bool frozen) {
    const float speed = std::hypot(vx, vz);
    const float gap = std::hypot(dx, dz);
    const float stop = mounted ? 0.35f : 0.16f;
    const bool travelling = speed > (moving ? 0.14f : 0.26f);
    if (frozen || (!travelling && gap < stop * (moving ? 1.f : 2.f)))
        return {0.f, 0.f, 0.f, false};

    const float cap = mounted ? 16.f : 9.f;
    if (!travelling) return {0.f, 0.f, std::clamp(gap * 2.2f, 0.55f, cap), true};
    const float along = (dx * vx + dz * vz) / speed;
    const float cross = std::abs(dx * vz - dz * vx) / speed;
    const float correction = std::clamp(2.f * along + 0.7f * cross, -speed * 0.8f, 3.5f);
    // Place walking destinations outside the task's arrival radius. The
    // short braking horizon is independent of the pathfinding destination.
    const float brake = mounted ? 0.24f : 0.18f;
    const float lead = std::max(brake, (mounted ? 1.5f : 0.9f) / speed);
    // Brake instead of turning around when a player runs into the replica.
    if (along < -speed * brake && cross < stop && gap < 1.5f)
        return {0.f, 0.f, 0.f, false};
    return {vx * lead, vz * lead, std::clamp(speed + correction, 0.35f, cap), true};
}

inline bool reservedActor(int actor, int local, int remote, int remoteMount) {
    return !actor || actor == local || actor == remote || actor == remoteMount;
}
} // namespace coop::live
