// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

// The core side of the companion asset builder (src/companion_assets): the game's RomFS as a
// builder Source, and the background build a companion client starts with "assets.build"
// (docs/ports/companion-service.md).

#pragma once

#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <thread>

#include <nlohmann/json.hpp>

#include "common/common_types.h"
#include "companion_assets/builder.h"
#include "core/file_sys/vfs/vfs_types.h"

namespace Core {
class System;
}

namespace Service::Companion {

/// A RomFS (VirtualDir, e.g. base + update as the game runs it) as a builder Source. Reads are
/// serialized: the game reads the same files from its own threads.
class VfsAssetSource final : public CompanionAssets::Source {
public:
    explicit VfsAssetSource(FileSys::VirtualDir root);

    std::optional<std::vector<u8>> Read(std::string_view romfs_path) override;
    std::vector<std::string> List(std::string_view romfs_dir) override;
    bool Exists(std::string_view romfs_path) override;

private:
    FileSys::VirtualDir root;
    std::mutex mutex;
};

/// The build id as the companion hello names it: hex, trailing zero bytes cut (at least 8 kept).
std::string BuildIdHex(std::span<const u8> build_id);

/// The RomFS of the running game as it runs (base + the update in use + LayeredFS), or nullptr.
FileSys::VirtualDir OpenRunningRomFS(Core::System& system);

/// A background asset build for the companion bridge. Progress and the end are reported as
/// event JSON through `send_event`, from the build's threads.
class AssetsJob {
public:
    using Emit = std::function<void(const nlohmann::json& event)>;
    using SourceFactory = std::function<std::shared_ptr<CompanionAssets::Source>()>;

    explicit AssetsJob(Emit send_event);
    ~AssetsJob();

    AssetsJob(const AssetsJob&) = delete;
    AssetsJob& operator=(const AssetsJob&) = delete;

    /// Starts a build into `out`, or when one for the same schema and folder runs, gives it the
    /// new priority. Never waits for a build to end (an older build is stopped on the new
    /// build's thread). Returns "started" or "reprioritized".
    std::string Start(const CompanionAssets::Profile& profile, SourceFactory source,
                      CompanionAssets::GameIdentity game, std::filesystem::path out,
                      CompanionAssets::BuildPriority priority);
    /// Stops the build and waits for it (game shutdown).
    void Stop();

private:
    struct Run;

    Emit send_event;
    std::mutex mutex;
    std::shared_ptr<Run> current;
    std::thread thread;
};

/// Handles a client's {"type": "assets.build", ...}: checks it, starts the job, and returns the
/// reply for that client (an "ack", or a "result" with status "error"). `title` is the running
/// title as the hello has it ({"id", "version", "build"} or null). Never blocks.
nlohmann::json HandleAssetsBuild(const nlohmann::json& request, const nlohmann::json& title,
                                 Core::System& system, AssetsJob& job);

} // namespace Service::Companion
