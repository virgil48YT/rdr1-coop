#pragma once
#include "coop_wire.hpp"
#include <algorithm>

namespace coop {
struct RenderPose {
    Entity id, parent;
    u16 attachmentRevision, flags;
    Vec position;
    Quat rotation;
    float aimYaw, aimPitch; // degrees
};

// One history per known entity. Clear it on lifecycle discontinuities and
// reliable teleports. Render the parent at the same tick before composing.
class MotionHistory {
public:
    bool push(u32 tick, const Pose& pose) {
        if (!validPose(pose) || (id_ && pose.id != id_)) return false;
        constexpr u32 depth = 32;
        if (!latest_ || newer(tick, *latest_)) {
            if (latest_ && tick - *latest_ >= depth) frames_ = {};
            latest_ = tick;
        }
        if (*latest_ - tick >= depth) return false;
        id_ = pose.id;
        frames_[tick % depth] = Frame{tick, pose};
        return true;
    }

    std::optional<RenderPose> sample(u32 tick, float fraction, float stepSeconds) const {
        if (!latest_ || !std::isfinite(fraction) || fraction < 0.f || fraction >= 1.f ||
            !std::isfinite(stepSeconds) || stepSeconds <= 0.f) return {};
        const Frame* before{};
        const Frame* after{};
        float previous = -10000.0f;
        float next = 10000.0f;
        for (const auto& entry : frames_) {
            if (!entry || *latest_ - entry->tick >= frames_.size()) continue;
            const auto dt = std::bit_cast<i32>(entry->tick - tick);
            if (dt < -32 || dt > 32) continue;
            const float distance = static_cast<float>(dt) - fraction;
            if (distance <= 0.f && distance > previous) {
                before = &*entry;
                previous = distance;
            }
            if (distance > 0.f && distance < next) {
                after = &*entry;
                next = distance;
            }
        }
        if (!before) {
            if (!after) return {};
            return render(after->pose);
        }
        auto rendered = render(before->pose);
        const auto& a = before->pose;
        if (!after) {
            const float seconds = std::min(-previous * stepSeconds, 0.066f);
            for (std::size_t i = 0; i < 3; ++i)
                rendered.position[i] += a.velocityCms[i] * 0.01f * seconds;
            return rendered;
        }

        const auto& b = after->pose;
        if (a.parent != b.parent || a.attachmentRevision != b.attachmentRevision) return rendered;
        const auto end = render(b);
        const float t = -previous / (next - previous);
        for (std::size_t i = 0; i < 3; ++i)
            rendered.position[i] = std::lerp(rendered.position[i], end.position[i], t);

        float dot{};
        for (std::size_t i = 0; i < 4; ++i) dot += rendered.rotation[i] * end.rotation[i];
        const float sign = dot < 0.f ? -1.f : 1.f;
        float length{};
        for (std::size_t i = 0; i < 4; ++i) {
            auto& v = rendered.rotation[i];
            v = std::lerp(v, sign * end.rotation[i], t);
            length += v * v;
        }
        for (auto& v : rendered.rotation) v /= std::sqrt(length);
        const float yawDelta = std::remainder(end.aimYaw - rendered.aimYaw, 360.f);
        rendered.aimYaw = std::remainder(rendered.aimYaw + t * yawDelta, 360.f);
        rendered.aimPitch = std::lerp(rendered.aimPitch, end.aimPitch, t);
        return rendered;
    }

private:
    struct Frame { u32 tick; Pose pose; };
    static RenderPose render(const Pose& pose) {
        RenderPose result{pose.id, pose.parent, pose.attachmentRevision, pose.flags, {},
                          *unpackRotation(pose.rotation), pose.aimYaw * 0.01f, pose.aimPitch * 0.01f};
        for (std::size_t i = 0; i < 3; ++i)
            result.position[i] = pose.cell[i] * 32.f + pose.positionCm[i] * 0.01f;
        return result;
    }

    std::array<std::optional<Frame>, 32> frames_{};
    std::optional<u32> latest_;
    Entity id_{};
};
} // namespace coop
