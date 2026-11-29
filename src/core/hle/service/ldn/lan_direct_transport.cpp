// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <chrono>
#include <cstring>

#ifndef _WIN32
#include <arpa/inet.h>
#include <cerrno>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include "common/logging.h"
#include "core/hle/service/ldn/lan_direct_transport.h"
#include "core/hle/service/ldn/ldn_trace.h"
#include "core/internal_network/network.h"
#include "core/internal_network/network_interface.h"

namespace Service::LDN {

namespace {

void PutU16(u8* out, u16 value) {
    out[0] = static_cast<u8>(value);
    out[1] = static_cast<u8>(value >> 8);
}

void PutU64(u8* out, u64 value) {
    for (int i = 0; i < 8; ++i) {
        out[i] = static_cast<u8>(value >> (8 * i));
    }
}

u16 GetU16(const u8* in) {
    return static_cast<u16>(in[0] | (in[1] << 8));
}

u64 GetU64(const u8* in) {
    u64 value = 0;
    for (int i = 0; i < 8; ++i) {
        value |= static_cast<u64>(in[i]) << (8 * i);
    }
    return value;
}

bool IsKnownType(u8 type) {
    return type <= static_cast<u8>(Network::LDNPacketType::ProbeReply);
}

} // namespace

std::vector<u8> EncodeLanDirectFrame(const LanDirectFrame& frame) {
    const std::size_t payload_size = (std::min)(frame.payload.size(), LanDirectPayloadMax);
    std::vector<u8> out(LanDirectHeaderSize + payload_size, 0);
    std::memcpy(out.data(), LanDirectMagic.data(), LanDirectMagic.size());
    out[4] = LanDirectVersion;
    out[5] = static_cast<u8>(frame.type);
    out[6] = frame.broadcast ? 1 : 0;
    PutU64(out.data() + 8, frame.local_communication_id);
    std::memcpy(out.data() + 16, frame.sender_ip.data(), 4);
    std::memcpy(out.data() + 20, frame.target_ip.data(), 4);
    PutU16(out.data() + 24, static_cast<u16>(payload_size));
    if (payload_size != 0) {
        std::memcpy(out.data() + LanDirectHeaderSize, frame.payload.data(), payload_size);
    }
    return out;
}

std::optional<LanDirectFrame> DecodeLanDirectFrame(std::span<const u8> datagram) {
    if (datagram.size() < LanDirectHeaderSize || datagram.size() > LanDirectDatagramMax) {
        return std::nullopt;
    }
    const u8* in = datagram.data();
    if (std::memcmp(in, LanDirectMagic.data(), LanDirectMagic.size()) != 0 ||
        in[4] != LanDirectVersion || !IsKnownType(in[5]) || (in[6] & ~1u) != 0 || in[7] != 0) {
        return std::nullopt;
    }
    for (std::size_t i = 26; i < LanDirectHeaderSize; ++i) {
        if (in[i] != 0) {
            return std::nullopt;
        }
    }
    const u16 payload_size = GetU16(in + 24);
    if (payload_size != datagram.size() - LanDirectHeaderSize) {
        return std::nullopt;
    }
    LanDirectFrame frame;
    frame.type = static_cast<Network::LDNPacketType>(in[5]);
    frame.broadcast = (in[6] & 1) != 0;
    frame.local_communication_id = GetU64(in + 8);
    std::memcpy(frame.sender_ip.data(), in + 16, 4);
    std::memcpy(frame.target_ip.data(), in + 20, 4);
    frame.payload.assign(in + LanDirectHeaderSize, in + datagram.size());
    return frame;
}

std::optional<LanDirectConfig> LanDirectConfig::FromSystem() {
    const auto iface = Network::GetSelectedNetworkInterface();
    if (!iface) {
        return std::nullopt;
    }
    LanDirectConfig config;
    config.interface_name = iface->name;
    config.local_ip = Network::TranslateIPv4(iface->ip_address);
    config.subnet_mask = Network::TranslateIPv4(iface->subnet_mask);
    config.bind_ip = {0, 0, 0, 0};
    Network::IPv4Address broadcast{};
    for (std::size_t i = 0; i < 4; ++i) {
        broadcast[i] = static_cast<u8>(config.local_ip[i] | ~config.subnet_mask[i]);
    }
    // A /32 (or no mask) has no subnet broadcast: fall back to the limited broadcast, which the
    // kernel sends out of the default route's interface.
    if (broadcast == config.local_ip) {
        broadcast = {255, 255, 255, 255};
    }
    config.broadcast_targets.push_back(broadcast);
    return config;
}

LanDirectTransport::LanDirectTransport(LanDirectConfig config_) : config(std::move(config_)) {}

LanDirectTransport::~LanDirectTransport() {
    Stop();
}

#ifdef _WIN32

bool LanDirectTransport::Start(ReceiveFunc, TickFunc) {
    LOG_ERROR(Service_LDN, "LDN lan-direct: not available on this platform");
    return false;
}
void LanDirectTransport::Stop() {}
void LanDirectTransport::Send(const Network::LDNPacket&, u64) {}
void LanDirectTransport::SendTo(const std::vector<u8>&, const Network::IPv4Address&) {}
void LanDirectTransport::ReceiveLoop() {}
void LanDirectTransport::SendProbes() {}
void LanDirectTransport::AnswerProbe(const LanDirectFrame&, const Network::IPv4Address&) {}

#else

namespace {

sockaddr_in MakeAddr(const Network::IPv4Address& ip, u16 port) {
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    std::memcpy(&addr.sin_addr, ip.data(), 4);
    return addr;
}

} // namespace

bool LanDirectTransport::Start(ReceiveFunc on_receive_, TickFunc on_tick_) {
    if (running) {
        return true;
    }
    fd = ::socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) {
        LOG_ERROR(Service_LDN, "LDN lan-direct: socket: {}", std::strerror(errno));
        return false;
    }
    const int one = 1;
    ::setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    ::setsockopt(fd, SOL_SOCKET, SO_BROADCAST, &one, sizeof(one));
    const sockaddr_in addr = MakeAddr(config.bind_ip, config.port);
    if (::bind(fd, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) != 0) {
        LOG_ERROR(Service_LDN, "LDN lan-direct: bind {}:{}: {}",
                  Network::IPv4AddressToString(config.bind_ip), config.port,
                  std::strerror(errno));
        ::close(fd);
        fd = -1;
        return false;
    }
    on_receive = std::move(on_receive_);
    on_tick = std::move(on_tick_);
    running = true;
    thread = std::thread([this] { ReceiveLoop(); });
    return true;
}

void LanDirectTransport::Stop() {
    if (!running.exchange(false)) {
        return;
    }
    if (thread.joinable()) {
        thread.join();
    }
    ::close(fd);
    fd = -1;
}

void LanDirectTransport::SendTo(const std::vector<u8>& datagram, const Network::IPv4Address& ip) {
    if (fd < 0) {
        return;
    }
    const sockaddr_in addr = MakeAddr(ip, config.port);
    if (::sendto(fd, datagram.data(), datagram.size(), 0, reinterpret_cast<const sockaddr*>(&addr),
                 sizeof(addr)) < 0) {
        LOG_WARNING(Service_LDN, "LDN lan-direct: send to {}: {}",
                    Network::IPv4AddressToString(ip), std::strerror(errno));
    }
}

void LanDirectTransport::Send(const Network::LDNPacket& packet, u64 local_communication_id) {
    if (!running) {
        return;
    }
    LanDirectFrame frame;
    frame.type = packet.type;
    frame.broadcast = packet.broadcast;
    frame.local_communication_id = local_communication_id;
    frame.sender_ip = config.local_ip;
    frame.target_ip = packet.broadcast ? Network::IPv4Address{} : packet.remote_ip;
    frame.payload = packet.data;
    if (frame.payload.size() > LanDirectPayloadMax) {
        LOG_ERROR(Service_LDN, "LDN lan-direct: payload of {} bytes too large, not sent",
                  frame.payload.size());
        return;
    }
    const auto datagram = EncodeLanDirectFrame(frame);
    if (packet.broadcast) {
        for (const auto& target : config.broadcast_targets) {
            SendTo(datagram, target);
        }
    } else {
        SendTo(datagram, packet.remote_ip);
    }
}

void LanDirectTransport::SendProbes() {
    const auto route = GetLanDirectRoute();
    if (!route || route->local_ip != config.local_ip) {
        return;
    }
    for (const auto& peer : route->peers) {
        const u32 seq = ++probe_seq;
        const u64 sent_us = static_cast<u64>(std::chrono::duration_cast<std::chrono::microseconds>(
                                                 std::chrono::steady_clock::now().time_since_epoch())
                                                 .count());
        LanDirectFrame frame;
        frame.type = Network::LDNPacketType::Probe;
        frame.sender_ip = config.local_ip;
        frame.target_ip = peer;
        frame.payload.resize(ProbePayloadSize);
        std::memcpy(frame.payload.data(), &seq, sizeof(seq));
        std::memcpy(frame.payload.data() + sizeof(seq), &sent_us, sizeof(sent_us));
        Trace::ProbeSent(peer, seq);
        SendTo(EncodeLanDirectFrame(frame), peer);
    }
}

void LanDirectTransport::AnswerProbe(const LanDirectFrame& frame,
                                     const Network::IPv4Address& source) {
    if (frame.payload.size() != ProbePayloadSize) {
        return;
    }
    if (frame.type == Network::LDNPacketType::Probe) {
        LanDirectFrame reply;
        reply.type = Network::LDNPacketType::ProbeReply;
        reply.sender_ip = config.local_ip;
        reply.target_ip = source;
        reply.payload = frame.payload;
        SendTo(EncodeLanDirectFrame(reply), source);
        return;
    }
    u32 seq{};
    u64 sent_us{};
    std::memcpy(&seq, frame.payload.data(), sizeof(seq));
    std::memcpy(&sent_us, frame.payload.data() + sizeof(seq), sizeof(sent_us));
    const auto now_us = std::chrono::duration_cast<std::chrono::microseconds>(
                            std::chrono::steady_clock::now().time_since_epoch())
                            .count();
    Trace::ProbeReply(source, seq,
                      std::chrono::microseconds(now_us - static_cast<s64>(sent_us)));
}

void LanDirectTransport::ReceiveLoop() {
    using Clock = std::chrono::steady_clock;
    constexpr auto TickInterval = std::chrono::milliseconds(1000);
    constexpr auto ProbeInterval = std::chrono::milliseconds(250);
    auto next_tick = Clock::now() + TickInterval;
    auto next_probe = Clock::now() + ProbeInterval;
    const bool probing = Trace::Enabled();
    std::array<u8, LanDirectDatagramMax + 1> buffer{};

    while (running) {
        const auto now = Clock::now();
        if (now >= next_tick) {
            next_tick = now + TickInterval;
            if (on_tick) {
                on_tick();
            }
        }
        if (probing && now >= next_probe) {
            next_probe = now + ProbeInterval;
            SendProbes();
        }
        const auto wait = std::chrono::duration_cast<std::chrono::milliseconds>(next_tick - now);
        pollfd pfd{fd, POLLIN, 0};
        const long long wait_ms = std::clamp<long long>(wait.count(), 0, 250);
        const int ready = ::poll(&pfd, 1, static_cast<int>(wait_ms));
        if (ready <= 0 || (pfd.revents & POLLIN) == 0) {
            continue;
        }
        sockaddr_in from{};
        socklen_t from_size = sizeof(from);
        const ssize_t size = ::recvfrom(fd, buffer.data(), buffer.size(), 0,
                                        reinterpret_cast<sockaddr*>(&from), &from_size);
        if (size < 0) {
            continue;
        }
        Network::IPv4Address source{};
        std::memcpy(source.data(), &from.sin_addr, 4);
        if (source == config.local_ip) {
            continue; // our own broadcast, looped back
        }
        const auto frame =
            DecodeLanDirectFrame(std::span<const u8>(buffer.data(), static_cast<size_t>(size)));
        if (!frame) {
            // Anything on the port that is not ours; log the first and then every 100th.
            if (dropped++ % 100 == 0) {
                LOG_WARNING(Service_LDN,
                            "LDN lan-direct: dropped a bad datagram of {} bytes from {} ({} so far)",
                            size, Network::IPv4AddressToString(source), dropped);
            }
            continue;
        }
        // Answered here, whatever LANDiscovery is doing: the latency of the link, nothing else.
        if (frame->type == Network::LDNPacketType::Probe ||
            frame->type == Network::LDNPacketType::ProbeReply) {
            AnswerProbe(*frame, source);
            continue;
        }
        Network::LDNPacket packet;
        packet.type = frame->type;
        packet.broadcast = frame->broadcast;
        packet.local_ip = source; // where it really came from, not what it claims
        packet.remote_ip = config.local_ip;
        packet.data = std::move(frame->payload);
        if (on_receive) {
            on_receive(packet, frame->local_communication_id);
        }
    }
}

#endif

} // namespace Service::LDN
