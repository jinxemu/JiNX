// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <tuple>

#include "common/common_types.h"
#include "core/file_sys/vfs/vfs_types.h"

namespace FileSys {

class VfsFilesystem;

struct FirmwareVersion {
    u8 major = 0;
    u8 minor = 0;
    u8 micro = 0;
    u8 revision = 0;
    std::string display; ///< "19.0.1"

    auto Key() const {
        return std::tie(major, minor, micro, revision);
    }
};

/// The version of the firmware in a folder of registered NCAs (its SystemVersion title,
/// 0100000000000809). nullopt when the folder has none or it cannot be read (no keys).
std::optional<FirmwareVersion> ReadFirmwareVersion(const VirtualDir& registered);

struct ExternalFirmware {
    VirtualDir dir; ///< opened read-only
    std::string path;
    FirmwareVersion version;
};

/// Firmware found elsewhere on the device (another emulator's NAND, an Emulation/bios folder,
/// an SD card) that is newer than the one in JiNX's NAND (`nand_registered`, which may be
/// empty). nullopt: the NAND's firmware is used. Nothing is copied or written.
std::optional<ExternalFirmware> PickExternalFirmware(VfsFilesystem& vfs,
                                                     const VirtualDir& nand_registered,
                                                     const std::filesystem::path& nand_registered_path);

/// This process runs the game `file` (a game start, -g). From then on PickExternalFirmware
/// keeps the NAND's firmware whenever the NAND has one, and otherwise uses only firmware on
/// internal storage or on the game's own drive, so pulling another card mid-game cannot take
/// the firmware away (ContentFinder::FirmwareSafeWhilePlaying).
void SetRunningGameFile(const std::filesystem::path& file);

} // namespace FileSys
