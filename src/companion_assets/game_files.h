// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "companion_assets/formats.h"
#include "companion_assets/source.h"
#include "companion_assets/zstd.h"

namespace CompanionAssets {

/// A file the builder needs is not in the game (message: its RomFS path).
class MissingFile : public FormatError {
public:
    using FormatError::FormatError;
};

/// The RomFS file holding the dictionaries of a game whose files are zstd compressed.
inline constexpr std::string_view ZsDicFile = "Pack/ZsDic.pack.zs";

/// The game's files as the parts read them (romfs.py): plain files, and the members of the packs
/// the profile names, with Yaz0 undone. A game whose files are zstd compressed (zs, TotK) stores
/// a file "<rel>" as "<rel>.zs": the parts name it without ".zs" and get it decompressed with the
/// dictionary its name asks for. Safe to use from several threads.
class GameFiles {
public:
    /// packed: member path -> the pack that holds it ("Map/MainField/Static.smubin" ->
    /// "Pack/Bootup.pack").
    GameFiles(Source& source, std::map<std::string, std::string, std::less<>> packed,
              bool zs = false);

    Source& Raw() {
        return source;
    }
    bool Zs() const {
        return zs;
    }
    /// The file or folder is there (as "<rel>.zs" too in a zs game).
    bool Exists(std::string_view rel);
    /// The RomFS path a plain file is stored at: rel, or "<rel>.zs" in a zs game; empty when it
    /// is not there.
    std::string StoredPath(std::string_view rel);
    /// A plain file as stored; throws MissingFile.
    std::vector<u8> ReadRaw(std::string_view rel);
    /// A plain file (Yaz0 or zstd undone) or a pack member, Yaz0 undone; throws MissingFile.
    std::vector<u8> Read(std::string_view rel);
    /// A pack (SARC), read once.
    std::shared_ptr<const Sarc> Pack(std::string_view rel);
    /// The pack holding rel, or empty.
    std::string PackOf(std::string_view rel) const;

private:
    /// A plain file decompressed (romfs._file), or nullopt.
    std::optional<std::vector<u8>> File(std::string_view rel);
    const Zstd::ZsDic& Dictionaries();

    Source& source;
    const std::map<std::string, std::string, std::less<>> packed;
    const bool zs;
    std::mutex mutex;
    std::map<std::string, std::shared_ptr<const Sarc>, std::less<>> packs;
    std::mutex zsdic_mutex;
    std::unique_ptr<Zstd::ZsDic> zsdic;
};

} // namespace CompanionAssets
