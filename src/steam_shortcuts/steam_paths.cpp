// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <system_error>

#include "steam_shortcuts/steam_paths.h"
#include "steam_shortcuts/vdf.h"

namespace Jinx::SteamShortcuts {

namespace fs = std::filesystem;

namespace {

constexpr const char* FlatpakSteam = ".var/app/com.valvesoftware.Steam";

std::optional<uint64_t> ParseU64(std::string_view s) {
    if (s.empty() || s.size() > 20) {
        return std::nullopt;
    }
    uint64_t v = 0;
    for (const char c : s) {
        if (c < '0' || c > '9') {
            return std::nullopt;
        }
        v = v * 10 + static_cast<uint64_t>(c - '0');
    }
    return v;
}

// A loginusers.vdf key is a SteamID64; an account id fits in 32 bits above the base.
std::optional<uint32_t> AccountIdFromSteamId(std::string_view s) {
    const auto id = ParseU64(s);
    if (!id || *id <= SteamId64Base || *id - SteamId64Base > 0xFFFFFFFFull) {
        return std::nullopt;
    }
    return static_cast<uint32_t>(*id - SteamId64Base);
}

bool EqualsNoCase(std::string_view a, std::string_view b) {
    return a.size() == b.size() &&
           std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
               return std::tolower(static_cast<unsigned char>(x)) ==
                      std::tolower(static_cast<unsigned char>(y));
           });
}

struct LoginUser {
    uint32_t account_id{};
    std::string account_name;
    bool most_recent{};
};

std::vector<LoginUser> LoginUsers(const fs::path& root) {
    std::vector<LoginUser> out;
    const auto text = Vdf::ReadFile(root / "config" / "loginusers.vdf");
    if (!text) {
        return out;
    }
    const auto doc = Vdf::ParseText(*text);
    const auto* users = doc.Find("users");
    if (users == nullptr) {
        return out;
    }
    for (const auto& u : users->children) {
        const auto id = AccountIdFromSteamId(u.key);
        if (!u.is_block || !id) {
            continue;
        }
        LoginUser user;
        user.account_id = *id;
        if (const auto* n = u.Find("AccountName"); n != nullptr) {
            user.account_name = n->value;
        }
        if (const auto* n = u.Find("MostRecent"); n != nullptr) {
            user.most_recent = n->value == "1";
        }
        out.push_back(std::move(user));
    }
    return out;
}

bool HasUserdata(const fs::path& root, uint32_t account_id) {
    std::error_code ec;
    return fs::is_directory(root / "userdata" / std::to_string(account_id), ec);
}

std::optional<SteamAccount> AccountIn(const std::vector<fs::path>& roots, uint32_t account_id,
                                      const char* source) {
    for (const auto& root : roots) {
        if (HasUserdata(root, account_id)) {
            return SteamAccount{root, account_id, source};
        }
    }
    return std::nullopt;
}

} // namespace

std::optional<std::string> ProcessEnv(const char* name) {
    const char* v = std::getenv(name);
    if (v == nullptr) {
        return std::nullopt;
    }
    return std::string{v};
}

fs::path SteamAccount::ConfigDir() const {
    return root / "userdata" / std::to_string(account_id) / "config";
}

fs::path SteamAccount::ShortcutsVdf() const {
    return ConfigDir() / "shortcuts.vdf";
}

fs::path SteamAccount::GridDir() const {
    return ConfigDir() / "grid";
}

std::vector<fs::path> SteamRoots(const EnvGetter& env) {
    std::vector<fs::path> candidates;
    if (const auto p = env("STEAM_COMPAT_CLIENT_INSTALL_PATH"); p && !p->empty()) {
        candidates.emplace_back(*p);
    }
    if (const auto home = env("HOME"); home && !home->empty()) {
        const fs::path h{*home};
        candidates.push_back(h / ".steam" / "steam");
        candidates.push_back(h / ".steam" / "root");
        candidates.push_back(h / ".local" / "share" / "Steam");
        candidates.push_back(h / FlatpakSteam / ".local" / "share" / "Steam");
        candidates.push_back(h / FlatpakSteam / "data" / "Steam");
    }

    std::vector<fs::path> roots;
    std::vector<fs::path> seen;
    for (const auto& c : candidates) {
        std::error_code ec;
        if (!fs::is_directory(c, ec)) {
            continue;
        }
        auto canonical = fs::canonical(c, ec);
        if (ec) {
            canonical = c;
        }
        if (std::find(seen.begin(), seen.end(), canonical) != seen.end()) {
            continue;
        }
        seen.push_back(canonical);
        roots.push_back(canonical);
    }
    return roots;
}

std::vector<fs::path> RegistryFiles(const EnvGetter& env) {
    std::vector<fs::path> out;
    if (const auto home = env("HOME"); home && !home->empty()) {
        const fs::path h{*home};
        out.push_back(h / ".steam" / "registry.vdf");
        out.push_back(h / FlatpakSteam / ".steam" / "registry.vdf");
    }
    return out;
}

std::vector<uint32_t> LocalAccounts(const fs::path& root) {
    std::vector<uint32_t> out;
    std::error_code ec;
    for (fs::directory_iterator it{root / "userdata", ec}, end; !ec && it != end;
         it.increment(ec)) {
        const auto id = ParseU64(it->path().filename().string());
        if (!id || *id == 0 || *id > 0xFFFFFFFFull) {
            continue;
        }
        std::error_code ec2;
        if (fs::is_regular_file(it->path() / "config" / "localconfig.vdf", ec2)) {
            out.push_back(static_cast<uint32_t>(*id));
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

std::optional<SteamAccount> FindRunningAccount(const EnvGetter& env, std::string* why) {
    const auto set_why = [why](std::string reason) {
        if (why != nullptr) {
            *why = std::move(reason);
        }
    };
    const auto roots = SteamRoots(env);
    if (roots.empty()) {
        set_why("no Steam install found");
        return std::nullopt;
    }

    // 1. Started by Steam: the account name in the launch environment.
    for (const char* var : {"SteamAppUser", "SteamUser"}) {
        const auto name = env(var);
        if (!name || name->empty()) {
            continue;
        }
        for (const auto& root : roots) {
            for (const auto& user : LoginUsers(root)) {
                // Steam account names are case-insensitive.
                if (EqualsNoCase(user.account_name, *name) &&
                    HasUserdata(root, user.account_id)) {
                    return SteamAccount{root, user.account_id, var};
                }
            }
        }
    }

    // 2. A running Steam's signed-in account.
    for (const auto& file : RegistryFiles(env)) {
        const auto text = Vdf::ReadFile(file);
        if (!text) {
            continue;
        }
        const auto doc = Vdf::ParseText(*text);
        const auto* active = doc.FindPath(
            {"Registry", "HKCU", "Software", "Valve", "Steam", "ActiveProcess", "ActiveUser"});
        if (active == nullptr) {
            continue;
        }
        const auto id = ParseU64(active->value);
        if (id && *id != 0 && *id <= 0xFFFFFFFFull) {
            if (auto acc = AccountIn(roots, static_cast<uint32_t>(*id), "registry")) {
                return acc;
            }
        }
    }

    // 3. The account Steam signed in last.
    for (const auto& root : roots) {
        for (const auto& user : LoginUsers(root)) {
            if (user.most_recent && HasUserdata(root, user.account_id)) {
                return SteamAccount{root, user.account_id, "MostRecent"};
            }
        }
    }
    set_why("no running or recent Steam account found");
    return std::nullopt;
}

std::string StableExePath(const EnvGetter& env, const std::string& running_binary) {
    if (const auto appimage = env("APPIMAGE"); appimage && !appimage->empty()) {
        return *appimage;
    }
    return running_binary;
}

} // namespace Jinx::SteamShortcuts
