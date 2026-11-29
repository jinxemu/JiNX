// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <system_error>

#include "steam_shortcuts/appid.h"
#include "steam_shortcuts/offline_backend.h"

namespace Jinx::SteamShortcuts {

namespace fs = std::filesystem;

OfflineBackend::OfflineBackend(fs::path shortcuts_vdf, fs::path grid)
    : vdf_path{std::move(shortcuts_vdf)}, grid_dir{std::move(grid)} {}

bool OfflineBackend::Load() {
    loaded = false;
    doc.clear();
    std::error_code ec;
    if (!fs::exists(vdf_path, ec)) {
        Vdf::ShortcutsMap(doc);
        loaded = true;
        return true;
    }
    const auto data = Vdf::ReadFile(vdf_path);
    if (!data) {
        return false;
    }
    auto parsed = Vdf::ParseBinary(*data);
    if (!parsed) {
        return false;
    }
    doc = std::move(*parsed);
    Vdf::ShortcutsMap(doc);
    loaded = true;
    return true;
}

bool OfflineBackend::Save() {
    return loaded && Vdf::WriteFileAtomic(vdf_path, Serialize(), true);
}

std::string OfflineBackend::Serialize() const {
    return Vdf::WriteBinary(doc);
}

std::optional<std::vector<Shortcut>> OfflineBackend::List() {
    if (!loaded) {
        return std::nullopt;
    }
    return Vdf::ShortcutsFromNodes(doc);
}

Vdf::Node* OfflineBackend::Entry(uint32_t appid) {
    if (!loaded) {
        return nullptr;
    }
    for (auto& e : Vdf::ShortcutsMap(doc).children) {
        if (e.type != Vdf::Type::Map) {
            continue;
        }
        const Vdf::Node* id = e.Find("appid");
        const auto v = id != nullptr ? id->AsUInt32() : std::nullopt;
        if (v && *v == appid) {
            return &e;
        }
        if (!v) {
            // An entry without an appid gets the computed one, as in List().
            const Vdf::Node* name = e.Find("AppName");
            const Vdf::Node* exe = e.Find("Exe");
            if (ShortcutAppId(Vdf::Unquote(exe != nullptr ? exe->AsString() : ""),
                              name != nullptr ? name->AsString() : "") == appid) {
                return &e;
            }
        }
    }
    return nullptr;
}

bool OfflineBackend::SetField(uint32_t appid, std::string_view key, std::string value) {
    Vdf::Node* e = Entry(appid);
    if (e == nullptr) {
        return false;
    }
    if (Vdf::Node* f = e->Find(key); f != nullptr) {
        f->type = Vdf::Type::String;
        f->value = std::move(value);
    } else {
        e->children.push_back(Vdf::Node::MakeString(std::string{key}, std::move(value)));
    }
    return true;
}

std::optional<uint32_t> OfflineBackend::Add(const Shortcut& s) {
    if (!loaded) {
        return std::nullopt;
    }
    Shortcut copy = s;
    copy.appid = ShortcutAppId(s.exe, s.name);
    if (Entry(copy.appid) != nullptr) {
        return std::nullopt; // same exe and name as an existing shortcut
    }
    auto& map = Vdf::ShortcutsMap(doc);
    map.children.push_back(Vdf::NodeFromShortcut(copy, map.children.size()));
    return copy.appid;
}

bool OfflineBackend::Rename(uint32_t appid, const std::string& name) {
    return SetField(appid, "AppName", name);
}

bool OfflineBackend::SetLaunchOptions(uint32_t appid, const std::string& opts) {
    return SetField(appid, "LaunchOptions", opts);
}

bool OfflineBackend::SetExe(uint32_t appid, const std::string& exe) {
    return SetField(appid, "Exe", Vdf::Quote(exe));
}

bool OfflineBackend::SetStartDir(uint32_t appid, const std::string& dir) {
    return SetField(appid, "StartDir", Vdf::Quote(dir));
}

bool OfflineBackend::SetArt(uint32_t appid, ArtKind kind, const std::string& png_path) {
    if (Entry(appid) == nullptr) {
        return false;
    }
    std::error_code ec;
    fs::create_directories(grid_dir, ec);
    const fs::path target = grid_dir / GridFileName(appid, kind);
    fs::copy_file(png_path, target, fs::copy_options::overwrite_existing, ec);
    if (ec) {
        return false;
    }
    if (kind == ArtKind::Icon) {
        return SetField(appid, "icon", target.string());
    }
    return true;
}

bool OfflineBackend::Remove(uint32_t appid) {
    Vdf::Node* e = Entry(appid);
    if (e == nullptr) {
        return false;
    }
    auto& entries = Vdf::ShortcutsMap(doc).children;
    entries.erase(entries.begin() + (e - entries.data()));
    // Steam numbers the entries 0, 1, 2, ...
    for (std::size_t i = 0; i < entries.size(); ++i) {
        entries[i].key = std::to_string(i);
    }
    return true;
}

bool OfflineBackend::EnsureCollection(const std::string&, const std::vector<uint32_t>&,
                                      const std::vector<uint32_t>&, std::string& reason) {
    reason = "not supported offline";
    return false;
}

} // namespace Jinx::SteamShortcuts
