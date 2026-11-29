// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/hle/service/ldn/lan_direct_self_test.h"

#ifdef _WIN32

#include <cstdio>

namespace Service::LDN {
int RunLanDirectSelfTest() {
    std::puts("ldn self-test: skipped (POSIX only)");
    return 77;
}
} // namespace Service::LDN

#else

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <functional>
#include <memory>
#include <random>
#include <string>
#include <thread>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <fmt/format.h>

#include "core/hle/service/ldn/lan_direct_transport.h"
#include "common/logging.h"
#include "core/hle/service/ldn/lan_discovery.h"
#include "core/hle/service/ldn/ldn_trace.h"

namespace Service::LDN {

namespace {

int failures = 0;
int checks = 0;

void Check(bool ok, const std::string& what) {
    ++checks;
    if (!ok) {
        ++failures;
    }
    fmt::print("{} {}\n", ok ? "ok  " : "FAIL", what);
    std::fflush(stdout);
}

struct Console;

/// A Connect's result against the expected one; says what came instead.
void CheckResult(Result got, Result want, const std::string& what, Console* console = nullptr);

bool WaitFor(const std::function<bool()>& condition,
             std::chrono::milliseconds timeout = std::chrono::milliseconds(3000)) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (std::chrono::steady_clock::now() < deadline) {
        if (condition()) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    return condition();
}

Network::IPv4Address Loopback(u8 last) {
    return {127, 0, 0, last};
}

constexpr u8 FirstHost = 2;
constexpr u8 LastHost = 7;

/// One emulated console: a LANDiscovery on its own loopback address.
struct Console {
    LANDiscovery discovery;
    LanDirectTransport* transport{};
    std::atomic<int> events{};
    Network::IPv4Address ip{};

    bool Start(u8 last, u16 port) {
        ip = Loopback(last);
        LanDirectConfig config;
        config.interface_name = "lo";
        config.local_ip = ip;
        config.subnet_mask = {255, 0, 0, 0};
        config.bind_ip = ip;
        config.port = port;
        for (u8 i = FirstHost; i <= LastHost; ++i) {
            config.broadcast_targets.push_back(Loopback(i));
        }
        auto owned = std::make_unique<LanDirectTransport>(config);
        transport = owned.get();
        return discovery.Initialize([this] { ++events; }, true, std::move(owned)).IsSuccess();
    }

    NetworkInfo Info() {
        NetworkInfo info{};
        discovery.GetNetworkInfo(info);
        return info;
    }
};

void CheckResult(Result got, Result want, const std::string& what, Console* console) {
    if (got == want) {
        Check(true, what);
        return;
    }
    Check(false, fmt::format("{} (got {:#x}, want {:#x}, state {})", what, got.raw, want.raw,
                             console ? static_cast<int>(console->discovery.GetState()) : -1));
}

UserConfig User(const char* name) {
    UserConfig user{};
    std::strncpy(reinterpret_cast<char*>(user.user_name.data()), name, UserNameBytesMax);
    return user;
}

SecurityConfig Security(const char* passphrase) {
    SecurityConfig security{};
    security.security_mode = SecurityMode::Retail;
    security.passphrase_size = static_cast<u16>(std::strlen(passphrase));
    std::memcpy(security.passphrase.data(), passphrase, security.passphrase_size);
    return security;
}

NetworkConfig MakeNetworkConfig(u64 local_communication_id, u16 scene, u8 node_count_max, u16 version) {
    NetworkConfig config{};
    config.intent_id.local_communication_id = local_communication_id;
    config.intent_id.scene_id = scene;
    config.channel = WifiChannel::Default;
    config.node_count_max = node_count_max;
    config.local_communication_version = version;
    return config;
}

std::vector<NetworkInfo> ScanWith(Console& console, const ScanFilter& filter) {
    std::vector<NetworkInfo> found(16);
    s16 count = 0;
    console.discovery.Scan(found, count, filter);
    found.resize(static_cast<std::size_t>(count));
    return found;
}

void CodecChecks() {
    LanDirectFrame frame;
    frame.type = Network::LDNPacketType::ScanResp;
    frame.broadcast = false;
    frame.local_communication_id = 0x0100'1234'5678'9000ULL;
    frame.sender_ip = {192, 168, 1, 20};
    frame.target_ip = {192, 168, 1, 21};
    frame.payload.resize(sizeof(NetworkInfo));
    for (std::size_t i = 0; i < frame.payload.size(); ++i) {
        frame.payload[i] = static_cast<u8>(i * 7);
    }
    const auto bytes = EncodeLanDirectFrame(frame);
    Check(bytes.size() == LanDirectHeaderSize + sizeof(NetworkInfo),
          fmt::format("codec: a scan reply is {} bytes", bytes.size()));
    const auto back = DecodeLanDirectFrame(bytes);
    Check(back && back->type == frame.type && back->broadcast == frame.broadcast &&
              back->local_communication_id == frame.local_communication_id &&
              back->sender_ip == frame.sender_ip && back->target_ip == frame.target_ip &&
              back->payload == frame.payload,
          "codec: encode -> decode round trip");

    LanDirectFrame empty;
    empty.type = Network::LDNPacketType::Keepalive;
    empty.broadcast = true;
    const auto empty_back = DecodeLanDirectFrame(EncodeLanDirectFrame(empty));
    Check(empty_back && empty_back->payload.empty() && empty_back->broadcast,
          "codec: empty payload round trip");

    const auto mutated = [&](std::size_t offset, u8 value) {
        auto copy = bytes;
        copy[offset] = value;
        return !DecodeLanDirectFrame(copy).has_value();
    };
    Check(!DecodeLanDirectFrame({}).has_value(), "codec: empty datagram rejected");
    Check(!DecodeLanDirectFrame(std::span(bytes.data(), LanDirectHeaderSize - 1)).has_value(),
          "codec: short header rejected");
    Check(mutated(0, 'X'), "codec: bad magic rejected");
    Check(mutated(4, LanDirectVersion + 1), "codec: other protocol version rejected");
    Check(mutated(5, 0x7F), "codec: unknown type rejected");
    Check(mutated(6, 0x02), "codec: unknown flag rejected");
    Check(mutated(27, 1), "codec: nonzero reserved byte rejected");
    Check(!DecodeLanDirectFrame(std::span(bytes.data(), bytes.size() - 1)).has_value(),
          "codec: truncated payload rejected");
    auto longer = bytes;
    longer.push_back(0);
    Check(!DecodeLanDirectFrame(longer).has_value(), "codec: payload size mismatch rejected");
    std::vector<u8> huge(LanDirectDatagramMax + 1, 0);
    std::memcpy(huge.data(), bytes.data(), LanDirectHeaderSize);
    Check(!DecodeLanDirectFrame(huge).has_value(), "codec: oversized datagram rejected");

    std::mt19937 random{1234};
    int accepted = 0;
    for (int i = 0; i < 20000; ++i) {
        std::vector<u8> junk(random() % (LanDirectDatagramMax + 64));
        for (auto& byte : junk) {
            byte = static_cast<u8>(random());
        }
        if (i % 2 == 0 && junk.size() >= 4) {
            std::memcpy(junk.data(), LanDirectMagic.data(), 4); // gets past the magic
        }
        accepted += DecodeLanDirectFrame(junk).has_value() ? 1 : 0;
    }
    Check(accepted == 0, fmt::format("codec: 20000 random datagrams, {} accepted", accepted));
}

void SendJunk(const Network::IPv4Address& to, u16 port, const Network::IPv4Address& from) {
    const int fd = ::socket(AF_INET, SOCK_DGRAM, 0);
    sockaddr_in local{};
    local.sin_family = AF_INET;
    std::memcpy(&local.sin_addr, from.data(), 4);
    ::bind(fd, reinterpret_cast<sockaddr*>(&local), sizeof(local));
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    std::memcpy(&addr.sin_addr, to.data(), 4);
    std::mt19937 random{99};
    for (int i = 0; i < 200; ++i) {
        std::vector<u8> junk(1 + random() % 1400);
        for (auto& byte : junk) {
            byte = static_cast<u8>(random());
        }
        if (i % 3 == 0) {
            std::memcpy(junk.data(), LanDirectMagic.data(), (std::min<std::size_t>)(4, junk.size()));
        }
        ::sendto(fd, junk.data(), junk.size(), 0, reinterpret_cast<sockaddr*>(&addr), sizeof(addr));
    }
    // Well-formed frames whose payloads are the wrong size for their type
    for (const auto type : {Network::LDNPacketType::ScanResp, Network::LDNPacketType::Connect,
                            Network::LDNPacketType::SyncNetwork,
                            Network::LDNPacketType::Disconnect, Network::LDNPacketType::Reject}) {
        LanDirectFrame frame;
        frame.type = type;
        frame.payload.assign(5, 0xEE);
        const auto bytes = EncodeLanDirectFrame(frame);
        ::sendto(fd, bytes.data(), bytes.size(), 0, reinterpret_cast<sockaddr*>(&addr),
                 sizeof(addr));
    }
    ::close(fd);
}

bool ProbeIsEchoed(const Network::IPv4Address& to, u16 port, const Network::IPv4Address& from) {
    const int fd = ::socket(AF_INET, SOCK_DGRAM, 0);
    sockaddr_in local{};
    local.sin_family = AF_INET;
    local.sin_port = htons(port);
    std::memcpy(&local.sin_addr, from.data(), 4);
    ::bind(fd, reinterpret_cast<sockaddr*>(&local), sizeof(local));
    timeval timeout{2, 0};
    ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    std::memcpy(&addr.sin_addr, to.data(), 4);

    LanDirectFrame frame;
    frame.type = Network::LDNPacketType::Probe;
    frame.sender_ip = from;
    frame.target_ip = to;
    frame.payload.assign(ProbePayloadSize, 0x5A);
    const auto bytes = EncodeLanDirectFrame(frame);
    ::sendto(fd, bytes.data(), bytes.size(), 0, reinterpret_cast<sockaddr*>(&addr), sizeof(addr));

    std::array<u8, LanDirectDatagramMax> buffer{};
    bool echoed = false;
    for (int i = 0; i < 20 && !echoed; ++i) {
        const ssize_t size = ::recv(fd, buffer.data(), buffer.size(), 0);
        if (size < 0) {
            break;
        }
        const auto reply = DecodeLanDirectFrame(std::span<const u8>(buffer.data(), size));
        echoed = reply && reply->type == Network::LDNPacketType::ProbeReply &&
                 reply->payload == frame.payload;
    }
    ::close(fd);
    return echoed;
}

bool LoopbackAddressesUsable(u16 port) {
    for (u8 i = FirstHost; i <= LastHost; ++i) {
        const int fd = ::socket(AF_INET, SOCK_DGRAM, 0);
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_port = htons(port);
        const auto ip = Loopback(i);
        std::memcpy(&addr.sin_addr, ip.data(), 4);
        const bool ok = ::bind(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0;
        ::close(fd);
        if (!ok) {
            return false;
        }
    }
    return true;
}

} // namespace

int RunLanDirectSelfTest() {
    failures = 0;
    checks = 0;
    if (Trace::Enabled()) {
        // Shows the trace's own lines next to the checks
        Common::Log::Initialize();
        Common::Log::SetColorConsoleBackendEnabled(true);
        Common::Log::Start();
    }
    CodecChecks();

    std::mt19937 random{std::random_device{}()};
    const u16 port = static_cast<u16>(40000 + random() % 20000);
    if (!LoopbackAddressesUsable(port)) {
        fmt::print("ldn self-test: codec checks done; consoles skipped (127.0.0.2-7 not "
                   "bindable here, Linux has them)\n");
        return failures == 0 ? 77 : 1;
    }

    constexpr u64 GameA = 0x0100152000022000ULL;
    constexpr u64 GameB = 0x01006A800016E000ULL;
    const SecurityConfig security = Security("JiNX-self-test");

    Console host, other_host, station1, station2, station3;
    Check(host.Start(2, port) && other_host.Start(3, port) && station1.Start(4, port) &&
              station2.Start(5, port) && station3.Start(6, port),
          fmt::format("five consoles on 127.0.0.2-6 UDP port {}", port));

    Check(host.discovery.OpenAccessPoint().IsSuccess() &&
              host.discovery
                  .CreateNetwork(security, User("host"), MakeNetworkConfig(GameA, 1, 3, 5))
                  .IsSuccess(),
          "host A: network of game A, scene 1, up to 3 nodes, version 5");
    Check(other_host.discovery.OpenAccessPoint().IsSuccess() &&
              other_host.discovery
                  .CreateNetwork(Security("other"), User("other"), MakeNetworkConfig(GameB, 2, 8, 1))
                  .IsSuccess(),
          "host B: network of game B, scene 2, up to 8 nodes");
    Check(host.Info().network_id.session_id != other_host.Info().network_id.session_id,
          "the two networks have different session ids");

    for (Console* station : {&station1, &station2, &station3}) {
        station->discovery.OpenStation();
    }

    ScanFilter any{};
    any.flag = ScanFilterFlag::None;
    const auto all = ScanWith(station1, any);
    Check(all.size() == 2, fmt::format("scan without a filter finds {} network(s)", all.size()));

    ScanFilter by_game{};
    by_game.flag = ScanFilterFlag::LocalCommunicationId;
    by_game.network_id.intent_id.local_communication_id = GameA;
    const auto game_a = ScanWith(station1, by_game);
    Check(game_a.size() == 1 &&
              game_a[0].network_id.intent_id.local_communication_id == GameA &&
              game_a[0].ldn.node_count == 1 && game_a[0].ldn.node_count_max == 3,
          "scan filtered by local communication id finds host A only");

    ScanFilter by_session{};
    by_session.flag = ScanFilterFlag::SessionId;
    by_session.network_id.session_id = other_host.Info().network_id.session_id;
    const auto session_b = ScanWith(station1, by_session);
    Check(session_b.size() == 1 &&
              session_b[0].network_id.intent_id.local_communication_id == GameB,
          "scan filtered by session id finds host B only");

    ScanFilter by_scene{};
    by_scene.flag = ScanFilterFlag::IntentId;
    by_scene.network_id.intent_id.local_communication_id = GameA;
    by_scene.network_id.intent_id.scene_id = 9;
    Check(ScanWith(station1, by_scene).empty(), "scan for another scene finds nothing");

    const NetworkInfo target = game_a.empty() ? NetworkInfo{} : game_a[0];

    Check(station1.discovery.Connect(target, User("one"), 5, security).IsSuccess() &&
              station1.discovery.GetState() == State::StationConnected,
          "station 1 connects");
    Check(WaitFor([&] { return host.Info().ldn.node_count == 2; }),
          "host sees 2 nodes");
    {
        const auto info = host.Info();
        Check(info.ldn.nodes[1].is_connected == 1 &&
                  info.ldn.nodes[1].ipv4_address == Network::IPv4Address{4, 0, 0, 127},
              "node 1 is station 1 at its real address (NodeInfo order)");
        Check(station1.Info().ldn.node_count == 2, "station 1 got the synced network");
    }

    Check(station2.discovery.Connect(target, User("two"), 6, security) ==
              ResultLocalCommunicationVersionTooHigh,
          "a newer local communication version is refused");
    Check(station2.discovery.Connect(target, User("two"), 4, security) ==
              ResultLocalCommunicationVersionTooLow,
          "an older local communication version is refused");
    Check(station2.discovery.Connect(target, User("two"), 5, Security("wrong")) ==
              ResultAuthenticationFailed,
          "a different passphrase is refused");
    Check(station2.discovery.Connect(target, User("two"), 5, security).IsSuccess(),
          "station 2 connects");
    Check(station3.discovery.Connect(target, User("three"), 5, security) ==
              ResultMaximumNodeCount,
          "a 4th node on a 3-node network is refused (full)");
    Check(WaitFor([&] {
              return host.Info().ldn.node_count == 3 && station1.Info().ldn.node_count == 3;
          }),
          "host and station 1 see 3 nodes");

    const std::array<u8, AdvertiseDataSizeMax> advertise = [] {
        std::array<u8, AdvertiseDataSizeMax> data{};
        for (std::size_t i = 0; i < data.size(); ++i) {
            data[i] = static_cast<u8>(0xA0 ^ i);
        }
        return data;
    }();
    Check(host.discovery.SetAdvertiseData(advertise).IsSuccess(),
          "host sets the largest advertise data (384 bytes)");
    std::array<u8, AdvertiseDataSizeMax + 1> too_big{};
    Check(host.discovery.SetAdvertiseData(too_big) == ResultAdvertiseDataTooLarge,
          "385 bytes of advertise data are refused");
    Check(WaitFor([&] {
              const auto info = station2.Info();
              return info.ldn.advertise_data_size == AdvertiseDataSizeMax &&
                     info.ldn.advertise_data == advertise;
          }),
          "station 2 receives the advertise data");

    const auto station2_address = host.Info().ldn.nodes[2].ipv4_address;
    Check(host.discovery.Reject(station2_address).IsSuccess(), "host rejects station 2");
    Check(WaitFor([&] {
              return station2.discovery.GetState() == State::StationOpened &&
                     station2.discovery.GetDisconnectReason() == DisconnectReason::Rejected;
          }),
          "station 2 is out, reason Rejected");
    Check(WaitFor([&] { return host.Info().ldn.node_count == 2; }), "host back to 2 nodes");

    Check(station1.discovery.Disconnect().IsSuccess() &&
              station1.discovery.GetDisconnectReason() == DisconnectReason::DisconnectedByUser,
          "station 1 disconnects, reason DisconnectedByUser");
    Check(WaitFor([&] { return host.Info().ldn.node_count == 1; }), "host back to 1 node");

    // Leave and come straight back, many times: an answer still in flight for the previous join
    // must not complete (or refuse) the next one.
    int quick_ok = 0;
    int quick_refused = 0;
    for (int i = 0; i < 10; ++i) {
        quick_ok += station1.discovery.Connect(target, User("one"), 5, security).IsSuccess();
        station1.discovery.Disconnect();
        host.discovery.SetStationAcceptPolicy(AcceptPolicy::RejectAll);
        quick_refused +=
            station1.discovery.Connect(target, User("one"), 5, security) == ResultConnectionFailed;
        host.discovery.SetStationAcceptPolicy(AcceptPolicy::AcceptAll);
    }
    Check(quick_ok == 10 && quick_refused == 10,
          fmt::format("10 quick join / leave / refused rounds: {} joins, {} refusals", quick_ok,
                      quick_refused));
    Check(WaitFor([&] {
              return host.Info().ldn.node_count == 1 &&
                     station1.discovery.GetState() == State::StationOpened;
          }),
          "after them: host has 1 node, station 1 is out");
    const int events_before = host.events.load();

    host.discovery.SetStationAcceptPolicy(AcceptPolicy::RejectAll);
    CheckResult(station1.discovery.Connect(target, User("one"), 5, security),
                ResultConnectionFailed, "accept policy RejectAll refuses a connect", &station1);
    host.discovery.SetStationAcceptPolicy(AcceptPolicy::AcceptAll);

    CheckResult(station1.discovery.Connect(target, User("one"), 5, security), ResultSuccess,
                "station 1 connects again", &station1);
    CheckResult(station2.discovery.Connect(target, User("two"), 5, security), ResultSuccess,
                "station 2 connects again (late join)", &station2);
    Check(WaitFor([&] { return host.Info().ldn.node_count == 3; }),
          fmt::format("host sees 3 nodes again ({})", host.Info().ldn.node_count));
    Check(host.events.load() > events_before, "the host's state change event fired");

    // The game of station 2 stops calling anything for longer than the peer timeout (a shader
    // compile, a loading screen): the link is kept by the transport threads, nobody may be dropped.
    std::this_thread::sleep_for(LANDiscovery::PeerTimeout + std::chrono::seconds(2));
    Check(host.Info().ldn.node_count == 3 &&
              station2.discovery.GetState() == State::StationConnected &&
              station1.discovery.GetState() == State::StationConnected,
          "games silent for longer than the peer timeout: everybody stays connected");

    // A latency probe from anyone is echoed, whatever the state of LDN on this side
    Check(ProbeIsEchoed(host.ip, port, Loopback(LastHost)), "a latency probe gets its echo");

    // Station 1 vanishes without a word (game killed, Wi-Fi gone)
    station1.transport->Stop();
    Check(WaitFor([&] { return host.Info().ldn.node_count == 2; }, std::chrono::seconds(10)),
          "host times out the vanished station 1");
    Check(station2.discovery.GetState() == State::StationConnected,
          "station 2 stays connected meanwhile");

    SendJunk(host.ip, port, Loopback(LastHost));
    const auto after_junk = ScanWith(station3, by_game);
    Check(after_junk.size() == 1, "host still answers scans after 205 bad datagrams");
    Check(station2.discovery.GetState() == State::StationConnected &&
              host.Info().ldn.node_count == 2,
          "the bad datagrams changed nothing");

    Check(host.discovery.DestroyNetwork().IsSuccess(), "host destroys its network");
    Check(WaitFor([&] {
              return station2.discovery.GetState() == State::StationOpened &&
                     station2.discovery.GetDisconnectReason() ==
                         DisconnectReason::DestroyedByUser;
          }),
          "station 2 is out, reason DestroyedByUser");

    // A host that vanishes
    Check(host.discovery
              .CreateNetwork(security, User("host"), MakeNetworkConfig(GameA, 1, 8, 5))
              .IsSuccess(),
          "host creates a new network (8 nodes)");
    const auto again = ScanWith(station2, by_game);
    Check(again.size() == 1 && again[0].ldn.node_count_max == 8, "station 2 finds it");
    Check(!again.empty() &&
              station2.discovery.Connect(again[0], User("two"), 5, security).IsSuccess(),
          "station 2 connects");
    host.transport->Stop();
    Check(WaitFor(
              [&] {
                  return station2.discovery.GetState() == State::StationOpened &&
                         station2.discovery.GetDisconnectReason() ==
                             DisconnectReason::SignalLost;
              },
              std::chrono::seconds(10)),
          "station 2 notices the vanished host, reason SignalLost");

    for (Console* console : {&host, &other_host, &station1, &station2, &station3}) {
        console->discovery.Finalize();
    }

    fmt::print("ldn self-test: {} of {} checks passed\n", checks - failures, checks);
    return failures == 0 ? 0 : 1;
}

} // namespace Service::LDN

#endif
