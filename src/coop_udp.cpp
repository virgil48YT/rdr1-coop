#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
#include <bcrypt.h>
#include "coop_live.hpp"

namespace coop::live {
namespace {
bool sameEndpoint(const sockaddr_in& a, const sockaddr_in& b) {
    return a.sin_addr.s_addr == b.sin_addr.s_addr && a.sin_port == b.sin_port;
}

bool privateAddress(const sockaddr_in& address) {
    const auto ip = ntohl(address.sin_addr.s_addr);
    return (ip >> 24) == 127 || (ip >> 24) == 10 || (ip >> 24) == 26 ||
           (ip >> 20) == 0xac1 || (ip >> 16) == 0xc0a8 ||
           (ip >> 16) == 0xa9fe;
}

u64 randomNonce() {
    u64 value{};
    if (BCryptGenRandom(nullptr, reinterpret_cast<PUCHAR>(&value), sizeof(value),
                       BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0) return 0;
    return value;
}
}

bool validSessionAddress(const char* address) {
    sockaddr_in ipv4{};
    return address && InetPtonA(AF_INET, address, &ipv4.sin_addr) == 1 && privateAddress(ipv4);
}

struct UdpSession::State {
    SOCKET socket{INVALID_SOCKET};
    Mode mode{Mode::Offline};
    sockaddr_in peer{}, configured{};
    bool winsock{}, connected{}, timedOut{};
    int error{};
    u64 guest{}, host{}, lastPacket{}, nextHello{}, nextStateSend{};
    std::optional<u64> joinStarted;
    u32 sequence{}, generation{};
    ReceivedSamples samples;

    void clearPeer() {
        peer = configured;
        connected = false;
        joinStarted.reset();
        guest = mode == Mode::Guest ? randomNonce() : 0;
        host = 0;
        lastPacket = nextHello = nextStateSend = 0;
        sequence = 0;
        samples.clear();
        ++generation;
    }

    void send(const sockaddr_in& address, const MessageData& data) {
        const auto packet = encode(data);
        if (!packet) return;
        const auto result = sendto(socket, reinterpret_cast<const char*>(packet->bytes.data()),
            static_cast<int>(packet->size), 0, reinterpret_cast<const sockaddr*>(&address),
            sizeof(address));
        if (result == SOCKET_ERROR) {
            const int why = WSAGetLastError();
            if (why != WSAEWOULDBLOCK) error = why;
        }
    }

    void accept(const sockaddr_in& sender, const MessageData& data, u64 now, u16 local) {
        if (!privateAddress(sender)) return;
        if (mode == Mode::Host && data.kind == Message::Hello) {
            if (guest && (!sameEndpoint(peer, sender) || guest != data.guest)) return;
            if (!guest) {
                host = randomNonce();
                if (!host) return;
                peer = sender;
                guest = data.guest;
                lastPacket = now;
            }
            send(peer, {Message::Welcome, guest, host, 0, local, {}});
            return;
        }
        if (!sameEndpoint(peer, sender) || !guest || guest != data.guest) return;
        if (mode == Mode::Guest && data.kind == Message::Welcome) {
            if (host && host != data.host) return;
            host = data.host;
            lastPacket = now;
            if (!connected) send(peer, {Message::Spawn, guest, host, 0, local, {}});
            connected = true;
            return;
        }
        if (!host || host != data.host) return;
        if (data.kind == Message::Spawn) {
            if (mode == Mode::Host || connected) {
                lastPacket = now;
                connected = true;
            }
            return;
        }
        if (data.kind != Message::State || !data.sample) return;
        const Entity expected = mode == Mode::Host ? 2 : 1;
        if (data.sample->pose.id != expected ||
            !samples.push(data.serial, data.senderTimeMs, now, *data.sample)) return;
        lastPacket = now;
        connected = true;
    }
};

UdpSession::UdpSession() : state_(new State) {}
UdpSession::~UdpSession() { close(); delete state_; }

bool UdpSession::open(Mode mode, const char* ipv4, u16 port) {
    close();
    auto& s = *state_;
    s.error = 0;
    s.timedOut = false;
    if (mode == Mode::Offline || !ipv4 || !port) return false;
    WSADATA data{};
    s.error = WSAStartup(MAKEWORD(2, 2), &data);
    if (s.error) return false;
    s.winsock = true;
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(port);
    if (InetPtonA(AF_INET, ipv4, &address.sin_addr) != 1 || !privateAddress(address)) {
        s.error = WSAEINVAL;
        close();
        return false;
    }
    s.socket = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s.socket == INVALID_SOCKET) {
        s.error = WSAGetLastError();
        close();
        return false;
    }
    u_long nonBlocking = 1;
    const BOOL exclusive = TRUE;
    if (ioctlsocket(s.socket, FIONBIO, &nonBlocking) == SOCKET_ERROR ||
        setsockopt(s.socket, SOL_SOCKET, SO_EXCLUSIVEADDRUSE,
                   reinterpret_cast<const char*>(&exclusive), sizeof(exclusive)) == SOCKET_ERROR ||
        (mode == Mode::Host && bind(s.socket, reinterpret_cast<const sockaddr*>(&address),
                                    sizeof(address)) == SOCKET_ERROR)) {
        s.error = WSAGetLastError();
        close();
        return false;
    }
    // A guest may start before the host. Ignore ICMP port-unreachable notifications.
    constexpr DWORD udpConnReset = _WSAIOW(IOC_VENDOR, 12);
    BOOL reset = FALSE;
    DWORD returned{};
    WSAIoctl(s.socket, udpConnReset, &reset, sizeof(reset), nullptr, 0,
             &returned, nullptr, nullptr);
    s.mode = mode;
    s.configured = mode == Mode::Guest ? address : sockaddr_in{};
    s.clearPeer();
    if (mode == Mode::Guest && !s.guest) {
        s.error = WSAEFAULT;
        close();
        return false;
    }
    return true;
}

void UdpSession::close() {
    auto& s = *state_;
    if (s.socket != INVALID_SOCKET) closesocket(s.socket);
    if (s.winsock) WSACleanup();
    s.socket = INVALID_SOCKET;
    s.winsock = false;
    s.mode = Mode::Offline;
    s.timedOut = false;
    s.configured = {};
    s.clearPeer();
}

void UdpSession::poll(u64 now, const std::optional<Sample>& local) {
    auto& s = *state_;
    if (s.mode == Mode::Offline) return;
    if (s.host && now - s.lastPacket > 5000) s.clearPeer();
    const u16 character = local ? local->character : NoCharacter;
    for (;;) {
        std::array<u8, 128> bytes{};
        sockaddr_in from{};
        int count = sizeof(from);
        const int length = recvfrom(s.socket, reinterpret_cast<char*>(bytes.data()),
                                    static_cast<int>(bytes.size()), 0,
                                    reinterpret_cast<sockaddr*>(&from), &count);
        if (length == SOCKET_ERROR) {
            const auto code = WSAGetLastError();
            if (code == WSAEMSGSIZE || code == WSAECONNRESET) continue;
            if (code != WSAEWOULDBLOCK) s.error = code;
            break;
        }
        if (from.sin_family == AF_INET) {
            if (auto packet = decode({bytes.data(), static_cast<std::size_t>(length)}))
                s.accept(from, *packet, now, character);
        }
    }
    if (s.mode == Mode::Guest && !s.connected) {
        if (!s.joinStarted) s.joinStarted = now;
        if (now - *s.joinStarted >= ConnectTimeoutMs) {
            close();
            s.timedOut = true;
            return;
        }
    }
    if (s.mode == Mode::Guest && (!s.connected || !local) && now >= s.nextHello && s.guest) {
        s.nextHello = now + 250;
        s.send(s.peer, {Message::Hello, s.guest, 0, 0, character, {}});
    }
    if (s.connected && local && now >= s.nextStateSend) {
        s.nextStateSend = now + StateSendIntervalMs;
        s.send(s.peer, {Message::State, s.guest, s.host, ++s.sequence, character, local, now});
    } else if (s.connected && s.mode == Mode::Host && now >= s.nextHello) {
        s.nextHello = now + 250;
        s.send(s.peer, {Message::Spawn, s.guest, s.host, 0, character, {}});
    }
}

Mode UdpSession::mode() const { return state_->mode; }
bool UdpSession::connected() const { return state_->connected; }
bool UdpSession::timedOut() const { return state_->timedOut; }
int UdpSession::error() const { return state_->error; }
u32 UdpSession::generation() const { return state_->generation; }
u32 UdpSession::receivedSerial() const {
    return state_->samples.latestSerial().value_or(0);
}
u64 UdpSession::receivedAt() const { return state_->samples.receivedAt(); }
u32 UdpSession::sentSerial() const { return state_->sequence; }
const std::optional<Sample>& UdpSession::remote() const { return state_->samples.latest(); }
std::vector<ReceivedSample> UdpSession::takeReceived() {
    return state_->samples.drain();
}
} // namespace coop::live

