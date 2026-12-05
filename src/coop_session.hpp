#pragma once
#include "coop_wire.hpp"

namespace coop {
using Peer = u8;
struct Received { Peer peer; Datagram data; };
struct Transport {
    virtual ~Transport() = default;
    virtual std::optional<Received> poll() = 0;
    virtual bool send(Peer peer, std::span<const u8> bytes, bool reliable) = 0;
};
struct MissionSample {
    u32 instance;
    u16 mission, checkpoint, stage;
    u64 objectives;
};
struct WorldAdapter {
    virtual ~WorldAdapter() = default;
    virtual void acceptInput(Peer peer, u32 tick, const Input&) = 0;
    virtual void stepHost(u32 tick) = 0;
    virtual std::span<const Pose> hostPoses(Peer peer) = 0;
    virtual std::optional<MissionSample> hostMission() = 0;
    virtual std::optional<Input> localInput() = 0;
    virtual void queuePose(u32 tick, const Pose&) = 0;
    virtual void mirrorMission(const Mission&) = 0;
};

class Session {
public:
    Session(bool host, u32 epoch, Transport& transport, WorldAdapter& world)
        : host_(host), epoch_(epoch), transport_(transport), world_(world) {}

    // Called after authentication and baseline activation. Slot 0 is the host.
    void activate(Peer peer) {
        if (peer >= peers_.size() || (host_ ? peer == 0 : peer != 0)) return;
        peers_[peer] = {};
        peers_[peer].active = true;
    }

    void deactivate(Peer peer) {
        if (peer < peers_.size()) peers_[peer] = {};
    }

    // One fixed step on the game thread. The caller operates the clock and
    // invokes this at 30 Hz, with bounded catch-up and no game-VM calls on I/O threads.
    void tick(u32 now) {
        for (unsigned budget = 64; budget; --budget) {
            auto message = transport_.poll();
            if (!message) break;
            receive(now, *message);
        }
        if (!host_) {
            if (peers_[0].active) {
                if (auto input = world_.localInput()) {
                    auto packet = encodeInput(epoch_, now, *input);
                    transport_.send(0, packet.view(), false);
                }
            }
            return;
        }

        world_.stepHost(now);
        if (const auto sample = world_.hostMission()) {
            Mission next{sample->instance, mission_.revision, sample->mission,
                         sample->checkpoint, sample->stage, sample->objectives};
            if (next != mission_ || !mission_.revision) {
                if (++next.revision == 0) ++next.revision;
                mission_ = next;
            }
        }
        for (Peer peer = 1; peer < peers_.size(); ++peer) {
            auto& state = peers_[peer];
            if (!state.active) continue;
            if (state.sentMission != mission_.revision) {
                auto packet = encodeMission(epoch_, now, mission_);
                if (transport_.send(peer, packet.view(), true))
                    state.sentMission = mission_.revision;
                // Mission messages are full state, so a newer revision supersedes a
                // failed enqueue. Story side effects belong to a separate event journal.
            }
            if (const auto packet = encodeSnapshot(epoch_, now, world_.hostPoses(peer)))
                transport_.send(peer, packet->view(), false);
        }
    }

private:
    struct PeerState {
        bool active{};
        u32 sentMission{};
        std::optional<u32> inputSequence;
    };

    void receive(u32 now, const Received& message) {
        if (message.peer >= peers_.size() || !peers_[message.peer].active ||
            message.data.size > message.data.bytes.size()) return;
        Reader reader{message.data.view()};
        const auto h = reader.header();
        if (!h || h->epoch != epoch_) return;
        if (host_) {
            if (h->kind != Kind::Input) return;
            auto& previous = peers_[message.peer].inputSequence;
            const auto input = decodeInput(reader);
            if (!input || (previous && !newer(input->sequence, *previous))) return;
            previous = input->sequence;
            world_.acceptInput(message.peer, now, *input);
            return;
        }
        if (h->kind == Kind::Mission) {
            const auto m = decodeMission(reader);
            if (m && (!mission_.revision || newer(m->revision, mission_.revision))) {
                mission_ = *m;
                world_.mirrorMission(mission_);
            }
        } else if (h->kind == Kind::Snapshot) {
            std::array<Pose, MaxPoses> poses{};
            if (const auto count = decodeSnapshot(reader, poses))
                for (std::size_t i = 0; i < *count; ++i) world_.queuePose(h->tick, poses[i]);
        }
    }

    bool host_;
    u32 epoch_;
    Transport& transport_;
    WorldAdapter& world_;
    std::array<PeerState, 4> peers_{};
    Mission mission_{};
};

struct PatternByte { u8 value, mask; }; // mask=0 means wildcard
inline std::optional<std::size_t> findUnique(std::span<const u8> section,
                                             std::span<const PatternByte> pattern) {
    if (pattern.empty() || pattern.size() > section.size()) return {};
    bool hasAnchor = false;
    for (auto part : pattern) hasAnchor |= part.mask != 0;
    if (!hasAnchor) return {};
    std::optional<std::size_t> match;
    for (std::size_t i = 0; i <= section.size() - pattern.size(); ++i) {
        std::size_t j = 0;
        while (j < pattern.size() && ((section[i+j] ^ pattern[j].value) & pattern[j].mask) == 0)
            ++j;
        if (j != pattern.size()) continue;
        if (match) return {};
        match = i;
    }
    return match;
}
} // namespace coop
