// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2022 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>

#include "common/settings.h"
#include "core/hle/service/ldn/lan_direct_transport.h"
#include "core/hle/service/ldn/lan_discovery.h"
#include "core/hle/service/ldn/ldn_trace.h"
#include "core/internal_network/network.h"
#include "core/internal_network/network_interface.h"

namespace Service::LDN {

namespace {

// NodeInfo::ipv4_address holds the address byte-reversed (as the console's u32); packets use
// network order.
Ipv4Address Reversed(Ipv4Address ip) {
    std::reverse(ip.begin(), ip.end());
    return ip;
}

std::string IpString(const Ipv4Address& ip) {
    return Network::IPv4AddressToString(ip);
}

std::string NodeName(const NodeInfo& node) {
    const auto& name = node.user_name;
    const auto end = std::find(name.begin(), name.end(), u8{0});
    return std::string(name.begin(), end);
}

u64 PassphraseHash(const SecurityConfig& config) {
    // FNV-1a: only tells "same passphrase" from "different"; the passphrase itself stays local.
    u64 hash = 0xcbf29ce484222325ULL;
    const std::size_t size = (std::min<std::size_t>)(config.passphrase_size, PassphraseLengthMax);
    for (std::size_t i = 0; i < size; ++i) {
        hash = (hash ^ config.passphrase[i]) * 0x100000001b3ULL;
    }
    return hash;
}

// A NetworkInfo from the wire is copied into the game's memory as is: refuse one whose counts
// or sizes could not come from a real network.
bool IsPlausible(const NetworkInfo& info) {
    return info.ldn.node_count <= NodeCountMax && info.ldn.node_count_max <= NodeCountMax &&
           info.ldn.advertise_data_size <= AdvertiseDataSizeMax &&
           info.common.ssid.length <= SsidLengthMax;
}

std::mt19937_64& Random() {
    static std::mt19937_64 engine{std::random_device{}()};
    return engine;
}

} // namespace

const LANDiscovery::LanEventFunc LANDiscovery::empty_func = [] {};

LanStation::LanStation(s8 node_id_, LANDiscovery* discovery_)
    : node_info(nullptr), status(NodeStatus::Disconnected), node_id(node_id_),
      discovery(discovery_) {}

LanStation::~LanStation() = default;

NodeStatus LanStation::GetStatus() const {
    return status;
}

void LanStation::OnClose() {
    LOG_INFO(Service_LDN, "OnClose {}", node_id);
    Reset();
    discovery->UpdateNodes();
}

void LanStation::Reset() {
    status = NodeStatus::Disconnected;
};

void LanStation::OverrideInfo() {
    bool connected = GetStatus() == NodeStatus::Connected;
    node_info->node_id = node_id;
    node_info->is_connected = connected ? 1 : 0;
}

LANDiscovery::LANDiscovery()
    : stations({{{1, this}, {2, this}, {3, this}, {4, this}, {5, this}, {6, this}, {7, this}}}){}

LANDiscovery::~LANDiscovery() {
    if (inited) {
        Result rc = Finalize();
        LOG_INFO(Service_LDN, "Finalize: {}", rc.raw);
    }
    if (transport) {
        transport->Stop();
    }
}

void LANDiscovery::InitNetworkInfo() {
    network_info.common.bssid = GetFakeMac();
    network_info.common.channel = WifiChannel::Wifi24_6;
    network_info.common.link_level = LinkLevel::Good;
    network_info.common.network_type = PackedNetworkType::Ldn;
    network_info.common.ssid = fake_ssid;

    auto& nodes = network_info.ldn.nodes;
    for (std::size_t i = 0; i < NodeCountMax; i++) {
        nodes[i].node_id = static_cast<s8>(i);
        nodes[i].is_connected = 0;
    }
}

void LANDiscovery::InitNodeStateChange() {
    for (auto& node_update : node_changes) {
        node_update.state_change = NodeStateChange::None;
    }
    for (auto& node_state : node_last_states) {
        node_state = 0;
    }
}

State LANDiscovery::GetState() const {
    return state;
}

void LANDiscovery::SetState(State new_state) {
    Trace::LdnState(static_cast<int>(state), static_cast<int>(new_state));
    state = new_state;
    PublishRoute();
    state_cv.notify_all();
}

void LANDiscovery::PublishRoute() {
    if (!transport || !transport->OwnsAddress()) {
        return;
    }
    if (state != State::AccessPointCreated && state != State::StationConnected) {
        ClearLanDirectRoute(this);
        return;
    }
    LanDirectRoute route;
    route.local_ip = transport->GetLocalIp();
    const auto mask = transport->GetSubnetMask();
    for (std::size_t i = 0; i < 4; ++i) {
        route.subnet_broadcast[i] = static_cast<u8>(route.local_ip[i] | ~mask[i]);
    }
    for (const NodeInfo& node : network_info.ldn.nodes) {
        const Ipv4Address ip = Reversed(node.ipv4_address);
        if (node.is_connected && ip != route.local_ip) {
            route.peers.push_back(ip);
        }
    }
    PublishLanDirectRoute(this, std::move(route));
}

Result LANDiscovery::GetNetworkInfo(NetworkInfo& out_network) const {
    if (state == State::AccessPointCreated || state == State::StationConnected) {
        std::memcpy(&out_network, &network_info, sizeof(network_info));
        return ResultSuccess;
    }

    return ResultBadState;
}

Result LANDiscovery::GetNetworkInfo(NetworkInfo& out_network,
                                    std::span<NodeLatestUpdate> out_updates) {
    if (out_updates.size() > NodeCountMax) {
        return ResultInvalidBufferCount;
    }

    if (state == State::AccessPointCreated || state == State::StationConnected) {
        std::memcpy(&out_network, &network_info, sizeof(network_info));
        for (std::size_t i = 0; i < out_updates.size(); i++) {
            out_updates[i].state_change = node_changes[i].state_change;
            node_changes[i].state_change = NodeStateChange::None;
        }
        return ResultSuccess;
    }

    return ResultBadState;
}

DisconnectReason LANDiscovery::GetDisconnectReason() const {
    return disconnect_reason;
}

Result LANDiscovery::Scan(std::span<NetworkInfo> out_networks, s16& out_count,
                          const ScanFilter& filter) {
    const u64 wanted_id = IsFlagSet(filter.flag, ScanFilterFlag::LocalCommunicationId)
                              ? filter.network_id.intent_id.local_communication_id
                              : 0;
    {
        std::scoped_lock lock{packet_mutex};
        scan_results.clear();

        SendBroadcast(Network::LDNPacketType::Scan, wanted_id);
    }

    LOG_INFO(Service_LDN, "Waiting for scan replies");
    // UDP can lose a datagram: ask three times within the second the scan takes.
    for (int i = 0; i < 2; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
        std::scoped_lock lock{packet_mutex};
        SendBroadcast(Network::LDNPacketType::Scan, wanted_id);
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(500));

    std::scoped_lock lock{packet_mutex};
    for (const auto& [key, info] : scan_results) {
        if (out_count >= static_cast<s16>(out_networks.size())) {
            break;
        }

        if (IsFlagSet(filter.flag, ScanFilterFlag::LocalCommunicationId)) {
            if (filter.network_id.intent_id.local_communication_id !=
                info.network_id.intent_id.local_communication_id) {
                continue;
            }
        }
        if (IsFlagSet(filter.flag, ScanFilterFlag::SessionId)) {
            if (filter.network_id.session_id != info.network_id.session_id) {
                continue;
            }
        }
        if (IsFlagSet(filter.flag, ScanFilterFlag::NetworkType) &&
            filter.network_type != NetworkType::All) {
            if (filter.network_type != static_cast<NetworkType>(info.common.network_type)) {
                continue;
            }
        }
        if (IsFlagSet(filter.flag, ScanFilterFlag::Bssid)) {
            if (filter.mac_address != info.common.bssid) {
                continue;
            }
        }
        if (IsFlagSet(filter.flag, ScanFilterFlag::Ssid)) {
            if (filter.ssid != info.common.ssid) {
                continue;
            }
        }
        if (IsFlagSet(filter.flag, ScanFilterFlag::SceneId)) {
            if (filter.network_id.intent_id.scene_id != info.network_id.intent_id.scene_id) {
                continue;
            }
        }

        out_networks[out_count++] = info;
    }

    LOG_INFO(Service_LDN, "LDN: scan found {} network(s), {} match the filter (flags {:#x})",
             scan_results.size(), out_count, static_cast<u32>(filter.flag));
    return ResultSuccess;
}

Result LANDiscovery::SetAdvertiseData(std::span<const u8> data) {
    std::scoped_lock lock{packet_mutex};
    const std::size_t size = data.size();
    if (size > AdvertiseDataSizeMax) {
        return ResultAdvertiseDataTooLarge;
    }

    std::memcpy(network_info.ldn.advertise_data.data(), data.data(), size);
    network_info.ldn.advertise_data_size = static_cast<u16>(size);

    UpdateNodes();

    return ResultSuccess;
}

Result LANDiscovery::OpenAccessPoint() {
    std::scoped_lock lock{packet_mutex};
    disconnect_reason = DisconnectReason::None;
    if (state == State::None) {
        return ResultBadState;
    }

    ResetStations();
    SetState(State::AccessPointOpened);

    return ResultSuccess;
}

Result LANDiscovery::CloseAccessPoint() {
    std::scoped_lock lock{packet_mutex};
    if (state == State::None) {
        return ResultBadState;
    }

    if (state == State::AccessPointCreated) {
        DestroyNetworkLocked();
    }

    ResetStations();
    SetState(State::Initialized);

    return ResultSuccess;
}

Result LANDiscovery::OpenStation() {
    std::scoped_lock lock{packet_mutex};
    disconnect_reason = DisconnectReason::None;
    if (state == State::None) {
        return ResultBadState;
    }

    ResetStations();
    SetState(State::StationOpened);

    return ResultSuccess;
}

Result LANDiscovery::CloseStation() {
    std::scoped_lock lock{packet_mutex};
    if (state == State::None) {
        return ResultBadState;
    }

    if (state == State::StationConnected) {
        DisconnectLocked();
    }

    ResetStations();
    SetState(State::Initialized);

    return ResultSuccess;
}

Result LANDiscovery::CreateNetwork(const SecurityConfig& security_config,
                                   const UserConfig& user_config,
                                   const NetworkConfig& network_config,
                                   const SecurityParameter* security_parameter) {
    std::scoped_lock lock{packet_mutex};

    if (state != State::AccessPointOpened) {
        return ResultBadState;
    }
    if (network_config.node_count_max > NodeCountMax) {
        return ResultInvalidNodeCount;
    }

    InitNetworkInfo();
    network_info.ldn.node_count_max =
        network_config.node_count_max == 0 ? NodeCountMax : network_config.node_count_max;
    network_info.ldn.security_mode = security_config.security_mode;
    network_info.ldn.station_accept_policy = accept_policy;

    if (network_config.channel == WifiChannel::Default) {
        network_info.common.channel = WifiChannel::Wifi24_6;
    } else {
        network_info.common.channel = network_config.channel;
    }

    // Random per network: two consoles hosting at once must not share a session id.
    if (security_parameter) {
        network_info.network_id.session_id = security_parameter->session_id;
        std::memcpy(network_info.ldn.security_parameter.data(), security_parameter->data.data(),
                    network_info.ldn.security_parameter.size());
    } else {
        network_info.network_id.session_id.high = Random()();
        network_info.network_id.session_id.low = Random()();
        for (auto& byte : network_info.ldn.security_parameter) {
            byte = static_cast<u8>(Random()());
        }
    }
    network_info.ldn.random_authentication_id = Random()();
    network_info.network_id.intent_id = network_config.intent_id;
    host_security = security_config;
    answered_scans.clear();
    client_last_seen.clear();

    NodeInfo& node0 = network_info.ldn.nodes[0];
    const Result rc2 = GetNodeInfo(node0, user_config, network_config.local_communication_version);
    if (rc2.IsError()) {
        return ResultAccessPointConnectionFailed;
    }

    SetState(State::AccessPointCreated);

    InitNodeStateChange();
    node0.is_connected = 1;
    UpdateNodes();

    LOG_INFO(Service_LDN,
             "LDN: hosting a network over {} at {}: local communication id {:#018x}, scene {}, "
             "up to {} nodes, version {}, security mode {}",
             transport ? transport->Name() : "nothing", IpString(GetLocalIp()),
             network_config.intent_id.local_communication_id, network_config.intent_id.scene_id,
             network_info.ldn.node_count_max, network_config.local_communication_version,
             static_cast<u16>(security_config.security_mode));
    return rc2;
}

Result LANDiscovery::DestroyNetwork() {
    std::scoped_lock lock{packet_mutex};
    return DestroyNetworkLocked();
}

Result LANDiscovery::DestroyNetworkLocked() {
    // Twice: a lost datagram would otherwise leave the station waiting for its timeout.
    for (int i = 0; i < 2; ++i) {
        for (auto local_ip : connected_clients) {
            SendPacket(Network::LDNPacketType::DestroyNetwork, local_ip);
        }
    }
    if (state == State::AccessPointCreated) {
        LOG_INFO(Service_LDN, "LDN: network destroyed ({} station(s) told)",
                 connected_clients.size());
    }

    ResetStations();

    SetState(State::AccessPointOpened);
    lan_event();

    return ResultSuccess;
}

Result LANDiscovery::Connect(const NetworkInfo& network_info_, const UserConfig& user_config,
                             u16 local_communication_version,
                             const SecurityConfig& security_config) {
    std::unique_lock lock{packet_mutex};
    if (state != State::StationOpened) {
        return ResultBadState;
    }
    if (network_info_.ldn.node_count == 0) {
        return ResultInvalidNodeCount;
    }

    Result rc = GetNodeInfo(node_info, user_config, local_communication_version);
    if (rc.IsError()) {
        return ResultConnectionFailed;
    }

    const Ipv4Address node_host = Reversed(network_info_.ldn.nodes[0].ipv4_address); // htonl
    host_ip = node_host;
    station_local_communication_id = network_info_.network_id.intent_id.local_communication_id;
    connect_result.reset();
    disconnect_reason = DisconnectReason::None;
    InitNodeStateChange();

    LdnConnectTrailer trailer;
    trailer.security_mode = security_config.security_mode;
    trailer.passphrase_size = security_config.passphrase_size;
    trailer.passphrase_hash = PassphraseHash(security_config);
    do {
        join_token = static_cast<u32>(Random()());
    } while (join_token == 0);
    trailer.join_token = join_token;
    std::vector<u8> payload(sizeof(NodeInfo) + sizeof(trailer));
    std::memcpy(payload.data(), &node_info, sizeof(NodeInfo));
    std::memcpy(payload.data() + sizeof(NodeInfo), &trailer, sizeof(trailer));

    LOG_INFO(Service_LDN, "LDN: connecting to host {} over {}", IpString(node_host),
             transport ? transport->Name() : "nothing");

    // Asks again every half second (a datagram can be lost; the host ignores a repeat).
    const auto deadline = Clock::now() + ConnectTimeout;
    while (true) {
        SendRawPacket(Network::LDNPacketType::Connect, payload, node_host);
        const auto wake = (std::min)(Clock::now() + std::chrono::milliseconds(500), deadline);
        state_cv.wait_until(lock, wake, [this] {
            return state == State::StationConnected || connect_result.has_value() ||
                   state != State::StationOpened;
        });
        if (state == State::StationConnected) {
            host_last_seen = Clock::now();
            LOG_INFO(Service_LDN, "LDN: connected to host {}, {} node(s) in the network",
                     IpString(node_host), network_info.ldn.node_count);
            return ResultSuccess;
        }
        if (connect_result) {
            const Result refused = *connect_result;
            connect_result.reset();
            host_ip = std::nullopt;
            LOG_WARNING(Service_LDN, "LDN: host {} refused the connect (result {:#x})",
                        IpString(node_host), refused.raw);
            return refused;
        }
        if (state != State::StationOpened || Clock::now() >= deadline) {
            host_ip = std::nullopt;
            LOG_WARNING(Service_LDN, "LDN: no answer from host {} within {} s",
                        IpString(node_host), ConnectTimeout.count());
            return ResultConnectionFailed;
        }
    }
}

Result LANDiscovery::Disconnect() {
    std::scoped_lock lock{packet_mutex};
    return DisconnectLocked();
}

Result LANDiscovery::DisconnectLocked() {
    if (host_ip) {
        // The join token after the NodeInfo: a copy that arrives late cannot end a newer join.
        std::vector<u8> payload(sizeof(NodeInfo) + sizeof(u32));
        std::memcpy(payload.data(), &node_info, sizeof(NodeInfo));
        std::memcpy(payload.data() + sizeof(NodeInfo), &join_token, sizeof(u32));
        for (int i = 0; i < 2; ++i) {
            SendRawPacket(Network::LDNPacketType::Disconnect, payload, *host_ip);
        }
        LOG_INFO(Service_LDN, "LDN: left the network of host {}", IpString(*host_ip));
    }
    host_ip = std::nullopt;
    if (state == State::StationConnected) {
        disconnect_reason = DisconnectReason::DisconnectedByUser;
    }

    SetState(State::StationOpened);
    lan_event();

    return ResultSuccess;
}

Result LANDiscovery::Reject(Ipv4Address node_address) {
    std::scoped_lock lock{packet_mutex};
    if (state != State::AccessPointCreated) {
        return ResultBadState;
    }
    for (LanStation& station : stations) {
        if (station.status == NodeStatus::Connected &&
            station.node_info->ipv4_address == node_address) {
            const Ipv4Address ip = Reversed(node_address);
            LOG_INFO(Service_LDN, "LDN: the game rejected station {} (node {})", IpString(ip),
                     station.node_id);
            const auto token = client_tokens.find(ip);
            SendReject(ip, station.node_info->mac_address, ResultConnectionFailed,
                       token != client_tokens.end() ? token->second : 0);
            DropClient(ip);
            UpdateNodes();
            return ResultSuccess;
        }
    }
    LOG_WARNING(Service_LDN, "LDN: Reject: no station at {}", IpString(Reversed(node_address)));
    return ResultSuccess;
}

Result LANDiscovery::SetStationAcceptPolicy(AcceptPolicy policy) {
    std::scoped_lock lock{packet_mutex};
    accept_policy = policy;
    network_info.ldn.station_accept_policy = policy;
    return ResultSuccess;
}

Result LANDiscovery::AddAcceptFilterEntry(const MacAddress& mac) {
    std::scoped_lock lock{packet_mutex};
    if (std::find(accept_filter.begin(), accept_filter.end(), mac) != accept_filter.end()) {
        return ResultSuccess;
    }
    if (accept_filter.size() >= AcceptFilterMax) {
        LOG_WARNING(Service_LDN, "LDN: accept filter full ({} entries)", AcceptFilterMax);
        return ResultSuccess;
    }
    accept_filter.push_back(mac);
    return ResultSuccess;
}

Result LANDiscovery::ClearAcceptFilter() {
    std::scoped_lock lock{packet_mutex};
    accept_filter.clear();
    return ResultSuccess;
}

Result LANDiscovery::Initialize(LanEventFunc lan_event_, bool listening,
                                std::unique_ptr<LdnTransport> transport_override) {
    std::scoped_lock lock{packet_mutex};
    if (inited) {
        return ResultSuccess;
    }

    for (auto& station : stations) {
        station.discovery = this;
        station.node_info = &network_info.ldn.nodes[station.node_id];
        station.Reset();
    }

    connected_clients.clear();
    client_last_seen.clear();
    accept_filter.clear();
    accept_policy = AcceptPolicy::AcceptAll;
    lan_event = lan_event_;

    const auto on_receive = [this](const Network::LDNPacket& packet, u64 id) {
        ReceivePacket(packet, id);
    };
    const auto on_tick = [this] { OnTick(); };

    if (transport_override) {
        transport = std::move(transport_override);
        if (!transport->Start(on_receive, on_tick)) {
            transport.reset();
            return ResultAirplaneModeEnabled;
        }
    } else {
        auto room_member = Network::GetRoomMember().lock();
        const bool in_room = room_member && room_member->IsConnected();
        if (!in_room && Settings::values.ldn_lan_direct.GetValue()) {
            if (auto config = LanDirectConfig::FromSystem()) {
                auto lan = std::make_unique<LanDirectTransport>(*config);
                if (lan->Start(on_receive, on_tick)) {
                    LOG_INFO(Service_LDN,
                             "LDN transport: lan-direct on {} {} mask {} UDP port {} "
                             "(broadcast {})",
                             config->interface_name, IpString(config->local_ip),
                             IpString(config->subnet_mask), config->port,
                             IpString(config->broadcast_targets.front()));
                    transport = std::move(lan);
                }
            } else {
                LOG_ERROR(Service_LDN, "LDN lan-direct: no network interface");
            }
        }
        if (!transport) {
            if (!room_member) {
                LOG_ERROR(Service_LDN, "Couldn't bind callback!");
                return ResultAirplaneModeEnabled;
            }
            transport = MakeRoomTransport();
            transport->Start(on_receive, on_tick);
            LOG_INFO(Service_LDN, "LDN transport: room ({})",
                     in_room ? "joined"
                             : "none joined and lan-direct off or unavailable: nobody will be found");
        }
    }

    SetState(State::Initialized);

    inited = true;
    return ResultSuccess;
}

Result LANDiscovery::Finalize() {
    {
        std::scoped_lock lock{packet_mutex};
        if (inited) {
            if (state == State::AccessPointCreated) {
                DestroyNetworkLocked();
            }
            if (state == State::StationConnected) {
                DisconnectLocked();
            }

            ResetStations();
            inited = false;
        }

        SetState(State::None);
    }

    ClearLanDirectRoute(this);

    // Outside the lock: the transport thread may be waiting for it.
    if (transport) {
        transport->Stop();
        transport.reset();
    }

    return ResultSuccess;
}

bool LANDiscovery::GetTransportAddress(Ipv4Address& out_ip, Ipv4Address& out_mask) const {
    if (!transport || !transport->OwnsAddress()) {
        return false;
    }
    out_ip = transport->GetLocalIp();
    out_mask = transport->GetSubnetMask();
    return true;
}

void LANDiscovery::ResetStations() {
    for (auto& station : stations) {
        station.Reset();
    }
    connected_clients.clear();
    client_last_seen.clear();
    client_tokens.clear();
}

void LANDiscovery::UpdateNodes() {
    u8 count = 0;
    for (auto& station : stations) {
        bool connected = station.GetStatus() == NodeStatus::Connected;
        if (connected) {
            count++;
        }
        station.OverrideInfo();
    }
    network_info.ldn.node_count = count + 1;

    for (auto local_ip : connected_clients) {
        SendSync(local_ip);
    }

    PublishRoute();
    OnNetworkInfoChanged();
}

void LANDiscovery::OnSyncNetwork(const NetworkInfo& info) {
    network_info = info;
    if (state == State::StationOpened) {
        SetState(State::StationConnected);
    }
    PublishRoute();
    OnNetworkInfoChanged();
}

void LANDiscovery::OnDisconnectFromHost() {
    LOG_INFO(Service_LDN, "OnDisconnectFromHost state: {}", static_cast<int>(state));
    host_ip = std::nullopt;
    if (state == State::StationConnected) {
        SetState(State::StationOpened);
        lan_event();
    }
}

void LANDiscovery::OnNetworkInfoChanged() {
    if (IsNodeStateChanged()) {
        lan_event();
    }
    return;
}

void LANDiscovery::OnTick() {
    std::scoped_lock lock{packet_mutex};
    if (!inited || !transport || !transport->UsesKeepalive()) {
        return;
    }
    const auto now = Clock::now();

    if (state == State::AccessPointCreated) {
        std::vector<Ipv4Address> lost;
        for (const auto& ip : connected_clients) {
            const auto seen = client_last_seen.find(ip);
            if (seen == client_last_seen.end() || now - seen->second > PeerTimeout) {
                lost.push_back(ip);
            }
        }
        for (const auto& ip : lost) {
            LOG_WARNING(Service_LDN, "LDN: station {} timed out (nothing for {} s)", IpString(ip),
                        PeerTimeout.count());
            DropClient(ip);
        }
        if (!lost.empty()) {
            UpdateNodes(); // sends the sync below too
        } else {
            // A resync each second: repairs a lost sync and is the stations' keepalive.
            for (const auto& ip : connected_clients) {
                SendSync(ip);
            }
        }
    } else if (state == State::StationConnected && host_ip) {
        if (now - host_last_seen > PeerTimeout) {
            LOG_WARNING(Service_LDN, "LDN: host {} lost (nothing for {} s)", IpString(*host_ip),
                        PeerTimeout.count());
            disconnect_reason = DisconnectReason::SignalLost;
            ResetStations();
            OnDisconnectFromHost();
        } else {
            SendPacket(Network::LDNPacketType::Keepalive, *host_ip);
        }
    }
}

void LANDiscovery::DropClient(Ipv4Address ip) {
    const Ipv4Address node_address = Reversed(ip);
    for (LanStation& station : stations) {
        if (station.status == NodeStatus::Connected &&
            station.node_info->ipv4_address == node_address) {
            station.Reset();
        }
    }
    connected_clients.erase(std::remove(connected_clients.begin(), connected_clients.end(), ip),
                            connected_clients.end());
    client_last_seen.erase(ip);
    client_tokens.erase(ip);
}

Network::IPv4Address LANDiscovery::GetLocalIp() const {
    if (transport) {
        return transport->GetLocalIp();
    }
    return {0xFF, 0xFF, 0xFF, 0xFF};
}

u64 LANDiscovery::CurrentLocalCommunicationId() const {
    if (state == State::AccessPointCreated) {
        return network_info.network_id.intent_id.local_communication_id;
    }
    if (state == State::StationOpened || state == State::StationConnected) {
        return station_local_communication_id;
    }
    return 0;
}

template <typename Data>
void LANDiscovery::SendPacket(Network::LDNPacketType type, const Data& data,
                              Ipv4Address remote_ip) {
    std::vector<u8> bytes(sizeof(data));
    std::memcpy(bytes.data(), &data, sizeof(data));
    SendRawPacket(type, std::move(bytes), remote_ip);
}

void LANDiscovery::SendRawPacket(Network::LDNPacketType type, std::vector<u8> data,
                              Ipv4Address remote_ip) {
    Network::LDNPacket packet;
    packet.type = type;

    packet.broadcast = false;
    packet.local_ip = GetLocalIp();
    packet.remote_ip = remote_ip;
    packet.data = std::move(data);

    SendPacket(packet, CurrentLocalCommunicationId());
}

void LANDiscovery::SendPacket(Network::LDNPacketType type, Ipv4Address remote_ip) {
    SendRawPacket(type, std::vector<u8>{}, remote_ip);
}

template <typename Data>
void LANDiscovery::SendBroadcast(Network::LDNPacketType type, const Data& data) {
    Network::LDNPacket packet;
    packet.type = type;

    packet.broadcast = true;
    packet.local_ip = GetLocalIp();

    packet.data.resize(sizeof(data));
    std::memcpy(packet.data.data(), &data, sizeof(data));
    SendPacket(packet, CurrentLocalCommunicationId());
}

void LANDiscovery::SendBroadcast(Network::LDNPacketType type, u64 local_communication_id) {
    Network::LDNPacket packet;
    packet.type = type;

    packet.broadcast = true;
    packet.local_ip = GetLocalIp();

    SendPacket(packet, local_communication_id);
}

void LANDiscovery::SendPacket(const Network::LDNPacket& packet, u64 local_communication_id) {
    if (Trace::Enabled() && !packet.broadcast) {
        Trace::LdnPacket(Trace::Dir::Out, packet.remote_ip, static_cast<u8>(packet.type),
                         packet.data.size());
    }
    if (transport) {
        transport->Send(packet, local_communication_id);
    }
}

void LANDiscovery::SendReject(Ipv4Address to, const MacAddress& target, Result result,
                              u32 token) {
    LdnRejectInfo info;
    info.disconnect_reason = DisconnectReason::Rejected;
    info.result_raw = result.raw;
    info.target = target;
    info.join_token = token;
    SendPacket(Network::LDNPacketType::Reject, info, to);
}

void LANDiscovery::SendSync(Ipv4Address to) {
    const auto token = client_tokens.find(to);
    if (token == client_tokens.end()) {
        SendPacket(Network::LDNPacketType::SyncNetwork, network_info, to);
        return;
    }
    std::vector<u8> payload(sizeof(NetworkInfo) + sizeof(u32));
    std::memcpy(payload.data(), &network_info, sizeof(NetworkInfo));
    std::memcpy(payload.data() + sizeof(NetworkInfo), &token->second, sizeof(u32));
    SendRawPacket(Network::LDNPacketType::SyncNetwork, std::move(payload), to);
}

void LANDiscovery::HandleConnect(const Network::LDNPacket& packet) {
    if (state != State::AccessPointCreated) {
        return;
    }
    if (packet.data.size() < sizeof(NodeInfo)) {
        LOG_WARNING(Service_LDN, "LDN: short Connect packet ({} bytes) from {}",
                    packet.data.size(), IpString(packet.local_ip));
        return;
    }
    NodeInfo info{};
    std::memcpy(&info, packet.data.data(), sizeof(NodeInfo));
    // The address the packet came from is the station's address, whatever it wrote itself.
    info.ipv4_address = Reversed(packet.local_ip);
    info.user_name.back() = 0;

    std::optional<LdnConnectTrailer> trailer;
    if (packet.data.size() >= sizeof(NodeInfo) + sizeof(LdnConnectTrailer)) {
        LdnConnectTrailer t;
        std::memcpy(&t, packet.data.data() + sizeof(NodeInfo), sizeof(t));
        if (t.magic == LdnConnectTrailer{}.magic) {
            trailer = t;
        }
    }

    // A repeat of a connect already taken (the station asks again until it hears back).
    for (LanStation& station : stations) {
        if (station.status == NodeStatus::Connected &&
            station.node_info->mac_address == info.mac_address) {
            const s8 node_id = station.node_id;
            *station.node_info = info;
            station.node_info->node_id = node_id;
            client_last_seen[packet.local_ip] = Clock::now();
            if (trailer) {
                client_tokens[packet.local_ip] = trailer->join_token;
            }
            UpdateNodes();
            return;
        }
    }

    const auto refuse = [&](Result result, const char* why) {
        LOG_INFO(Service_LDN, "LDN: refused the connect of {} (\"{}\"): {}",
                 IpString(packet.local_ip), NodeName(info), why);
        SendReject(packet.local_ip, info.mac_address, result, trailer ? trailer->join_token : 0);
    };

    const bool listed =
        std::find(accept_filter.begin(), accept_filter.end(), info.mac_address) !=
        accept_filter.end();
    if (accept_policy == AcceptPolicy::RejectAll ||
        (accept_policy == AcceptPolicy::BlackList && listed) ||
        (accept_policy == AcceptPolicy::WhiteList && !listed)) {
        refuse(ResultConnectionFailed, "the game's accept policy");
        return;
    }

    const s16 host_version = network_info.ldn.nodes[0].local_communication_version;
    if (info.local_communication_version < host_version) {
        refuse(ResultLocalCommunicationVersionTooLow, "older local communication version");
        return;
    }
    if (info.local_communication_version > host_version) {
        refuse(ResultLocalCommunicationVersionTooHigh, "newer local communication version");
        return;
    }

    if (trailer && (trailer->passphrase_size != host_security.passphrase_size ||
                    trailer->passphrase_hash != PassphraseHash(host_security))) {
        refuse(ResultAuthenticationFailed, "different passphrase");
        return;
    }

    const int usable =
        (std::min)(static_cast<int>(network_info.ldn.node_count_max) - 1, StationCountMax);
    for (int i = 0; i < usable; ++i) {
        LanStation& station = stations[i];
        if (station.status == NodeStatus::Connected) {
            continue;
        }
        *station.node_info = info;
        station.node_info->node_id = station.node_id;
        station.status = NodeStatus::Connected;
        if (std::find(connected_clients.begin(), connected_clients.end(), packet.local_ip) ==
            connected_clients.end()) {
            connected_clients.push_back(packet.local_ip);
        }
        client_last_seen[packet.local_ip] = Clock::now();
        if (trailer) {
            client_tokens[packet.local_ip] = trailer->join_token;
        } else {
            client_tokens.erase(packet.local_ip);
        }
        LOG_INFO(Service_LDN, "LDN: station {} (\"{}\") joined as node {}",
                 IpString(packet.local_ip), NodeName(info), station.node_id);
        UpdateNodes();
        return;
    }

    refuse(ResultMaximumNodeCount, "the network is full");
}

void LANDiscovery::ReceivePacket(const Network::LDNPacket& packet, u64 local_communication_id) {
    if (Trace::Enabled()) {
        Trace::LdnPacket(Trace::Dir::In, packet.local_ip, static_cast<u8>(packet.type),
                         packet.data.size());
    }
    std::scoped_lock lock{packet_mutex};
    if (!inited) {
        return;
    }

    // Another game's network on the same LAN (the room path does not carry the id: 0).
    const u64 own_id = CurrentLocalCommunicationId();
    if (packet.type != Network::LDNPacketType::Scan &&
        packet.type != Network::LDNPacketType::ScanResp && local_communication_id != 0 &&
        own_id != 0 && local_communication_id != own_id) {
        return;
    }

    const bool from_host = host_ip && packet.local_ip == *host_ip;
    if (from_host) {
        host_last_seen = Clock::now();
    }
    if (const auto seen = client_last_seen.find(packet.local_ip); seen != client_last_seen.end()) {
        seen->second = Clock::now();
    }

    switch (packet.type) {
    case Network::LDNPacketType::Scan: {
        LOG_DEBUG(Service_LDN, "Scan packet received!");
        if (state == State::AccessPointCreated &&
            (local_communication_id == 0 ||
             local_communication_id == network_info.network_id.intent_id.local_communication_id)) {
            // Reply to the sender
            SendPacket(Network::LDNPacketType::ScanResp, network_info, packet.local_ip);
            if (answered_scans.insert(packet.local_ip).second) {
                LOG_INFO(Service_LDN, "LDN: answered a scan from {}", IpString(packet.local_ip));
            }
        }
        break;
    }
    case Network::LDNPacketType::ScanResp: {
        LOG_DEBUG(Service_LDN, "ScanResp packet received!");
        if (packet.data.size() != sizeof(NetworkInfo)) {
            break;
        }

        NetworkInfo info{};
        std::memcpy(&info, packet.data.data(), sizeof(NetworkInfo));
        if (!IsPlausible(info)) {
            break;
        }
        if (scan_results.insert({info.common.bssid, info}).second) {
            LOG_INFO(Service_LDN,
                     "LDN: found the network of {}: local communication id {:#018x}, scene {}, "
                     "{}/{} nodes",
                     IpString(packet.local_ip), info.network_id.intent_id.local_communication_id,
                     info.network_id.intent_id.scene_id, info.ldn.node_count,
                     info.ldn.node_count_max);
        }

        break;
    }
    case Network::LDNPacketType::Connect: {
        LOG_DEBUG(Service_LDN, "Connect packet received!");
        HandleConnect(packet);
        break;
    }
    case Network::LDNPacketType::Disconnect: {
        LOG_DEBUG(Service_LDN, "Disconnect packet received!");
        if (state != State::AccessPointCreated || packet.data.size() < sizeof(NodeInfo)) {
            break;
        }

        NodeInfo info{};
        std::memcpy(&info, packet.data.data(), sizeof(NodeInfo));
        if (packet.data.size() >= sizeof(NodeInfo) + sizeof(u32)) {
            u32 token{};
            std::memcpy(&token, packet.data.data() + sizeof(NodeInfo), sizeof(token));
            const auto joined = client_tokens.find(packet.local_ip);
            if (joined != client_tokens.end() && joined->second != token) {
                break; // a late copy from an earlier join
            }
        }

        for (LanStation& station : stations) {
            if (station.status == NodeStatus::Connected &&
                station.node_info->mac_address == info.mac_address) {
                LOG_INFO(Service_LDN, "LDN: station {} (node {}) left",
                         IpString(packet.local_ip), station.node_id);
                connected_clients.erase(std::remove(connected_clients.begin(),
                                                    connected_clients.end(), packet.local_ip),
                                        connected_clients.end());
                client_last_seen.erase(packet.local_ip);
                client_tokens.erase(packet.local_ip);
                station.OnClose();
                break;
            }
        }

        break;
    }
    case Network::LDNPacketType::DestroyNetwork: {
        if (!from_host) {
            break;
        }
        LOG_INFO(Service_LDN, "LDN: host {} closed the network", IpString(packet.local_ip));
        if (state == State::StationConnected) {
            disconnect_reason = DisconnectReason::DestroyedByUser;
        }
        ResetStations();
        OnDisconnectFromHost();
        break;
    }
    case Network::LDNPacketType::SyncNetwork: {
        // Without a token: a host that does not send one (an older build over a room).
        const bool with_token = packet.data.size() == sizeof(NetworkInfo) + sizeof(u32);
        if (!from_host || (packet.data.size() != sizeof(NetworkInfo) && !with_token)) {
            break;
        }
        if (with_token) {
            u32 token{};
            std::memcpy(&token, packet.data.data() + sizeof(NetworkInfo), sizeof(token));
            if (token != join_token) {
                break; // an answer to an earlier join
            }
        }
        if (state == State::StationOpened || state == State::StationConnected) {
            LOG_DEBUG(Service_LDN, "SyncNetwork packet received!");
            NetworkInfo info{};
            std::memcpy(&info, packet.data.data(), sizeof(NetworkInfo));
            if (!IsPlausible(info)) {
                break;
            }

            OnSyncNetwork(info);
        } else {
            LOG_DEBUG(Service_LDN, "SyncNetwork packet received but in wrong State!");
        }

        break;
    }
    case Network::LDNPacketType::Reject: {
        if (!from_host || packet.data.size() != sizeof(LdnRejectInfo)) {
            break;
        }
        LdnRejectInfo info;
        std::memcpy(&info, packet.data.data(), sizeof(info));
        if (info.target != node_info.mac_address || info.join_token != join_token) {
            break;
        }
        if (state == State::StationConnected) {
            LOG_INFO(Service_LDN, "LDN: host {} removed this console from its network",
                     IpString(packet.local_ip));
            disconnect_reason = DisconnectReason::Rejected;
            ResetStations();
            OnDisconnectFromHost();
        } else if (state == State::StationOpened) {
            connect_result = Result{info.result_raw};
            if (!connect_result->IsError()) {
                connect_result = ResultConnectionFailed;
            }
        }
        break;
    }
    case Network::LDNPacketType::Keepalive:
        break; // last-seen updated above
    default: {
        LOG_INFO(Frontend, "ReceivePacket unhandled type {}", static_cast<int>(packet.type));
        break;
    }
    }
    state_cv.notify_all();
}

bool LANDiscovery::IsNodeStateChanged() {
    bool changed = false;
    const auto& nodes = network_info.ldn.nodes;
    for (int i = 0; i < NodeCountMax; i++) {
        if (nodes[i].is_connected != node_last_states[i]) {
            if (nodes[i].is_connected) {
                node_changes[i].state_change |= NodeStateChange::Connect;
            } else {
                node_changes[i].state_change |= NodeStateChange::Disconnect;
            }
            node_last_states[i] = nodes[i].is_connected;
            changed = true;
        }
    }
    return changed;
}

bool LANDiscovery::IsFlagSet(ScanFilterFlag flag, ScanFilterFlag search_flag) const {
    const auto flag_value = static_cast<u32>(flag);
    const auto search_flag_value = static_cast<u32>(search_flag);
    return (flag_value & search_flag_value) == search_flag_value;
}

int LANDiscovery::GetStationCount() const {
    return static_cast<int>(
        std::count_if(stations.begin(), stations.end(), [](const auto& station) {
            return station.GetStatus() != NodeStatus::Disconnected;
        }));
}

MacAddress LANDiscovery::GetFakeMac() const {
    MacAddress mac{};
    mac.raw[0] = 0x02;
    mac.raw[1] = 0x00;

    const auto ip = GetLocalIp();
    memcpy(mac.raw.data() + 2, &ip, sizeof(ip));

    return mac;
}

Result LANDiscovery::GetNodeInfo(NodeInfo& node, const UserConfig& userConfig,
                                 u16 localCommunicationVersion) {
    if (!transport || !transport->OwnsAddress()) {
        const auto network_interface = Network::GetSelectedNetworkInterface();

        if (!network_interface) {
            LOG_ERROR(Service_LDN, "No network interface available");
            return ResultNoIpAddress;
        }
    }

    node.mac_address = GetFakeMac();
    node.is_connected = 1;
    std::memcpy(node.user_name.data(), userConfig.user_name.data(), UserNameBytesMax + 1);
    node.local_communication_version = localCommunicationVersion;

    node.ipv4_address = Reversed(GetLocalIp()); // ntohl

    return ResultSuccess;
}

} // namespace Service::LDN
