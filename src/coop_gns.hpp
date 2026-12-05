#pragma once
#include "coop_session.hpp"
#include <steam/isteamnetworkingsockets.h>
#include <cstring>

namespace coop {
// One owner thread. The lobby handles callbacks and calls bind after admission.
// Keep unauthenticated traffic in a different poll group.
class GnsTransport final : public Transport {
public:
    explicit GnsTransport(ISteamNetworkingSockets& sockets)
        : sockets_(sockets), group_(sockets.CreatePollGroup()) {}
    ~GnsTransport() override { if (group_) sockets_.DestroyPollGroup(group_); }
    GnsTransport(const GnsTransport&) = delete;
    GnsTransport& operator=(const GnsTransport&) = delete;

    bool bind(Peer peer, HSteamNetConnection conn) {
        if (!group_ || !conn || peer >= handles_.size() || handles_[peer]) return false;
        for (auto handle : handles_) if (handle == conn) return false;
        if (!sockets_.SetConnectionPollGroup(conn, group_)) return false;
        handles_[peer] = conn;
        return true;
    }
    void unbind(Peer peer) {
        if (peer >= handles_.size() || !handles_[peer]) return;
        sockets_.SetConnectionPollGroup(handles_[peer], k_HSteamNetPollGroup_Invalid);
        handles_[peer] = k_HSteamNetConnection_Invalid;
    }

    std::optional<Received> poll() override {
        if (!group_) return {};
        for (int attempt = 0; attempt < 4; ++attempt) {
            SteamNetworkingMessage_t* message{};
            if (sockets_.ReceiveMessagesOnPollGroup(group_, &message, 1) != 1) return {};
            std::optional<Received> result;
            if (message->m_cbSize >= int(HeaderBytes) &&
                message->m_cbSize <= int(Datagram{}.bytes.size())) {
                for (Peer peer = 0; peer < handles_.size(); ++peer) {
                    if (!handles_[peer] || handles_[peer] != message->m_conn) continue;
                    result.emplace();
                    result->peer = peer;
                    result->data.size = static_cast<std::size_t>(message->m_cbSize);
                    std::memcpy(result->data.bytes.data(), message->m_pData, result->data.size);
                    break;
                }
            }
            message->Release();
            if (result) return result;
        }
        return {};
    }

    bool send(Peer peer, std::span<const u8> bytes, bool reliable) override {
        if (peer >= handles_.size() || !handles_[peer] || bytes.size() > Datagram{}.bytes.size())
            return false;
        const int flags = reliable ? k_nSteamNetworkingSend_Reliable
                                   : k_nSteamNetworkingSend_UnreliableNoDelay;
        return sockets_.SendMessageToConnection(handles_[peer], bytes.data(),
                   static_cast<u32>(bytes.size()), flags, nullptr) == k_EResultOK;
    }

private:
    ISteamNetworkingSockets& sockets_;
    HSteamNetPollGroup group_;
    std::array<HSteamNetConnection, 4> handles_{};
};
} // namespace coop
