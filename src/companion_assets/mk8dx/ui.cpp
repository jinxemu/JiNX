// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

// What the Mario Kart 8 Deluxe parts share: keys, the game's texts, the textures inside the UI's
// layout packs, and the cup table.

#include <algorithm>
#include <system_error>

#include "companion_assets/mk8dx/mk8dx.h"
#include "companion_assets/msbt.h"
#include "companion_assets/png.h"
#include "companion_assets/source.h"

namespace CompanionAssets::Mk8dx {

namespace {

constexpr std::string_view Messages = "Common.msbt";
// UI/<region><lang> folders to take the texts from, first that has them.
constexpr std::string_view Languages[] = {"USen", "EUen"};

constexpr std::string_view DriverPrefix = "tc_MapChara_";
constexpr std::string_view ItemPrefix = "tc_Item_";

// The cups' names: label = base + index (the base cups, then the Booster cups). The four base
// cups after the Thunder (Lightning) cup are the DLC cups, whose icons are named DLC02 to DLC05.
constexpr CupRow Cups[] = {
    {"mushroom", "Mushroom", 1301},   {"flower", "Flower", 1302},       {"star", "Star", 1303},
    {"special", "Special", 1304},     {"shell", "Shell", 1305},         {"banana", "Banana", 1306},
    {"leaf", "Leaf", 1307},           {"thunder", "Thunder", 1308},     {"egg", "DLC02", 1309},
    {"triforce", "DLC03", 1310},      {"crossing", "DLC04", 1311},      {"bell", "DLC05", 1312},
    {"booster00", "Charger00", 11601}, {"booster01", "Charger01", 11602}, {"booster02", "Charger02", 11603},
    {"booster03", "Charger03", 11604}, {"booster04", "Charger04", 11605}, {"booster05", "Charger05", 11606},
    {"booster06", "Charger06", 11607}, {"booster07", "Charger07", 11608}, {"booster08", "Charger08", 11609},
    {"booster09", "Charger09", 11610}, {"booster10", "Charger10", 11611}, {"booster11", "Charger11", 11612},
};

std::string MessagePack(std::string_view language) {
    return "UI/" + std::string{language} + "/message.sarc";
}

} // Anonymous namespace

std::string SafeKey(std::string_view name) {
    std::string key;
    for (const char ch : name) {
        const char lower = ch >= 'A' && ch <= 'Z' ? static_cast<char>(ch - 'A' + 'a') : ch;
        const bool ok = (lower >= 'a' && lower <= 'z') || (lower >= '0' && lower <= '9') || lower == '_';
        key.push_back(ok ? lower : '_');
    }
    return key;
}

std::string_view TextureBase(std::string_view name) {
    return name.substr(0, name.find_first_of("^+"));
}

std::optional<DriverIcon> DriverIconOf(std::string_view texture) {
    const auto name = TextureBase(texture);
    if (!name.starts_with(DriverPrefix)) {
        return std::nullopt;
    }
    auto stem = name.substr(DriverPrefix.size());
    std::size_t digits = 0;
    while (digits < stem.size() && stem[stem.size() - 1 - digits] >= '0' &&
           stem[stem.size() - 1 - digits] <= '9') {
        ++digits;
    }
    DriverIcon icon;
    for (const char ch : stem.substr(stem.size() - digits)) {
        icon.variant = std::min(icon.variant * 10 + (ch - '0'), 100000);
    }
    stem.remove_suffix(digits);
    if (stem.empty()) {
        return std::nullopt;
    }
    icon.key = SafeKey(stem);
    return icon;
}

std::optional<std::string> ItemKeyOf(std::string_view texture) {
    const auto name = TextureBase(texture);
    if (!name.starts_with(ItemPrefix) || name.size() == ItemPrefix.size()) {
        return std::nullopt;
    }
    return SafeKey(name.substr(ItemPrefix.size()));
}

std::string Texts::Get(int label) const {
    const auto it = labels.find(std::to_string(label));
    return it == labels.end() ? std::string{} : it->second;
}

Texts LoadTexts(GameFiles& files) {
    Texts out;
    for (const auto lang : Languages) {
        if (!files.Exists(MessagePack(lang))) {
            continue;
        }
        const auto pack = files.Pack(MessagePack(lang));
        if (pack->Contains(Messages)) {
            out.labels = Msbt::Parse(pack->Get(Messages));
            out.language = std::string{lang};
            break;
        }
    }
    return out;
}

std::vector<std::string> TextFiles(GameFiles& files) {
    std::vector<std::string> out;
    for (const auto lang : Languages) {
        if (files.Exists(MessagePack(lang))) {
            out.push_back(MessagePack(lang));
        }
    }
    return out;
}

std::string LocalizedPack(GameFiles& files, std::string_view file) {
    for (const auto lang : Languages) {
        const auto path = "UI/" + std::string{lang} + "/" + std::string{file};
        if (files.Exists(path)) {
            return path;
        }
    }
    return {};
}

void WriteImage(const std::filesystem::path& path, const Image& image, int level) {
    if (!WritePng(path, image, level)) {
        throw std::runtime_error("cannot write " + path.string());
    }
}

bool IsPng(const std::filesystem::path& path) {
    const auto bytes = ReadHostFile(path);
    return bytes && PngSize(*bytes);
}

std::map<std::string, Bntx::Texture, std::less<>> LayoutTextures(GameFiles& files,
                                                                 std::string_view pack,
                                                                 std::string_view member) {
    const auto outer = files.Pack(pack);
    if (!outer->Contains(member)) {
        throw MissingFile(std::string{pack} + ":" + std::string{member});
    }
    const auto bytes = outer->Get(member);
    const Sarc layout{std::vector<u8>(bytes.begin(), bytes.end())};
    for (const auto& name : layout.Names()) {
        const auto data = layout.Get(name);
        if (data.size() >= 4 && data[0] == 'B' && data[1] == 'N' && data[2] == 'T' && data[3] == 'X') {
            auto file = std::make_shared<const std::vector<u8>>(data.begin(), data.end());
            std::map<std::string, Bntx::Texture, std::less<>> out;
            for (auto& texture : Bntx::Parse(file)) {
                out.emplace(texture.name, std::move(texture));
            }
            return out;
        }
    }
    throw FormatError(std::string{member} + ": no BNTX in the layout pack");
}

Image TexturePicture(const Bntx::Texture& texture) {
    return Bntx::Decode(Bntx::RawMip(texture));
}

void RemoveStale(const std::filesystem::path& dir, const std::set<std::string>& keep) {
    std::error_code ec;
    std::vector<std::filesystem::path> stale;
    for (std::filesystem::recursive_directory_iterator it{dir, ec}, end; !ec && it != end;
         it.increment(ec)) {
        if (!it->is_directory() && !keep.contains(it->path().lexically_relative(dir).generic_string())) {
            stale.push_back(it->path());
        }
    }
    for (const auto& path : stale) {
        std::filesystem::remove(path, ec);
    }
}

std::span<const CupRow> CupRows() {
    return Cups;
}

int CupLabel(std::string_view cup) {
    for (const auto& row : Cups) {
        if (row.key == cup) {
            return row.label;
        }
    }
    return 0;
}

} // namespace CompanionAssets::Mk8dx
