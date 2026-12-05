#pragma once
#include "coop_motion.hpp"

namespace coop::live {
inline constexpr u16 Port = 27015;
inline constexpr u64 ConnectTimeoutMs = 8000;
inline constexpr u32 TargetBuild = 49788435;
inline constexpr u32 Magic = 0x31434452;
inline constexpr u16 Version = 1;
enum class Message : u8 { Hello = 1, Welcome, Spawn, State };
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

struct Sample {
    Pose pose{};
    u16 character{NoCharacter};
    i16 weapon{NoWeapon};
};
struct MessageData {
    Message kind{};
    u64 guest{}, host{};
    u32 serial{};
    u16 character{NoCharacter};
    std::optional<Sample> sample;
};

inline bool knownWeapon(i16 value) {
    return value >= NoWeapon && value <= 37 && !(value >= 26 && value <= 28);
}
inline std::optional<Datagram> encode(const MessageData& data) {
    Writer writer;
    writer.put(Magic, 4); writer.put(Version, 2); writer.put(TargetBuild, 4);
    writer.put(static_cast<u8>(data.kind), 1);
    writer.put(data.guest, 8); writer.put(data.host, 8);
    writer.put(data.serial, 4); writer.put(data.character, 2);
    if (data.kind == Message::State) {
        if (!data.sample || data.character >= Characters.size() || !knownWeapon(data.sample->weapon) ||
            data.sample->pose.parent || (data.sample->pose.flags & ~LivePoseFlags)) return {};
        const auto snapshot = encodeSnapshot(0, data.serial, {&data.sample->pose, 1});
        if (!snapshot) return {};
        writer.put(static_cast<u16>(data.sample->weapon), 2);
        for (auto byte : snapshot->view().subspan(HeaderBytes + 1)) writer.put(byte, 1);
    }
    return writer.packet;
}
inline std::optional<MessageData> decode(std::span<const u8> bytes) {
    if (bytes.size() < 33 || bytes.size() > 33 + 2 + PoseBytes) return {};
    Reader reader{bytes};
    if (reader.get(4) != Magic || reader.get(2) != Version || reader.get(4) != TargetBuild) return {};
    MessageData data{};
    data.kind = static_cast<Message>(reader.get(1));
    data.guest = reader.get(8); data.host = reader.get(8);
    data.serial = reader.scalar<u32>(); data.character = reader.scalar<u16>();
    if (!data.guest || (data.character != NoCharacter && data.character >= Characters.size())) return {};
    switch (data.kind) {
        case Message::Hello:
            if (data.host || data.serial || !reader.bytes.empty()) return {};
            break;
        case Message::Welcome:
        case Message::Spawn:
            if (!data.host || data.serial || !reader.bytes.empty()) return {};
            break;
        case Message::State: {
            if (!data.host || data.character >= Characters.size() || reader.bytes.size() != PoseBytes + 2)
                return {};
            const auto weapon = reader.scalar<i16>();
            if (!knownWeapon(weapon)) return {};
            // Reuse the reference's snapshot validation and canonical pose layout.
            std::array<u8, 1 + PoseBytes> payload{};
            payload[0] = 1;
            for (std::size_t i = 0; i < PoseBytes; ++i) payload[i + 1] = reader.bytes[i];
            Sample sample{};
            if (!decodeSnapshot(Reader{payload}, {&sample.pose, 1}) || sample.pose.parent ||
                sample.pose.attachmentRevision || (sample.pose.flags & ~LivePoseFlags)) return {};
            sample.character = data.character;
            sample.weapon = weapon;
            data.sample = sample;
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
    void poll(u64 milliseconds, const std::optional<Sample>& local);
    Mode mode() const;
    bool connected() const;
    bool timedOut() const;
    int error() const;
    u32 generation() const;
    u32 receivedSerial() const;
    u64 receivedAt() const;
    const std::optional<Sample>& remote() const;
private:
    struct State;
    State* state_;
};
bool validSessionAddress(const char* address);
} // namespace coop::live

