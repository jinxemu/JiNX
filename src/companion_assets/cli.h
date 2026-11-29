// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

// The command-line build shared by `JiNX --companion-assets` and the standalone test tool.

#pragma once

#include <optional>
#include <string>
#include <vector>

#include "companion_assets/builder.h"

namespace CompanionAssets {

struct CliArgs {
    std::string out;
    std::string extract_to;    // --companion-assets-extract / extract --to
    std::string priority;      // "H-4,G-4", or per layer "surface:H-4,G-4/sky:H-4"
    std::string layer;         // --layer: the layer the player is on (games with layers)
    std::string only;          // "tiles,reveal"
    int jobs = 0;
    int png_level = 3;
    int max_zoom = 7;          // tiles
    int hidden_zoom = 6;       // reveal
    int cells_zoom = 1;        // reveal
    bool force = false;
    bool compact = true;       // --no-compact: leave out the compaction stage
    bool compact_only = false; // --compact-only: only the compaction stage
    std::vector<std::string> rest; // arguments not known here
};

/// Reads the shared flags (--out, --priority, --layer, --only, --jobs, --png-level, --max-zoom,
/// --hidden-zoom, --cells-zoom, --force, --no-compact, --compact-only); anything else goes to rest. nullopt + error on a bad
/// value.
std::optional<CliArgs> ParseCliArgs(const std::vector<std::string>& args, std::string& error);

/// The cells of a "H-4,G-4" list; error names the first bad one.
std::optional<std::vector<CellId>> ParseCells(const Profile& profile, const std::string& list,
                                              std::string& error);

/// A --priority value ("H-4,G-4", or "surface:H-4,G-4/sky:H-4" for a game with layers) and the
/// --layer one; error names the first bad cell or layer.
std::optional<BuildPriority> ParsePriority(const Profile& profile, const std::string& text,
                                           const std::string& layer, std::string& error);

/// Builds (or with extract_to set, extracts) and prints the timings per part. Returns the
/// process exit code: 0 ok, 1 a part failed, 2 bad arguments.
int RunCli(const Profile& profile, Source& source, const GameIdentity& game, const CliArgs& args);

} // namespace CompanionAssets
