// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef _WIN32
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

#include <chrono>
#include <cstdio>
#include <system_error>
#include <thread>

#include "steam_shortcuts/json.h"
#include "steam_shortcuts/state.h"
#include "steam_shortcuts/vdf.h"

namespace Jinx::SteamShortcuts {

namespace fs = std::filesystem;

namespace {

constexpr int StateVersion = 1;

} // namespace

StateLock::StateLock(const fs::path& state_file, int wait_ms) {
#ifndef _WIN32
    std::error_code ec;
    fs::create_directories(state_file.parent_path(), ec);
    fs::path lock = state_file;
    lock += ".lock";
    const int f = open(lock.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (f < 0) {
        return;
    }
    for (int waited = 0;; waited += 50) {
        if (flock(f, LOCK_EX | LOCK_NB) == 0) {
            fd = f;
            return;
        }
        if (waited >= wait_ms) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    close(f);
#else
    (void)state_file;
    (void)wait_ms;
    fd = 0;
#endif
}

StateLock::~StateLock() {
#ifndef _WIN32
    if (fd >= 0) {
        flock(fd, LOCK_UN);
        close(fd);
    }
#endif
}

std::optional<std::string> FileHash(const fs::path& file) {
    const auto data = Vdf::ReadFile(file);
    if (!data) {
        return std::nullopt;
    }
    uint64_t h = 0xcbf29ce484222325ull;
    for (const char c : *data) {
        h ^= static_cast<uint8_t>(c);
        h *= 0x100000001b3ull;
    }
    char buf[17];
    std::snprintf(buf, sizeof(buf), "%016llx", static_cast<unsigned long long>(h));
    return std::string{buf};
}

const std::string* AccountState::TitleOf(uint32_t appid) const {
    for (const auto& [tid, rec] : games) {
        if (rec.appid == appid) {
            return &tid;
        }
    }
    return nullptr;
}

fs::path StateDir(const EnvGetter& env) {
    fs::path base;
    if (const auto xdg = env("XDG_DATA_HOME"); xdg && !xdg->empty() && xdg->front() == '/') {
        base = *xdg;
    } else if (const auto home = env("HOME"); home && !home->empty()) {
        base = fs::path{*home} / ".local" / "share";
    }
    return base / "JiNX" / "steam-shortcuts";
}

fs::path StateFile(const fs::path& dir, uint32_t account_id) {
    return dir / (std::to_string(account_id) + ".json");
}

namespace {

Json::Value RecordToJson(const ShortcutRecord& rec) {
    auto g = Json::Value::MakeObject();
    g.object["appid"] = Json::Value::MakeNumber(rec.appid);
    g.object["ours"] = Json::Value::MakeBool(rec.ours);
    g.object["taken_over"] = Json::Value::MakeBool(rec.taken_over);
    g.object["name"] = Json::Value::MakeString(rec.name);
    g.object["art_hash"] = Json::Value::MakeString(rec.art_hash);
    if (!rec.art_files.empty()) {
        auto files = Json::Value::MakeObject();
        for (const auto& [slot, hash] : rec.art_files) {
            files.object[slot] = Json::Value::MakeString(hash);
        }
        g.object["art_files"] = std::move(files);
    }
    return g;
}

ShortcutRecord RecordFromJson(const Json::Value& g, uint32_t appid) {
    ShortcutRecord rec;
    rec.appid = appid;
    rec.ours = g.BoolOr("ours", true);
    rec.taken_over = g.BoolOr("taken_over", false);
    rec.name = g.StringOr("name");
    rec.art_hash = g.StringOr("art_hash");
    if (const auto* files = g.Find("art_files"); files != nullptr && files->IsObject()) {
        for (const auto& [slot, hash] : files->object) {
            if (hash.IsString()) {
                rec.art_files[slot] = hash.string;
            }
        }
    }
    return rec;
}

} // Anonymous namespace

std::string StateToJson(const AccountState& state) {
    auto root = Json::Value::MakeObject();
    root.object["version"] = Json::Value::MakeNumber(StateVersion);
    root.object["account_id"] = Json::Value::MakeNumber(state.account_id);
    auto games = Json::Value::MakeObject();
    for (const auto& [tid, rec] : state.games) {
        auto g = RecordToJson(rec);
        games.object[tid] = std::move(g);
    }
    root.object["games"] = std::move(games);
    if (state.app && state.app->appid != 0) {
        root.object["app"] = RecordToJson(*state.app);
    }
    if (!state.collection_drop.empty()) {
        auto drop = Json::Value::MakeArray();
        for (const uint32_t appid : state.collection_drop) {
            drop.array.push_back(Json::Value::MakeNumber(appid));
        }
        root.object["collection_drop"] = std::move(drop);
    }
    return Json::Dump(root);
}

std::optional<AccountState> StateFromJson(std::string_view text, uint32_t account_id) {
    const auto doc = Json::Parse(text);
    if (!doc || !doc->IsObject()) {
        return std::nullopt;
    }
    AccountState state;
    state.account_id = account_id;
    if (const auto* drop = doc->Find("collection_drop"); drop != nullptr && drop->IsArray()) {
        for (const auto& v : drop->array) {
            if (v.type == Json::Value::Type::Number && v.number > 0 && v.number <= 4294967295.0) {
                state.collection_drop.insert(static_cast<uint32_t>(v.number));
            }
        }
    }
    if (const auto* app = doc->Find("app"); app != nullptr && app->IsObject()) {
        const double appid = app->NumberOr("appid", 0);
        if (appid > 0 && appid <= 4294967295.0) {
            state.app = RecordFromJson(*app, static_cast<uint32_t>(appid));
        }
    }
    const auto* games = doc->Find("games");
    if (games == nullptr || !games->IsObject()) {
        return state;
    }
    for (const auto& [tid, g] : games->object) {
        const double appid = g.NumberOr("appid", 0);
        if (!g.IsObject() || appid <= 0 || appid > 4294967295.0) {
            continue;
        }
        state.games[tid] = RecordFromJson(g, static_cast<uint32_t>(appid));
    }
    return state;
}

std::optional<AccountState> LoadState(const fs::path& file, uint32_t account_id) {
    std::error_code ec;
    if (!fs::exists(file, ec)) {
        return AccountState{account_id, {}};
    }
    const auto text = Vdf::ReadFile(file);
    if (!text) {
        return std::nullopt;
    }
    return StateFromJson(*text, account_id);
}

bool SaveState(const fs::path& file, const AccountState& state) {
    return Vdf::WriteFileAtomic(file, StateToJson(state), false);
}

} // namespace Jinx::SteamShortcuts
