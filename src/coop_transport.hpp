#pragma once
#include "coop_live.hpp"

namespace coop::live {
// A scan spans several UDP packets. Accept late chunks for other entities
// without rewinding an entity already updated by a more recent scan.
class SnapshotWindow {
    struct Chunk {
        u32 serial{};
        std::array<Entity, NpcsPerPacket> ids{};
    };
    static_assert(PropsPerPacket <= NpcsPerPacket);
    std::array<Chunk, 32> chunks_{};
    u32 newest_{};
public:
    bool accept(u32 serial, Entity id) {
        if (!serial || !id) return false;
        if (!newest_ || newer(serial, newest_)) newest_ = serial;
        if (newest_ - serial >= chunks_.size()) return false;
        for (const auto& chunk : chunks_) {
            if (!chunk.serial || newest_ - chunk.serial >= chunks_.size() ||
                newer(serial, chunk.serial)) continue;
            if (std::find(chunk.ids.begin(), chunk.ids.end(), id) != chunk.ids.end()) return false;
        }
        auto& current = chunks_[serial % chunks_.size()];
        if (current.serial != serial) current = Chunk{serial};
        for (auto& slot : current.ids) {
            if (!slot) {
                slot = id;
                return true;
            }
        }
        return false;
    }
};

// Sender ticks are modular. Keep the render cursor in double precision on an
// expanded timeline so long sessions retain sub-frame precision across wrap.
class PlaybackClock {
public:
    void observe(u32 tick, u64 now) {
        if (!started_) {
            started_ = true;
            latest_ = tick;
            cursor_ = latest_ - BaseDelay;
        } else {
            if (!newer(tick, wire_) || now < at_) return;
            const double advance = tick - wire_;
            const double elapsed = double(now - at_) / SenderTickIntervalMs;
            // Relative transit time needs no synchronization between PCs.
            jitter_ += (std::abs(elapsed - advance) - jitter_) / 16.0;
            cursor_ = std::min(latest_ + CoastTicks, cursor_ + elapsed * rate_);
            latest_ += advance;
            const double error = latest_ - delay() - cursor_;
            if (error > 12.0) cursor_ = latest_ - delay();
            else cursor_ += std::clamp(error * 0.05, 0.0, 0.1);
            // Slow down to refill a depleted buffer without stepping backwards.
            rate_ = std::clamp(1.0 + error * 0.08, 0.9, 1.05);
        }
        wire_ = tick;
        at_ = now;
    }

    double position(u64 now) const {
        const double elapsed = now > at_ ? double(now - at_) / SenderTickIntervalMs : 0.0;
        // Coast briefly across a missing snapshot. Holding the last position
        // immediately makes the replica stop every time a frame arrives late.
        return started_ ? std::clamp(cursor_ + elapsed * rate_, 0.0, latest_ + CoastTicks) : 0.0;
    }
    unsigned delayMs() const { return static_cast<unsigned>(std::round(delay() * SenderTickIntervalMs)); }
    unsigned jitterMs() const { return static_cast<unsigned>(std::min(jitter_ * SenderTickIntervalMs, 9999.0)); }
    unsigned drift() const {
        return static_cast<unsigned>(std::abs(latest_ - delay() - cursor_));
    }
private:
    static constexpr double BaseDelay = 1.5;
    static constexpr double CoastTicks = 1.25;
    double delay() const { return std::min(BaseDelay + 1.5 * jitter_, 5.0); }
    bool started_{};
    u32 wire_{};
    u64 at_{};
    double latest_{}, cursor_{}, jitter_{}, rate_{1.0};
};

inline u32 nextId(u32 id) { return id == UINT32_MAX ? 1u : id + 1; }

// Keep independent ordered streams so a missing door cannot delay chat or
// health. Never cumulatively acknowledge across a gap during the retry window.
template<class T>
class OrderedInbox {
    struct Entry { T value; u64 at; };
    std::vector<Entry> waiting_;
    u32 delivered_{};
public:
    u32 ack() const { return delivered_; }

    void receive(const T& value, u64 now, std::vector<T>& ready) {
        if (!newer(value.id, delivered_)) return;
        auto it = std::lower_bound(waiting_.begin(), waiting_.end(), value.id,
            [](const Entry& entry, u32 id) { return newer(id, entry.value.id); });
        if (it != waiting_.end() && it->value.id == value.id) return;
        waiting_.insert(it, {value, now});
        flush(now, ready);
    }

    void flush(u64 now, std::vector<T>& ready) {
        while (!waiting_.empty()) {
            const auto& first = waiting_.front();
            if (first.value.id != nextId(delivered_) && waiting_.size() < 64 &&
                now - first.at < EventAttempts * ResendEventMs) break;
            ready.push_back(first.value);
            delivered_ = first.value.id;
            waiting_.erase(waiting_.begin());
        }
    }
};

template<class T>
struct RetryQueue {
    struct Pending { T value; u64 nextAt; unsigned attempts; };
    std::vector<Pending> items;

    template<class Send>
    void pump(u64 now, Send send) {
        std::erase_if(items, [now](const Pending& p) { return !p.attempts && now >= p.nextAt; });
        for (auto& p : items) {
            if (now < p.nextAt) continue;
            --p.attempts;
            p.nextAt = now + ResendEventMs;
            send(p.value);
        }
    }
};
} // namespace coop::live
