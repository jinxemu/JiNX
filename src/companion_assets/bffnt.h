// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

// The game's Latin UI font (Font/Font_US.sbfarc: Normal_00.bffnt), a bitmap font of
// anti-aliased glyphs on BC4 sheets, converted to an outline TrueType font (bffnt.py): each
// glyph's coverage is traced at 50% with marching squares, simplified, and written as straight
// TrueType contours. The bytes are the Python's.

#pragma once

#include <array>
#include <functional>
#include <map>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "common/common_types.h"

namespace CompanionAssets::Bffnt {

inline constexpr const char* FontArchive = "Font/Font_US.sbfarc";
inline constexpr const char* FontFile = "Normal_00.bffnt";
inline constexpr const char* Family = "Wayfarer Game Font";

struct Font {
    explicit Font(std::vector<u8> data);

    /// Coverage (one byte per pixel, rows top to bottom) of sheet s, read shift_gobs GOBs
    /// (512 bytes) after the data offset.
    std::vector<u8> Sheet(int s, int shift_gobs) const;
    /// widths.get(i, default_width)
    std::array<int, 3> Width(int glyph) const;

    std::vector<u8> d;
    int height = 0, width = 0, ascent = 0, linefeed = 0;
    std::array<int, 3> default_width{}; // left, glyph width, advance
    int cw = 0, ch = 0, nsheets = 0, baseline = 0, fmt = 0, cpr = 0, cpc = 0, sw = 0, sh = 0;
    u32 sheet_size = 0, sheet_off = 0;
    bool has_tglp = false;
    std::map<int, std::array<int, 3>> widths;
    std::map<u32, int> cmap; // code -> glyph index
};

struct LayoutGuess {
    int shift;
    int y0;
    int mismatch;
};
/// find_layout: the GOB shift and the y of glyph row 0, from the width table.
LayoutGuess FindLayout(const Font& font, int pitch_x = 0);

using Point = std::pair<double, double>;
using Poly = std::vector<Point>;
/// Closed contours of cov >= iso by marching squares over pixel centers (y down).
std::vector<Poly> TraceCoverage(const std::vector<u8>& cov, int w, int h, int iso = 128);
/// Douglas-Peucker on a closed polygon.
Poly Simplify(const Poly& poly, double tol = 0.12);
double Area(const Poly& poly);

using IPoint = std::pair<int, int>;
using Contour = std::vector<IPoint>;
struct Glyph {
    int advance;
    std::vector<Contour> contours;
};
/// The TrueType font (glyph 0 = .notdef).
std::vector<u8> WriteTtf(const std::vector<Glyph>& glyphs, const std::map<u32, int>& cmap, int upm,
                         int ascent, int descent, const std::string& family,
                         const std::string& style = "Regular");

/// How a font is traced. The defaults are the Zelda UI font's.
struct ConvertOptions {
    /// The coverage (0-255) a glyph's edge is traced at. A font that bakes an outline into its
    /// glyphs (outline at about half coverage, fill at full) traced above the outline gives the
    /// clean letter.
    int iso = 128;
    /// Refuse a font whose sheets do not match its width table (the check is written against the
    /// Zelda font's cell grid).
    bool check_layout = true;
    /// Distance between the cells of a row in pixels; 0 = the sheet's width over the cells per row.
    int pitch_x = 0;
    /// A font that has only full-width forms (U+FF01 to U+FF5E, as Mario Kart 8's number fonts
    /// have) also gets the ASCII code of each, so plain digits work.
    bool fold_fullwidth = false;
    std::string family = Family;
};

/// The TTF of a BFFNT and its glyph count. parallel(n, fn) runs fn(0..n-1) (on workers).
std::pair<std::vector<u8>, int> Convert(
    std::vector<u8> bffnt, const std::function<void(const std::string&)>& log,
    const std::function<void(int, const std::function<void(int)>&)>& parallel,
    const ConvertOptions& options = {});

} // namespace CompanionAssets::Bffnt
