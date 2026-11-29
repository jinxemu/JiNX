// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <cstring>

#include "common/fs/path_util.h"
#include "common/logging.h"
#include "content_finder/content_finder.h"
#include "core/file_sys/content_archive.h"
#include "core/file_sys/external_firmware.h"
#include "core/file_sys/registered_cache.h"
#include "core/file_sys/romfs.h"
#include "core/file_sys/vfs/vfs.h"
#include "core/hle/service/set/settings_types.h"

namespace FileSys {

std::optional<FirmwareVersion> ReadFirmwareVersion(const VirtualDir& registered) {
    constexpr u64 SystemVersionId = 0x0100000000000809;
    if (registered == nullptr) {
        return std::nullopt;
    }
    const RegisteredCache cache{registered};
    const auto nca = cache.GetEntry(SystemVersionId, ContentRecordType::Data);
    if (nca == nullptr || nca->GetRomFS() == nullptr) {
        return std::nullopt;
    }
    const auto romfs = ExtractRomFS(nca->GetRomFS());
    const auto file = romfs ? romfs->GetFile("file") : nullptr;
    if (file == nullptr) {
        return std::nullopt;
    }
    const auto data = file->ReadAllBytes();
    Service::Set::FirmwareVersionFormat format{};
    if (data.size() != sizeof(format)) {
        return std::nullopt;
    }
    std::memcpy(&format, data.data(), sizeof(format));
    FirmwareVersion out;
    out.major = format.major;
    out.minor = format.minor;
    out.micro = format.micro;
    out.revision = format.revision_major;
    out.display = std::string{format.display_version.data(),
                              strnlen(format.display_version.data(), format.display_version.size())};
    return out;
}

namespace {
std::filesystem::path running_game_file;
} // namespace

void SetRunningGameFile(const std::filesystem::path& file) {
    running_game_file = file;
}

std::optional<ExternalFirmware> PickExternalFirmware(VfsFilesystem& vfs,
                                                     const VirtualDir& nand_registered,
                                                     const std::filesystem::path& nand_registered_path) {
    namespace CF = Jinx::ContentFinder;
    const auto own = ReadFirmwareVersion(nand_registered);
    const bool playing = !running_game_file.empty();
    if (playing && own) {
        // A game runs: the NAND's firmware cannot go away with a card
        return std::nullopt;
    }
    const auto env = CF::ProcessEnv();
    const auto drives = CF::FindDrives(env);
    const auto found = CF::FindFirmware(env, drives, nand_registered_path);
    if (found.dirs.empty()) {
        return std::nullopt;
    }
    std::optional<ExternalFirmware> best;
    for (const auto& path : found.dirs) {
        if (playing && !CF::FirmwareSafeWhilePlaying(path, running_game_file, drives)) {
            LOG_INFO(Service_FS, "Firmware in {} is not used: it is on another drive than the game",
                     Common::FS::PathToUTF8String(path));
            continue;
        }
        const std::string text = Common::FS::PathToUTF8String(path);
        auto dir = vfs.OpenDirectory(text, OpenMode::Read);
        auto version = ReadFirmwareVersion(dir);
        if (!version) {
            continue;
        }
        if ((own && version->Key() <= own->Key()) || (best && version->Key() <= best->version.Key())) {
            continue;
        }
        best = ExternalFirmware{std::move(dir), text, std::move(*version)};
    }
    if (best) {
        LOG_INFO(Service_FS, "Using firmware {} in {}", best->version.display, best->path);
    }
    return best;
}

} // namespace FileSys
