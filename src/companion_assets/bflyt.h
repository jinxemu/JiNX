// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

// BFLYT layouts (Switch, version 8): the parts the theme needs (bflyt.py). Materials with their
// black/white colors and texture names, every pane with its translation, size and scale, and the
// text boxes.

#pragma once

#include <array>
#include <map>
#include <span>
#include <string>
#include <vector>

#include "common/common_types.h"

namespace CompanionAssets::Bflyt {

using Rgba = std::array<int, 4>;

struct Material {
    std::string name;
    u32 flags = 0;
    Rgba black{};
    Rgba white{};
    std::vector<std::string> textures;
};

/// bflyt.Layout: the texture list (txl1) and the materials (mat1).
struct Layout {
    explicit Layout(std::span<const u8> data);

    /// The first material of that name, or nullptr.
    const Material* MaterialNamed(std::string_view name) const;

    u32 version = 0;
    std::vector<std::string> textures;
    std::vector<Material> materials;
};

/// A pane as bflyt.panes lists it. pos adds the translations of its parents.
struct Pane {
    std::string type; // "pan1", "pic1", ...
    std::string name;
    bool visible = false;
    int alpha = 0;
    std::array<double, 2> t{};
    std::array<double, 2> size{};
    std::array<double, 2> scale{};
    std::vector<std::string> path;
    std::array<double, 2> pos{};
};

/// Every pane of a layout, in file order.
std::vector<Pane> Panes(std::span<const u8> data);

/// A text pane as bflyt.text_boxes has it (the fields the theme reads).
struct TextBox {
    int material = 0;
    int font = 0;
    std::array<int, 2> position{}; // pane origin codes: 0 center, 1 left or top, 2 right or bottom
    double tilt = 0;
    Rgba top{};
    Rgba bottom{};
    std::array<double, 2> font_size{};
    double char_space = 0;
    double line_space = 0;
};

/// The text panes by name (a later pane of the same name wins, as in the Python dict).
std::map<std::string, TextBox, std::less<>> TextBoxes(std::span<const u8> data);

/// data[a:b].split(b"\0")[0].decode("ascii", "replace"), a clipped to the data.
std::string AsciiName(std::span<const u8> data, std::size_t offset, std::size_t length);

} // namespace CompanionAssets::Bflyt
