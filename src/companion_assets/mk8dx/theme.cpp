// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

// The theme part: theme/theme.json with the race view's colors, pictures and fonts.
//
//  - player1 .. player4: the middle pixel of the rank list's color strips tc_RC_<n>P_00 (the
//    split-screen player colors; UI/<region><lang>/race.sarc: rc_L_Rank_00.szs);
//  - coin: ym_Coin_00 of the lap and coin counters (UI/cmn/race.sarc: rc_L_LapCoin_00.szs);
//  - fonts: the game's bitmap fonts (UI/<region><lang>/font.sarc), traced to TrueType with the
//    library's font code: race = the seven-segment digits of the counters (turbo_PointNum),
//    title = the Mario Kart logo font (turbo_MARIOFont), text = the general text font
//    (turbo_messageFontOutline_50). The last two bake a light outline into their glyphs (half
//    coverage around full-coverage letters); they are traced above it, so a glyph is the letter
//    alone and the app draws its own outline.
//
// The cells of a row are one pixel wider than a glyph cell apart. The outlined fonts' ink is wider
// than their width table says (the outline), so the table check is only used for the digits.
//
// Every piece is optional: one that fails is left out and named in "problems".

#include <cstdio>
#include <set>

#include "companion_assets/bffnt.h"
#include "companion_assets/mk8dx/mk8dx.h"
#include "companion_assets/png.h"
#include "companion_assets/pyjson.h"
#include "companion_assets/workers.h"

namespace CompanionAssets::Mk8dx {

namespace {

constexpr std::string_view RankPack = "race.sarc"; // under UI/<region><lang>/
constexpr std::string_view RankLayout = "rc_L_Rank_00.szs";
constexpr std::string_view CoinPack = "UI/cmn/race.sarc";
constexpr std::string_view CoinLayout = "rc_L_LapCoin_00.szs";
constexpr std::string_view CoinTexture = "ym_Coin_00";
constexpr std::string_view FontPack = "font.sarc";

struct FontRow {
    std::string_view name;   // theme.json "fonts" name
    std::string_view member; // in font.sarc
    std::string_view file;   // theme/fonts/<file>
    std::string_view family;
    int iso;                 // trace level (see the header comment)
    bool check;              // the sheets must match the width table (not with a baked-in outline)
};

constexpr FontRow Fonts[] = {
    {"race", "turbo_PointNum.bffnt", "PointNum.ttf", "Wayfarer Race Numbers", 128, true},
    {"title", "turbo_MARIOFont.bffnt", "MARIOFont.ttf", "Wayfarer Race Title", 192, false},
    {"text", "turbo_messageFontOutline_50.bffnt", "messageFontOutline.ttf", "Wayfarer Race Text", 192, false},
};

std::string Hex(const u8* rgb) {
    char out[8];
    std::snprintf(out, sizeof(out), "#%02x%02x%02x", rgb[0], rgb[1], rgb[2]);
    return out;
}

std::string RankPackPath(GameFiles& files) {
    return LocalizedPack(files, RankPack);
}

class ThemePart final : public Part {
public:
    std::string_view Name() const override {
        return "theme";
    }

    std::vector<std::string> Required() const override {
        return {};
    }

    std::vector<std::string> InputFiles(GameFiles& files) override {
        std::vector<std::string> out;
        for (const auto& path :
             {RankPackPath(files), std::string{CoinPack}, LocalizedPack(files, FontPack)}) {
            if (!path.empty() && files.Exists(path)) {
                out.push_back(path);
            }
        }
        return out;
    }

    Json Options() const override {
        return Json::object();
    }

    void Build(Context& ctx, Stage stage) override {
        if (stage != Stage::Meta) {
            return;
        }
        auto& files = ctx.Files();
        const auto dir = ctx.Out() / "theme";
        std::set<std::string> kept{"theme.json"};
        Json colors = Json::object();
        Json images = Json::object();
        Json fonts = Json::object();
        Json problems = Json::array();
        const auto problem = [&](const std::string& what) {
            problems.push_back(what);
            ctx.Log("theme: " + what);
        };

        try {
            const auto pack = RankPackPath(files);
            if (pack.empty()) {
                throw MissingFile("UI/<region><lang>/" + std::string{RankPack});
            }
            const auto textures = LayoutTextures(files, pack, RankLayout);
            for (int n = 1; n <= 4; ++n) {
                const auto name = "tc_RC_" + std::to_string(n) + "P_00";
                for (const auto& [full, texture] : textures) {
                    if (TextureBase(full) == name) {
                        const auto strip = TexturePicture(texture);
                        colors["player" + std::to_string(n)] =
                            Hex(strip.Row(strip.h / 2) + 4 * (strip.w / 2));
                    }
                }
                if (!colors.contains("player" + std::to_string(n))) {
                    problem("colors: no " + name);
                }
            }
        } catch (const Cancelled&) {
            throw;
        } catch (const std::exception& e) {
            problem(std::string{"colors: "} + e.what());
        }

        try {
            const auto textures = LayoutTextures(files, CoinPack, CoinLayout);
            bool done = false;
            for (const auto& [full, texture] : textures) {
                if (TextureBase(full) == CoinTexture) {
                    WriteImage(dir / "coin.png", TexturePicture(texture), ctx.PngLevel());
                    images["coin"] = "theme/coin.png";
                    kept.insert("coin.png");
                    done = true;
                }
            }
            if (!done) {
                problem("images: no " + std::string{CoinTexture});
            }
        } catch (const Cancelled&) {
            throw;
        } catch (const std::exception& e) {
            problem(std::string{"images: "} + e.what());
        }

        const auto font_pack = LocalizedPack(files, FontPack);
        for (const auto& row : Fonts) {
            try {
                if (font_pack.empty()) {
                    throw MissingFile("UI/<region><lang>/" + std::string{FontPack});
                }
                const auto pack = files.Pack(font_pack);
                if (!pack->Contains(row.member)) {
                    throw MissingFile(font_pack + ":" + std::string{row.member});
                }
                const auto member = pack->Get(row.member);
                Bffnt::ConvertOptions options;
                options.iso = row.iso;
                options.check_layout = row.check;
                options.fold_fullwidth = true;
                options.pitch_x = Bffnt::Font{std::vector<u8>(member.begin(), member.end())}.cw + 1;
                options.family = std::string{row.family};
                const auto [ttf, glyphs] = Bffnt::Convert(
                    std::vector<u8>(member.begin(), member.end()),
                    [&](const std::string& line) { ctx.Log("theme: " + std::string{row.name} + " " + line); },
                    [&](int n, const std::function<void(int)>& fn) {
                        ParallelFor(ctx.Jobs(), ctx.LowPriority(), ctx.CancelFlag(), n, fn);
                    },
                    options);
                std::error_code ec;
                std::filesystem::create_directories(dir / "fonts", ec);
                const auto path = dir / "fonts" / std::string{row.file};
                FILE* f = std::fopen(path.string().c_str(), "wb");
                if (f == nullptr || std::fwrite(ttf.data(), 1, ttf.size(), f) != ttf.size()) {
                    if (f != nullptr) {
                        std::fclose(f);
                    }
                    throw std::runtime_error("cannot write " + path.string());
                }
                std::fclose(f);
                fonts[std::string{row.name}] = "theme/fonts/" + std::string{row.file};
                kept.insert("fonts/" + std::string{row.file});
            } catch (const Cancelled&) {
                throw;
            } catch (const std::exception& e) {
                problem("fonts: " + std::string{row.name} + ": " + e.what());
            }
        }

        RemoveStale(dir, kept);
        const Json doc{{"v", 1}, {"colors", colors}, {"images", images}, {"fonts", fonts},
                       {"problems", problems}};
        if (!WritePyJson(dir / "theme.json", doc, JsonStyle::Indent1, false)) {
            throw std::runtime_error("cannot write theme/theme.json");
        }
        result = Json{{"colors", colors.size()}, {"images", images.size()},
                      {"fonts", fonts.size()}, {"problems", problems}};
        ctx.Log("theme: " + std::to_string(colors.size()) + " colors, " +
                std::to_string(images.size()) + " images, " + std::to_string(fonts.size()) + " fonts");
        ctx.Progress("theme", 1, 1, true);
    }

    Json Result() const override {
        return result;
    }

    std::vector<std::string> Check(const std::filesystem::path& out) const override {
        const Json doc = ReadJsonFile(out / "theme" / "theme.json");
        if (!doc.is_object() || doc.value("v", Json(nullptr)) != 1) {
            return {"theme/theme.json: missing or not JSON"};
        }
        std::vector<std::string> probs;
        const Json images = doc.value("images", Json::object());
        const Json fonts = doc.value("fonts", Json::object());
        if (!images.is_object() || !fonts.is_object()) {
            return {"theme/theme.json: images and fonts must be objects"};
        }
        for (const auto& [name, file] : images.items()) {
            if (!file.is_string() || !IsPng(out / file.get<std::string>())) {
                probs.push_back("theme: image " + name + ": missing or not a PNG");
            }
        }
        for (const auto& [name, file] : fonts.items()) {
            const auto bytes = file.is_string() ? ReadHostFile(out / file.get<std::string>())
                                                : std::nullopt;
            if (!bytes || bytes->size() < 12 || (*bytes)[0] != 0 || (*bytes)[1] != 1) {
                probs.push_back("theme: font " + name + ": missing or not TrueType");
            }
        }
        return probs;
    }

    u64 Bytes(const std::filesystem::path& out) const override {
        return FolderBytes(out / "theme");
    }

private:
    Json result = Json::object();
};

} // Anonymous namespace

std::unique_ptr<Part> MakeThemePart(const Json& options) {
    return std::make_unique<ThemePart>();
}

} // namespace CompanionAssets::Mk8dx
