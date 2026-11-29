// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "common/common_types.h"

namespace CompanionAssets {

/// Where the builder reads the game's files: the RomFS of the game as it runs (base + update),
/// or an extracted RomFS folder. Paths are RomFS-relative with "/" separators ("Pack/Bootup.pack").
/// Implementations must allow calls from several threads at once.
class Source {
public:
    virtual ~Source() = default;

    /// The whole file, raw (no decompression), or nullopt when it is not there.
    virtual std::optional<std::vector<u8>> Read(std::string_view romfs_path) = 0;
    /// The names of the files (not folders) in a folder, sorted; empty when there is none.
    virtual std::vector<std::string> List(std::string_view romfs_dir) = 0;
    /// True for an existing file or folder.
    virtual bool Exists(std::string_view romfs_path) = 0;
};

/// An extracted RomFS folder (JiNX's "Dump RomFS" output, or a copy made by
/// `JiNX --companion-assets-extract`).
class DirectorySource final : public Source {
public:
    explicit DirectorySource(std::filesystem::path root);

    std::optional<std::vector<u8>> Read(std::string_view romfs_path) override;
    std::vector<std::string> List(std::string_view romfs_dir) override;
    bool Exists(std::string_view romfs_path) override;

    const std::filesystem::path& Root() const {
        return root;
    }

private:
    std::filesystem::path PathOf(std::string_view romfs_path) const;

    std::filesystem::path root;
};

/// Reads a whole host file; nullopt when it cannot.
std::optional<std::vector<u8>> ReadHostFile(const std::filesystem::path& path);

} // namespace CompanionAssets
