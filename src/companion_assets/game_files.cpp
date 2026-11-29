// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "companion_assets/game_files.h"

namespace CompanionAssets {

GameFiles::GameFiles(Source& source_, std::map<std::string, std::string, std::less<>> packed_,
                     bool zs_)
    : source{source_}, packed{std::move(packed_)}, zs{zs_} {}

bool GameFiles::Exists(std::string_view rel) {
    return source.Exists(rel) || (zs && source.Exists(std::string{rel} + ".zs"));
}

std::string GameFiles::StoredPath(std::string_view rel) {
    if (source.Exists(rel)) {
        return std::string{rel};
    }
    if (zs && source.Exists(std::string{rel} + ".zs")) {
        return std::string{rel} + ".zs";
    }
    return {};
}

const Zstd::ZsDic& GameFiles::Dictionaries() {
    std::scoped_lock lk{zsdic_mutex};
    if (!zsdic) {
        zsdic = std::make_unique<Zstd::ZsDic>(ReadRaw(ZsDicFile));
    }
    return *zsdic;
}

std::optional<std::vector<u8>> GameFiles::File(std::string_view rel) {
    if (auto data = source.Read(rel)) {
        return MaybeYaz0(std::move(*data));
    }
    if (zs) {
        const auto name = std::string{rel} + ".zs";
        if (auto data = source.Read(name)) {
            return Dictionaries().Decompress(name, *data);
        }
    }
    return std::nullopt;
}

std::vector<u8> GameFiles::ReadRaw(std::string_view rel) {
    auto data = source.Read(rel);
    if (!data) {
        throw MissingFile(std::string{rel});
    }
    return std::move(*data);
}

std::shared_ptr<const Sarc> GameFiles::Pack(std::string_view rel) {
    {
        std::scoped_lock lk{mutex};
        if (const auto it = packs.find(rel); it != packs.end()) {
            return it->second;
        }
    }
    // Read outside the lock; two threads asking at once both read it, one copy is kept.
    auto data = File(rel);
    if (!data) {
        throw MissingFile(std::string{rel});
    }
    auto sarc = std::make_shared<const Sarc>(std::move(*data));
    std::scoped_lock lk{mutex};
    return packs.try_emplace(std::string{rel}, std::move(sarc)).first->second;
}

std::string GameFiles::PackOf(std::string_view rel) const {
    const auto it = packed.find(rel);
    return it == packed.end() ? std::string{} : it->second;
}

std::vector<u8> GameFiles::Read(std::string_view rel) {
    if (auto data = File(rel)) {
        return std::move(*data);
    }
    const auto pack_name = PackOf(rel);
    if (pack_name.empty()) {
        throw MissingFile(std::string{rel});
    }
    const auto sarc = Pack(pack_name);
    if (!sarc->Contains(rel)) {
        throw MissingFile(std::string{rel} + " in " + pack_name);
    }
    const auto member = sarc->Get(rel);
    return MaybeYaz0(std::vector<u8>(member.begin(), member.end()));
}

} // namespace CompanionAssets
