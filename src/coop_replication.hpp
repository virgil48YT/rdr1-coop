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

// Separate navigation from speed control. Keep the existing stride until
// the course changes or the actor approaches the end of its path.
struct Course {
    float x{}, z{}, speed{};
    int gait{};
    bool issue{}, adjust{};
};

class Stride {
    float vx_{}, vz_{}, speed_{}, applied_{}, x_{}, z_{};
    u64 frame_{}, issued_{};
    int gait_{};
    bool travelling_{};
public:
    Course plan(u64 now, float x, float z, float dx, float dz, float vx, float vz,
                bool active, bool horse, bool frozen, bool crouch = false, bool sprint = false) {
        const bool start = !active || !gait_ || now - frame_ > 200;
        const float dt = static_cast<float>(now - frame_);
        frame_ = now;
        const bool reverse = vx * vx_ + vz * vz_ < 0.f;
        const bool stop = std::hypot(vx, vz) < 0.14f;
        const float blend = start || reverse || stop ? 1.f : -std::expm1(-dt / 48.f);
        vx_ = std::lerp(vx_, vx, blend);
        vz_ = std::lerp(vz_, vz, blend);
        const auto drive = steer(dx, dz, vx_, vz_, active, horse, frozen);
        if (!drive.moving) {
            gait_ = 0;
            return {};
        }
        const float pace = std::hypot(vx_, vz_);
        const bool travel = pace > (active ? 0.14f : 0.26f);
        const bool changed = start || reverse || travel != travelling_;
        speed_ = std::lerp(speed_, drive.speed, changed ? 1.f : -std::expm1(-dt / 65.f));
        const float run = (horse ? 2.f : 1.65f) + (gait_ >= 2 ? -0.18f : 0.12f);
        const float fast = (horse ? 4.5f : 3.8f) + (gait_ == 3 ? -0.35f : 0.15f);
        const int gait = crouch ? 1 : (sprint || speed_ > fast) ? 3 : speed_ > run ? 2 : 1;
        const float horizon = travel ? std::max(horse ? 0.80f : 0.68f,
                                                (horse ? 2.8f : 1.8f) / pace) : 0.f;
        const float tx = x + vx_ * horizon, tz = z + vz_ * horizon;
        const float rx = x_ - x, rz = z_ - z;
        const bool turning = travel && std::abs(rx * vz_ - rz * vx_) > pace * (horse ? 0.48f : 0.24f);
        const bool renew = travel ? rx * vx_ + rz * vz_ < 0.28f * pace * pace
                                  : std::hypot(rx, rz) > 0.22f;
        const auto age = now - issued_;
        const bool issue = changed || (age >= 65 && (gait != gait_ || turning || renew || age >= 900));
        const bool adjust = issue || std::abs(speed_ - applied_) > 0.12f;
        if (issue) {
            x_ = tx;
            z_ = tz;
            gait_ = gait;
            travelling_ = travel;
            issued_ = now;
        }
        if (adjust) applied_ = speed_;
        return {tx, tz, speed_, gait, issue, adjust};
    }
};

enum class ControlAction { None, Block, Restore };
struct MenuControl {
    int owner{};
    ControlAction update(int actor, bool liveMenu, bool controllable) {
        if (actor != owner) owner = 0;
        if (actor && liveMenu && controllable) {
            owner = actor;
            return ControlAction::Block;
        }
        if (!liveMenu && owner) {
            owner = 0;
            if (!controllable) return ControlAction::Restore;
        }
        return ControlAction::None;
    }
};

// Only select riders alongside a live mount. A pair near the roster limit
// may consume the last two slots even if the horse sorts behind the cutoff.
inline std::size_t selectNpcs(std::span<const std::pair<float, NpcSnapshot>> sorted,
                              std::span<NpcSnapshot> output) {
    std::size_t count{};
    const auto selected = [&](Entity id) {
        for (const auto& npc : output.first(count)) if (npc.id == id) return true;
        return false;
    };
    for (const auto& entry : sorted) {
        if (count == output.size()) break;
        const auto& npc = entry.second;
        if (selected(npc.id)) continue;
        if (npc.mountId) {
            const auto horse = std::find_if(sorted.begin(), sorted.end(), [&](const auto& item) {
                return item.second.id == npc.mountId && !(item.second.flags & (NpcDead | NpcHuman));
            });
            if (horse == sorted.end()) continue;
            if (!selected(npc.mountId)) {
                if (count + 2 > output.size()) continue;
                output[count++] = horse->second;
            }
        }
        output[count++] = npc;
    }
    return count;
}

inline bool tagProjection(float x, float y, float cx, float cy) {
    return std::isfinite(x) && std::isfinite(y) && std::isfinite(cx) && std::isfinite(cy) &&
           x >= 0.f && x <= 1.f && y >= 0.f && cy > y && cy <= 1.f &&
           cx >= 0.f && cx <= 1.f && std::abs(cx - x) <= 0.12f;
}

inline bool reservedActor(int actor, int local, int remote, int remoteMount) {
    return !actor || actor == local || actor == remote || actor == remoteMount;
}
} // namespace coop::live
