// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <cstdio>
#include <regex>
#include <system_error>

#include "companion_assets/builder.h"
#include "companion_assets/pyjson.h"
#include "companion_assets/theme_kit.h"

namespace CompanionAssets::ThemeKit {

// ---------------------------------------------------------------------------------------------
// Pictures (theme.py helpers, the same integer arithmetic)

std::string HexColor(const Rgba& c) {
    char s[16];
    if (c[3] == 255) {
        std::snprintf(s, sizeof(s), "#%02x%02x%02x", c[0], c[1], c[2]);
    } else {
        std::snprintf(s, sizeof(s), "#%02x%02x%02x%02x", c[3], c[0], c[1], c[2]);
    }
    return s;
}

/// out = black + (white - black) * texel / 255, per channel (RGBA).
Image Tint(const Image& img, const Rgba& black, const Rgba& white) {
    std::array<std::array<u8, 256>, 4> luts{};
    for (int ch = 0; ch < 4; ++ch) {
        const int b = black[static_cast<std::size_t>(ch)], w = white[static_cast<std::size_t>(ch)];
        for (int v = 0; v < 256; ++v) {
            const long long x = FloorDiv(static_cast<long long>(b) * 255 + (w - b) * v + 127, 255);
            luts[static_cast<std::size_t>(ch)][static_cast<std::size_t>(v)] =
                static_cast<u8>(std::clamp<long long>(x, 0, 255));
        }
    }
    Image out(img.w, img.h);
    for (std::size_t i = 0; i < img.data.size(); ++i) {
        out.data[i] = luts[i % 4][img.data[i]];
    }
    return out;
}

/// Alpha-composites src onto dst at (x, y).
void Over(Image& dst, const Image& src, int x, int y) {
    for (int yy = 0; yy < src.h; ++yy) {
        const int dy = y + yy;
        if (dy < 0 || dy >= dst.h) {
            continue;
        }
        for (int xx = 0; xx < src.w; ++xx) {
            const int dx = x + xx;
            if (dx < 0 || dx >= dst.w) {
                continue;
            }
            const u8* s = src.data.data() + (static_cast<std::size_t>(yy) * src.w + xx) * 4;
            const int a = s[3];
            if (!a) {
                continue;
            }
            u8* d = dst.data.data() + (static_cast<std::size_t>(dy) * dst.w + dx) * 4;
            if (a == 255) {
                std::copy(s, s + 4, d);
                continue;
            }
            const int da = d[3];
            const int oa = a + da * (255 - a) / 255;
            for (int k = 0; k < 3; ++k) {
                d[k] = static_cast<u8>(
                    std::min(255, (s[k] * a + d[k] * da * (255 - a) / 255) / std::max(1, oa)));
            }
            d[3] = static_cast<u8>(oa);
        }
    }
}

Image FlipH(const Image& img) {
    Image out(img.w, img.h);
    for (int y = 0; y < img.h; ++y) {
        for (int x = 0; x < img.w; ++x) {
            std::copy(img.Row(y) + static_cast<std::size_t>(img.w - 1 - x) * 4,
                      img.Row(y) + static_cast<std::size_t>(img.w - x) * 4,
                      out.Row(y) + static_cast<std::size_t>(x) * 4);
        }
    }
    return out;
}

Image FlipV(const Image& img) {
    Image out(img.w, img.h);
    for (int y = 0; y < img.h; ++y) {
        std::copy(img.Row(img.h - 1 - y),
                  img.Row(img.h - 1 - y) + static_cast<std::size_t>(img.w) * 4, out.Row(y));
    }
    return out;
}

/// One quarter of an icon (quarter 1 top right, 2 bottom right, 3 bottom left, 4 top left),
/// reaching `overlap` pixels past the middle lines.
Image Quadrant(const Image& img, int k, int overlap) {
    Image out(img.w, img.h);
    const long long s = static_cast<long long>(img.w) * 4;
    const int hx = img.w / 2, hy = img.h / 2;
    const bool right = k == 1 || k == 2;
    const bool top = k == 1 || k == 4;
    const long long x0 = right ? hx - overlap : 0, x1 = right ? img.w : hx + overlap;
    const long long y0 = top ? 0 : hy - overlap, y1 = top ? hy + overlap : img.h;
    for (long long y = y0; y < y1; ++y) {
        // out.data[a:b] = img.data[a:b] (Python slice bounds; same length on both sides)
        const auto [a, b] = PySlice(y * s + x0 * 4, y * s + x1 * 4, img.data.size());
        std::copy(img.data.begin() + static_cast<std::ptrdiff_t>(a),
                  img.data.begin() + static_cast<std::ptrdiff_t>(b),
                  out.data.begin() + static_cast<std::ptrdiff_t>(a));
    }
    return out;
}

/// The icon cropped to its visible part.
Image Trimmed(const Image& img, int min_alpha) {
    std::vector<int> xs, ys;
    for (int x = 0; x < img.w; ++x) {
        int m = 0;
        for (int y = 0; y < img.h; ++y) {
            m = std::max<int>(m, img.Row(y)[x * 4 + 3]);
        }
        if (m >= min_alpha) {
            xs.push_back(x);
        }
    }
    for (int y = 0; y < img.h; ++y) {
        int m = 0;
        for (int x = 0; x < img.w; ++x) {
            m = std::max<int>(m, img.Row(y)[x * 4 + 3]);
        }
        if (m >= min_alpha) {
            ys.push_back(y);
        }
    }
    if (xs.empty() || ys.empty()) {
        return img;
    }
    return Crop(img, xs.front(), ys.front(), xs.back() - xs.front() + 1,
                ys.back() - ys.front() + 1);
}

/// The icon's shape in a neutral grey, for a quarter that is missing.
Image Greyed(const Image& img) {
    Image out(img.w, img.h);
    for (std::size_t i = 0; i < img.data.size(); i += 4) {
        const int a = img.data[i + 3];
        if (a) {
            out.data[i] = out.data[i + 1] = out.data[i + 2] = 112;
            out.data[i + 3] = static_cast<u8>(static_cast<int>(a * 0.7));
        }
    }
    return out;
}

/// Drops the corner texture's empty outer margin (top rows, left columns).
Image TrimOuter(const Image& corner, int min_alpha) {
    const auto alpha = [&](int x, int y) { return corner.Row(y)[x * 4 + 3]; };
    int top = 0;
    while (top < corner.h - 1) {
        int m = 0;
        for (int x = 0; x < corner.w; ++x) {
            m = std::max<int>(m, alpha(x, top));
        }
        if (m >= min_alpha) {
            break;
        }
        ++top;
    }
    int left = 0;
    while (left < corner.w - 1) {
        int m = 0;
        for (int y = 0; y < corner.h; ++y) {
            m = std::max<int>(m, alpha(left, y));
        }
        if (m >= min_alpha) {
            break;
        }
        ++left;
    }
    if (top || left) {
        return Crop(corner, left, top, corner.w - left, corner.h - top);
    }
    return corner;
}


/// A 9-slice image the way the game's one-frame windows are drawn: the top-left corner texture
/// mirrored to the four corners, its inner edge stretched along the sides, the content color in
/// the middle.
Window9 MakeWindow(std::optional<Image> corner, const std::optional<Rgba>& fill, int inner) {
    if (corner) {
        corner = TrimOuter(*corner);
    }
    const int cw = corner ? corner->w : 8;
    const int ch = corner ? corner->h : 8;
    if (inner < 0) {
        throw PyError("negative count");
    }
    const int W = 2 * cw + inner, H = 2 * ch + inner;
    Image out(W, H);
    if (fill && (*fill)[3]) {
        const int x0 = corner ? cw : 0, y0 = corner ? ch : 0;
        for (int y = y0; y < H - y0; ++y) {
            for (int x = x0; x < W - x0; ++x) {
                u8* d = out.Row(y) + static_cast<std::size_t>(x) * 4;
                for (int k = 0; k < 4; ++k) {
                    d[k] = static_cast<u8>((*fill)[static_cast<std::size_t>(k)]);
                }
            }
        }
    }
    if (corner) {
        const Image& lt = *corner;
        const Image rt = FlipH(lt);
        const Image lb = FlipV(lt);
        const Image rb = FlipH(lb);
        // sides: the corner's last column / row, stretched
        Image top(inner, ch);
        Image left(cw, inner);
        for (int y = 0; y < ch; ++y) {
            const u8* p = lt.Row(y) + static_cast<std::size_t>(cw - 1) * 4;
            for (int x = 0; x < inner; ++x) {
                std::copy(p, p + 4, top.Row(y) + static_cast<std::size_t>(x) * 4);
            }
        }
        for (int y = 0; y < inner; ++y) {
            std::copy(lt.Row(ch - 1), lt.Row(ch - 1) + static_cast<std::size_t>(cw) * 4,
                      left.Row(y));
        }
        Over(out, lt, 0, 0);
        Over(out, rt, W - cw, 0);
        Over(out, lb, 0, H - ch);
        Over(out, rb, W - cw, H - ch);
        Over(out, top, cw, 0);
        Over(out, FlipV(top), cw, H - ch);
        Over(out, left, 0, ch);
        Over(out, FlipH(left), W - cw, ch);
    }
    return {std::move(out), {cw, ch, cw, ch}};
}

Image Scaled(const Image& img, double f) {
    return Resize(img, static_cast<int>(std::max<long long>(1, PyRoundInt(img.w * f))),
                  static_cast<int>(std::max<long long>(1, PyRoundInt(img.h * f))));
}

/// A map marker the way its layout stacks it: the soft shadow under the picture, both centered.
Image PinArt(const Image& icon, const std::optional<Image>& shadow, double icon_px,
             double shadow_px, double cap) {
    if (icon_px == 0) {
        throw PyError("float division by zero");
    }
    const double k = icon.w / icon_px;
    long long side = icon.w;
    if (shadow) {
        side = std::max<long long>(icon.w,
                                   std::min(PyRoundInt(shadow_px * k), PyRoundInt(icon.w * cap)));
    }
    Image out(static_cast<int>(side), static_cast<int>(side));
    if (shadow) {
        const long long sw = std::max<long long>(1, PyRoundInt(shadow_px * k));
        const Image sh =
            sw != shadow->w ? Resize(*shadow, static_cast<int>(sw), static_cast<int>(sw)) : *shadow;
        Over(out, sh, static_cast<int>(FloorDiv(side - sh.w, 2)),
             static_cast<int>(FloorDiv(side - sh.h, 2)));
    }
    Over(out, icon, static_cast<int>(FloorDiv(side - icon.w, 2)),
         static_cast<int>(FloorDiv(side - icon.h, 2)));
    return out;
}

/// The texture a TexPattern animation shows at a frame: its last key at or before it.
std::optional<std::string> Stepped(Pattern pattern, double frame) {
    std::sort(pattern.begin(), pattern.end());
    std::optional<std::string> best;
    for (const auto& [f, name] : pattern) {
        if (f <= frame) {
            best = name;
        }
    }
    return best;
}

// _pane: the nth pane of that name (a copy: the panes are small)
Bflyt::Pane FindPane(const std::vector<Bflyt::Pane>& panes, std::string_view name, int nth) {
    int n = 0;
    for (const auto& p : panes) {
        if (p.name == name && n++ == nth) {
            return p;
        }
    }
    throw PyError("list index out of range");
}

Json R1(double v) {
    return Json(PyRound(v, 1));
}

// where a pane is in a tile: center, size and top-left (y down from the tile's corner)

std::vector<std::string> CheckTheme(const std::filesystem::path& out) {
    const auto d = out / "theme";
    const Json doc = ReadJsonFile(d / "theme.json");
    if (!doc.is_object()) {
        return {"theme/theme.json: missing or not JSON"};
    }
    std::vector<std::string> probs;
    if (!doc.contains("version") || doc["version"] != 1) {
        probs.push_back("theme.json: version is not 1");
    }
    for (const auto& p : doc.value("problems", Json::array())) {
        probs.push_back("theme.json: build problem: " +
                        (p.is_string() ? p.get<std::string>() : p.dump()));
    }
    static const std::regex hex{"^#(?:[0-9a-f]{6}|[0-9a-f]{8})$"};
    const Json colors = doc.value("colors", Json::object());
    for (const auto& [k, v] : colors.items()) {
        if (!v.is_string() || !std::regex_search(v.get<std::string>(), hex)) {
            probs.push_back("theme.json: color " + k + " = " + v.dump());
        }
    }
    const Json images = doc.value("images", Json::object());
    bool fx = false;
    for (const auto& [k, v] : images.items()) {
        fx = fx || k.starts_with("tileFx_");
        const auto file = v.is_object() ? v.value("file", "") : std::string{};
        const auto data = ReadHostFile(d / file);
        const auto size = data ? PngSize(*data) : std::nullopt;
        if (!size) {
            probs.push_back("theme image " + k + ": not a readable PNG");
            continue;
        }
        const auto img = DecodePng(*data);
        if (img && IsBlank(*img) && !(v.is_object() && v.value("blank", false))) {
            probs.push_back("theme image " + k + ": fully transparent");
        }
        const Json sl = v.value("slice", Json(nullptr));
        if (sl.is_array() && sl.size() == 4 &&
            (JsonInt(sl[0]) + JsonInt(sl[2]) > size->first ||
             JsonInt(sl[1]) + JsonInt(sl[3]) > size->second)) {
            probs.push_back("theme image " + k + ": slice [" + Int(JsonInt(sl[0])) + ", " +
                            Int(JsonInt(sl[1])) + ", " + Int(JsonInt(sl[2])) + ", " +
                            Int(JsonInt(sl[3])) + "] larger than " + Int(size->first) + "x" +
                            Int(size->second));
        }
    }
    if (fx && !(doc.contains("tileLayout") && doc.contains("descLayout"))) {
        probs.push_back("theme.json: tile art without tileLayout / descLayout");
    }
    std::error_code ec;
    const Json fonts = doc.value("fonts", Json::object());
    for (const auto& [k, v] : fonts.items()) {
        const auto file = v.is_object() ? v.value("file", "") : std::string{};
        if (file.empty() || !std::filesystem::is_regular_file(d / file, ec)) {
            probs.push_back("theme font " + k + ": file missing");
        }
    }
    return probs;
}

} // namespace CompanionAssets::ThemeKit
