// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <cstring>
#include <memory>
#include <mutex>
#include <span>
#include <string_view>

#include <fmt/format.h>

#include "common/hex_util.h"
#include "common/logging.h"
#include "core/core.h"
#include "core/file_sys/control_metadata.h"
#include "core/file_sys/patch_manager.h"
#include "core/hle/result.h"
#include "core/hle/service/cmif_serialization.h"
#include "core/hle/service/cmif_types.h"
#include "core/hle/service/companion/companion.h"
#include "core/hle/service/companion/companion_assets.h"
#include "core/hle/service/companion/companion_bridge.h"
#include "core/hle/service/filesystem/filesystem.h"
#include "core/hle/service/server_manager.h"
#include "core/hle/service/service.h"

namespace Service::Companion {

namespace {

// Interface version returned by GetVersion; raised when a command is added or changed.
constexpr u32 ServiceVersion = 1;
constexpr std::size_t MaxHelloSize = 4096;

// Not a Nintendo module: JiNX only.
constexpr auto ErrorModuleCompanion = static_cast<ErrorModule>(510);
constexpr Result ResultTooLarge(ErrorModuleCompanion, 1);
constexpr Result ResultInvalidJson(ErrorModuleCompanion, 2);
constexpr Result ResultBufferTooSmall(ErrorModuleCompanion, 3);
constexpr Result ResultNoHello(ErrorModuleCompanion, 4);
constexpr Result ResultOtherModuleActive(ErrorModuleCompanion, 5);

Bridge::TitleProvider MakeTitleProvider(Core::System& system) {
    struct Cache {
        std::mutex mutex;
        u64 program_id = 0;
        nlohmann::json title;
    };
    // One title per emulation session: once known, the kernel is not asked again (this also runs
    // while the session shuts down).
    return [&system, cache = std::make_shared<Cache>()]() -> nlohmann::json {
        std::scoped_lock lk{cache->mutex};
        if (cache->program_id == 0) {
            const u64 program_id = system.GetApplicationProcessProgramID();
            if (program_id == 0) {
                return nullptr;
            }
            const FileSys::PatchManager pm{program_id, system.GetFileSystemController(),
                                           system.GetContentProvider()};
            const auto metadata = pm.GetControlMetadata();
            // The build id is the main NSO's, zero-padded to 32 bytes: trailing zero bytes are cut.
            const auto& build_id = system.GetApplicationProcessBuildID();
            std::size_t length = build_id.size();
            while (length > 8 && build_id[length - 1] == 0) {
                --length;
            }
            cache->program_id = program_id;
            cache->title = {
                {"id", fmt::format("{:016X}", program_id)},
                {"version", metadata.first != nullptr ? metadata.first->GetVersionString() : ""},
                {"build", Common::HexToString(std::span{build_id.data(), length})},
            };
        }
        return cache->title;
    };
}

struct Channel {
    explicit Channel(Core::System& system)
        : bridge{DefaultSocketPath(), MakeTitleProvider(system)},
          assets{[this](const nlohmann::json& event) { bridge.Broadcast(event); }} {
        bridge.SetAssetsHandler(
            [this, &system](const nlohmann::json& request, const nlohmann::json& title) {
                return HandleAssetsBuild(request, title, system, assets);
            });
    }

    Bridge bridge;
    // After the bridge: destroyed first, so a build still running stops (and reports) while the
    // bridge is there
    AssetsJob assets;
    std::mutex owner_mutex;
    const void* owner = nullptr; // the session whose module said Hello
};

Result ToResult(PushStatus status) {
    switch (status) {
    case PushStatus::Ok:
        R_SUCCEED();
    case PushStatus::TooLarge:
        R_THROW(ResultTooLarge);
    case PushStatus::BadJson:
        R_THROW(ResultInvalidJson);
    }
    R_THROW(ResultInvalidJson);
}

} // Anonymous namespace

class ICompanionService final : public ServiceFramework<ICompanionService> {
public:
    explicit ICompanionService(Core::System& system_, std::shared_ptr<Channel> channel_)
        : ServiceFramework{system_, "edx:cmp"}, channel{std::move(channel_)} {
        // clang-format off
        static const FunctionInfo functions[] = {
            {0, C<&ICompanionService::GetVersion>, "GetVersion"},
            {1, C<&ICompanionService::Hello>, "Hello"},
            {2, C<&ICompanionService::PushState>, "PushState"},
            {3, C<&ICompanionService::PopCommand>, "PopCommand"},
            {4, C<&ICompanionService::PushResult>, "PushResult"},
        };
        // clang-format on
        RegisterHandlers(functions);
    }

    ~ICompanionService() override {
        std::scoped_lock lk{channel->owner_mutex};
        if (channel->owner == this) {
            channel->owner = nullptr;
            channel->bridge.ModuleDisconnected();
            LOG_INFO(Service_Companion, "Module session closed");
        }
    }

private:
    Result GetVersion(Out<u32> out_version) {
        *out_version = ServiceVersion;
        R_SUCCEED();
    }

    Result Hello(u64 program_id, InBuffer<BufferAttr_HipcMapAlias> info) {
        R_UNLESS(info.size() <= MaxHelloSize, ResultTooLarge);
        const std::string_view text{reinterpret_cast<const char*>(info.data()), info.size()};
        auto hello = nlohmann::json::parse(text, nullptr, false);
        R_UNLESS(!hello.is_discarded() && hello.is_object(), ResultInvalidJson);

        std::scoped_lock lk{channel->owner_mutex};
        R_UNLESS(channel->owner == nullptr || channel->owner == this, ResultOtherModuleActive);
        channel->owner = this;

        const u64 running = system.GetApplicationProcessProgramID();
        LOG_INFO(Service_Companion, "Module hello: title {:016X} (running {:016X}), schema {}, module {}",
                 program_id, running, hello.value("schema", nlohmann::json{}).dump(),
                 hello.value("module", nlohmann::json{}).dump());
        if (program_id != running) {
            LOG_WARNING(Service_Companion, "Module was made for another title");
        }
        channel->bridge.ModuleConnected(hello.value("schema", nlohmann::json{}),
                                        hello.value("module", nlohmann::json{}));
        R_SUCCEED();
    }

    Result PushState(Out<u32> out_clients, InBuffer<BufferAttr_HipcMapAlias> message) {
        R_UNLESS(IsOwner(), ResultNoHello);
        const auto status = channel->bridge.PushState(
            {reinterpret_cast<const char*>(message.data()), message.size()});
        *out_clients = channel->bridge.ClientCount();
        R_RETURN(ToResult(status));
    }

    Result PopCommand(Out<u32> out_size, Out<u32> out_clients,
                      OutBuffer<BufferAttr_HipcMapAlias> out_message) {
        R_UNLESS(IsOwner(), ResultNoHello);
        *out_clients = channel->bridge.ClientCount();
        std::size_t needed = 0;
        const auto command = channel->bridge.PopCommand(out_message.size(), needed);
        if (!command) {
            *out_size = static_cast<u32>(needed);
            R_UNLESS(needed == 0, ResultBufferTooSmall);
            R_SUCCEED();
        }
        std::memcpy(out_message.data(), command->data(), command->size());
        *out_size = static_cast<u32>(command->size());
        R_SUCCEED();
    }

    Result PushResult(Out<u32> out_clients, InBuffer<BufferAttr_HipcMapAlias> message) {
        R_UNLESS(IsOwner(), ResultNoHello);
        const auto status = channel->bridge.PushMessage(
            {reinterpret_cast<const char*>(message.data()), message.size()});
        *out_clients = channel->bridge.ClientCount();
        R_RETURN(ToResult(status));
    }

    bool IsOwner() {
        std::scoped_lock lk{channel->owner_mutex};
        return channel->owner == this;
    }

    std::shared_ptr<Channel> channel;
};

void LoopProcess(Core::System& system) {
    auto channel = std::make_shared<Channel>(system);
    channel->bridge.Start();

    auto server_manager = std::make_unique<ServerManager>(system);
    server_manager->RegisterNamedService(
        "edx:cmp",
        [&system, channel]() -> SessionRequestHandlerPtr {
            return std::make_shared<ICompanionService>(system, channel);
        },
        4);
    ServerManager::RunServer(std::move(server_manager));
}

} // namespace Service::Companion
