// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

// The cups part: cups.json and cups/<cup>.png.
//
// Each cup has a few pictures (UI/cmn/race/ym_CupIcon<Name>_*.bntx). The one used is the
// 130x130 badge (the colored, ready-lit one): the "Nml" picture is a normal map the game lights
// in a shader, and the "Line" ones are outlines. The cup keys are the ones courses.json uses;
// the table of keys and icon names is in ui.cpp. A cup's name is its label in Common.msbt.

#include <set>

#include "companion_assets/mk8dx/mk8dx.h"
#include "companion_assets/png.h"
#include "companion_assets/pyjson.h"

namespace CompanionAssets::Mk8dx {

namespace {

std::string IconFile(std::string_view icon) {
    return "UI/cmn/race/ym_CupIcon" + std::string{icon} + "_130x130^h.bntx";
}

class CupsPart final : public Part {
public:
    std::string_view Name() const override {
        return "cups";
    }

    std::vector<std::string> Required() const override {
        return {"UI/cmn/race"};
    }

    std::vector<std::string> InputFiles(GameFiles& files) override {
        std::vector<std::string> out;
        for (const auto& row : CupRows()) {
            if (files.Exists(IconFile(row.icon))) {
                out.push_back(IconFile(row.icon));
            }
        }
        for (auto& text : TextFiles(files)) {
            out.push_back(std::move(text));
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
        const Texts texts = LoadTexts(files);
        if (texts.language.empty()) {
            ctx.Log("cups: no cup names (no UI/<region><lang>/message.sarc with Common.msbt)");
        }
        const auto root = ctx.Out() / "cups";
        std::set<std::string> kept{"cups.json"};
        Json cups = Json::object();
        Json unnamed = Json::array();
        int order = 0;
        for (const auto& row : CupRows()) {
            const auto path = IconFile(row.icon);
            if (!files.Exists(path)) {
                continue;
            }
            ctx.CheckCancel();
            const auto file = std::make_shared<const std::vector<u8>>(files.Read(path));
            const auto textures = Bntx::Parse(file);
            if (textures.empty()) {
                throw FormatError(path + ": no texture in the BNTX");
            }
            const std::string key{row.key};
            WriteImage(root / (key + ".png"), TexturePicture(textures.front()), ctx.PngLevel());
            kept.insert(key + ".png");
            auto name = texts.Get(row.label);
            if (name.empty()) {
                unnamed.push_back(key);
                name = key;
            }
            cups[key] = Json{{"name", name}, {"icon", "cups/" + key + ".png"}, {"order", order++}};
        }
        if (cups.empty()) {
            throw MissingFile("UI/cmn/race/ym_CupIcon*_130x130^h.bntx");
        }
        RemoveStale(root, kept);
        if (!WritePyJson(ctx.Out() / "cups.json", Json{{"v", 1}, {"cups", cups}}, JsonStyle::Indent0,
                         false)) {
            throw std::runtime_error("cannot write cups.json");
        }
        result = Json{{"cups", cups.size()}, {"unnamed", unnamed}, {"language", texts.language}};
        ctx.Log("cups: " + std::to_string(cups.size()) + " cups");
        ctx.Progress("cups", 1, 1, true);
    }

    Json Result() const override {
        return result;
    }

    std::vector<std::string> Check(const std::filesystem::path& out) const override {
        const Json doc = ReadJsonFile(out / "cups.json");
        const Json list = doc.is_object() ? doc.value("cups", Json(nullptr)) : Json(nullptr);
        if (!doc.is_object() || doc.value("v", Json(nullptr)) != 1 || !list.is_object() ||
            list.empty()) {
            return {"cups.json: missing or no cups"};
        }
        std::vector<std::string> probs;
        for (const auto& [key, cup] : list.items()) {
            const Json icon = cup.is_object() ? cup.value("icon", Json(nullptr)) : Json(nullptr);
            if (!icon.is_string() || !IsPng(out / icon.get<std::string>())) {
                probs.push_back("cups/" + key + ".png: missing or not a PNG");
            }
        }
        return probs;
    }

    u64 Bytes(const std::filesystem::path& out) const override {
        return FolderBytes(out / "cups") + FileBytes(out / "cups.json");
    }

private:
    Json result = Json::object();
};

} // Anonymous namespace

std::unique_ptr<Part> MakeCupsPart(const Json& options) {
    return std::make_unique<CupsPart>();
}

} // namespace CompanionAssets::Mk8dx
