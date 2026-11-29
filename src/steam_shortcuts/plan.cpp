// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <set>
#include <unordered_map>

#include "steam_shortcuts/appid.h"
#include "steam_shortcuts/launch_options.h"
#include "steam_shortcuts/list_games.h"
#include "steam_shortcuts/plan.h"

namespace Jinx::SteamShortcuts {

namespace {

constexpr ArtKind AllArtKinds[] = {ArtKind::Grid, ArtKind::Wide, ArtKind::Hero, ArtKind::Logo,
                                   ArtKind::Icon};

std::string Lower(std::string_view s) {
    std::string out{s};
    for (auto& c : out) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return out;
}

bool StartsWith(std::string_view s, std::string_view prefix) {
    return s.substr(0, prefix.size()) == prefix;
}

std::string_view TrimBlanks(std::string_view s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) {
        s.remove_prefix(1);
    }
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) {
        s.remove_suffix(1);
    }
    return s;
}

// Title comparison for take-over: case-insensitive (ASCII), trademark signs dropped, blanks
// collapsed.
std::string NormalizeTitle(std::string_view s) {
    std::string out;
    bool blank = false;
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s.compare(i, 3, "\xE2\x84\xA2") == 0) { // ™
            i += 2;
            continue;
        }
        if (s.compare(i, 2, "\xC2\xAE") == 0 || s.compare(i, 2, "\xC2\xA9") == 0) { // ® ©
            i += 1;
            continue;
        }
        const auto c = static_cast<unsigned char>(s[i]);
        if (std::isspace(c)) {
            blank = !out.empty();
            continue;
        }
        if (blank) {
            out.push_back(' ');
            blank = false;
        }
        out.push_back(static_cast<char>(std::tolower(c)));
    }
    return out;
}

// The product's name before the rename to JiNX (migration): its AppImages, wrapper scripts and
// shortcut names are still recognized.
constexpr std::string_view NameBeforeJinx = "edinx";

bool IsJinxExe(const std::string& exe, const SyncOptions& options) {
    if (!options.exe.empty() && exe == options.exe) {
        return true;
    }
    const std::string base = Lower(std::filesystem::path{exe}.filename().string());
    return (base.find("jinx") != std::string::npos ||
            base.find(NameBeforeJinx) != std::string::npos) &&
           base.find(".appimage") != std::string::npos;
}

// The app shortcut's exe as the old name made it: an AppImage or an Edinx*.sh wrapper.
bool IsExeBeforeJinx(const std::string& exe) {
    const std::string base = Lower(std::filesystem::path{exe}.filename().string());
    return base.find(NameBeforeJinx) != std::string::npos &&
           (base.find(".appimage") != std::string::npos ||
            (base.starts_with(NameBeforeJinx) && base.ends_with(".sh")));
}

std::string StartDirOf(const SyncOptions& options) {
    if (!options.start_dir.empty()) {
        return options.start_dir;
    }
    return std::filesystem::path{options.exe}.parent_path().string();
}

// How well a hand-made shortcut maps to a game: 3 its --program-id, 2 its -g file, 1 its name;
// 0 no match.
int MatchScore(const Shortcut& s, const Game& g) {
    const auto args = ParseJinxArgs(s.launch_options);
    if (!args.program_id.empty() && Lower(args.program_id) == Lower(g.title_id)) {
        return 3;
    }
    if (!args.file.empty() && args.file == g.file) {
        return 2;
    }
    const std::string prefixed = JinxPrefixedTitle(s.name);
    const std::string& name = prefixed.empty() ? s.name : prefixed;
    if (!g.title.empty() && NormalizeTitle(name) == NormalizeTitle(g.title)) {
        return 1;
    }
    return 0;
}

const char* ArtSlotName(ArtKind kind) {
    switch (kind) {
    case ArtKind::Grid:
        return "grid";
    case ArtKind::Wide:
        return "wide";
    case ArtKind::Hero:
        return "hero";
    case ArtKind::Logo:
        return "logo";
    case ArtKind::Icon:
        return "icon";
    }
    return "";
}

// Whether JiNX may set this art slot: not when it holds the user's own image (SteamGridDB,
// Steam's own "Set custom artwork"). Steam keeps the image in the grid folder in the format
// it was given.
bool ArtSlotIsOurs(const ShortcutRecord& rec, uint32_t appid, ArtKind kind,
                   const std::filesystem::path& grid_dir) {
    const auto last = rec.art_files.find(ArtSlotName(kind));
    if (kind == ArtKind::Icon) {
        // The icon is a path in the shortcut, which the list does not report
        return !rec.taken_over || last != rec.art_files.end();
    }
    if (grid_dir.empty()) {
        return true;
    }
    for (const char* ext : {"png", "jpg", "jpeg", "webp"}) {
        const auto file = grid_dir / GridFileName(appid, kind, ext);
        std::error_code ec;
        if (!std::filesystem::exists(file, ec)) {
            continue;
        }
        if (last == rec.art_files.end() || FileHash(file) != last->second) {
            return false;
        }
    }
    return true;
}

} // namespace

std::string GameLaunchArgs(const Game& game) {
    return JoinArgs(LaunchArgs(game));
}

std::string JinxPrefixedTitle(std::string_view name) {
    name = TrimBlanks(name);
    std::size_t prefix = 0;
    if (Lower(name.substr(0, 4)) == "jinx") {
        prefix = 4;
    } else if (Lower(name.substr(0, NameBeforeJinx.size())) == NameBeforeJinx) {
        prefix = NameBeforeJinx.size();
    } else {
        return {};
    }
    std::string_view rest = TrimBlanks(name.substr(prefix));
    if (StartsWith(rest, "\xE2\x80\x93") || StartsWith(rest, "\xE2\x80\x94")) { // – —
        rest.remove_prefix(3);
    } else if (StartsWith(rest, "-")) {
        rest.remove_prefix(1);
    } else {
        return {};
    }
    return std::string{TrimBlanks(rest)};
}

bool IsJinxAppShortcut(const Shortcut& s) {
    const std::string n = NormalizeTitle(s.name);
    return n == "jinx" || IsAppShortcutBeforeJinx(s);
}

bool IsAppShortcutBeforeJinx(const Shortcut& s) {
    const std::string n = NormalizeTitle(s.name);
    return n == NameBeforeJinx || n == std::string{NameBeforeJinx} + " touch";
}

std::vector<Action> PlanSync(const std::vector<Game>& games, const std::vector<Shortcut>& existing,
                             const AccountState& state, const SyncOptions& options) {
    std::vector<Action> actions;
    std::unordered_map<uint32_t, const Shortcut*> by_appid;
    for (const auto& s : existing) {
        by_appid.emplace(s.appid, &s);
    }
    // Shortcuts already ours, or claimed by a game in this plan, are not taken over again.
    std::set<uint32_t> claimed;
    for (const auto& [tid, rec] : state.games) {
        claimed.insert(rec.appid);
    }
    std::set<std::string> found;

    const auto push = [&actions](ActionKind kind, const std::string& tid, uint32_t appid,
                                 std::string value = {}) {
        actions.push_back(Action{kind, tid, appid, {}, std::move(value)});
    };

    // Brings one of our shortcuts (existing, or about to be added) up to date.
    const auto update = [&](const Game& g, const Shortcut& s, const std::string& last_name,
                            const std::string& last_art, bool force_rename) {
        if (!s.details_known) {
            return; // its exe and launch options are unknown, not empty
        }
        const std::string& title = g.title;
        if (s.name != title && (force_rename || last_name.empty() || s.name == last_name)) {
            push(ActionKind::Rename, g.title_id, s.appid, title);
        }
        if (s.exe != options.exe) {
            push(ActionKind::SetExe, g.title_id, s.appid, options.exe);
            // The old start folder may be gone with the old exe; a folder the user chose
            // stays as long as the exe does
            if (s.start_dir != StartDirOf(options)) {
                push(ActionKind::SetStartDir, g.title_id, s.appid, StartDirOf(options));
            }
        }
        const std::string opts = ComposeLaunchOptions(s.launch_options, GameLaunchArgs(g));
        if (opts != s.launch_options) {
            push(ActionKind::SetLaunchOptions, g.title_id, s.appid, opts);
        }
        if (const auto it = options.art_hash.find(g.title_id);
            it != options.art_hash.end() && it->second != last_art) {
            push(ActionKind::SetArt, g.title_id, s.appid, it->second);
        }
    };

    // The games to plan, in order (the scanner de-duplicates; the first copy wins here too),
    // and the shortcut each one already has.
    struct Entry {
        const Game* game;
        const ShortcutRecord* rec;
        const Shortcut* mine;
        bool hidden;
    };
    std::vector<Entry> entries;
    for (const auto& g : games) {
        if (g.title_id.empty() || !found.insert(g.title_id).second) {
            continue;
        }
        if (g.title.empty()) {
            continue; // no name to give it (Steam refuses an empty one); its record stays
        }
        const auto rec_it = state.games.find(g.title_id);
        const ShortcutRecord* rec = rec_it != state.games.end() ? &rec_it->second : nullptr;
        const Shortcut* mine = nullptr;
        if (rec != nullptr) {
            if (const auto it = by_appid.find(rec->appid); it != by_appid.end()) {
                mine = it->second;
            }
        }
        entries.push_back(Entry{&g, rec, mine, options.hidden.contains(g.title_id)});
    }

    // Shortcuts to take over: hand-made JiNX ones, or ours from a lost state file. Every
    // (game, shortcut) pair is scored first and the best pairs are assigned first, so a game
    // earlier in the list cannot take a shortcut that points at a later game by its
    // --program-id (regional copies share one title).
    struct Candidate {
        int score;
        std::size_t entry;
        const Shortcut* shortcut;
        bool recovery;
    };
    std::vector<Candidate> candidates;
    std::set<std::size_t> unknown_match;
    for (std::size_t i = 0; i < entries.size(); ++i) {
        const Entry& e = entries[i];
        if (e.hidden || e.mine != nullptr) {
            continue;
        }
        for (const auto& s : existing) {
            if (claimed.contains(s.appid) || IsJinxAppShortcut(s)) {
                continue;
            }
            if (!s.details_known) {
                // Could be this game's hand-made shortcut: neither take it over nor add a
                // second one until Steam tells what it starts
                if (!JinxPrefixedTitle(s.name).empty() && MatchScore(s, *e.game) > 0) {
                    unknown_match.insert(i);
                }
                continue;
            }
            const bool prefixed = !JinxPrefixedTitle(s.name).empty();
            if (!prefixed && !IsJinxExe(s.exe, options)) {
                continue;
            }
            const int score = MatchScore(s, *e.game);
            // Looks just like one JiNX makes (a lost state file), not like a hand-made one.
            const bool recovery = score == 3 && s.exe == options.exe && !prefixed;
            if (score == 0 || (!options.take_over && !recovery)) {
                continue;
            }
            candidates.push_back(Candidate{score, i, &s, recovery});
        }
    }
    std::stable_sort(candidates.begin(), candidates.end(),
                     [](const Candidate& x, const Candidate& y) {
                         return x.score != y.score ? x.score > y.score : x.entry < y.entry;
                     });
    std::unordered_map<std::size_t, const Candidate*> assigned;
    for (const auto& c : candidates) {
        if (!assigned.contains(c.entry) && !claimed.contains(c.shortcut->appid)) {
            claimed.insert(c.shortcut->appid);
            assigned.emplace(c.entry, &c);
        }
    }

    for (std::size_t i = 0; i < entries.size(); ++i) {
        const Game& g = *entries[i].game;
        const ShortcutRecord* rec = entries[i].rec;
        const Shortcut* mine = entries[i].mine;

        if (entries[i].hidden) {
            // A taken-over shortcut was the user's own (play time, collections): forgotten,
            // never removed
            if (mine != nullptr && rec->ours && !rec->taken_over) {
                push(ActionKind::Remove, g.title_id, rec->appid);
            } else if (rec != nullptr) {
                push(ActionKind::Forget, g.title_id, rec->appid);
            }
            continue;
        }

        if (mine != nullptr) {
            if (rec->ours) {
                update(g, *mine, rec->name, rec->art_hash, false);
            }
            continue;
        }
        if (rec != nullptr) {
            // Our shortcut is gone from Steam: the record goes, a new shortcut comes below.
            push(ActionKind::Forget, g.title_id, rec->appid);
        }

        if (const auto it = assigned.find(i); it != assigned.end()) {
            const Shortcut& best = *it->second->shortcut;
            const bool recovery = it->second->recovery;
            push(ActionKind::TakeOver, g.title_id, best.appid, best.name);
            // A taken-over name is JiNX's to change; a recovered one may be the user's.
            update(g, best, recovery ? std::string{} : best.name, {}, !recovery);
            continue;
        }
        if (unknown_match.contains(i)) {
            continue;
        }

        Shortcut s;
        s.name = g.title;
        s.exe = options.exe;
        s.start_dir = StartDirOf(options);
        s.launch_options = GameLaunchArgs(g);
        s.icon = g.icon_png;
        Action add{ActionKind::Add, g.title_id, 0, s, {}};
        actions.push_back(std::move(add));
        if (const auto it = options.art_hash.find(g.title_id); it != options.art_hash.end()) {
            push(ActionKind::SetArt, g.title_id, 0, it->second);
        }
    }

    // The app shortcut under its name before the rename ("Edinx", "Edinx Touch") is now "JiNX",
    // with its appid; only the name changes. Not when it starts something else.
    for (const auto& s : existing) {
        if (s.details_known && IsAppShortcutBeforeJinx(s) &&
            (IsExeBeforeJinx(s.exe) || IsJinxExe(s.exe, options))) {
            push(ActionKind::RenameApp, {}, s.appid, std::string{AppShortcutName});
        }
    }

    // JiNX's own art on its app shortcut (the first one, if the user has more), when it is new
    // or changed since JiNX last set it there
    if (!options.app_art_hash.empty()) {
        for (const auto& s : existing) {
            if (!s.details_known || !IsJinxAppShortcut(s) ||
                !(IsExeBeforeJinx(s.exe) || IsJinxExe(s.exe, options))) {
                continue;
            }
            if (!state.app || state.app->appid != s.appid ||
                state.app->art_hash != options.app_art_hash) {
                push(ActionKind::SetAppArt, std::string{AppArtKey}, s.appid,
                     options.app_art_hash);
            }
            break;
        }
    }

    // Records of games no longer found.
    for (const auto& [tid, rec] : state.games) {
        if (found.contains(tid)) {
            continue;
        }
        const bool exists = by_appid.contains(rec.appid);
        if (!exists) {
            push(ActionKind::Forget, tid, rec.appid);
        } else if (options.remove_missing && rec.ours && !rec.taken_over) {
            push(ActionKind::Remove, tid, rec.appid);
        }
    }
    return actions;
}

ApplyReport ApplyPlan(const std::vector<Action>& actions, SteamBackend& backend,
                      AccountState& state, const std::map<std::string, ArtSet>& art,
                      const std::filesystem::path& grid_dir) {
    ApplyReport report;
    std::map<std::string, uint32_t> added;
    std::set<std::string> failed_add;

    const auto fail = [&report](const Action& a, const char* what) {
        report.failures.push_back(std::string{what} + " failed for " + a.title_id);
    };
    // Sets each slot of `set` that is still JiNX's; false when Steam refused one.
    const auto set_art = [&backend, &grid_dir](ShortcutRecord& rec, uint32_t appid,
                                               const ArtSet& set) {
        bool ok = true;
        for (const auto kind : AllArtKinds) {
            const auto f = set.files.find(kind);
            if (f == set.files.end() || !ArtSlotIsOurs(rec, appid, kind, grid_dir)) {
                continue;
            }
            if (backend.SetArt(appid, kind, f->second)) {
                rec.art_files[ArtSlotName(kind)] = FileHash(f->second).value_or("");
            } else {
                ok = false;
            }
        }
        return ok;
    };

    for (const auto& a : actions) {
        if (failed_add.contains(a.title_id)) {
            continue;
        }
        uint32_t appid = a.appid;
        if (appid == 0 && a.kind != ActionKind::Add) {
            const auto it = added.find(a.title_id);
            if (it == added.end()) {
                continue;
            }
            appid = it->second;
        }
        switch (a.kind) {
        case ActionKind::Add: {
            const auto id = backend.Add(a.shortcut);
            if (!id || *id == 0) {
                failed_add.insert(a.title_id);
                fail(a, "add");
                continue;
            }
            added[a.title_id] = *id;
            state.games[a.title_id] = ShortcutRecord{*id, true, false, a.shortcut.name, {}, {}};
            break;
        }
        case ActionKind::TakeOver:
            state.games[a.title_id] = ShortcutRecord{appid, true, true, a.value, {}, {}};
            break;
        case ActionKind::Rename:
            if (!backend.Rename(appid, a.value)) {
                fail(a, "rename");
                continue;
            }
            state.games[a.title_id].name = a.value;
            break;
        case ActionKind::RenameApp:
            if (!backend.Rename(appid, a.value)) {
                fail(a, "rename of the app shortcut");
                continue;
            }
            break;
        case ActionKind::SetLaunchOptions:
            if (!backend.SetLaunchOptions(appid, a.value)) {
                fail(a, "launch options");
                continue;
            }
            break;
        case ActionKind::SetExe:
            if (!backend.SetExe(appid, a.value)) {
                fail(a, "exe");
                continue;
            }
            break;
        case ActionKind::SetStartDir:
            if (!backend.SetStartDir(appid, a.value)) {
                fail(a, "start folder");
                continue;
            }
            break;
        case ActionKind::SetArt: {
            const auto it = art.find(a.title_id);
            if (it == art.end()) {
                fail(a, "art (none built)");
                continue;
            }
            ShortcutRecord& rec = state.games[a.title_id];
            if (!set_art(rec, appid, it->second)) {
                fail(a, "art");
                continue;
            }
            rec.art_hash = a.value;
            break;
        }
        case ActionKind::SetAppArt: {
            const auto it = art.find(a.title_id);
            if (it == art.end()) {
                fail(a, "art (none built)");
                continue;
            }
            if (!state.app || state.app->appid != appid) {
                // Not taken over: its icon is JiNX's to set, its grid slots are checked
                state.app = ShortcutRecord{appid, false, false, std::string{AppShortcutName}, {}, {}};
            }
            if (!set_art(*state.app, appid, it->second)) {
                fail(a, "art");
                continue;
            }
            state.app->art_hash = a.value;
            break;
        }
        case ActionKind::Remove:
            if (!backend.Remove(appid)) {
                fail(a, "remove");
                continue;
            }
            state.games.erase(a.title_id);
            break;
        case ActionKind::Forget:
            if (const auto it = state.games.find(a.title_id);
                it != state.games.end() && it->second.appid == appid) {
                state.games.erase(it);
            }
            break;
        }
        ++report.done;
    }
    return report;
}

} // namespace Jinx::SteamShortcuts
