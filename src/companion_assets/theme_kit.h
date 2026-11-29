// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

// What the theme parts of both games share (botw/theme.py, which totk/theme.py uses): drawing a
// texture in a material's colors, 9-slice windows, icon pieces, map markers, the layout archive
// with its layouts, animations and textures (theme.Source), and the image writer (theme.Builder).

#pragma once

#include <array>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "companion_assets/bflan.h"
#include "companion_assets/bflyt.h"
#include "companion_assets/bntx.h"
#include "companion_assets/formats.h"
#include "companion_assets/game_files.h"
#include "companion_assets/image.h"
#include "companion_assets/png.h"
#include "companion_assets/pymath.h"

namespace CompanionAssets::ThemeKit {

using Rgba = std::array<int, 4>;
using Pattern = std::vector<std::pair<double, std::string>>;

constexpr int PngLevel = 9; // as theme.py writes them (small images)

/// An error whose message is the one Python's str() gives for the exception theme.py hits there.
class PyError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

inline std::string Quote(const std::string& s) {
    return "'" + s + "'";
}

[[noreturn]] inline void NoneAttr() {
    throw PyError("'NoneType' object has no attribute 'w'");
}

inline std::string Int(long long v) {
    return std::to_string(v);
}


struct Window9 {
    Image img;
    std::array<int, 4> slice;
};

std::string HexColor(const Rgba& c);
Image Tint(const Image& img, const Rgba& black, const Rgba& white);
void Over(Image& dst, const Image& src, int x = 0, int y = 0);
Image FlipH(const Image& img);
Image FlipV(const Image& img);
Image Quadrant(const Image& img, int k, int overlap = 2);
Image Trimmed(const Image& img, int min_alpha = 16);
Image Greyed(const Image& img);
Image TrimOuter(const Image& corner, int min_alpha = 16);
Window9 MakeWindow(std::optional<Image> corner, const std::optional<Rgba>& fill, int inner = 8);
Image Scaled(const Image& img, double f);
/// A map marker the way its layout stacks it: the soft shadow under the picture, both centered.
Image PinArt(const Image& icon, const std::optional<Image>& shadow, double icon_px,
             double shadow_px, double cap = 1.5);
std::optional<std::string> Stepped(Pattern pattern, double frame);
Bflyt::Pane FindPane(const std::vector<Bflyt::Pane>& panes, std::string_view name, int nth = 0);
Json R1(double v);
/// theme.check: problems of out/theme (theme.json, its images and fonts).
std::vector<std::string> CheckTheme(const std::filesystem::path& out);

// ---------------------------------------------------------------------------------------------
// The game files (theme.Source)

struct MaterialColors {
    Rgba black;
    Rgba white;
    std::vector<std::string> textures;
};

class ThemeSource {
public:
    explicit ThemeSource(GameFiles& files, const std::string& archive) : arc{files.Read(archive)} {
        auto bntx = std::make_shared<const std::vector<u8>>(Member("timg/__Combined.bntx"));
        for (auto& t : Bntx::Parse(bntx, 0)) {
            textures.insert_or_assign(t.name, std::move(t));
        }
    }

    /// arc.get(name): KeyError when it is not there
    std::vector<u8> Member(const std::string& name) const {
        if (!arc.Contains(name)) {
            throw PyError(Quote(name));
        }
        const auto d = arc.Get(name);
        return {d.begin(), d.end()};
    }

    const Bflyt::Layout& Layout(const std::string& name) {
        auto it = layouts.find(name);
        if (it == layouts.end()) {
            it = layouts.emplace(name, Bflyt::Layout{Member("blyt/" + name + ".bflyt")}).first;
        }
        return it->second;
    }

    const auto& Anim(const std::string& name) {
        auto it = anims.find(name);
        if (it == anims.end()) {
            it = anims.emplace(name, Bflan::ReadMaterialCurves(Member("anim/" + name + ".bflan")))
                     .first;
        }
        return it->second;
    }

    std::vector<Bflyt::Pane> Panes(const std::string& layout) const {
        return Bflyt::Panes(Member("blyt/" + layout + ".bflyt"));
    }

    /// (black, white, textures) of a material, at an animation frame ("" anim: none).
    MaterialColors Material(const std::string& layout, const std::string& mat,
                            const std::string& anim = {}, int frame = 0) {
        const auto* m = Layout(layout).MaterialNamed(mat);
        if (m == nullptr) {
            throw PyError(Quote(layout + ":" + mat));
        }
        MaterialColors out{m->black, m->white, m->textures};
        if (!anim.empty()) {
            const auto& cur = Anim(anim);
            out.white = Bflan::WhiteAt(cur, mat, frame, out.white);
            const auto c = cur.find(mat);
            for (int i = 0; i < 4; ++i) {
                const Bflan::Curve* keys = nullptr;
                if (c != cur.end()) {
                    if (const auto k = c->second.find(i); k != c->second.end()) {
                        keys = &k->second;
                    }
                }
                if (const auto v = Bflan::Sample(keys, frame)) {
                    out.black[static_cast<std::size_t>(i)] =
                        static_cast<int>(std::clamp<long long>(PyRoundInt(*v), 0, 255));
                }
            }
        }
        return out;
    }

    const Image& Texture(const std::string& name) {
        auto it = images.find(name);
        if (it == images.end()) {
            const auto t = textures.find(name);
            if (t == textures.end()) {
                throw PyError(Quote(name));
            }
            it = images.emplace(name, Bntx::Decode(Bntx::RawMip(t->second, 0, 0))).first;
        }
        return it->second;
    }

private:
    Sarc arc;
    std::map<std::string, Bntx::Texture, std::less<>> textures;
    std::map<std::string, Bflyt::Layout, std::less<>> layouts;
    std::map<std::string, std::map<std::string, Bflan::MaterialCurves, std::less<>>, std::less<>>
        anims;
    std::map<std::string, Image, std::less<>> images;
};

// ---------------------------------------------------------------------------------------------
// theme.Builder

struct Layer {
    std::optional<Image> img;
    Rgba white;
    std::string tex;
};

struct WinPart {
    const char* layout;
    const char* corner;
    const char* center; // nullptr: none
    const char* anim;   // nullptr: none
    int frame;
    int alpha; // -1: none
};

class ThemeBuilder {
public:
    ThemeBuilder(ThemeSource& src_, std::filesystem::path dir_) : src{src_}, dir{std::move(dir_)} {}

    Layer MatLayer(const std::string& layout, const std::string& mat, const std::string& anim = {},
                   int frame = 0, const std::string& texture = {}, int alpha = -1) {
        auto m = src.Material(layout, mat, anim, frame);
        if (alpha >= 0) {
            m.white[3] = alpha;
        }
        std::string tex =
            !texture.empty() ? texture : (m.textures.empty() ? std::string{} : m.textures[0]);
        Layer out{std::nullopt, m.white, tex};
        if (!tex.empty()) {
            out.img = Tint(src.Texture(tex), m.black, m.white);
        }
        return out;
    }

    void Put(const std::string& name, const Image& img, const std::string& source,
             const std::optional<std::array<int, 4>>& slice = std::nullopt,
             const std::optional<std::array<double, 2>>& anchor = std::nullopt,
             bool blank = false) {
        // blank: the image is meant to be empty (marked "blank" in theme.json, so Check accepts it)
        const std::string fn = name + ".png";
        if (IsBlank(img) && !blank) {
            throw PyError("image " + name + " is fully transparent (" + source + ")");
        }
        if (!WritePng(dir / fn, img, PngLevel)) {
            throw std::runtime_error("cannot write " + (dir / fn).string());
        }
        written.insert(fn);
        Json e{{"file", fn}, {"size", Json::array({img.w, img.h})}};
        if (blank) {
            e["blank"] = true;
        }
        if (slice) {
            e["slice"] = Json::array({(*slice)[0], (*slice)[1], (*slice)[2], (*slice)[3]});
        }
        if (anchor) {
            e["anchor"] = Json::array({(*anchor)[0], (*anchor)[1]});
        }
        images[name] = std::move(e);
        sources[name] = source;
    }

    void Win(const std::string& name, const std::vector<WinPart>& parts,
             const std::string& source) {
        std::optional<Image> base;
        std::array<int, 4> sl{};
        for (const auto& p : parts) {
            const std::string anim = p.anim ? p.anim : "";
            auto corner = MatLayer(p.layout, p.corner, anim, p.frame, {}, p.alpha).img;
            std::optional<Rgba> fill;
            if (p.center) {
                Rgba fw = src.Material(p.layout, p.center, anim, p.frame).white;
                if (p.alpha >= 0) {
                    fw[3] = p.alpha;
                }
                fill = fw;
            }
            auto w = MakeWindow(std::move(corner), fill);
            if (!base) {
                base = std::move(w.img);
                sl = w.slice;
            } else {
                Image img = std::move(w.img);
                if (img.w != base->w || img.h != base->h) {
                    Image pad(base->w, base->h);
                    Over(pad, img, static_cast<int>(FloorDiv(base->w - img.w, 2)),
                         static_cast<int>(FloorDiv(base->h - img.h, 2)));
                    img = std::move(pad);
                }
                Over(*base, img);
            }
        }
        Put(name, *base, source, sl);
    }

    /// layers drawn centered on each other
    void Icon(const std::string& name, const std::vector<std::optional<Image>>& layers,
              const std::string& source, int size = 0) {
        if (layers.empty()) {
            throw PyError("max() iterable argument is empty"); // Python 3.14 wording
        }
        int W = 0, H = 0;
        for (const auto& l : layers) {
            if (!l) {
                NoneAttr();
            }
            W = std::max(W, l->w);
            H = std::max(H, l->h);
        }
        Image out(W, H);
        for (const auto& l : layers) {
            Over(out, *l, (W - l->w) / 2, (H - l->h) / 2);
        }
        if (size && (out.w != size || out.h != size)) {
            out = Scaled(out, static_cast<double>(size) / std::max(out.w, out.h));
        }
        Put(name, out, source);
    }

    void Icon(const std::string& name, const Image& layer, const std::string& source) {
        Icon(name, std::vector<std::optional<Image>>{layer}, source);
    }

    /// A map marker the way its layout draws it (theme.Builder.marker).
    void Marker(const std::string& name, const std::string& layout, const std::string& icon,
                const std::string& shadow = {}, const std::string& icon_tex = {},
                const std::string& shadow_tex = {}, const std::string& anim = {}, int frame = 0,
                const std::string& note = {}) {
        std::map<std::string, Bflyt::Pane> panes;
        for (auto& p : src.Panes(layout)) {
            panes.insert_or_assign(p.name, std::move(p));
        }
        struct Drawn {
            Image img;
            double px;
        };
        const auto draw = [&](const std::string& pane, const std::string& tex,
                              const std::string& an) {
            auto m = src.Material(layout, pane, an, frame);
            const auto it = panes.find(pane);
            if (it == panes.end()) {
                throw PyError(Quote(pane));
            }
            const auto& p = it->second;
            m.white[3] = m.white[3] * p.alpha / 255;
            std::string t = tex;
            if (t.empty()) {
                if (m.textures.empty()) {
                    throw PyError("list index out of range");
                }
                t = m.textures[0];
            }
            return Drawn{Tint(src.Texture(t), m.black, m.white), p.size[0] * p.scale[0]};
        };
        const auto pic = draw(icon, icon_tex, anim);
        std::optional<Image> sh;
        double sh_px = 0;
        if (!shadow.empty()) {
            auto d = draw(shadow, shadow_tex, {});
            sh = std::move(d.img);
            sh_px = d.px;
        }
        const auto art = PinArt(pic.img, sh, pic.px, sh_px);
        Put(name, art,
            layout + " " + icon + (shadow.empty() ? "" : " over " + shadow) +
                (note.empty() ? "" : " (" + note + ")"),
            std::nullopt, std::array<double, 2>{0.5, 0.5});
    }

    ThemeSource& src;
    std::filesystem::path dir;
    Json images = Json::object();
    Json sources = Json::object();
    Json layouts = Json::object(); // tileLayout, descLayout
    bool has_layout = false;
    std::set<std::string> written;
};

} // namespace CompanionAssets::ThemeKit
