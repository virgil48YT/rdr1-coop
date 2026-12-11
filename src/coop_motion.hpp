#pragma once
#include "coop_wire.hpp"
#include <algorithm>

namespace coop {
inline constexpr u64 SenderTickIntervalMs = 34;

struct RenderPose {
    Entity id, parent;
    u16 attachmentRevision, flags;
    Vec position, velocity;
    Quat rotation;
    float aimYaw, aimPitch; // degrees
    i16 model{-1};
};

class MotionHistory {
public:
    static constexpr double TeleportDistanceMeters = 9.0;
    static constexpr double SenderTickMs = static_cast<double>(SenderTickIntervalMs);
    static constexpr double MaximumExtrapolationMs = 125.0;

    bool push(u32 tick, const Pose& pose, i16 model = -1) {
        if (wireLatest_ && !newer(tick, *wireLatest_)) return false;
        double expanded = static_cast<double>(tick);
        if (wireLatest_) {
            const auto delta = std::bit_cast<i32>(tick - *wireLatest_);
            expanded = expandedTick_ + delta;
        }
        const bool accepted = push(expanded * SenderTickMs, pose, model);
        if (accepted && (!wireLatest_ || newer(tick, *wireLatest_))) {
            wireLatest_ = tick;
            expandedTick_ = expanded;
        }
        return accepted;
    }

    bool push(double timeMs, const Pose& pose, i16 model = -1) {
        if (!validPose(pose) || !std::isfinite(timeMs)) return false;
        if (id_ && pose.id != id_) clear();
        if (const auto* latest = latestFrame()) {
            if (latest->pose.parent != pose.parent ||
                latest->pose.attachmentRevision != pose.attachmentRevision ||
                distanceSquared(latest->pose, pose) >
                    TeleportDistanceMeters * TeleportDistanceMeters) {
                clear();
            } else if (latestTime_ && *latestTime_ - timeMs > 2000.0) {
                return false;
            }
        }
        id_ = pose.id;
        frames_[next_] = Frame{timeMs, pose, model};
        next_ = (next_ + 1) % frames_.size();
        count_ = std::min(count_ + 1, frames_.size());
        if (!latestTime_ || timeMs > *latestTime_) latestTime_ = timeMs;
        return true;
    }

    std::optional<RenderPose> sample(double timeMs, double maxExtrapolationMs) const {
        if (!count_ || !std::isfinite(timeMs) || !std::isfinite(maxExtrapolationMs) ||
            maxExtrapolationMs < 0.0) return {};
        const Frame* before{};
        const Frame* after{};
        for (const auto& entry : frames_) {
            if (!entry) continue;
            if (entry->timeMs <= timeMs && (!before || entry->timeMs > before->timeMs))
                before = &*entry;
            if (entry->timeMs > timeMs && (!after || entry->timeMs < after->timeMs))
                after = &*entry;
        }
        if (!before) {
            return {};
        }

        auto rendered = render(before->pose, before->model);
        const auto& a = before->pose;
        if (!after) {
            const double elapsedMs = timeMs - before->timeMs;
            if (elapsedMs > maxExtrapolationMs) return {};
            const float seconds = static_cast<float>(elapsedMs / 1000.0);
            const float speed = std::sqrt(rendered.velocity[0] * rendered.velocity[0] +
                                          rendered.velocity[1] * rendered.velocity[1] +
                                          rendered.velocity[2] * rendered.velocity[2]);
            const float scale = speed > 12.f ? 12.f / speed : 1.f;
            for (std::size_t i = 0; i < 3; ++i)
                rendered.position[i] += rendered.velocity[i] * scale * seconds;
            return rendered;
        }

        const auto& b = after->pose;
        if (a.parent != b.parent || a.attachmentRevision != b.attachmentRevision) return rendered;
        const auto end = render(b, after->model);
        const float t = static_cast<float>((timeMs - before->timeMs) /
                                           (after->timeMs - before->timeMs));
        for (std::size_t i = 0; i < 3; ++i) {
            // Blend with endpoint velocities when they agree with the chord.
            // Limit tangents so packet gaps and turns cannot overshoot either pose.
            const float start = rendered.position[i];
            const float delta = end.position[i] - start;
            const float seconds = static_cast<float>((after->timeMs - before->timeMs) / 1000.0);
            float value = std::lerp(start, end.position[i], t);
            if (seconds <= 0.25f && std::abs(delta) > 0.001f &&
                (std::abs(rendered.velocity[i]) + std::abs(end.velocity[i])) > 0.01f) {
                const auto tangent = [&](float speed) {
                    return std::clamp(speed * seconds / delta, 0.f, 2.f) * delta;
                };
                value += t * (1.f - t) * ((1.f - t) * (tangent(rendered.velocity[i]) - delta) -
                                          t * (tangent(end.velocity[i]) - delta));
            }
            rendered.position[i] = value;
            rendered.velocity[i] = std::lerp(rendered.velocity[i], end.velocity[i], t);
        }

        float dot{};
        for (std::size_t i = 0; i < 4; ++i) dot += rendered.rotation[i] * end.rotation[i];
        const float sign = dot < 0.f ? -1.f : 1.f;
        float length{};
        for (std::size_t i = 0; i < 4; ++i) {
            auto& v = rendered.rotation[i];
            v = std::lerp(v, sign * end.rotation[i], t);
            length += v * v;
        }
        if (!std::isfinite(length) || length <= 1e-8f) {
            rendered.rotation = end.rotation;
        } else {
            for (auto& v : rendered.rotation) v /= std::sqrt(length);
        }
        const float yawDelta = std::remainder(end.aimYaw - rendered.aimYaw, 360.f);
        rendered.aimYaw = std::remainder(rendered.aimYaw + t * yawDelta, 360.f);
        rendered.aimPitch = std::lerp(rendered.aimPitch, end.aimPitch, t);
        return rendered;
    }

    std::optional<RenderPose> sample(u32 tick, float fraction, float stepSeconds) const {
        if (!wireLatest_ || !std::isfinite(fraction) || fraction < 0.f || fraction >= 1.f ||
            !std::isfinite(stepSeconds) || stepSeconds <= 0.f) return {};
        const auto delta = std::bit_cast<i32>(tick - *wireLatest_);
        // Only scale the fractional step. Multiplying a large absolute tick
        // by rounded float seconds accumulates whole seconds of error at wrap.
        const double timeMs = (expandedTick_ + delta) * SenderTickMs +
                              fraction * static_cast<double>(stepSeconds) * 1000.0;
        return sample(timeMs, MaximumExtrapolationMs);
    }

    void clear() {
        frames_ = {};
        next_ = count_ = 0;
        latestTime_.reset();
        id_ = 0;
        wireLatest_.reset();
        expandedTick_ = 0.0;
    }

    std::size_t size() const { return count_; }

private:
    struct Frame { double timeMs; Pose pose; i16 model; };

    static double distanceSquared(const Pose& a, const Pose& b) {
        double result{};
        for (std::size_t i = 0; i < 3; ++i) {
            const double left = a.cell[i] * 32.0 + a.positionCm[i] * 0.01;
            const double right = b.cell[i] * 32.0 + b.positionCm[i] * 0.01;
            const double delta = left - right;
            result += delta * delta;
        }
        return result;
    }

    const Frame* latestFrame() const {
        const Frame* latest{};
        for (const auto& entry : frames_)
            if (entry && (!latest || entry->timeMs > latest->timeMs)) latest = &*entry;
        return latest;
    }

    static RenderPose render(const Pose& pose, i16 model) {
        RenderPose result{pose.id, pose.parent, pose.attachmentRevision, pose.flags, {}, {}, {},
                          pose.aimYaw * 0.01f, pose.aimPitch * 0.01f, model};
        for (std::size_t i = 0; i < 3; ++i) {
            result.position[i] = pose.cell[i] * 32.f + pose.positionCm[i] * 0.01f;
            result.velocity[i] = pose.velocityCms[i] * 0.01f;
        }
        result.rotation = *unpackRotation(pose.rotation);
        return result;
    }

    std::array<std::optional<Frame>, 64> frames_{};
    std::optional<double> latestTime_;
    std::optional<u32> wireLatest_;
    double expandedTick_{};
    Entity id_{};
    std::size_t next_{}, count_{};
};
} // namespace coop
