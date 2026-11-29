// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include "steam_shortcuts/types.h"
#include "steam_shortcuts/vdf.h"

namespace Jinx::SteamShortcuts {

/// Shortcuts in an account's shortcuts.vdf and art in its grid folder. Steam reads that file
/// once at start and writes it back whole, so this is only for when Steam is closed (the
/// offline fallback), for reading shortcuts to take over, and for tests. Changes stay in memory
/// until Save(); fields JiNX does not know (play time, tags, ...) are kept as they are.
class OfflineBackend final : public SteamBackend {
public:
    OfflineBackend(std::filesystem::path shortcuts_vdf, std::filesystem::path grid_dir);

    /// Reads the file. A missing file is an empty list; an unreadable or broken one fails, and
    /// then every call fails too.
    bool Load();
    /// Writes the file atomically; the first write keeps a backup of the original.
    bool Save();
    /// The document as it would be saved.
    std::string Serialize() const;

    std::optional<std::vector<Shortcut>> List() override;
    std::optional<uint32_t> Add(const Shortcut&) override;
    bool Rename(uint32_t appid, const std::string& name) override;
    bool SetLaunchOptions(uint32_t appid, const std::string& opts) override;
    bool SetExe(uint32_t appid, const std::string& exe) override;
    bool SetStartDir(uint32_t appid, const std::string& dir) override;
    bool SetArt(uint32_t appid, ArtKind kind, const std::string& png_path) override;
    bool Remove(uint32_t appid) override;
    /// Collections live in Steam's cloud storage, not in shortcuts.vdf: always false
    /// ("not supported offline").
    bool EnsureCollection(const std::string& name, const std::vector<uint32_t>& add,
                          const std::vector<uint32_t>& remove, std::string& reason) override;

private:
    Vdf::Node* Entry(uint32_t appid);
    bool SetField(uint32_t appid, std::string_view key, std::string value);

    std::filesystem::path vdf_path;
    std::filesystem::path grid_dir;
    std::vector<Vdf::Node> doc;
    bool loaded = false;
};

} // namespace Jinx::SteamShortcuts
