// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <atomic>
#include <chrono>
#include <optional>
#include <string>
#include <vector>

#include "common/common_types.h"
#include "common/socket_types.h"

namespace Service::LDN {

/**
 * Where lan-direct sends a game's broadcast: the LDN nodes of the current network, one unicast
 * each. Wi-Fi sends a broadcast without acknowledgement or retry, at the lowest basic rate, and
 * an access point holds it back until the next DTIM beacon as soon as any client sleeps; a
 * unicast is acknowledged and retried. Set by the LANDiscovery that runs lan-direct.
 */
struct LanDirectRoute {
    Network::IPv4Address local_ip{};
    Network::IPv4Address subnet_broadcast{};
    std::vector<Network::IPv4Address> peers; ///< the other nodes, network order
};

void PublishLanDirectRoute(const void* owner, LanDirectRoute route);
void ClearLanDirectRoute(const void* owner);
/// Nullopt when no lan-direct network is up. Copies; cheap enough per broadcast.
std::optional<LanDirectRoute> GetLanDirectRoute();
/// True when `ip` is a broadcast address the route fans out (255.255.255.255 or the subnet's).
bool IsLanDirectBroadcast(const LanDirectRoute& route, const Network::IPv4Address& ip);

/**
 * LDN trace, for finding why a session breaks: JINX_LDN_TRACE=1 in the environment (2 also
 * logs every socket call) or the setting ldn_trace. Everything goes to the log at Info with the
 * prefix "LDN trace:". Off, each hook is one relaxed atomic load.
 */
namespace Trace {

enum class Dir : u8 { Out, In };

/// 0 off, 1 summaries + events, 2 also every socket call.
int Level();
inline bool Enabled() {
    return Level() > 0;
}

/// LDN control packets (LANDiscovery).
void LdnPacket(Dir dir, const Network::IPv4Address& peer, u8 type, std::size_t size);
void LdnState(int from, int to);
void LdnNote(const std::string& what);

/// Game sockets (bsd). `errno_value` is the guest Errno; 0 on success.
void SocketCall(const char* call, s32 fd, s32 result, u32 errno_value);
void SocketEndpoint(const char* call, s32 fd, const Network::SockAddrIn& addr, s32 result,
                    u32 errno_value);
void GameSend(s32 fd, const Network::SockAddrIn& to, std::size_t size, s32 result,
              u32 errno_value, std::chrono::microseconds took, bool fanned_out);
void GameRecv(s32 fd, const Network::SockAddrIn* from, std::size_t buffer, s32 result,
              u32 errno_value, std::chrono::microseconds took, bool dont_wait);
void GamePoll(s32 nfds, s32 timeout, s32 result, std::chrono::microseconds took);

/// Latency probes (lan-direct transport, only with the trace on): one per peer about 4x a second.
void ProbeSent(const Network::IPv4Address& peer, u32 seq);
void ProbeReply(const Network::IPv4Address& peer, u32 seq, std::chrono::microseconds rtt);

/// bsd requests in progress at once (the sockets server's host threads all busy = queueing).
void BsdBusy(int in_flight, int threads);

} // namespace Trace

} // namespace Service::LDN
