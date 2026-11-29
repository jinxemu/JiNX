// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <functional>
#include <memory>
#include <string>

#include "common/common_types.h"
#include "network/network.h"

namespace Service::LDN {

/// How LANDiscovery's LDN control messages (Network::LDNPacket) reach the other consoles.
/// The game's own traffic does not go through here: it uses the emulated BSD sockets, which
/// follow the same choice (room proxy sockets in a room, host sockets otherwise).
class LdnTransport {
public:
    /// `local_communication_id` is the game's network the packet belongs to, 0 for "any"
    /// (a scan without that filter). The room transport does not carry it.
    using ReceiveFunc =
        std::function<void(const Network::LDNPacket& packet, u64 local_communication_id)>;
    /// Called about once a second from the transport's own thread, for keepalives and timeouts.
    using TickFunc = std::function<void()>;

    virtual ~LdnTransport() = default;

    /// Starts delivering packets. False when the transport cannot work (no interface, port taken).
    virtual bool Start(ReceiveFunc on_receive, TickFunc on_tick) = 0;
    /// Stops delivery; no callback runs after it returns. Must not be called from a callback.
    virtual void Stop() = 0;

    /// `packet.broadcast` set: every console on the network; else `packet.remote_ip`.
    virtual void Send(const Network::LDNPacket& packet, u64 local_communication_id) = 0;

    /// This console's address as the game and the other consoles see it (network order).
    virtual Network::IPv4Address GetLocalIp() const = 0;
    virtual Network::IPv4Address GetSubnetMask() const = 0;

    /// True when peers that stop sending must be timed out by LANDiscovery (no room server
    /// tells us when someone leaves).
    virtual bool UsesKeepalive() const = 0;
    /// True when GetLocalIp/GetSubnetMask are this console's real address (lan-direct).
    virtual bool OwnsAddress() const = 0;

    virtual const char* Name() const = 0;
};

/// Today's path: packets go through the joined multiplayer room (fake IPs). Inert outside a room.
std::unique_ptr<LdnTransport> MakeRoomTransport();

} // namespace Service::LDN
