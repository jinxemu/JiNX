// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

// Tears of the Kingdom 1.4.3: the game profile (schema totk/1), wayfarer_assets/totk. Files are
// zstd compressed with the game's dictionaries (Pack/ZsDic.pack.zs). The map has three layers
// (sky, surface, depths), each its own folder of the output.

#pragma once

#include <bitset>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "companion_assets/builder.h"
#include "companion_assets/pyramid.h"

namespace CompanionAssets::Totk {

inline constexpr std::string_view Schema = "totk/1";
inline constexpr std::string_view TitleId = "0100F2C0115B6000";

/// The layers in the Python's order (tiles.LAYERS).
inline const std::vector<std::string> Layers{"sky", "surface", "depths"};

/// The map of each layer: 12 x 10 cells of 1000 units, columns Z, A..K, rows 0..9 (as BotW).
MapGrid Grid();
/// "H-4" -> {column 8, row 4}.
std::optional<CellId> ParseCell(std::string_view name);
std::string CellName(int c, int r);

// ---- mapdata.py --------------------------------------------------------------------------------

inline constexpr std::string_view MapDir = "UI/Map/MainField";

/// The file prefix of a layer's pictures: G surface, S sky, U depths.
char LayerPrefix(std::string_view layer);

/// (letters, state) -> the picture's RomFS path without ".zs".
using LodVariants = std::map<std::pair<std::string, std::string>, std::string>;
/// (column, row) -> lod -> variants.
using LayerCells = std::map<std::pair<int, int>, std::map<int, LodVariants>>;

/// The pictures of UI/Map/MainField by prefix ('G', 'S', 'U'): mapdata.catalog.
struct Catalog {
    std::map<char, LayerCells> prefixes;

    const LayerCells& Of(char prefix) const;
    /// The variants of a cell at a lod, or nullptr.
    const LodVariants* Variants(char prefix, int c, int r, int lod) const;
};
Catalog LoadCatalog(GameFiles& files);

/// mapdata.pick_state: the first state (deepest, then by name) with the all-revealed picture;
/// nullopt when there is none.
std::optional<std::string> PickState(const LodVariants& v, std::size_t n);
/// The most letters of any picture of a cell at a lod (0 for none).
std::size_t MaxLetters(const LodVariants& v);
/// mapdata.letter_count: the most letters of any picture of the cell, all lods.
std::size_t LetterCount(const LayerCells& cells, int c, int r);

/// The picture a plain (every region revealed) or hidden (none) tile is made of (tiles.layer_file);
/// empty when there is none.
std::string LayerFile(const Catalog& cat, std::string_view layer, bool plain, int c, int r, int lod);
/// The depths' hidden look: the surface's north-west cell, unrevealed (tiles.depths_hidden_file).
std::string DepthsHiddenFile(const Catalog& cat, int lod);

/// tiles.SOURCES: (lod, halvings, pixels per cell after halving) for a deepest level.
struct SourceChoice {
    int lod;
    int halvings;
    int px;
};
SourceChoice PickSource(int level);
/// A layer pyramid's meta.json (tiles.build_layer), before any graft.
Json LayerMeta(std::string_view layer, int max_zoom);

inline constexpr int MaskPx = 135;    // pixels per cell of the OpenMask pictures
inline constexpr int FootPx = 27;     // the placement search's resolution (LOD 4)
inline constexpr int Regions = 15;

using Foot = std::bitset<FootPx * FootPx>;

/// mapdata.analyze: where each region's mask lies and which region each letter of a cell is.
struct Analysis {
    struct Mask {
        int w = 0, h = 0;
        std::vector<u8> alpha;
    };
    std::vector<Mask> masks;                                // region nn at [nn - 1]
    std::vector<std::pair<int, int>> placement;             // [nn - 1] -> (column, row)
    std::vector<double> fit;                                // [nn - 1] -> mean IoU (rounded)
    std::map<std::pair<int, int>, std::vector<int>> letters; // cell -> region per letter (0: none)
    std::vector<std::pair<int, int>> unresolved;            // sorted
    /// cell -> [(region, mask pixels)] in the Python dict's insertion order
    std::map<std::pair<int, int>, std::vector<std::pair<int, int>>> touch;

    int Touch(int c, int r, int nn) const;
};
/// The files analyze() reads (for InputFiles): the 15 masks and the LOD 4 pictures compared.
std::vector<std::string> AnalysisFiles(const Catalog& cat);
Analysis Analyze(GameFiles& files, const Catalog& cat,
                 const std::function<void(const std::string&)>& log);

// ---- places.py ---------------------------------------------------------------------------------

inline constexpr std::string_view MessagePack = "Mals/USen.Product.142.sarc";
inline constexpr std::string_view LocationMessages = "LocationMsg/Location.msbt";

struct Marker {
    std::string field;
    std::string category;
    std::string id;
    double x = 0, y = 0, z = 0; // rounded to 2 digits
    std::string layer;
    int zoom = 0;
};
struct Places {
    std::vector<Marker> markers;
    std::map<std::string, std::string, std::less<>> names; // place id -> English
};
/// places.load
Places LoadPlaces(GameFiles& files);
/// The files LoadPlaces reads.
std::vector<std::string> PlaceFiles();
/// places.SAFE_ID
bool SafeId(std::string_view id);
/// places.DEFAULT_SHOW of a class ("District", "City", "SpotBig", "SpotMiddle", "SpotSmall").
int DefaultShow(std::string_view cls);

// ---- the parts ---------------------------------------------------------------------------------

std::unique_ptr<Part> MakePointsPart(const Json& options);
std::unique_ptr<Part> MakeItemsPart(const Json& options);
std::unique_ptr<Part> MakeIconsPart(const Json& options);
std::unique_ptr<Part> MakeRecipesPart(const Json& options);
std::unique_ptr<Part> MakeTilesPart(const Json& options);
std::unique_ptr<Part> MakeRevealPart(const Json& options);
std::unique_ptr<Part> MakeThemePart(const Json& options);

/// The profile: points, items, icons, recipes, tiles, reveal, theme (the Python's order).
const Profile& GetProfile();

/// The layers in build order: the player's (ctx.PriorityLayer()) first, then surface, sky,
/// depths.
std::vector<std::string> LayerOrder(const Context& ctx);

/// The stored path ("<rel>.zs" or rel) of each file that exists, for InputFiles.
std::vector<std::string> Stored(GameFiles& files, const std::vector<std::string>& rels);

} // namespace CompanionAssets::Totk
