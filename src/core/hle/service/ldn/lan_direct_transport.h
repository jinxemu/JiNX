// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <vector>

#include "common/common_types.h"
#include "core/hle/service/ldn/ldn_transport.h"
#include "core/hle/service/ldn/ldn_types.h"

namespace Service::LDN {

/**
 * Lan-direct wire format: one UDP datagram per LDN packet, little-endian.
 *
 *   off size  field
 *     0    4  magic "EDXL"
 *     4    1  protocol version (LanDirectVersion)
 *     5    1  type (Network::LDNPacketType)
 *     6    1  flags: bit 0 = broadcast
 *     7    1  reserved, 0
 *     8    8  local communication id of the game's network, 0 = any (scan without that filter)
 *    16    4  sender IPv4 (network order; informational, the UDP source address is what counts)
 *    20    4  target IPv4 (network order; 0.0.0.0 for a broadcast)
 *    24    2  payload size
 *    26    6  reserved, 0
 *    32    n  payload: the same bytes the room path carries in LDNPacket::data
 *
 * A datagram whose magic, version, type, sizes or reserved bytes do not check out is dropped.
 * The payload of each type is checked again against the LDN struct sizes in LANDiscovery.
 */
constexpr std::array<u8, 4> LanDirectMagic{'E', 'D', 'X', 'L'};
constexpr u8 LanDirectVersion = 1;
constexpr u16 LanDirectPort = 11453;
constexpr std::size_t LanDirectHeaderSize = 32;
/// Probe / ProbeReply payload: u32 sequence + u64 sender's clock in microseconds.
constexpr std::size_t ProbePayloadSize = 12;
/// The largest payload any type carries: a NetworkInfo (scan reply / sync), with room to spare
/// for a connect request (NodeInfo plus its security trailer).
constexpr std::size_t LanDirectPayloadMax = sizeof(NetworkInfo) + 0x40;
constexpr std::size_t LanDirectDatagramMax = LanDirectHeaderSize + LanDirectPayloadMax;
static_assert(LanDirectDatagramMax <= 1472, "a lan-direct datagram must fit one Ethernet frame");

struct LanDirectFrame {
    Network::LDNPacketType type{};
    bool broadcast{};
    u64 local_communication_id{};
    Network::IPv4Address sender_ip{};
    Network::IPv4Address target_ip{};
    std::vector<u8> payload;
};

std::vector<u8> EncodeLanDirectFrame(const LanDirectFrame& frame);
/// Nullopt for anything that is not a well-formed lan-direct datagram of a known type.
std::optional<LanDirectFrame> DecodeLanDirectFrame(std::span<const u8> datagram);

/// Where lan-direct runs. FromSystem() picks Settings::values.network_interface, else the
/// interface of the default route; tests fill it by hand (loopback addresses).
struct LanDirectConfig {
    std::string interface_name;
    Network::IPv4Address local_ip{};
    Network::IPv4Address subnet_mask{};
    /// Address the socket binds to; 0.0.0.0 receives broadcasts.
    Network::IPv4Address bind_ip{};
    u16 port{LanDirectPort};
    /// Where a broadcast goes; normally the interface's subnet broadcast address.
    std::vector<Network::IPv4Address> broadcast_targets;

    static std::optional<LanDirectConfig> FromSystem();
};

class LanDirectTransport final : public LdnTransport {
public:
    explicit LanDirectTransport(LanDirectConfig config);
    ~LanDirectTransport() override;

    bool Start(ReceiveFunc on_receive, TickFunc on_tick) override;
    void Stop() override;
    void Send(const Network::LDNPacket& packet, u64 local_communication_id) override;

    Network::IPv4Address GetLocalIp() const override {
        return config.local_ip;
    }
    Network::IPv4Address GetSubnetMask() const override {
        return config.subnet_mask;
    }
    bool UsesKeepalive() const override {
        return true;
    }
    bool OwnsAddress() const override {
        return true;
    }
    const char* Name() const override {
        return "lan-direct";
    }

    const LanDirectConfig& GetConfig() const {
        return config;
    }

private:
    void SendTo(const std::vector<u8>& datagram, const Network::IPv4Address& ip);
    void ReceiveLoop();
    void SendProbes();
    void AnswerProbe(const LanDirectFrame& frame, const Network::IPv4Address& source);

    LanDirectConfig config;
    int fd{-1};
    std::atomic<bool> running{};
    std::thread thread;
    ReceiveFunc on_receive;
    TickFunc on_tick;
    u64 dropped{};
    u32 probe_seq{};
};

} // namespace Service::LDN
