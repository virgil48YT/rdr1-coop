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
    const float lead = mounted ? 0.24f : 0.18f;
    // Brake instead of turning around when a player runs into the replica.
    if (along < -speed * lead && cross < stop && gap < 1.5f)
        return {0.f, 0.f, 0.f, false};
    return {vx * lead, vz * lead, std::clamp(speed + correction, 0.35f, cap), true};
}

inline bool reservedActor(int actor, int local, int remote, int remoteMount) {
    return !actor || actor == local || actor == remote || actor == remoteMount;
}
} // namespace coop::live
