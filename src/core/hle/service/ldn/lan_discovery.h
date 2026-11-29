// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2022 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <random>
#include <set>
#include <span>
#include <thread>
#include <vector>
#include "common/container/unordered_map.h"

#include "common/logging.h"
#include "common/socket_types.h"
#include "core/hle/result.h"
#include "core/hle/service/ldn/ldn_results.h"
#include "core/hle/service/ldn/ldn_transport.h"
#include "core/hle/service/ldn/ldn_types.h"
#include "network/network.h"

namespace Service::LDN {

class LANDiscovery;

/// Sent after the NodeInfo of a Connect packet, so the host can refuse a station the real
/// console would refuse. A host that does not know it reads only the NodeInfo.
struct LdnConnectTrailer {
    std::array<u8, 4> magic{'C', 'O', 'N', '1'};
    SecurityMode security_mode{};
    u16 passphrase_size{};
    u64 passphrase_hash{};
    /// Random per Connect call. The host appends it to every SyncNetwork and Reject for this
    /// station, so a packet of an earlier join (still in flight) cannot answer this one.
    u32 join_token{};
    u32 reserved{};
};
static_assert(sizeof(LdnConnectTrailer) == 0x18, "LdnConnectTrailer is an invalid size");

/// Payload of Network::LDNPacketType::Reject: host -> station.
struct LdnRejectInfo {
    DisconnectReason disconnect_reason{DisconnectReason::Rejected};
    u16 reserved{};
    u32 result_raw{}; ///< what the station's Connect returns when it was refused while connecting
    MacAddress target{};
    u16 reserved2{};
    u32 join_token{}; ///< the token of the Connect this answers
    u32 reserved3{};
};
static_assert(sizeof(LdnRejectInfo) == 0x18, "LdnRejectInfo is an invalid size");

class LanStation {
public:
    LanStation(s8 node_id_, LANDiscovery* discovery_);
    ~LanStation();

    void OnClose();
    NodeStatus GetStatus() const;
    void Reset();
    void OverrideInfo();

protected:
    friend class LANDiscovery;
    NodeInfo* node_info;
    NodeStatus status;
    s8 node_id;
    LANDiscovery* discovery;
};

class LANDiscovery {
public:
    using LanEventFunc = std::function<void()>;

    /// A peer that sent nothing for this long is gone (lan-direct only; a room tells us).
    static constexpr auto PeerTimeout = std::chrono::seconds(6);
    /// How long Connect waits for the host's answer.
    static constexpr auto ConnectTimeout = std::chrono::seconds(5);

    LANDiscovery();
    ~LANDiscovery();

    State GetState() const;
    void SetState(State new_state);

    Result GetNetworkInfo(NetworkInfo& out_network) const;
    Result GetNetworkInfo(NetworkInfo& out_network, std::span<NodeLatestUpdate> out_updates);

    DisconnectReason GetDisconnectReason() const;
    Result Scan(std::span<NetworkInfo> out_networks, s16& out_count, const ScanFilter& filter);
    Result SetAdvertiseData(std::span<const u8> data);

    Result OpenAccessPoint();
    Result CloseAccessPoint();

    Result OpenStation();
    Result CloseStation();

    /// `security_parameter` set (CreateNetworkPrivate): the network keeps that session id and
    /// security data, so stations that knew the old network can find it again.
    Result CreateNetwork(const SecurityConfig& security_config, const UserConfig& user_config,
                         const NetworkConfig& network_config,
                         const SecurityParameter* security_parameter = nullptr);
    Result DestroyNetwork();

    Result Connect(const NetworkInfo& network_info_, const UserConfig& user_config,
                   u16 local_communication_version, const SecurityConfig& security_config = {});
    Result Disconnect();

    /// Host: drops the station with this address (as NodeInfo::ipv4_address holds it).
    Result Reject(Ipv4Address node_address);
    Result SetStationAcceptPolicy(AcceptPolicy policy);
    Result AddAcceptFilterEntry(const MacAddress& mac);
    Result ClearAcceptFilter();

    /// Picks the transport: a joined room, else lan-direct when the setting is on. Tests pass
    /// their own transport.
    Result Initialize(LanEventFunc lan_event_ = empty_func, bool listening = true,
                      std::unique_ptr<LdnTransport> transport_override = nullptr);
    Result Finalize();

    /// For GetIpv4Address: this console's address when the transport uses the real one.
    bool GetTransportAddress(Ipv4Address& out_ip, Ipv4Address& out_mask) const;

    void ReceivePacket(const Network::LDNPacket& packet, u64 local_communication_id = 0);
    /// About once a second from the transport thread: keepalives, resyncs, timeouts.
    void OnTick();

protected:
    friend class LanStation;
    using Clock = std::chrono::steady_clock;

    void InitNetworkInfo();
    void InitNodeStateChange();

    void ResetStations();
    void UpdateNodes();

    void OnSyncNetwork(const NetworkInfo& info);
    void OnDisconnectFromHost();
    void OnNetworkInfoChanged();

    Result DestroyNetworkLocked();
    Result DisconnectLocked();
    void HandleConnect(const Network::LDNPacket& packet);
    void SendReject(Ipv4Address to, const MacAddress& target, Result result, u32 token);
    /// SyncNetwork to one station, with its join token when it sent one.
    void SendSync(Ipv4Address to);
    void DropClient(Ipv4Address ip);
    /// Lan-direct: tells the socket layer who the other nodes are (a game's broadcast goes to them).
    void PublishRoute();

    bool IsNodeStateChanged();
    bool IsFlagSet(ScanFilterFlag flag, ScanFilterFlag search_flag) const;
    int GetStationCount() const;
    MacAddress GetFakeMac() const;
    Result GetNodeInfo(NodeInfo& node, const UserConfig& user_config,
                       u16 local_communication_version);
    u64 CurrentLocalCommunicationId() const;

    Network::IPv4Address GetLocalIp() const;
    template <typename Data>
    void SendPacket(Network::LDNPacketType type, const Data& data, Ipv4Address remote_ip);
    void SendPacket(Network::LDNPacketType type, Ipv4Address remote_ip);
    void SendRawPacket(Network::LDNPacketType type, std::vector<u8> data, Ipv4Address remote_ip);
    template <typename Data>
    void SendBroadcast(Network::LDNPacketType type, const Data& data);
    void SendBroadcast(Network::LDNPacketType type, u64 local_communication_id = 0);
    void SendPacket(const Network::LDNPacket& packet, u64 local_communication_id);

    static const LanEventFunc empty_func;
    static constexpr Ssid fake_ssid{"YuzuFakeSsidForLdn"};
    static constexpr std::size_t AcceptFilterMax = 32;

    bool inited{};
    std::mutex packet_mutex;
    std::condition_variable state_cv;
    std::array<LanStation, StationCountMax> stations;
    std::array<NodeLatestUpdate, NodeCountMax> node_changes{};
    std::array<u8, NodeCountMax> node_last_states{};
    ::Common::unordered_map<MacAddress, NetworkInfo, MACAddressHash> scan_results{};
    NodeInfo node_info{};
    NetworkInfo network_info{};
    State state{State::None};
    DisconnectReason disconnect_reason{DisconnectReason::None};

    // TODO (flTobi): Should this be an std::set?
    std::vector<Ipv4Address> connected_clients;
    std::optional<Ipv4Address> host_ip;

    std::unique_ptr<LdnTransport> transport;
    SecurityConfig host_security{};
    AcceptPolicy accept_policy{AcceptPolicy::AcceptAll};
    std::vector<MacAddress> accept_filter;
    u64 station_local_communication_id{};
    std::optional<Result> connect_result;
    std::map<Ipv4Address, Clock::time_point> client_last_seen;
    std::map<Ipv4Address, u32> client_tokens;
    u32 join_token{};
    Clock::time_point host_last_seen{};
    std::set<Ipv4Address> answered_scans;

    LanEventFunc lan_event;
};
} // namespace Service::LDN
