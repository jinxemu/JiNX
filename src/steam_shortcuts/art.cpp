// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#ifdef __linux__
#include <unistd.h>
#endif

// Both libraries are compiled into this file only, with internal linkage.
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#endif
#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include <stb_truetype.h>
#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#include <stb_image.h>
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

#include "companion_assets/image.h"
#include "companion_assets/png.h"
#include "steam_shortcuts/art.h"

namespace Jinx::SteamShortcuts {

namespace {

namespace fs = std::filesystem;
using CompanionAssets::Image;

// Bump when the look changes, so every game's art is made again.
constexpr int ArtVersion = 1;
constexpr int PngLevel = 6;
constexpr const char* ShippedFont = "NotoSansCJKjp-Bold-Subset.otf";

struct Rgb {
    int r, g, b;
};

// ---- hashing (FNV-1a 64) ----

class Hasher {
public:
    void Add(const void* data, std::size_t size) {
        const auto* p = static_cast<const std::uint8_t*>(data);
        for (std::size_t i = 0; i < size; ++i) {
            h = (h ^ p[i]) * 0x100000001b3ULL;
        }
    }
    void Add(std::string_view s) {
        AddU64(s.size());
        Add(s.data(), s.size());
    }
    void AddU64(std::uint64_t v) {
        std::array<std::uint8_t, 8> b{};
        for (int i = 0; i < 8; ++i) {
            b[i] = static_cast<std::uint8_t>(v >> (8 * i));
        }
        Add(b.data(), b.size());
    }
    std::uint64_t Value() const {
        return h;
    }
    std::string Hex() const {
        static constexpr char digits[] = "0123456789abcdef";
        std::string s(16, '0');
        for (int i = 0; i < 16; ++i) {
            s[15 - i] = digits[(h >> (4 * i)) & 0xF];
        }
        return s;
    }

private:
    std::uint64_t h = 0xcbf29ce484222325ULL;
};

std::optional<std::vector<std::uint8_t>> ReadFile(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return std::nullopt;
    }
    std::vector<std::uint8_t> data((std::istreambuf_iterator<char>(in)),
                                   std::istreambuf_iterator<char>());
    if (in.bad()) {
        return std::nullopt;
    }
    return data;
}

// ---- fonts ----

struct Font {
    std::vector<std::uint8_t> data;
    stbtt_fontinfo info{};
};

struct FontSet {
    std::vector<std::unique_ptr<Font>> fonts;
    std::uint64_t hash = 0;
};

// Fonts are read once per process; the shipped one is 4 MB.
std::shared_ptr<const FontSet> LoadFonts(const std::vector<fs::path>& paths) {
    static std::mutex mutex;
    static std::map<std::vector<std::string>, std::shared_ptr<const FontSet>> cache;

    std::vector<std::string> key;
    for (const auto& p : paths) {
        key.push_back(p.string());
    }
    std::scoped_lock lock{mutex};
    if (const auto it = cache.find(key); it != cache.end()) {
        return it->second;
    }
    auto set = std::make_shared<FontSet>();
    Hasher hasher;
    for (const auto& p : paths) {
        auto data = ReadFile(p);
        if (!data || data->empty()) {
            continue;
        }
        auto font = std::make_unique<Font>();
        font->data = std::move(*data);
        const int offset = stbtt_GetFontOffsetForIndex(font->data.data(), 0);
        if (offset < 0 || !stbtt_InitFont(&font->info, font->data.data(), offset)) {
            continue;
        }
        // The bytes, not the path: the same font anywhere gives the same art.
        hasher.Add(font->data.data(), font->data.size());
        set->fonts.push_back(std::move(font));
    }
    set->hash = hasher.Value();
    if (set->fonts.empty()) {
        return nullptr;
    }
    cache.emplace(std::move(key), set);
    return set;
}

// ---- text ----

struct Cell {
    char32_t cp = 0;
    const Font* font = nullptr;
    int glyph = 0;
    bool space = false;
    bool break_before = false;  // a line may start here
    bool forced_before = false; // a subtitle starts here ("Zelda: Tears ...")
    bool wide_space = false;    // U+3000, which Japanese titles put before the subtitle
    float adv = 0.0f;
    float kern = 0.0f; // against the cell before, when both use the same font
};

using Line = std::vector<Cell>;

struct TextBlock {
    int px = 0;
    std::vector<Line> lines;
    bool fits = true; // false: shrunk to the smallest size and cut with an ellipsis
};

std::u32string DecodeUtf8(std::string_view s) {
    std::u32string out;
    std::size_t i = 0;
    while (i < s.size()) {
        const auto c = static_cast<unsigned char>(s[i]);
        int n = 0;
        char32_t cp = 0;
        if (c < 0x80) {
            cp = c;
        } else if ((c & 0xE0) == 0xC0) {
            n = 1;
            cp = c & 0x1F;
        } else if ((c & 0xF0) == 0xE0) {
            n = 2;
            cp = c & 0x0F;
        } else if ((c & 0xF8) == 0xF0) {
            n = 3;
            cp = c & 0x07;
        } else {
            ++i;
            continue;
        }
        bool ok = true;
        for (int k = 1; k <= n; ++k) {
            if (i + k >= s.size() || (static_cast<unsigned char>(s[i + k]) & 0xC0) != 0x80) {
                ok = false;
                break;
            }
            cp = (cp << 6) | (static_cast<unsigned char>(s[i + k]) & 0x3F);
        }
        i += ok ? n + 1 : 1;
        if (ok) {
            out.push_back(cp);
        }
    }
    return out;
}

bool IsSpace(char32_t cp) {
    return cp == U' ' || cp == U'\t' || cp == U'\n' || cp == U'\r' || cp == 0xA0 ||
           cp == 0x3000;
}

// Scripts written without spaces: a line may break between any two of their characters.
bool IsCjk(char32_t cp) {
    return (cp >= 0x2E80 && cp <= 0x303F) || (cp >= 0x3040 && cp <= 0x30FF) ||
           (cp >= 0x31F0 && cp <= 0x31FF) || (cp >= 0x3400 && cp <= 0x4DBF) ||
           (cp >= 0x4E00 && cp <= 0x9FFF) || (cp >= 0xF900 && cp <= 0xFAFF) ||
           (cp >= 0xFF00 && cp <= 0xFF60) || (cp >= 0x20000 && cp <= 0x3FFFF);
}

// Katakana words are loanwords: like Latin words, they are not broken.
bool IsKatakana(char32_t cp) {
    return (cp >= 0x30A0 && cp <= 0x30FF) || (cp >= 0x31F0 && cp <= 0x31FF) ||
           (cp >= 0xFF66 && cp <= 0xFF9F);
}

// Kinsoku: characters that never start a line, and ones that never end one.
bool NoBreakBefore(char32_t cp) {
    static constexpr std::u32string_view chars =
        U"、。，．・：；？！ー」』）】〕〉》｝］〙〗ゝゞヽヾぁぃぅぇぉっゃゅょゎァィゥェォッャュョヮヵヶ"
        U"～…‥）,.:;!?)]}";
    return chars.find(cp) != std::u32string_view::npos;
}

bool NoBreakAfter(char32_t cp) {
    static constexpr std::u32string_view chars = U"「『（【〔〈《｛［〘〖(［[{";
    return chars.find(cp) != std::u32string_view::npos;
}

bool IsJoiner(char32_t cp) {
    static constexpr std::u32string_view chars = U"+&~-/\u00D7\u2013\u2014\u00B7";
    return chars.find(cp) != std::u32string_view::npos;
}

Cell MakeCell(const FontSet& fonts, char32_t cp) {
    Cell cell;
    cell.cp = cp;
    cell.space = IsSpace(cp);
    const char32_t look = cell.space ? U' ' : cp;
    for (const auto& f : fonts.fonts) {
        const int g = stbtt_FindGlyphIndex(&f->info, static_cast<int>(look));
        if (g != 0) {
            cell.font = f.get();
            cell.glyph = g;
            break;
        }
    }
    return cell;
}

// Cells of a title: spaces collapsed, characters no font has dropped (never a box).
std::vector<Cell> MakeCells(const FontSet& fonts, std::string_view title) {
    std::vector<Cell> cells;
    for (const char32_t cp : DecodeUtf8(title)) {
        if (cp < 0x20 && !IsSpace(cp)) {
            continue;
        }
        Cell cell = MakeCell(fonts, cp);
        if (cell.space) {
            cell.wide_space = cp == 0x3000;
            if (cells.empty()) {
                continue;
            }
            if (cells.back().space) {
                cells.back().wide_space |= cell.wide_space;
                continue;
            }
            cell.cp = U' ';
        }
        if (cell.font == nullptr) {
            continue;
        }
        cells.push_back(cell);
    }
    while (!cells.empty() && cells.back().space) {
        cells.pop_back();
    }
    for (std::size_t i = 1; i < cells.size(); ++i) {
        const Cell& prev = cells[i - 1];
        Cell& cur = cells[i];
        if (cur.space) {
            continue;
        }
        if (prev.space) {
            // A lone joiner ("Mario + Rabbids", "Torna ~ The") stays with both neighbors.
            auto lone_joiner = [&](std::size_t k) {
                return k < cells.size() && IsJoiner(cells[k].cp) &&
                       (k == 0 || cells[k - 1].space) &&
                       (k + 1 >= cells.size() || cells[k + 1].space);
            };
            cur.break_before = !lone_joiner(i) && !(i >= 2 && lone_joiner(i - 2));
            // "Title: Subtitle" starts the subtitle on its own line
            if ((i >= 2 && cells[i - 2].cp == U':') || prev.wide_space) {
                cur.forced_before = true;
            }
        } else if ((IsCjk(prev.cp) || IsCjk(cur.cp)) && !NoBreakBefore(cur.cp) &&
                   !NoBreakAfter(prev.cp) && !(IsKatakana(prev.cp) && IsKatakana(cur.cp))) {
            cur.break_before = true;
        }
        if (prev.cp == 0xFF1A || prev.cp == 0xFF5E) { // full-width colon, wave dash
            cur.break_before = true;
            cur.forced_before = true;
        }
    }
    return cells;
}

float Scale(const Font& font, int px) {
    return stbtt_ScaleForMappingEmToPixels(&font.info, static_cast<float>(px));
}

void SetSize(std::vector<Cell>& cells, int px) {
    for (std::size_t i = 0; i < cells.size(); ++i) {
        Cell& c = cells[i];
        const float scale = Scale(*c.font, px);
        int advance = 0, lsb = 0;
        stbtt_GetGlyphHMetrics(&c.font->info, c.glyph, &advance, &lsb);
        c.adv = static_cast<float>(advance) * scale;
        c.kern = 0.0f;
        if (i > 0 && cells[i - 1].font == c.font && !c.space && !cells[i - 1].space) {
            c.kern = static_cast<float>(
                         stbtt_GetGlyphKernAdvance(&c.font->info, cells[i - 1].glyph, c.glyph)) *
                     scale;
        }
    }
}

float LineWidth(const Line& line) {
    float w = 0.0f;
    for (std::size_t i = 0; i < line.size(); ++i) {
        w += line[i].adv + (i > 0 ? line[i].kern : 0.0f);
    }
    return w;
}

Line Trimmed(const std::vector<Cell>& cells, std::size_t begin, std::size_t end) {
    while (begin < end && cells[begin].space) {
        ++begin;
    }
    while (end > begin && cells[end - 1].space) {
        --end;
    }
    return Line(cells.begin() + static_cast<std::ptrdiff_t>(begin),
                cells.begin() + static_cast<std::ptrdiff_t>(end));
}

// Greedy wrap. nullopt when a word is wider than max_w and char_break is off.
std::optional<std::vector<Line>> Wrap(const std::vector<Cell>& cells, float max_w,
                                      bool char_break) {
    std::vector<Line> lines;
    std::size_t i = 0;
    while (i < cells.size()) {
        while (i < cells.size() && cells[i].space) {
            ++i;
        }
        if (i >= cells.size()) {
            break;
        }
        const std::size_t start = i;
        std::size_t last_break = start;
        float width = 0.0f;
        std::size_t j = start;
        std::size_t end = cells.size();
        for (; j < cells.size(); ++j) {
            const Cell& c = cells[j];
            if (j > start && c.break_before) {
                last_break = j;
            }
            const float w = width + c.adv + (j > start ? c.kern : 0.0f);
            if (!c.space && w > max_w && j > start) {
                if (last_break > start) {
                    end = last_break;
                } else if (char_break) {
                    end = j;
                } else {
                    return std::nullopt;
                }
                break;
            }
            width = w;
        }
        if (j >= cells.size()) {
            end = cells.size();
        }
        Line line = Trimmed(cells, start, end);
        if (!char_break && LineWidth(line) > max_w) {
            return std::nullopt;
        }
        lines.push_back(std::move(line));
        i = end;
    }
    return lines;
}

struct TextBox {
    int max_w;
    int max_h;
    int max_lines;
    int px_max;
    int px_min;
};

int LineHeight(int px) {
    return (px * 5 + 2) / 4;
}

// Balanced lines: the narrowest width that still needs no more lines than max_w does.
std::optional<std::vector<Line>> Balanced(const std::vector<Cell>& cells, int max_w) {
    const auto lines = Wrap(cells, static_cast<float>(max_w), false);
    if (!lines) {
        return std::nullopt;
    }
    int lo = 1, hi = max_w;
    while (lo < hi) {
        const int mid = (lo + hi) / 2;
        const auto trial = Wrap(cells, static_cast<float>(mid), false);
        if (trial && trial->size() <= lines->size()) {
            hi = mid;
        } else {
            lo = mid + 1;
        }
    }
    return Wrap(cells, static_cast<float>(hi), false);
}

// The lines at size px, or nullopt when they do not fit the box. forced: every subtitle
// starts a new line, and each part is balanced on its own.
std::optional<std::vector<Line>> FitAt(std::vector<Cell>& cells, const TextBox& box, int px,
                                       bool forced) {
    SetSize(cells, px);
    std::vector<Line> lines;
    std::size_t begin = 0;
    for (std::size_t i = 1; i <= cells.size(); ++i) {
        if (i < cells.size() && !(forced && cells[i].forced_before)) {
            continue;
        }
        const std::vector<Cell> part(cells.begin() + static_cast<std::ptrdiff_t>(begin),
                                     cells.begin() + static_cast<std::ptrdiff_t>(i));
        auto part_lines = Balanced(part, box.max_w);
        if (!part_lines) {
            return std::nullopt;
        }
        lines.insert(lines.end(), part_lines->begin(), part_lines->end());
        begin = i;
    }
    if (lines.empty() || static_cast<int>(lines.size()) > box.max_lines ||
        static_cast<int>(lines.size()) * LineHeight(px) > box.max_h) {
        return std::nullopt;
    }
    return lines;
}

// Largest size whose lines fit. A subtitle on its own line wins unless that costs more than
// 15% of the size. At the smallest size, long words break anywhere and the last line ends in
// an ellipsis.
TextBlock FitText(const FontSet& fonts, std::vector<Cell> cells, const TextBox& box) {
    std::optional<TextBlock> best_any;
    std::optional<TextBlock> best_forced;
    const bool has_forced =
        std::any_of(cells.begin(), cells.end(), [](const Cell& c) { return c.forced_before; });
    for (int px = box.px_max; px >= box.px_min; px -= 2) {
        if (has_forced && !best_forced) {
            if (auto lines = FitAt(cells, box, px, true)) {
                best_forced = TextBlock{px, std::move(*lines)};
            }
        }
        if (!best_any) {
            if (auto lines = FitAt(cells, box, px, false)) {
                best_any = TextBlock{px, std::move(*lines)};
            }
        }
        if (best_any && (!has_forced || best_forced || px * 100 < best_any->px * 85)) {
            break;
        }
    }
    if (best_forced && (!best_any || best_forced->px * 100 >= best_any->px * 85)) {
        return *best_forced;
    }
    if (best_any) {
        return *best_any;
    }

    TextBlock block{box.px_min, {}, false};
    SetSize(cells, block.px);
    block.lines = *Wrap(cells, static_cast<float>(box.max_w), true);
    block.fits = false;
    const auto max_lines =
        static_cast<std::size_t>(std::max(1, std::min(box.max_lines, box.max_h /
                                                                         LineHeight(block.px))));
    if (block.lines.size() > max_lines) {
        block.lines.resize(max_lines);
        Line& last = block.lines.back();
        const Cell ellipsis = MakeCell(fonts, U'…');
        for (;;) {
            while (!last.empty() && last.back().space) {
                last.pop_back();
            }
            Line trial = last;
            if (ellipsis.font != nullptr) {
                trial.push_back(ellipsis);
            }
            SetSize(trial, block.px);
            if (LineWidth(trial) <= static_cast<float>(box.max_w) || last.size() <= 1) {
                last = std::move(trial);
                break;
            }
            last.pop_back();
        }
    }
    return block;
}

// One-channel coverage.
struct Mask {
    Mask() = default;
    Mask(int w_, int h_) : w{w_}, h{h_}, a(static_cast<std::size_t>(w_) * h_) {}
    std::uint8_t& At(int x, int y) {
        return a[static_cast<std::size_t>(y) * w + x];
    }
    const std::uint8_t& At(int x, int y) const {
        return a[static_cast<std::size_t>(y) * w + x];
    }
    int w = 0;
    int h = 0;
    std::vector<std::uint8_t> a;
};

Mask CropToInk(const Mask& m) {
    int x0 = m.w, y0 = m.h, x1 = -1, y1 = -1;
    for (int y = 0; y < m.h; ++y) {
        for (int x = 0; x < m.w; ++x) {
            if (m.At(x, y) != 0) {
                x0 = std::min(x0, x);
                x1 = std::max(x1, x);
                y0 = std::min(y0, y);
                y1 = std::max(y1, y);
            }
        }
    }
    if (x1 < 0) {
        return {};
    }
    Mask out(x1 - x0 + 1, y1 - y0 + 1);
    for (int y = 0; y < out.h; ++y) {
        std::memcpy(&out.At(0, y), &m.At(x0, y0 + y), static_cast<std::size_t>(out.w));
    }
    return out;
}

// The block's ink, cropped; lines centered or left-aligned.
Mask RenderText(const TextBlock& block, bool center) {
    const Font& primary = *block.lines.front().front().font;
    int ascent = 0, descent = 0, gap = 0;
    if (!stbtt_GetFontVMetricsOS2(&primary.info, &ascent, &descent, &gap)) {
        stbtt_GetFontVMetrics(&primary.info, &ascent, &descent, &gap);
    }
    const float scale0 = Scale(primary, block.px);
    const float asc = static_cast<float>(ascent) * scale0;
    const float desc = static_cast<float>(-descent) * scale0;
    const int line_h = LineHeight(block.px);
    float max_w = 0.0f;
    for (const auto& line : block.lines) {
        max_w = std::max(max_w, LineWidth(line));
    }
    const int pad = block.px / 4 + 4;
    const int n = static_cast<int>(block.lines.size());
    Mask mask(static_cast<int>(std::ceil(max_w)) + 2 * pad,
              static_cast<int>(std::ceil(asc + desc)) + (n - 1) * line_h + 2 * pad);
    std::vector<unsigned char> buf;
    for (int i = 0; i < n; ++i) {
        const Line& line = block.lines[static_cast<std::size_t>(i)];
        const int baseline = pad + static_cast<int>(std::lround(asc)) + i * line_h;
        float pen = static_cast<float>(pad) + (center ? (max_w - LineWidth(line)) / 2.0f : 0.0f);
        for (std::size_t k = 0; k < line.size(); ++k) {
            const Cell& c = line[k];
            if (k > 0) {
                pen += c.kern;
            }
            if (!c.space) {
                const float scale = Scale(*c.font, block.px);
                const float ix = std::floor(pen);
                const float fx = pen - ix;
                int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
                stbtt_GetGlyphBitmapBoxSubpixel(&c.font->info, c.glyph, scale, scale, fx, 0.0f,
                                                &x0, &y0, &x1, &y1);
                const int gw = x1 - x0, gh = y1 - y0;
                if (gw > 0 && gh > 0) {
                    buf.assign(static_cast<std::size_t>(gw) * gh, 0);
                    stbtt_MakeGlyphBitmapSubpixel(&c.font->info, buf.data(), gw, gh, gw, scale,
                                                  scale, fx, 0.0f, c.glyph);
                    const int ox = static_cast<int>(ix) + x0, oy = baseline + y0;
                    for (int y = 0; y < gh; ++y) {
                        const int my = oy + y;
                        if (my < 0 || my >= mask.h) {
                            continue;
                        }
                        for (int x = 0; x < gw; ++x) {
                            const int mx = ox + x;
                            if (mx < 0 || mx >= mask.w) {
                                continue;
                            }
                            const int v =
                                mask.At(mx, my) + buf[static_cast<std::size_t>(y) * gw + x];
                            mask.At(mx, my) = static_cast<std::uint8_t>(std::min(255, v));
                        }
                    }
                }
            }
            pen += c.adv;
        }
    }
    return CropToInk(mask);
}

// ---- pixels ----

// Box blur with clamped edges on interleaved channels; three passes look Gaussian.
void BoxBlur(std::vector<std::uint8_t>& d, int w, int h, int channels, int r, int passes = 3) {
    if (r <= 0 || w == 0 || h == 0) {
        return;
    }
    const int n = 2 * r + 1;
    std::vector<std::uint8_t> tmp(d.size());
    auto idx = [&](int x, int y, int c) {
        return (static_cast<std::size_t>(y) * w + x) * channels + c;
    };
    for (int pass = 0; pass < passes; ++pass) {
        for (int y = 0; y < h; ++y) {
            for (int c = 0; c < channels; ++c) {
                int sum = 0;
                for (int k = -r; k <= r; ++k) {
                    sum += d[idx(std::clamp(k, 0, w - 1), y, c)];
                }
                for (int x = 0; x < w; ++x) {
                    tmp[idx(x, y, c)] = static_cast<std::uint8_t>((sum + n / 2) / n);
                    sum += d[idx(std::min(x + r + 1, w - 1), y, c)] -
                           d[idx(std::max(x - r, 0), y, c)];
                }
            }
        }
        for (int x = 0; x < w; ++x) {
            for (int c = 0; c < channels; ++c) {
                int sum = 0;
                for (int k = -r; k <= r; ++k) {
                    sum += tmp[idx(x, std::clamp(k, 0, h - 1), c)];
                }
                for (int y = 0; y < h; ++y) {
                    d[idx(x, y, c)] = static_cast<std::uint8_t>((sum + n / 2) / n);
                    sum += tmp[idx(x, std::min(y + r + 1, h - 1), c)] -
                           tmp[idx(x, std::max(y - r, 0), c)];
                }
            }
        }
    }
}

Mask Padded(const Mask& m, int pad) {
    Mask out(m.w + 2 * pad, m.h + 2 * pad);
    for (int y = 0; y < m.h; ++y) {
        std::memcpy(&out.At(pad, pad + y), &m.At(0, y), static_cast<std::size_t>(m.w));
    }
    return out;
}

// Straight-alpha "over" of one color at coverage a (0-255).
void Blend(std::uint8_t* o, Rgb c, int a) {
    if (a <= 0) {
        return;
    }
    const int da = o[3];
    const int inv = 255 - a;
    const int oa = a * 255 + da * inv; // alpha * 255
    const int src[3] = {c.r, c.g, c.b};
    for (int k = 0; k < 3; ++k) {
        o[k] = static_cast<std::uint8_t>((src[k] * a * 255 + o[k] * da * inv + oa / 2) / oa);
    }
    o[3] = static_cast<std::uint8_t>((oa + 127) / 255);
}

void DrawMask(Image& dst, const Mask& m, int x, int y, Rgb color, int opacity) {
    for (int my = 0; my < m.h; ++my) {
        const int dy = y + my;
        if (dy < 0 || dy >= dst.h) {
            continue;
        }
        for (int mx = 0; mx < m.w; ++mx) {
            const int dx = x + mx;
            if (dx < 0 || dx >= dst.w || m.At(mx, my) == 0) {
                continue;
            }
            Blend(dst.Row(dy) + static_cast<std::size_t>(dx) * 4, color,
                  (m.At(mx, my) * opacity + 127) / 255);
        }
    }
}

// Text with a soft shadow, its ink centered in (or left-aligned to) the box.
void DrawTitle(Image& dst, const Mask& ink, int px, int box_x, int box_y, int box_w, int box_h,
               bool center) {
    if (ink.w == 0) {
        return;
    }
    const int x = center ? box_x + (box_w - ink.w) / 2 : box_x;
    const int y = box_y + (box_h - ink.h) / 2;
    const int r = std::max(2, px / 14);
    Mask shadow = Padded(ink, 3 * r);
    BoxBlur(shadow.a, shadow.w, shadow.h, 1, r);
    DrawMask(dst, shadow, x - 3 * r, y - 3 * r + std::max(1, px / 24), {0, 0, 0}, 190);
    DrawMask(dst, ink, x, y, {255, 255, 255}, 255);
}

// Catmull-Rom resize, for the icon's integer upscale.
Image ResizeCubic(const Image& src, int w, int h) {
    auto weights = [](int out, int in) {
        struct Tap {
            int first;
            std::array<double, 4> w;
        };
        std::vector<Tap> taps(static_cast<std::size_t>(out));
        for (int o = 0; o < out; ++o) {
            const double s = (o + 0.5) * in / out - 0.5;
            const double f = std::floor(s);
            const double t = s - f;
            auto cr = [](double x) {
                x = std::fabs(x);
                if (x < 1.0) {
                    return 1.5 * x * x * x - 2.5 * x * x + 1.0;
                }
                if (x < 2.0) {
                    return -0.5 * x * x * x + 2.5 * x * x - 4.0 * x + 2.0;
                }
                return 0.0;
            };
            taps[static_cast<std::size_t>(o)] = {static_cast<int>(f) - 1,
                                                 {cr(1.0 + t), cr(t), cr(1.0 - t), cr(2.0 - t)}};
        }
        return taps;
    };
    const auto tx = weights(w, src.w);
    const auto ty = weights(h, src.h);
    std::vector<double> mid(static_cast<std::size_t>(w) * src.h * 4);
    for (int y = 0; y < src.h; ++y) {
        for (int x = 0; x < w; ++x) {
            const auto& t = tx[static_cast<std::size_t>(x)];
            for (int c = 0; c < 4; ++c) {
                double v = 0.0;
                for (int k = 0; k < 4; ++k) {
                    const int sx = std::clamp(t.first + k, 0, src.w - 1);
                    v += t.w[static_cast<std::size_t>(k)] * src.Row(y)[sx * 4 + c];
                }
                mid[(static_cast<std::size_t>(y) * w + x) * 4 + c] = v;
            }
        }
    }
    Image out(w, h);
    for (int y = 0; y < h; ++y) {
        const auto& t = ty[static_cast<std::size_t>(y)];
        for (int x = 0; x < w; ++x) {
            for (int c = 0; c < 4; ++c) {
                double v = 0.0;
                for (int k = 0; k < 4; ++k) {
                    const int sy = std::clamp(t.first + k, 0, src.h - 1);
                    v += t.w[static_cast<std::size_t>(k)] *
                         mid[(static_cast<std::size_t>(sy) * w + x) * 4 + c];
                }
                out.Row(y)[x * 4 + c] =
                    static_cast<std::uint8_t>(std::clamp(std::lround(v), 0L, 255L));
            }
        }
    }
    return out;
}

// Bilinear upscale of a small, blurred image with a 4x4 ordered dither (no banding).
Image UpscaleSmooth(const Image& s, int w, int h) {
    static constexpr int bayer[4][4] = {
        {0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
    auto coord = [](int o, int out, int in) {
        const std::int64_t v =
            (static_cast<std::int64_t>(2 * o + 1) * in * 256) / (2 * out) - 128;
        const std::int64_t max = static_cast<std::int64_t>(in - 1) * 256;
        return static_cast<int>(std::clamp<std::int64_t>(v, 0, max));
    };
    Image out(w, h);
    for (int y = 0; y < h; ++y) {
        const int fy = coord(y, h, s.h);
        const int y0 = fy >> 8, wy = fy & 255, y1 = std::min(y0 + 1, s.h - 1);
        for (int x = 0; x < w; ++x) {
            const int fx = coord(x, w, s.w);
            const int x0 = fx >> 8, wx = fx & 255, x1 = std::min(x0 + 1, s.w - 1);
            const int d = bayer[y & 3][x & 3] * 16 + 8;
            for (int c = 0; c < 4; ++c) {
                const int p00 = s.Row(y0)[x0 * 4 + c], p10 = s.Row(y0)[x1 * 4 + c];
                const int p01 = s.Row(y1)[x0 * 4 + c], p11 = s.Row(y1)[x1 * 4 + c];
                const int top = p00 * (256 - wx) + p10 * wx;    // 8 fraction bits
                const int bottom = p01 * (256 - wx) + p11 * wx; // 8 fraction bits
                const int v = (top * (256 - wy) + bottom * wy) >> 8;
                out.Row(y)[x * 4 + c] = static_cast<std::uint8_t>(std::min(255, (v + d) >> 8));
            }
        }
    }
    return out;
}

// The icon's most common saturated color (4-bit bins, weighted by saturation).
Rgb DominantColor(const Image& icon) {
    std::vector<std::int64_t> weight(4096), sum_r(4096), sum_g(4096), sum_b(4096), count(4096);
    for (int y = 0; y < icon.h; ++y) {
        for (int x = 0; x < icon.w; ++x) {
            const std::uint8_t* p = icon.Row(y) + x * 4;
            if (p[3] < 128) {
                continue;
            }
            const int bin = (p[0] >> 4) << 8 | (p[1] >> 4) << 4 | (p[2] >> 4);
            const int sat = std::max({p[0], p[1], p[2]}) - std::min({p[0], p[1], p[2]});
            weight[bin] += 16 + sat;
            sum_r[bin] += p[0];
            sum_g[bin] += p[1];
            sum_b[bin] += p[2];
            ++count[bin];
        }
    }
    const auto best = static_cast<std::size_t>(
        std::max_element(weight.begin(), weight.end()) - weight.begin());
    if (count[best] == 0) {
        return {40, 44, 52};
    }
    return {static_cast<int>(sum_r[best] / count[best]),
            static_cast<int>(sum_g[best] / count[best]),
            static_cast<int>(sum_b[best] / count[best])};
}

// A dark, calm color for games without an icon, picked by the title.
Rgb TitleColor(std::string_view title) {
    static constexpr Rgb palette[] = {{52, 72, 120}, {110, 48, 62}, {40, 96, 88},  {96, 70, 34},
                                      {74, 52, 110}, {36, 84, 118}, {104, 56, 96}, {60, 90, 52}};
    Hasher h;
    h.Add(title);
    return palette[h.Value() % std::size(palette)];
}

// Blurred, darkened backdrop from the icon (cover crop), or a gradient from the color.
Image Backdrop(const Image* icon, int w, int h, Rgb dom) {
    Image small;
    if (icon != nullptr) {
        int cw = icon->w, ch = icon->h;
        if (static_cast<std::int64_t>(w) * icon->h > static_cast<std::int64_t>(h) * icon->w) {
            ch = std::max(1, static_cast<int>(static_cast<std::int64_t>(icon->w) * h / w));
        } else {
            cw = std::max(1, static_cast<int>(static_cast<std::int64_t>(icon->h) * w / h));
        }
        const Image crop =
            CompanionAssets::Crop(*icon, (icon->w - cw) / 2, (icon->h - ch) / 2, cw, ch);
        small = CompanionAssets::Resize(crop, std::max(4, w / 24), std::max(4, h / 24));
        BoxBlur(small.data, small.w, small.h, 4, 1, 2);
        for (std::size_t i = 0; i < small.data.size(); i += 4) {
            const int src[3] = {small.data[i], small.data[i + 1], small.data[i + 2]};
            const int tint[3] = {dom.r, dom.g, dom.b};
            for (int k = 0; k < 3; ++k) {
                small.data[i + k] =
                    static_cast<std::uint8_t>(((src[k] * 3 + tint[k]) / 4) * 150 / 256);
            }
            small.data[i + 3] = 255;
        }
    } else {
        small = Image(1, 2);
        const int top[3] = {dom.r, dom.g, dom.b};
        for (int k = 0; k < 3; ++k) {
            small.data[k] = static_cast<std::uint8_t>(std::min(255, top[k] * 5 / 4));
            small.data[4 + k] = static_cast<std::uint8_t>(top[k] * 2 / 5);
        }
        small.data[3] = small.data[7] = 255;
    }
    return UpscaleSmooth(small, w, h);
}

// Darkens toward black along y (vertical) or x, from alpha a0 at p0 to a1 at p1.
void Darken(Image& img, bool vertical, int p0, int p1, int a0, int a1) {
    for (int y = 0; y < img.h; ++y) {
        for (int x = 0; x < img.w; ++x) {
            const int p = vertical ? y : x;
            int a = 0;
            if (p <= p0) {
                a = a0;
            } else if (p >= p1) {
                a = a1;
            } else {
                a = a0 + (a1 - a0) * (p - p0) / (p1 - p0);
            }
            if (a <= 0) {
                continue;
            }
            std::uint8_t* o = img.Row(y) + x * 4;
            for (int k = 0; k < 3; ++k) {
                o[k] = static_cast<std::uint8_t>((o[k] * (255 - a) + 127) / 255);
            }
        }
    }
}

// Rounded-corner coverage, 4x4 supersampled.
Mask RoundRect(int w, int h, int r) {
    Mask m(w, h);
    const std::int64_t rr = static_cast<std::int64_t>(8 * r) * (8 * r);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            int inside = 0;
            for (int sy = 0; sy < 4; ++sy) {
                for (int sx = 0; sx < 4; ++sx) {
                    const int X = 8 * x + 2 * sx + 1, Y = 8 * y + 2 * sy + 1;
                    const std::int64_t dx = std::max({0, 8 * r - X, X - 8 * (w - r)});
                    const std::int64_t dy = std::max({0, 8 * r - Y, Y - 8 * (h - r)});
                    inside += dx * dx + dy * dy <= rr ? 1 : 0;
                }
            }
            m.At(x, y) = static_cast<std::uint8_t>((inside * 255 + 8) / 16);
        }
    }
    return m;
}

// The icon at an integer scale, rounded corners and a soft shadow.
void DrawIcon(Image& dst, const Image& icon, int scale, int x, int y) {
    const Image big = scale == 1 ? icon : ResizeCubic(icon, icon.w * scale, icon.h * scale);
    const int radius = big.w / 16;
    const Mask shape = RoundRect(big.w, big.h, radius);
    const int blur = std::max(4, big.w / 24);
    Mask shadow = Padded(shape, 3 * blur);
    BoxBlur(shadow.a, shadow.w, shadow.h, 1, blur);
    DrawMask(dst, shadow, x - 3 * blur, y - 3 * blur + big.w / 40, {0, 0, 0}, 170);
    for (int yy = 0; yy < big.h; ++yy) {
        const int dy = y + yy;
        if (dy < 0 || dy >= dst.h) {
            continue;
        }
        for (int xx = 0; xx < big.w; ++xx) {
            const int dx = x + xx;
            if (dx < 0 || dx >= dst.w) {
                continue;
            }
            const std::uint8_t* p = big.Row(yy) + xx * 4;
            Blend(dst.Row(dy) + static_cast<std::size_t>(dx) * 4, {p[0], p[1], p[2]},
                  (shape.At(xx, yy) * p[3] + 127) / 255);
        }
    }
}

// ---- the five images ----

struct Inputs {
    std::string title;
    std::vector<std::uint8_t> icon_bytes;
    std::optional<Image> icon; // RGBA, square
    std::shared_ptr<const FontSet> fonts;
    std::string hash;
};

std::string TitleOf(const Game& game) {
    if (!game.title.empty()) {
        return game.title;
    }
    return fs::path(game.file).stem().string();
}

std::optional<Image> DecodeIcon(const std::vector<std::uint8_t>& bytes) {
    if (bytes.empty()) {
        return std::nullopt;
    }
    int w = 0, h = 0, n = 0;
    stbi_uc* px =
        stbi_load_from_memory(bytes.data(), static_cast<int>(bytes.size()), &w, &h, &n, 4);
    if (px == nullptr) {
        return std::nullopt;
    }
    Image img(w, h);
    std::memcpy(img.data.data(), px, img.data.size());
    stbi_image_free(px);
    if (w < 16 || h < 16) {
        return std::nullopt;
    }
    // NACP icons are 256x256; anything else is center-cropped to a square.
    if (w != h) {
        const int s = std::min(w, h);
        img = CompanionAssets::Crop(img, (w - s) / 2, (h - s) / 2, s, s);
    }
    return img;
}

std::optional<Inputs> GatherInputs(const Game& game, const ArtOptions& options,
                                   std::string* error) {
    Inputs in;
    in.title = TitleOf(game);
    const auto font_paths = options.fonts.empty() ? DefaultArtFonts() : options.fonts;
    in.fonts = LoadFonts(font_paths);
    if (!in.fonts) {
        if (error) {
            *error = "no usable font (looked for " + std::string(ShippedFont) + ")";
        }
        return std::nullopt;
    }
    if (!game.icon_png.empty()) {
        if (auto bytes = ReadFile(game.icon_png)) {
            in.icon_bytes = std::move(*bytes);
        }
    }
    Hasher h;
    h.AddU64(ArtVersion);
    h.Add(in.title);
    h.Add(std::string_view(reinterpret_cast<const char*>(in.icon_bytes.data()),
                           in.icon_bytes.size()));
    h.AddU64(in.fonts->hash);
    in.hash = h.Hex();
    return in;
}

Image MakeGrid(const Inputs& in, Rgb dom) {
    constexpr int W = 600, H = 900;
    Image img = Backdrop(in.icon ? &*in.icon : nullptr, W, H, dom);
    TextBox box{520, 260, 3, 76, 34};
    int box_y = 604;
    if (in.icon) {
        Darken(img, true, 470, H, 0, 150);
        DrawIcon(img, *in.icon, 2, (W - 512) / 2, 64);
    } else {
        box = {504, 640, 6, 104, 40};
        box_y = 130;
    }
    const TextBlock block = FitText(*in.fonts, MakeCells(*in.fonts, in.title), box);
    if (!block.lines.empty()) {
        DrawTitle(img, RenderText(block, true), block.px, (W - box.max_w) / 2, box_y, box.max_w,
                  box.max_h, true);
    }
    return img;
}

Image MakeWide(const Inputs& in, Rgb dom) {
    constexpr int W = 920, H = 430;
    Image img = Backdrop(in.icon ? &*in.icon : nullptr, W, H, dom);
    if (in.icon) {
        Darken(img, false, 280, W, 0, 110);
        DrawIcon(img, *in.icon, 1, 64, (H - 256) / 2);
        const TextBox box{500, 360, 3, 68, 30};
        const TextBlock block = FitText(*in.fonts, MakeCells(*in.fonts, in.title), box);
        if (!block.lines.empty()) {
            DrawTitle(img, RenderText(block, false), block.px, 372, (H - box.max_h) / 2,
                      box.max_w, box.max_h, false);
        }
    } else {
        const TextBox box{800, 340, 3, 88, 36};
        const TextBlock block = FitText(*in.fonts, MakeCells(*in.fonts, in.title), box);
        if (!block.lines.empty()) {
            DrawTitle(img, RenderText(block, true), block.px, (W - box.max_w) / 2,
                      (H - box.max_h) / 2, box.max_w, box.max_h, true);
        }
    }
    return img;
}

// No title: Steam draws the logo over the hero (bottom left by default), so the icon sits on
// the right and the lower left is darker.
Image MakeHero(const Inputs& in, Rgb dom) {
    constexpr int W = 1920, H = 620;
    Image img = Backdrop(in.icon ? &*in.icon : nullptr, W, H, dom);
    Darken(img, true, 260, H, 0, 90);
    if (in.icon) {
        DrawIcon(img, *in.icon, 2, W - 512 - 220, (H - 512) / 2);
    }
    return img;
}

// White title with a dark outline and shadow on a transparent canvas cropped to the ink.
Image MakeLogo(const Inputs& in) {
    const auto cells = MakeCells(*in.fonts, in.title);
    // Two lines read best where Steam places the logo; three only for very long titles.
    TextBlock block = FitText(*in.fonts, cells, {1400, 600, 2, 160, 96});
    if (!block.fits) {
        block = FitText(*in.fonts, cells, {1400, 600, 3, 120, 64});
    }
    if (block.lines.empty()) {
        return Image(16, 16);
    }
    const Mask ink = RenderText(block, true);
    const int r = std::max(3, block.px / 16);
    const int margin = 4 * r;
    Image img(ink.w + 2 * margin, ink.h + 2 * margin);
    Mask outline = Padded(ink, margin);
    BoxBlur(outline.a, outline.w, outline.h, 1, r / 2 + 1, 2);
    for (auto& v : outline.a) {
        v = static_cast<std::uint8_t>(std::min(255, v * 4));
    }
    Mask shadow = Padded(ink, margin);
    BoxBlur(shadow.a, shadow.w, shadow.h, 1, r);
    DrawMask(img, shadow, 0, r / 2, {0, 0, 0}, 150);
    DrawMask(img, outline, 0, 0, {16, 16, 20}, 230);
    DrawMask(img, ink, margin, margin, {255, 255, 255}, 255);
    return img;
}

Image MakeIcon(const Inputs& in, Rgb dom) {
    if (in.icon) {
        return in.icon->w == 256 ? *in.icon : CompanionAssets::Resize(*in.icon, 256, 256);
    }
    Image img = Backdrop(nullptr, 256, 256, dom);
    // The title's first character, large.
    const auto cells = MakeCells(*in.fonts, in.title);
    if (!cells.empty()) {
        TextBlock block{150, {Line{cells.front()}}, true};
        SetSize(block.lines.front(), block.px);
        DrawTitle(img, RenderText(block, true), block.px, 0, 0, 256, 256, true);
    }
    return img;
}

const char* FileSuffix(ArtKind kind) {
    switch (kind) {
    case ArtKind::Grid:
        return "-grid.png";
    case ArtKind::Wide:
        return "-wide.png";
    case ArtKind::Hero:
        return "-hero.png";
    case ArtKind::Logo:
        return "-logo.png";
    case ArtKind::Icon:
        return "-icon.png";
    }
    return "-art.png";
}

constexpr std::array<ArtKind, 5> AllKinds = {ArtKind::Grid, ArtKind::Wide, ArtKind::Hero,
                                             ArtKind::Logo, ArtKind::Icon};

} // Anonymous namespace

std::vector<fs::path> DefaultArtFonts() {
    std::vector<fs::path> out;
    std::error_code ec;
#ifdef __linux__
    std::array<char, 4096> exe{};
    const ssize_t n = readlink("/proc/self/exe", exe.data(), exe.size() - 1);
    if (n > 0) {
        const fs::path dir =
            fs::path(std::string(exe.data(), static_cast<std::size_t>(n))).parent_path();
        for (const fs::path& p : {dir / ".." / "share" / "JiNX" / "fonts" / ShippedFont,
                                  dir / "fonts" / ShippedFont}) {
            if (fs::is_regular_file(p, ec)) {
                out.push_back(p.lexically_normal());
                break;
            }
        }
    }
#endif
    // Only for characters the shipped subset lacks (rare hanzi/kanji, archaic Hangul).
    for (const char* p : {"/usr/share/fonts/noto-cjk/NotoSansCJK-Bold.ttc",
                          "/usr/share/fonts/opentype/noto/NotoSansCJK-Bold.ttc",
                          "/usr/share/fonts/google-noto-cjk/NotoSansCJK-Bold.ttc",
                          "/usr/share/fonts/noto-cjk/NotoSansCJK-Regular.ttc",
                          "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc"}) {
        if (fs::is_regular_file(p, ec)) {
            out.emplace_back(p);
        }
    }
    return out;
}

std::optional<std::string> ArtInputHash(const Game& game, const ArtOptions& options) {
    const auto in = GatherInputs(game, options, nullptr);
    if (!in) {
        return std::nullopt;
    }
    return in->hash;
}

std::optional<ArtSet> BuildArt(const Game& game, const fs::path& out_dir,
                               const ArtOptions& options, std::string* error) {
    if (game.title_id.empty()) {
        if (error) {
            *error = "empty title ID";
        }
        return std::nullopt;
    }
    auto in = GatherInputs(game, options, error);
    if (!in) {
        return std::nullopt;
    }
    ArtSet set;
    set.credit = ArtCredit;
    set.hash = in->hash;
    for (const ArtKind kind : AllKinds) {
        set.files[kind] = (out_dir / (game.title_id + FileSuffix(kind))).string();
    }

    const fs::path stamp = out_dir / (game.title_id + "-art.hash");
    std::error_code ec;
    if (const auto old = ReadFile(stamp);
        old && std::string(old->begin(), old->end()) == in->hash + "\n" &&
        std::all_of(set.files.begin(), set.files.end(),
                    [&](const auto& f) { return fs::is_regular_file(f.second, ec); })) {
        return set;
    }

    in->icon = DecodeIcon(in->icon_bytes);
    const Rgb dom = in->icon ? DominantColor(*in->icon) : TitleColor(in->title);
    const std::map<ArtKind, Image> images = {{ArtKind::Grid, MakeGrid(*in, dom)},
                                             {ArtKind::Wide, MakeWide(*in, dom)},
                                             {ArtKind::Hero, MakeHero(*in, dom)},
                                             {ArtKind::Logo, MakeLogo(*in)},
                                             {ArtKind::Icon, MakeIcon(*in, dom)}};
    for (const auto& [kind, image] : images) {
        if (!CompanionAssets::WritePng(set.files[kind], image, PngLevel)) {
            if (error) {
                *error = "cannot write " + set.files[kind];
            }
            return std::nullopt;
        }
    }
    const std::string text = in->hash + "\n";
    if (!CompanionAssets::WriteFileAtomic(
            stamp, std::span(reinterpret_cast<const u8*>(text.data()), text.size()))) {
        if (error) {
            *error = "cannot write " + stamp.string();
        }
        return std::nullopt;
    }
    return set;
}

} // namespace Jinx::SteamShortcuts
