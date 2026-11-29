// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

// JiNX-steam-shortcut-probe: a manual check of the live writer on a device with Steam running
// (its DevTools port on). Lists shortcuts and adds, renames and removes one test shortcut.

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

#include "steam_shortcuts/live_backend.h"

using namespace Jinx::SteamShortcuts;

namespace {

constexpr const char* kTestName = "JiNX shortcut probe (test)";

int Usage() {
    std::fprintf(stderr,
                 "usage: JiNX-steam-shortcut-probe [--port N] COMMAND\n"
                 "  list                         all non-Steam shortcuts (appid, name, exe, options)\n"
                 "  account                      the signed-in account's 32-bit id\n"
                 "  add NAME EXE [OPTIONS]       add a shortcut, print its appid\n"
                 "  rename APPID NAME\n"
                 "  options APPID OPTIONS\n"
                 "  exe APPID EXE\n"
                 "  art APPID grid|wide|hero|logo|icon PNG\n"
                 "  remove APPID\n"
                 "  collection NAME              the user collection Steam has under NAME: its id\n"
                 "                               and app count (read-only)\n"
                 "  test                         add \"%s\" (/bin/true), rename it, list,\n"
                 "                               remove it; [--keep] leaves it for a look in Steam\n"
                 "  scripts DIR                  write the JavaScript it sends to DIR (no Steam)\n",
                 kTestName);
    return 2;
}

bool ParseAppid(const char* text, uint32_t& appid) {
    char* end = nullptr;
    const unsigned long long v = std::strtoull(text, &end, 10);
    if (!end || *end || v == 0 || v > 0xffffffffull) {
        return false;
    }
    appid = static_cast<uint32_t>(v);
    return true;
}

int Report(bool ok, LiveBackend& live) {
    if (!ok) {
        std::fprintf(stderr, "failed: %s\n", live.LastError().c_str());
        return 1;
    }
    std::printf("ok\n");
    return 0;
}

void Print(const std::vector<Shortcut>& list) {
    for (const auto& s : list) {
        std::printf("%u\t%s\t%s\t%s\n", s.appid, s.name.c_str(), s.exe.c_str(),
                    s.launch_options.c_str());
    }
}

int WriteScripts(const std::string& dir) {
    Shortcut s{0, "Name \"quoted\"", "/x/JiNX.AppImage", "/x", "-g \"/g/a b.nsp\"", "/x/i.png", {}};
    const std::pair<const char*, std::string> scripts[] = {
        {"list.js", LiveScripts::List(5000)},
        {"add.js", LiveScripts::Add(s)},
        {"rename.js", LiveScripts::Call("SetShortcutName", 2147483649u, "New name")},
        {"remove.js", LiveScripts::Remove(2147483649u)},
        {"art_chunk.js", LiveScripts::ArtChunk("t0", "iVBORw0KGgo=", true)},
        {"art_apply.js", LiveScripts::ArtApply("t0", 2147483649u, 1)},
        {"art_apply_logo.js", LiveScripts::ArtApply("t0", 2147483649u, LiveScripts::AssetType(ArtKind::Logo))},
        {"art_drop.js", LiveScripts::ArtDrop("t0")},
        {"current_user.js", LiveScripts::CurrentUser()},
        {"collection_find.js", LiveScripts::FindCollection("Nintendo Switch")},
        // The node test (collection_test.mjs) runs these against a fake collectionStore
        {"collection_ensure.js",
         LiveScripts::EnsureCollection("Nintendo Switch", {2147483649u, 2147483650u}, {2147483651u}, 300)},
        {"collection_ensure_late.js",
         LiveScripts::EnsureCollection("Nintendo Switch", {2147483649u, 2147483653u}, {}, 300)},
    };
    for (const auto& [name, js] : scripts) {
        std::ofstream f(dir + "/" + name, std::ios::binary);
        f << js << "\n";
        if (!f) {
            std::fprintf(stderr, "could not write %s/%s\n", dir.c_str(), name);
            return 1;
        }
    }
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    LiveOptions options;
    bool keep = false;
    std::vector<std::string> args;
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--port") && i + 1 < argc) {
            options.port = std::atoi(argv[++i]);
        } else if (!std::strcmp(argv[i], "--keep")) {
            keep = true;
        } else {
            args.emplace_back(argv[i]);
        }
    }
    if (args.empty()) {
        return Usage();
    }
    const std::string& cmd = args[0];
    if (cmd == "scripts" && args.size() == 2) {
        return WriteScripts(args[1]);
    }

    LiveBackend live(options);
    uint32_t appid = 0;
    if (cmd == "list" && args.size() == 1) {
        const auto list = live.List();
        if (!list) {
            return Report(false, live);
        }
        Print(*list);
        std::printf("%zu shortcut(s)%s%s\n", list->size(), live.LastError().empty() ? "" : "; ",
                    live.LastError().c_str());
        return 0;
    }
    if (cmd == "account" && args.size() == 1) {
        const auto id = live.RunningAccountId();
        if (!id) {
            return Report(false, live);
        }
        std::printf("%u\n", *id);
        return 0;
    }
    if (cmd == "add" && (args.size() == 3 || args.size() == 4)) {
        Shortcut s;
        s.name = args[1];
        s.exe = args[2];
        if (args.size() == 4) {
            s.launch_options = args[3];
        }
        const auto id = live.Add(s);
        if (!id) {
            return Report(false, live);
        }
        std::printf("%u\n", *id);
        return 0;
    }
    if (cmd == "collection" && args.size() == 2) {
        const auto info = live.FindCollection(args[1]);
        if (!info) {
            if (!live.LastError().empty()) {
                return Report(false, live);
            }
            std::printf("no user collection named \"%s\"\n", args[1].c_str());
            return 1;
        }
        std::printf("%s\t%zu app(s)\t%s%s\n", info->id.c_str(), info->apps, info->name.c_str(),
                    info->dynamic ? "\tdynamic" : "");
        return 0;
    }
    if (args.size() >= 2 && !ParseAppid(args[1].c_str(), appid) && cmd != "test") {
        std::fprintf(stderr, "bad appid: %s\n", args[1].c_str());
        return 2;
    }
    if (cmd == "rename" && args.size() == 3) {
        return Report(live.Rename(appid, args[2]), live);
    }
    if (cmd == "options" && args.size() == 3) {
        return Report(live.SetLaunchOptions(appid, args[2]), live);
    }
    if (cmd == "exe" && args.size() == 3) {
        return Report(live.SetExe(appid, args[2]), live);
    }
    if (cmd == "remove" && args.size() == 2) {
        return Report(live.Remove(appid), live);
    }
    if (cmd == "art" && args.size() == 4) {
        static const std::pair<const char*, ArtKind> kinds[] = {
            {"grid", ArtKind::Grid}, {"wide", ArtKind::Wide}, {"hero", ArtKind::Hero},
            {"logo", ArtKind::Logo}, {"icon", ArtKind::Icon}};
        for (const auto& [name, kind] : kinds) {
            if (args[2] == name) {
                return Report(live.SetArt(appid, kind, args[3]), live);
            }
        }
        return Usage();
    }
    if (cmd == "test" && args.size() == 1) {
        Shortcut s;
        s.name = kTestName;
        s.exe = "/bin/true";
        s.start_dir = "/";
        s.launch_options = "--probe";
        const auto id = live.Add(s);
        if (!id) {
            return Report(false, live);
        }
        std::printf("added %u\n", *id);
        if (!live.Rename(*id, std::string(kTestName) + " renamed")) {
            std::fprintf(stderr, "rename failed: %s\n", live.LastError().c_str());
        }
        const auto list = live.List();
        bool seen = false;
        if (list) {
            for (const auto& x : *list) {
                if (x.appid == *id) {
                    seen = true;
                    std::printf("listed: %u\t%s\t%s\t%s\n", x.appid, x.name.c_str(), x.exe.c_str(),
                                x.launch_options.c_str());
                }
            }
        }
        std::printf("in list: %s\n", seen ? "yes" : "NO");
        if (keep) {
            std::printf("kept; remove later with: JiNX-steam-shortcut-probe remove %u\n", *id);
            return seen ? 0 : 1;
        }
        const bool removed = live.Remove(*id);
        std::printf("removed: %s\n", removed ? "yes" : live.LastError().c_str());
        return seen && removed ? 0 : 1;
    }
    return Usage();
}
