// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <condition_variable>
#include <cstdlib>
#include <map>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <tuple>

#include <fmt/format.h>

#include "common/jinx_env.h"
#include "common/logging.h"
#include "common/settings.h"
#include "core/hle/service/ldn/ldn_trace.h"
#include "core/internal_network/network.h"

namespace Service::LDN {

namespace {

std::mutex route_mutex;
const void* route_owner{};
std::optional<LanDirectRoute> current_route;

} // namespace

void PublishLanDirectRoute(const void* owner, LanDirectRoute route) {
    std::scoped_lock lock{route_mutex};
    route_owner = owner;
    current_route = std::move(route);
}

void ClearLanDirectRoute(const void* owner) {
    std::scoped_lock lock{route_mutex};
    if (route_owner == owner) {
        route_owner = nullptr;
        current_route.reset();
    }
}

std::optional<LanDirectRoute> GetLanDirectRoute() {
    std::scoped_lock lock{route_mutex};
    return current_route;
}

bool IsLanDirectBroadcast(const LanDirectRoute& route, const Network::IPv4Address& ip) {
    return ip == Network::IPv4Address{255, 255, 255, 255} || ip == route.subnet_broadcast;
}

namespace Trace {

namespace {

using Clock = std::chrono::steady_clock;

constexpr u32 ErrnoAgain = 11;
constexpr u32 ErrnoTimedOut = 110;
constexpr auto GameGapEvent = std::chrono::milliseconds(500);
constexpr auto LdnGapEvent = std::chrono::milliseconds(1500);
constexpr int EventsPerSecondMax = 60;
constexpr int DetailedCallsPerSocket = 30;

std::string Endpoint(const Network::IPv4Address& ip, u16 port) {
    return fmt::format("{}:{}", Network::IPv4AddressToString(ip), port);
}

constexpr auto ProbeSpike = std::chrono::milliseconds(100);
constexpr auto ProbeSilence = std::chrono::milliseconds(500);
constexpr auto ProbeLostAfter = std::chrono::seconds(2);

/// Round trips to one peer, on the LDN port.
struct ProbeStats {
    std::map<u32, Clock::time_point> outstanding;
    std::vector<long long> rtt_us; ///< this second
    u64 sent{}, lost{};
    Clock::time_point last_reply{};
    bool silent{}; ///< the silence event was logged and the gap is still open
};

struct PeerKey {
    Network::IPv4Address ip{};
    u16 port{};
    bool game{};
    bool operator<(const PeerKey& other) const {
        return std::tie(game, ip, port) < std::tie(other.game, other.ip, other.port);
    }
};

struct PeerStats {
    u64 out_packets{}, out_bytes{}, in_packets{}, in_bytes{}, fanned_out{};
    std::size_t out_max_size{}, in_max_size{};
    Clock::time_point last_in{}, last_out{};
    long long max_gap_in_ms{}, max_gap_out_ms{};
    Clock::time_point last_active{};
};

struct Tracer {
    std::mutex mutex;
    std::map<PeerKey, PeerStats> peers;
    std::map<Network::IPv4Address, ProbeStats> probes;
    std::map<s32, int> detailed_calls;
    u64 send_errors{}, recv_errors{}, recv_again{}, recv_ok{}, polls{}, poll_ready{};
    long long poll_max_us{}, recv_max_us{}, send_max_us{};
    int busy_max{}, busy_threads{};
    int events{}, suppressed{};
    bool any{};

    /// Rate-limited event line; the caller holds the mutex.
    template <typename... Args>
    void Event(fmt::format_string<Args...> format, Args&&... args) {
        if (events >= EventsPerSecondMax) {
            ++suppressed;
            return;
        }
        ++events;
        LOG_INFO(Service_LDN, "LDN trace: {}", fmt::format(format, std::forward<Args>(args)...));
    }

    void Count(const PeerKey& key, Dir dir, std::size_t size, bool fanned_out = false) {
        const auto now = Clock::now();
        auto& peer = peers[key];
        peer.last_active = now;
        any = true;
        auto& last = dir == Dir::In ? peer.last_in : peer.last_out;
        if (last != Clock::time_point{}) {
            const auto gap = now - last;
            const long long gap_ms =
                std::chrono::duration_cast<std::chrono::milliseconds>(gap).count();
            auto& max_gap = dir == Dir::In ? peer.max_gap_in_ms : peer.max_gap_out_ms;
            max_gap = (std::max)(max_gap, gap_ms);
            if (gap > (key.game ? GameGapEvent : LdnGapEvent)) {
                Event("{} {} {} after {} ms of silence", key.game ? "game" : "ldn",
                      dir == Dir::In ? "packet from" : "packet to", Endpoint(key.ip, key.port),
                      gap_ms);
            }
        }
        last = now;
        if (dir == Dir::In) {
            ++peer.in_packets;
            peer.in_bytes += size;
            peer.in_max_size = (std::max)(peer.in_max_size, size);
        } else {
            ++peer.out_packets;
            peer.out_bytes += size;
            peer.out_max_size = (std::max)(peer.out_max_size, size);
            peer.fanned_out += fanned_out ? 1 : 0;
        }
    }

    bool Detailed(s32 fd) {
        if (Level() >= 2) {
            return true;
        }
        return detailed_calls[fd]++ < DetailedCallsPerSocket;
    }

    void ProbeSummary(Clock::time_point now) {
        for (auto it = probes.begin(); it != probes.end();) {
            auto& [ip, probe] = *it;
            for (auto sent = probe.outstanding.begin(); sent != probe.outstanding.end();) {
                if (now - sent->second > ProbeLostAfter) {
                    ++probe.lost;
                    sent = probe.outstanding.erase(sent);
                } else {
                    ++sent;
                }
            }
            if (probe.sent == 0 && probe.rtt_us.empty() && probe.outstanding.empty()) {
                it = probes.erase(it); // no longer a member
                continue;
            }
            auto& rtt = probe.rtt_us;
            std::sort(rtt.begin(), rtt.end());
            long long sum = 0;
            for (const long long value : rtt) {
                sum += value;
            }
            const auto ms = [](long long us) { return static_cast<double>(us) / 1000.0; };
            if (rtt.empty()) {
                LOG_INFO(Service_LDN,
                         "LDN trace: [1s] rtt {}: no reply, sent {} lost {} (outstanding {})",
                         Network::IPv4AddressToString(ip), probe.sent, probe.lost,
                         probe.outstanding.size());
            } else {
                const std::size_t p95 = (rtt.size() * 95 + 99) / 100 - 1;
                LOG_INFO(Service_LDN,
                         "LDN trace: [1s] rtt {}: min {:.1f} avg {:.1f} max {:.1f} p95 {:.1f} ms, "
                         "sent {} replies {} lost {}",
                         Network::IPv4AddressToString(ip), ms(rtt.front()),
                         ms(sum / static_cast<long long>(rtt.size())), ms(rtt.back()),
                         ms(rtt[p95]), probe.sent, rtt.size(), probe.lost);
            }
            rtt.clear();
            probe.sent = probe.lost = 0;
            ++it;
        }
    }

    void Summary(long long late_ms) {
        std::scoped_lock lock{mutex};
        if (late_ms > 250) {
            LOG_INFO(Service_LDN,
                     "LDN trace: this process stalled: the summary thread woke {} ms late",
                     late_ms);
        }
        if (!any && suppressed == 0 && probes.empty()) {
            events = 0;
            return;
        }
        const auto now = Clock::now();
        for (auto it = peers.begin(); it != peers.end();) {
            auto& [key, peer] = *it;
            const long long idle_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                                          now - peer.last_active)
                                          .count();
            if (idle_ms > 30'000) {
                it = peers.erase(it);
                continue;
            }
            const auto since = [&](Clock::time_point t) -> long long {
                return t == Clock::time_point{}
                           ? -1
                           : std::chrono::duration_cast<std::chrono::milliseconds>(now - t)
                                 .count();
            };
            LOG_INFO(Service_LDN,
                     "LDN trace: [1s] {} {}: out {} pkt {} B max {} B (max gap {} ms, last {} ms "
                     "ago{}), in {} pkt {} B max {} B (max gap {} ms, last {} ms ago)",
                     key.game ? "game" : "ldn ", Endpoint(key.ip, key.port), peer.out_packets,
                     peer.out_bytes, peer.out_max_size, peer.max_gap_out_ms, since(peer.last_out),
                     peer.fanned_out ? fmt::format(", {} as unicast from a broadcast",
                                                   peer.fanned_out)
                                     : std::string{},
                     peer.in_packets, peer.in_bytes, peer.in_max_size, peer.max_gap_in_ms,
                     since(peer.last_in));
            peer.out_packets = peer.out_bytes = peer.in_packets = peer.in_bytes = 0;
            peer.out_max_size = peer.in_max_size = 0;
            peer.fanned_out = 0;
            peer.max_gap_in_ms = peer.max_gap_out_ms = 0;
            ++it;
        }
        ProbeSummary(now);
        LOG_INFO(Service_LDN,
                 "LDN trace: [1s] sockets: recv ok {} again {} errors {} (longest {} us), send "
                 "errors {} (longest {} us), polls {} ready {} (longest {} us), bsd busy max "
                 "{}/{} threads, {} event line(s) suppressed",
                 recv_ok, recv_again, recv_errors, recv_max_us, send_errors, send_max_us, polls,
                 poll_ready, poll_max_us, busy_max, busy_threads, suppressed);
        recv_ok = recv_again = recv_errors = send_errors = polls = poll_ready = 0;
        poll_max_us = recv_max_us = send_max_us = 0;
        busy_max = 0;
        events = suppressed = 0;
        any = !peers.empty();
    }
};

Tracer* tracer{};
std::atomic<int> level{-1};

void Run() {
    auto next = Clock::now() + std::chrono::seconds(1);
    while (true) {
        std::this_thread::sleep_until(next);
        const long long late_ms =
            std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - next).count();
        next += std::chrono::seconds(1);
        if (Clock::now() > next) {
            next = Clock::now() + std::chrono::seconds(1);
        }
        tracer->Summary(late_ms);
    }
}

int Compute() {
    int value = 0;
    if (const char* env = Common::GetJinxEnv("JINX_LDN_TRACE", "EDINX_LDN_TRACE"); env && *env) {
        value = std::atoi(env);
        if (value == 0 && std::string_view(env) != "0") {
            value = 1;
        }
    } else if (Settings::values.ldn_trace.GetValue()) {
        value = 1;
    }
    return std::clamp(value, 0, 2);
}

} // namespace

int Level() {
    const int cached = level.load(std::memory_order_relaxed);
    if (cached >= 0) {
        return cached;
    }
    static std::once_flag once;
    std::call_once(once, [] {
        const int value = Compute();
        if (value > 0) {
            // Never freed and detached: lives as long as the process, so exit needs no order.
            tracer = new Tracer;
            std::thread(Run).detach();
            LOG_INFO(Service_LDN,
                     "LDN trace: on (level {}): per-peer counts and gaps, socket calls, a "
                     "summary every second",
                     value);
        }
        level.store(value, std::memory_order_relaxed);
    });
    return level.load(std::memory_order_relaxed);
}

void LdnPacket(Dir dir, const Network::IPv4Address& peer, u8 type, std::size_t size) {
    if (!Enabled()) {
        return;
    }
    std::scoped_lock lock{tracer->mutex};
    tracer->Count(PeerKey{peer, 0, false}, dir, size);
    if (Level() >= 2) {
        tracer->Event("ldn {} type {} {} B {}", dir == Dir::In ? "in" : "out", type, size,
                      Network::IPv4AddressToString(peer));
    }
}

void LdnState(int from, int to) {
    if (!Enabled() || from == to) {
        return;
    }
    static constexpr const char* names[] = {"None",           "Initialized",
                                            "AccessPointOpened", "AccessPointCreated",
                                            "StationOpened",  "StationConnected",
                                            "Error"};
    const auto name = [](int s) { return s >= 0 && s < 7 ? names[s] : "?"; };
    std::scoped_lock lock{tracer->mutex};
    LOG_INFO(Service_LDN, "LDN trace: state {} -> {}", name(from), name(to));
}

void LdnNote(const std::string& what) {
    if (!Enabled()) {
        return;
    }
    LOG_INFO(Service_LDN, "LDN trace: {}", what);
}

void SocketCall(const char* call, s32 fd, s32 result, u32 errno_value) {
    if (!Enabled()) {
        return;
    }
    std::scoped_lock lock{tracer->mutex};
    tracer->Event("socket fd={} {} -> {} errno {}", fd, call, result, errno_value);
}

void SocketEndpoint(const char* call, s32 fd, const Network::SockAddrIn& addr, s32 result,
                    u32 errno_value) {
    if (!Enabled()) {
        return;
    }
    std::scoped_lock lock{tracer->mutex};
    tracer->Event("socket fd={} {} {} -> {} errno {}", fd, call, Endpoint(addr.ip, addr.portno),
                  result, errno_value);
}

void GameSend(s32 fd, const Network::SockAddrIn& to, std::size_t size, s32 result,
              u32 errno_value, std::chrono::microseconds took, bool fanned_out) {
    if (!Enabled()) {
        return;
    }
    std::scoped_lock lock{tracer->mutex};
    tracer->send_max_us = (std::max)(tracer->send_max_us, static_cast<long long>(took.count()));
    if (result < 0) {
        ++tracer->send_errors;
        tracer->Event("sendto fd={} {} {} B failed: errno {}", fd, Endpoint(to.ip, to.portno),
                      size, errno_value);
    } else {
        tracer->Count(PeerKey{to.ip, to.portno, true}, Dir::Out, size, fanned_out);
    }
    if (tracer->Detailed(fd)) {
        tracer->Event("sendto fd={} {} {} B -> {} errno {} ({} us){}", fd,
                      Endpoint(to.ip, to.portno), size, result, errno_value, took.count(),
                      fanned_out ? " [unicast from a broadcast]" : "");
    }
}

void GameRecv(s32 fd, const Network::SockAddrIn* from, std::size_t buffer, s32 result,
              u32 errno_value, std::chrono::microseconds took, bool dont_wait) {
    if (!Enabled()) {
        return;
    }
    std::scoped_lock lock{tracer->mutex};
    tracer->recv_max_us = (std::max)(tracer->recv_max_us, static_cast<long long>(took.count()));
    if (result >= 0) {
        ++tracer->recv_ok;
        if (from) {
            tracer->Count(PeerKey{from->ip, from->portno, true}, Dir::In,
                          static_cast<std::size_t>(result));
        }
    } else if (errno_value == ErrnoAgain || errno_value == ErrnoTimedOut) {
        ++tracer->recv_again;
    } else {
        ++tracer->recv_errors;
        tracer->Event("recvfrom fd={} failed: errno {} (buffer {} B)", fd, errno_value, buffer);
    }
    if (took > std::chrono::milliseconds(200)) {
        tracer->Event("recvfrom fd={} blocked {} ms -> {}", fd, took.count() / 1000, result);
    }
    if (result >= 0 && tracer->Detailed(fd)) {
        tracer->Event("recvfrom fd={} {} B of {} from {} ({} us{})", fd, result, buffer,
                      from ? Endpoint(from->ip, from->portno) : std::string("-"), took.count(),
                      dont_wait ? ", dontwait" : "");
    }
}

void GamePoll(s32 nfds, s32 timeout, s32 result, std::chrono::microseconds took) {
    if (!Enabled()) {
        return;
    }
    std::scoped_lock lock{tracer->mutex};
    ++tracer->polls;
    tracer->poll_ready += result > 0 ? 1 : 0;
    tracer->poll_max_us = (std::max)(tracer->poll_max_us, static_cast<long long>(took.count()));
    if (Level() >= 2) {
        tracer->Event("poll nfds={} timeout={} -> {} ({} us)", nfds, timeout, result,
                      took.count());
    }
}

void ProbeSent(const Network::IPv4Address& peer, u32 seq) {
    if (!Enabled()) {
        return;
    }
    const auto now = Clock::now();
    std::scoped_lock lock{tracer->mutex};
    auto& probe = tracer->probes[peer];
    ++probe.sent;
    probe.outstanding[seq] = now;
    if (probe.last_reply == Clock::time_point{}) {
        probe.last_reply = now; // the gap counts from the first probe
    }
    if (!probe.silent && now - probe.last_reply > ProbeSilence) {
        probe.silent = true;
        tracer->Event("rtt {}: no probe reply for {} ms", Network::IPv4AddressToString(peer),
                      std::chrono::duration_cast<std::chrono::milliseconds>(now - probe.last_reply)
                          .count());
    }
}

void ProbeReply(const Network::IPv4Address& peer, u32 seq, std::chrono::microseconds rtt) {
    if (!Enabled()) {
        return;
    }
    const auto now = Clock::now();
    std::scoped_lock lock{tracer->mutex};
    auto& probe = tracer->probes[peer];
    if (probe.outstanding.erase(seq) == 0) {
        return; // counted as lost already, or a duplicate
    }
    probe.rtt_us.push_back(rtt.count());
    if (rtt > ProbeSpike) {
        tracer->Event("rtt {}: spike {} ms", Network::IPv4AddressToString(peer),
                      rtt.count() / 1000);
    }
    if (probe.silent) {
        tracer->Event("rtt {}: replies again after {} ms of silence",
                      Network::IPv4AddressToString(peer),
                      std::chrono::duration_cast<std::chrono::milliseconds>(now - probe.last_reply)
                          .count());
        probe.silent = false;
    }
    probe.last_reply = now;
}

void BsdBusy(int in_flight, int threads) {
    if (!Enabled()) {
        return;
    }
    std::scoped_lock lock{tracer->mutex};
    tracer->busy_threads = threads;
    if (in_flight > tracer->busy_max) {
        tracer->busy_max = in_flight;
    }
    if (in_flight >= threads) {
        tracer->Event("all {} bsd server threads busy: further socket calls wait", threads);
    }
}

} // namespace Trace

} // namespace Service::LDN
