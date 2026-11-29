// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "steam_shortcuts/sync.h"

#include <chrono>
#include <ctime>
#include <map>
#include <set>
#include <system_error>

#include "steam_shortcuts/state.h"
#include "steam_shortcuts/vdf.h"

namespace fs = std::filesystem;

namespace Jinx::SteamShortcuts {

namespace {

// Counts what really happened, for the result line.
class CountingBackend final : public SteamBackend {
public:
    explicit CountingBackend(SteamBackend& inner_) : inner{inner_} {}

    std::optional<std::vector<Shortcut>> List() override {
        return inner.List();
    }
    std::optional<uint32_t> Add(const Shortcut& s) override {
        auto id = inner.Add(s);
        added += id && *id != 0 ? 1 : 0;
        return id;
    }
    bool Rename(uint32_t appid, const std::string& name) override {
        const bool ok = inner.Rename(appid, name);
        renamed += ok ? 1 : 0;
        return ok;
    }
    bool SetLaunchOptions(uint32_t appid, const std::string& opts) override {
        return inner.SetLaunchOptions(appid, opts);
    }
    bool SetExe(uint32_t appid, const std::string& exe) override {
        return inner.SetExe(appid, exe);
    }
    bool SetStartDir(uint32_t appid, const std::string& dir) override {
        return inner.SetStartDir(appid, dir);
    }
    bool SetArt(uint32_t appid, ArtKind kind, const std::string& png_path) override {
        return inner.SetArt(appid, kind, png_path);
    }
    bool Remove(uint32_t appid) override {
        const bool ok = inner.Remove(appid);
        removed += ok ? 1 : 0;
        if (ok) {
            removed_appids.push_back(appid);
        }
        return ok;
    }
    bool EnsureCollection(const std::string& name, const std::vector<uint32_t>& add,
                          const std::vector<uint32_t>& remove, std::string& reason) override {
        return inner.EnsureCollection(name, add, remove, reason);
    }

    SteamBackend& inner;
    std::vector<uint32_t> removed_appids;
    int added = 0;
    int renamed = 0;
    int removed = 0;
};

bool Cancelled(const std::atomic_bool* cancel) {
    return cancel != nullptr && cancel->load(std::memory_order_relaxed);
}

std::string Today() {
    const std::time_t now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    std::tm tm{};
    localtime_r(&now, &tm);
    char buf[16];
    std::strftime(buf, sizeof buf, "%Y%m%d", &tm);
    return buf;
}

// Actions that change Steam (not only JiNX's own state).
bool Writes(const Action& a) {
    return a.kind != ActionKind::TakeOver && a.kind != ActionKind::Forget;
}

std::string Error(const SyncRequest& request, const char* what) {
    std::string why = request.backend_error ? request.backend_error() : std::string{};
    return why.empty() ? std::string{what} : std::string{what} + ": " + why;
}

} // Anonymous namespace

std::optional<fs::path> BackupBeforeFirstSync(const fs::path& shortcuts_vdf, std::string_view date,
                                              std::string& error) {
    error.clear();
    std::error_code ec;
    const fs::path dir = shortcuts_vdf.parent_path();
    const std::string prefix = shortcuts_vdf.filename().string() + std::string{BackupSuffix};
    const std::string prefix_before_jinx =
        shortcuts_vdf.filename().string() + std::string{BackupSuffixBeforeJinx};
    for (const auto& entry : fs::directory_iterator(dir, ec)) {
        const std::string name = entry.path().filename().string();
        if (name.starts_with(prefix) || name.starts_with(prefix_before_jinx)) {
            return std::nullopt; // made once already
        }
    }
    const fs::path backup = dir / (prefix + std::string{date});
    fs::create_directories(dir, ec);
    std::string data;
    if (fs::exists(shortcuts_vdf, ec)) {
        const auto bytes = Vdf::ReadFile(shortcuts_vdf);
        if (!bytes) {
            error = "could not read shortcuts.vdf for its backup";
            return std::nullopt;
        }
        data = *bytes;
    }
    if (!Vdf::WriteFileAtomic(backup, data, false)) {
        error = "could not write the backup of shortcuts.vdf";
        return std::nullopt;
    }
    return backup;
}

SyncResult RunSync(const SyncRequest& request, SteamBackend& steam, const SteamAccount& account,
                   const fs::path& state_dir) {
    SyncResult result;
    const fs::path state_file = StateFile(state_dir, account.account_id);
    const StateLock lock{state_file, request.lock_wait_ms};
    if (!lock.IsHeld()) {
        result.error = "another JiNX is updating the Steam shortcuts right now";
        return result;
    }
    if (request.running_account) {
        const auto running = request.running_account();
        if (running && *running != account.account_id) {
            result.error = "the Steam account signed in is not the one JiNX found running; "
                           "nothing was changed";
            return result;
        }
        if (!running) {
            result.notes.push_back(Error(request, "could not check the signed-in Steam account"));
        }
    }
    auto state = LoadState(state_file, account.account_id);
    if (!state) {
        result.error = "JiNX's record of its Steam shortcuts could not be read; nothing was changed";
        return result;
    }
    const auto existing = steam.List();
    if (!existing) {
        result.error = Error(request, "Steam's shortcuts could not be read");
        return result;
    }
    if (Cancelled(request.cancel)) {
        result.cancelled = true;
        return result;
    }

    SyncOptions options = request.options;
    options.art_hash.clear();
    options.app_art_hash.clear();
    if (request.app_art_hash) {
        options.app_art_hash = request.app_art_hash().value_or("");
    }
    std::map<std::string, const Game*> by_tid;
    for (const auto& g : request.games) {
        by_tid.emplace(g.title_id, &g);
        if (request.art_hash && !g.title.empty() && !options.hidden.contains(g.title_id)) {
            if (auto hash = request.art_hash(g)) {
                options.art_hash[g.title_id] = *hash;
            }
        }
    }

    // Take-over: the games that only a "yes" would take over are the ones to ask about
    options.take_over = false;
    std::vector<Action> plan = PlanSync(request.games, *existing, *state, options);
    if (request.take_over != TakeOverChoice::No) {
        std::set<std::string> plain;
        for (const auto& a : plan) {
            if (a.kind == ActionKind::TakeOver) {
                plain.insert(a.title_id);
            }
        }
        options.take_over = true;
        std::vector<Action> with = PlanSync(request.games, *existing, *state, options);
        if (request.take_over == TakeOverChoice::Yes) {
            plan = std::move(with);
        } else {
            std::set<std::string> asked;
            for (const auto& a : with) {
                if (a.kind == ActionKind::TakeOver && !plain.contains(a.title_id)) {
                    asked.insert(a.title_id);
                    result.take_over_names.push_back(a.value);
                }
            }
            // Until the answer, those games are left alone: no second shortcut next to the
            // hand-made one
            std::erase_if(plan, [&](const Action& a) { return asked.contains(a.title_id); });
        }
    }

    // The backup comes before the first write to this account
    bool writes = false;
    for (const auto& a : plan) {
        writes = writes || Writes(a);
    }
    if (writes) {
        std::string error;
        const auto backup = BackupBeforeFirstSync(account.ShortcutsVdf(),
                                                  request.date.empty() ? Today() : request.date, error);
        if (!error.empty()) {
            result.error = error + "; nothing was changed";
            return result;
        }
        result.backup = backup.value_or(fs::path{});
    }

    // Applied one game at a time (a game's actions are next to each other in the plan), so a
    // cancel stops between games and the state keeps what was done
    CountingBackend backend{steam};
    std::map<std::string, ArtSet> art;
    std::size_t at = 0;
    while (at < plan.size()) {
        if (Cancelled(request.cancel)) {
            result.cancelled = true;
            break;
        }
        std::size_t end = at + 1;
        while (end < plan.size() && plan[end].title_id == plan[at].title_id) {
            ++end;
        }
        const std::vector<Action> group(plan.begin() + static_cast<std::ptrdiff_t>(at),
                                        plan.begin() + static_cast<std::ptrdiff_t>(end));
        for (const auto& a : group) {
            if (a.kind == ActionKind::SetAppArt && request.build_app_art &&
                !art.contains(a.title_id)) {
                if (auto set = request.build_app_art()) {
                    art.emplace(a.title_id, std::move(*set));
                }
                continue;
            }
            if (a.kind != ActionKind::SetArt || !request.build_art || art.contains(a.title_id)) {
                continue;
            }
            if (const auto g = by_tid.find(a.title_id); g != by_tid.end()) {
                if (auto set = request.build_art(*g->second)) {
                    art.emplace(a.title_id, std::move(*set));
                }
            }
        }
        const auto before = state->games;
        ApplyReport report = ApplyPlan(group, backend, *state, art, account.GridDir());
        for (auto& line : report.failures) {
            result.failures.push_back(std::move(line));
        }
        for (const auto& a : group) {
            const auto rec = state->games.find(a.title_id);
            if (a.kind == ActionKind::TakeOver && rec != state->games.end() && rec->second.taken_over &&
                !(before.contains(a.title_id) && before.at(a.title_id).taken_over)) {
                ++result.taken_over;
            }
            if (a.kind == ActionKind::SetArt && rec != state->games.end() &&
                rec->second.art_hash == a.value) {
                ++result.art_set;
            }
            if (a.kind == ActionKind::SetAppArt && state->app && state->app->art_hash == a.value) {
                result.app_art_set = true;
            }
        }
        at = end;
    }

    // The collection, after the shortcuts: every shortcut of ours in it, the ones JiNX removed
    // out of it (also those of earlier syncs it could not take out then)
    for (const uint32_t appid : backend.removed_appids) {
        state->collection_drop.insert(appid);
    }
    if (!request.collection.empty() && !result.cancelled) {
        std::set<uint32_t> ours;
        for (const auto& [tid, rec] : state->games) {
            if (rec.ours && rec.appid != 0) {
                ours.insert(rec.appid);
            }
        }
        std::vector<uint32_t> drop;
        for (const uint32_t appid : state->collection_drop) {
            if (!ours.contains(appid)) {
                drop.push_back(appid);
            }
        }
        std::string reason;
        if (steam.EnsureCollection(request.collection, {ours.begin(), ours.end()}, drop, reason)) {
            state->collection_drop.clear();
        } else {
            result.collection_error = "\"" + request.collection + "\" collection: " +
                                      (reason.empty() ? std::string{"Steam did not say why"} : reason);
        }
    }

    if (!SaveState(state_file, *state)) {
        result.failures.push_back("JiNX's record of its Steam shortcuts could not be saved");
    }
    for (const auto& g : request.games) {
        if (!options.hidden.contains(g.title_id) && state->games.contains(g.title_id)) {
            ++result.in_steam;
        }
    }
    result.added = backend.added;
    result.renamed = backend.renamed;
    result.removed = backend.removed;
    result.ok = true;
    return result;
}

std::string DescribeResult(const SyncResult& r) {
    if (!r.ok) {
        return r.error;
    }
    std::string text = std::to_string(r.in_steam) + (r.in_steam == 1 ? " game" : " games") +
                       " in Steam";
    const auto part = [&text](int n, const char* what) {
        if (n > 0) {
            text += ", " + std::to_string(n) + " " + what;
        }
    };
    part(r.added, "added");
    part(r.renamed, "renamed");
    part(r.taken_over, "taken over");
    part(r.removed, "removed");
    if (!r.failures.empty()) {
        text += ", " + std::to_string(r.failures.size()) + " failed";
    }
    if (r.cancelled) {
        text += " (stopped early)";
    }
    if (!r.collection_error.empty()) {
        text += "; " + r.collection_error;
    }
    return text;
}

} // namespace Jinx::SteamShortcuts
