// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

// The pane tree of a BFLYT with real parents and absolute geometry (totk/layout.py). A pas1 ..
// pae1 block holds the children of the current pane, and after its pae1 the pane that owned the
// block is the current one again (a pane can own several blocks: TotK's tile PaIconBtn_01 has one
// for N_ParamInvalid_00 and, after an ali1 tag, a second). Bflyt::Panes keeps the last child as
// current instead, which gives the wrong parents for such a layout.

#pragma once

#include <array>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "common/common_types.h"

namespace CompanionAssets::Totk::Layout {

struct Pane {
    std::string name;
    std::string type;
    bool visible = false;
    int alpha = 0;
    std::array<double, 2> t{};
    std::array<double, 2> size{};
    std::array<double, 2> scale{};
    std::array<int, 2> origin{}; // horizontal, vertical: 0 center, 1 left / top, 2 right / bottom
    int parent = -1;
    double x = 0, y = 0;   // the center in layout units (y up), every parent's scale applied
    double sx = 1, sy = 1; // the scale with the parents'
    double w = 0, h = 0;   // the drawn size
};

/// The panes in file order (layout.tree). Throws FormatError("not BFLYT").
std::vector<Pane> Tree(std::span<const u8> data);
/// The nth pane of that name (layout.find); throws "list index out of range".
Pane Find(const std::vector<Pane>& panes, std::string_view name, int nth = 0);
/// (cx, cy, w, h) of a pane: the center, unless the origin names an edge (layout.box).
std::array<double, 4> Box(const Pane& p);

} // namespace CompanionAssets::Totk::Layout
