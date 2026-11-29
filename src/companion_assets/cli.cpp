// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <mutex>

#include "companion_assets/cli.h"
#include "companion_assets/pyjson.h"
#include "companion_assets/workers.h"

namespace CompanionAssets {

namespace {

std::vector<std::string> Split(const std::string& list) {
    std::vector<std::string> out;
    std::size_t start = 0;
    while (start <= list.size()) {
        const auto comma = list.find(',', start);
        auto item = list.substr(start, comma == std::string::npos ? std::string::npos : comma - start);
        if (!item.empty()) {
            out.push_back(std::move(item));
        }
        if (comma == std::string::npos) {
            break;
        }
        start = comma + 1;
    }
    return out;
}

bool ParseInt(const std::string& text, int min, int max, int& out) {
    char* end = nullptr;
    const long v = std::strtol(text.c_str(), &end, 10);
    if (text.empty() || *end != '\0' || v < min || v > max) {
        return false;
    }
    out = static_cast<int>(v);
    return true;
}

} // Anonymous namespace

std::optional<CliArgs> ParseCliArgs(const std::vector<std::string>& args, std::string& error) {
    CliArgs a;
    for (std::size_t i = 0; i < args.size(); ++i) {
        const auto& arg = args[i];
        const auto value = [&](std::string& out) {
            if (i + 1 >= args.size()) {
                error = arg + " needs a value";
                return false;
            }
            out = args[++i];
            return true;
        };
        const auto number = [&](int min, int max, int& out) {
            std::string text;
            if (!value(text)) {
                return false;
            }
            if (!ParseInt(text, min, max, out)) {
                error = arg + ": " + text + " is not " + std::to_string(min) + ".." +
                        std::to_string(max);
                return false;
            }
            return true;
        };
        bool ok = true;
        if (arg == "--out") {
            ok = value(a.out);
        } else if (arg == "--priority") {
            ok = value(a.priority);
        } else if (arg == "--layer") {
            ok = value(a.layer);
        } else if (arg == "--only") {
            ok = value(a.only);
        } else if (arg == "--jobs") {
            ok = number(1, 256, a.jobs);
        } else if (arg == "--png-level") {
            ok = number(1, 9, a.png_level);
        } else if (arg == "--max-zoom") {
            ok = number(3, 7, a.max_zoom);
        } else if (arg == "--hidden-zoom") {
            ok = number(3, 7, a.hidden_zoom);
        } else if (arg == "--cells-zoom") {
            ok = number(0, 3, a.cells_zoom);
        } else if (arg == "--force") {
            a.force = true;
        } else if (arg == "--no-compact") {
            a.compact = false;
        } else if (arg == "--compact-only") {
            a.compact_only = true;
        } else {
            a.rest.push_back(arg);
        }
        if (!ok) {
            return std::nullopt;
        }
    }
    return a;
}

std::optional<std::vector<CellId>> ParseCells(const Profile& profile, const std::string& list,
                                              std::string& error) {
    std::vector<CellId> out;
    for (const auto& name : Split(list)) {
        const auto cell = profile.parse_cell ? profile.parse_cell(name) : std::nullopt;
        if (!cell) {
            error = "not a map cell: " + name;
            return std::nullopt;
        }
        out.push_back(*cell);
    }
    return out;
}

std::optional<BuildPriority> ParsePriority(const Profile& profile, const std::string& text,
                                           const std::string& layer, std::string& error) {
    BuildPriority p;
    const auto known = [&](const std::string& l) {
        return std::find(profile.layers.begin(), profile.layers.end(), l) != profile.layers.end();
    };
    if (!layer.empty()) {
        if (!known(layer)) {
            error = "not a map layer: " + layer;
            return std::nullopt;
        }
        p.layer = layer;
    }
    if (text.find(':') == std::string::npos) {
        auto cells = ParseCells(profile, text, error);
        if (!cells) {
            return std::nullopt;
        }
        p.cells = std::move(*cells);
        return p;
    }
    std::size_t start = 0;
    while (start <= text.size()) {
        const auto slash = text.find('/', start);
        const auto group =
            text.substr(start, slash == std::string::npos ? std::string::npos : slash - start);
        if (!group.empty()) {
            const auto colon = group.find(':');
            const auto name = group.substr(0, colon);
            if (colon == std::string::npos || !known(name)) {
                error = "not a map layer: " + name;
                return std::nullopt;
            }
            auto cells = ParseCells(profile, group.substr(colon + 1), error);
            if (!cells) {
                return std::nullopt;
            }
            p.layers.emplace_back(name, std::move(*cells));
        }
        if (slash == std::string::npos) {
            break;
        }
        start = slash + 1;
    }
    return p;
}

int RunCli(const Profile& profile, Source& source, const GameIdentity& game, const CliArgs& args) {
    std::string error;
    const auto priority = ParsePriority(profile, args.priority, args.layer, error);
    if (!priority) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 2;
    }
    BuildOptions options;
    options.out = args.out;
    options.game = game;
    options.jobs = args.jobs;
    options.png_level = args.png_level;
    options.force = args.force;
    options.only = Split(args.only);
    options.priority = *priority;
    options.part_options = Json{{"tiles", Json{{"maxZoom", args.max_zoom}}},
                                {"reveal", Json{{"maxZoom", args.hidden_zoom},
                                                {"cellsZoom", args.cells_zoom}}}};
    const auto t0 = std::chrono::steady_clock::now();
    const auto since = [t0] {
        return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    };
    std::mutex print_mutex;
    options.log = [&](const std::string& line) {
        std::scoped_lock lk{print_mutex};
        std::printf("[%7.2f] %s\n", since(), line.c_str());
        std::fflush(stdout);
    };
    std::string last_part;
    options.on_progress = [&](const ProgressEvent& e) {
        std::scoped_lock lk{print_mutex};
        if (e.part != last_part || e.done == e.total) {
            std::printf("[%7.2f] %s: %llu/%llu (stamp %llu)\n", since(), e.part.c_str(),
                        static_cast<unsigned long long>(e.done),
                        static_cast<unsigned long long>(e.total),
                        static_cast<unsigned long long>(e.stamp));
            std::fflush(stdout);
            last_part = e.part;
        }
    };

    Builder builder{profile, source, options};
    if (!args.extract_to.empty()) {
        try {
            const auto n = builder.Extract(args.extract_to);
            std::printf("extracted %zu files to %s in %.1f s\n", n, args.extract_to.c_str(), since());
            return 0;
        } catch (const std::exception& e) {
            std::fprintf(stderr, "extract failed: %s\n", e.what());
            return 1;
        }
    }
    if (args.out.empty()) {
        std::fprintf(stderr, "--out <dir> is required\n");
        return 2;
    }
    BuildSummary summary;
    if (args.compact_only) {
        summary.ok = true;
    } else {
        try {
            summary = builder.Run();
        } catch (const std::exception& e) {
            std::fprintf(stderr, "build failed: %s\n", e.what());
            return 1;
        }
    }
    for (const auto& [name, info] : summary.parts.items()) {
        std::printf("%-8s %8.1f s  %s\n", name.c_str(), JsonFloat(info["seconds"]),
                    PyJsonDump(info["result"], JsonStyle::Compact, false).c_str());
    }
    for (const auto& s : summary.skipped) {
        std::printf("%-8s up to date\n", s.c_str());
    }
    for (const auto& f : summary.failed) {
        std::printf("FAILED   %s\n", f.c_str());
    }
    // The compaction stage, after a complete build (full speed, normal priority: nothing else runs)
    if (summary.ok && (args.compact || args.compact_only)) {
        const double t_compact = since();
        try {
            const auto c = builder.Compact(false, 1.0);
            if (!c.ran) {
                std::printf("compact  nothing to do (compacted before, or no complete build)\n");
            } else {
                std::printf("compact  %8.1f s  %llu of %llu PNGs smaller, %.1f MB -> %.1f MB\n",
                            since() - t_compact, static_cast<unsigned long long>(c.rewritten),
                            static_cast<unsigned long long>(c.files), c.bytes_before / 1e6,
                            c.bytes_after / 1e6);
            }
        } catch (const std::exception& e) {
            std::fprintf(stderr, "compact failed: %s\n", e.what());
            return 1;
        }
    }
    std::printf("total %.1f s\n", since());
    return summary.ok ? 0 : 1;
}

} // namespace CompanionAssets
