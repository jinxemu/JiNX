// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

// Item icons (totk/icons.py): icons/<ItemName>.png (128 x 128) and icons/index.json from
// UI/Tex/Icon/<ItemName>.bntx.zs (one 256 x 256 ASTC texture each). <ItemName> is the actor's
// internal name, the one totk/1 item keys carry; dyed armor has its own picture.

#include <atomic>
#include <set>
#include <system_error>

#include "companion_assets/bntx.h"
#include "companion_assets/png.h"
#include "companion_assets/pyjson.h"
#include "companion_assets/totk/items.h"
#include "companion_assets/totk/totk.h"
#include "companion_assets/workers.h"

namespace CompanionAssets::Totk {

namespace {

constexpr int Size = 128;
constexpr int PngLevel = 9; // as icons.py

class IconsPart final : public Part {
public:
    std::string_view Name() const override {
        return "icons";
    }

    std::vector<std::string> Required() const override {
        return {std::string{ZsDicFile}};
    }

    std::vector<std::string> InputFiles(GameFiles& files) override {
        std::vector<std::string> out{std::string{ZsDicFile}};
        for (const auto& n : IconNames(files)) {
            out.push_back(std::string{IconDir} + "/" + n + std::string{IconExt});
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
        const auto names = IconNames(files);
        const auto dir = ctx.Out() / "icons";
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);

        // One bad file must not stop the rest: its message is kept, it gets no icon
        const int n = static_cast<int>(names.size());
        std::vector<std::string> errors(names.size());
        std::vector<char> made(names.size(), 0);
        std::atomic<u64> done{0};
        ParallelFor(ctx.Jobs(), ctx.LowPriority(), ctx.CancelFlag(), n, [&](int i) {
            const auto& name = names[static_cast<std::size_t>(i)];
            try {
                auto file = std::make_shared<const std::vector<u8>>(
                    files.Read(std::string{IconDir} + "/" + name + ".bntx"));
                const auto textures = Bntx::Find(file);
                const Image img = Resize(Bntx::Decode(Bntx::RawMip(textures.at(0))), Size, Size);
                if (!WritePng(dir / (name + ".png"), img, PngLevel)) {
                    throw std::runtime_error("cannot write " + name + ".png");
                }
                made[static_cast<std::size_t>(i)] = 1;
            } catch (const Cancelled&) {
                throw;
            } catch (const std::exception& e) {
                errors[static_cast<std::size_t>(i)] = name + ": " + e.what();
            }
            ctx.Progress("icons", ++done, static_cast<u64>(n));
        });

        Json items = Json::array();
        std::set<std::string> keep{"index.json"};
        for (std::size_t i = 0; i < names.size(); ++i) {
            if (made[i]) {
                items.push_back(names[i]);
                keep.insert(names[i] + ".png");
            }
        }
        if (!WritePyJson(dir / "index.json",
                         Json{{"version", 1}, {"size", Size}, {"items", items}}, JsonStyle::Indent0,
                         true)) {
            throw std::runtime_error("cannot write icons/index.json");
        }
        // The folder holds this build's icons only (the Python builder swaps in a new folder)
        std::vector<std::filesystem::path> stale;
        for (std::filesystem::directory_iterator it{dir, ec}, end; !ec && it != end;
             it.increment(ec)) {
            if (!keep.contains(it->path().filename().string())) {
                stale.push_back(it->path());
            }
        }
        for (const auto& p : stale) {
            std::filesystem::remove_all(p, ec);
        }
        Json errs = Json::array();
        u64 count = 0;
        for (const auto& e : errors) {
            if (!e.empty()) {
                if (errs.size() < 20) {
                    errs.push_back(e);
                }
                ++count;
            }
        }
        ctx.Log("icons: " + std::to_string(items.size()) + "/" + std::to_string(n) +
                (count ? ", " + std::to_string(count) + " failed" : ""));
        result = Json{{"icons", items.size()}, {"errors", errs}, {"errorCount", count}};
        ctx.Progress("icons", static_cast<u64>(n), static_cast<u64>(n), true);
    }

    Json Result() const override {
        return result;
    }

    std::vector<std::string> Check(const std::filesystem::path& out) const override {
        // botw/icons.check
        const auto dir = out / "icons";
        const Json idx = ReadJsonFile(dir / "index.json");
        if (!idx.is_object()) {
            return {"icons/index.json: missing or not JSON"};
        }
        const Json items = idx.value("items", Json(nullptr));
        if (!items.is_array() || items.empty()) {
            return {"icons/index.json: no items"};
        }
        const Json size = idx.value("size", Json(nullptr));
        std::vector<std::string> probs;
        for (const auto& item : items) {
            const std::string n = item.is_string() ? item.get<std::string>() : item.dump();
            const auto data = ReadHostFile(dir / (n + ".png"));
            const auto wh = data ? PngSize(*data) : std::nullopt;
            if (!wh) {
                probs.push_back("icons/" + n + ".png: " + (data ? "not a PNG" : "missing"));
            } else if (!size.is_number() || wh->first != JsonInt(size) ||
                       wh->second != JsonInt(size)) {
                probs.push_back("icons/" + n + ".png: " + std::to_string(wh->first) + "x" +
                                std::to_string(wh->second));
            }
        }
        return probs;
    }

    u64 Bytes(const std::filesystem::path& out) const override {
        return FolderBytes(out / "icons");
    }

private:
    Json result = Json::object();
};

} // Anonymous namespace

std::unique_ptr<Part> MakeIconsPart(const Json& options) {
    return std::make_unique<IconsPart>();
}

} // namespace CompanionAssets::Totk
