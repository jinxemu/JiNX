// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/hle/service/ldn/ldn_transport.h"

namespace Service::LDN {

namespace {

class RoomTransport final : public LdnTransport {
public:
    ~RoomTransport() override {
        Stop();
    }

    bool Start(ReceiveFunc on_receive, TickFunc) override {
        auto room_member = Network::GetRoomMember().lock();
        if (!room_member) {
            return false;
        }
        handle = room_member->BindOnLdnPacketReceived(
            [on_receive = std::move(on_receive)](const Network::LDNPacket& packet) {
                on_receive(packet, 0);
            });
        bound = true;
        return true;
    }

    void Stop() override {
        if (!bound) {
            return;
        }
        if (auto room_member = Network::GetRoomMember().lock()) {
            room_member->Unbind(handle);
        }
        bound = false;
    }

    void Send(const Network::LDNPacket& packet, u64) override {
        if (auto room_member = Network::GetRoomMember().lock()) {
            if (room_member->IsConnected()) {
                room_member->SendLdnPacket(packet);
            }
        }
    }

    Network::IPv4Address GetLocalIp() const override {
        Network::IPv4Address local_ip{0xFF, 0xFF, 0xFF, 0xFF};
        if (auto room_member = Network::GetRoomMember().lock()) {
            if (room_member->IsConnected()) {
                local_ip = room_member->GetFakeIpAddress();
            }
        }
        return local_ip;
    }

    Network::IPv4Address GetSubnetMask() const override {
        return {255, 255, 255, 0};
    }

    bool UsesKeepalive() const override {
        return false;
    }
    bool OwnsAddress() const override {
        return false;
    }
    const char* Name() const override {
        return "room";
    }

private:
    Network::RoomMember::CallbackHandle<Network::LDNPacket> handle;
    bool bound{};
};

} // namespace

std::unique_ptr<LdnTransport> MakeRoomTransport() {
    return std::make_unique<RoomTransport>();
}

} // namespace Service::LDN
