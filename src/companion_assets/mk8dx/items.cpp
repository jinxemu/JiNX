// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

// The items part: items.json and items/<item>.png.
//
// The held-item icons are the tc_Item_<Name> textures of the item box layout (UI/cmn/race.sarc:
// rc_L_ItemBox_00.szs); a triple item has an icon of its own (tc_Item_Banana3). The game has no
// text for the items, so items.json has no names: the app labels them itself.

#include <set>

#include "companion_assets/mk8dx/mk8dx.h"
#include "companion_assets/png.h"
#include "companion_assets/pyjson.h"

namespace CompanionAssets::Mk8dx {

namespace {

constexpr std::string_view IconPack = "UI/cmn/race.sarc";
constexpr std::string_view IconLayout = "rc_L_ItemBox_00.szs";

class ItemsPart final : public Part {
public:
    std::string_view Name() const override {
        return "items";
    }

    std::vector<std::string> Required() const override {
        return {std::string{IconPack}};
    }

    std::vector<std::string> InputFiles(GameFiles&) override {
        return {std::string{IconPack}};
    }

    Json Options() const override {
        return Json::object();
    }

    void Build(Context& ctx, Stage stage) override {
        if (stage != Stage::Meta) {
            return;
        }
        const auto textures = LayoutTextures(ctx.Files(), IconPack, IconLayout);
        const auto root = ctx.Out() / "items";
        std::set<std::string> kept{"items.json"};
        Json items = Json::object();
        for (const auto& [name, texture] : textures) {
            const auto key = ItemKeyOf(name);
            if (!key || items.contains(*key)) {
                continue;
            }
            ctx.CheckCancel();
            WriteImage(root / (*key + ".png"), TexturePicture(texture), ctx.PngLevel());
            kept.insert(*key + ".png");
            items[*key] = Json{{"icon", "items/" + *key + ".png"}};
        }
        if (items.empty()) {
            throw MissingFile("tc_Item_* in " + std::string{IconLayout});
        }
        RemoveStale(root, kept);
        if (!WritePyJson(ctx.Out() / "items.json", Json{{"v", 1}, {"items", items}},
                         JsonStyle::Indent0, false)) {
            throw std::runtime_error("cannot write items.json");
        }
        result = Json{{"items", items.size()}};
        ctx.Log("items: " + std::to_string(items.size()) + " icons");
        ctx.Progress("items", 1, 1, true);
    }

    Json Result() const override {
        return result;
    }

    std::vector<std::string> Check(const std::filesystem::path& out) const override {
        const Json doc = ReadJsonFile(out / "items.json");
        const Json list = doc.is_object() ? doc.value("items", Json(nullptr)) : Json(nullptr);
        if (!doc.is_object() || doc.value("v", Json(nullptr)) != 1 || !list.is_object() ||
            list.empty()) {
            return {"items.json: missing or no items"};
        }
        std::vector<std::string> probs;
        for (const auto& [key, item] : list.items()) {
            const Json icon = item.is_object() ? item.value("icon", Json(nullptr)) : Json(nullptr);
            if (!icon.is_string() || !IsPng(out / icon.get<std::string>())) {
                probs.push_back("items/" + key + ".png: missing or not a PNG");
            }
        }
        return probs;
    }

    u64 Bytes(const std::filesystem::path& out) const override {
        return FolderBytes(out / "items") + FileBytes(out / "items.json");
    }

private:
    Json result = Json::object();
};

} // Anonymous namespace

std::unique_ptr<Part> MakeItemsPart(const Json& options) {
    return std::make_unique<ItemsPart>();
}

} // namespace CompanionAssets::Mk8dx
