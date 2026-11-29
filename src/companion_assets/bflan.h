// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

// BFLAN layout animations (bflan.py): material color curves (FLMC) and texture patterns (FLTP).
// The game switches map icon states with "_Color" animations whose frames are the states, and a
// picture's texture with "_TexPattern" animations.

#pragma once

#include <array>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "common/common_types.h"

namespace CompanionAssets::Bflan {

struct Key {
    double frame;
    double value;
    double slope;
};
using Curve = std::vector<Key>;
/// FLMC targets: 0-3 black RGBA, 4-7 white RGBA.
using MaterialCurves = std::map<int, Curve>;

/// {material name: {target: keys}} from the FLMC tags of every pai1.
std::map<std::string, MaterialCurves, std::less<>> ReadMaterialCurves(std::span<const u8> data);

/// The value of a curve at a frame (a key at the frame wins, else linear), nullopt for none.
std::optional<double> Sample(const Curve* keys, double frame);

/// The white color of a material at a frame, from base where there is no curve.
std::array<int, 4> WhiteAt(const std::map<std::string, MaterialCurves, std::less<>>& curves,
                           std::string_view material, double frame, std::array<int, 4> base);

/// {pane name: [(frame, texture name), ...]} from the FLTP tags of the first pai1.
std::map<std::string, std::vector<std::pair<double, std::string>>, std::less<>> TexturePattern(
    std::span<const u8> data);

} // namespace CompanionAssets::Bflan
