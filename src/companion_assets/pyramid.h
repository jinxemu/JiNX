// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

// A tile pyramid made from a grid of square map cells (pyramid.py / botw/tiles.py), built per
// "unit" (a level-4 tile and everything under it) instead of row by row: every unit decodes only
// the parts of the cells it covers, units run in parallel in priority order, and each tile is
// written complete (all its cells decoded), atomically. The pixels are the Python's: nearest
// samples of the cells at the deepest level, Half() of four children above it.

#pragma once

#include <array>
#include <functional>
#include <future>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "companion_assets/bntx.h"
#include "companion_assets/builder.h"
#include "companion_assets/game_files.h"
#include "companion_assets/prune.h"

namespace CompanionAssets {

/// The map's grid of cells and the square the pyramid splits (tiles/meta.json).
struct MapGrid {
    std::string columns;              // one letter per column, west to east
    int rows = 0;                     // north to south
    double cell = 0;                  // world units per cell
    std::array<double, 4> bounds{};   // minX, minZ, maxX, maxZ
    double side = 0;                  // the square's side, from (minX, minZ)
    int tile = 256;

    int Cols() const {
        return static_cast<int>(columns.size());
    }
    std::string CellName(int c, int r) const {
        return std::string(1, columns[static_cast<std::size_t>(c)]) + "-" + std::to_string(r);
    }
};

/// The pictures a pyramid samples: one texture per cell.
struct CellSource {
    std::function<std::string(int c, int r)> path; // RomFS path of the cell's picture
    int cell_px = 0;  // the picture's width
    int halvings = 0; // Half() applied after decoding
    int Pixels() const {
        return cell_px >> halvings;
    }
};

/// Decoded (deswizzled) cell pictures shared by the pyramids of a part, least recently used
/// dropped beyond `capacity`. Missing files are remembered as missing.
class CellCache {
public:
    CellCache(GameFiles& files, std::size_t capacity);

    /// The cell's first texture, mip 0, or nullptr when the file is not there.
    std::shared_ptr<const Bntx::LinearMip> Get(const std::string& rel);

private:
    using Value = std::shared_ptr<const Bntx::LinearMip>;
    struct Entry {
        std::shared_future<Value> value;
        u64 used = 0;
    };

    GameFiles& files;
    const std::size_t capacity;
    std::mutex mutex;
    std::map<std::string, Entry, std::less<>> entries;
    u64 clock = 0;
};

/// Loads the first texture (mip 0) of a cell picture file (Yaz0 BNTX inside a BFRES or alone).
std::shared_ptr<const Bntx::LinearMip> LoadCellTexture(GameFiles& files, const std::string& rel);

struct PyramidSpec {
    std::string folder;     // under the output folder ("tiles")
    std::string state_key;  // its entry in the part's resume state
    std::string label;      // the "part" of its progress events
    MapGrid grid;
    CellSource source;
    int level = 0;          // the deepest level, sampled from the cells
    int write_min = 0;      // the levels written (others are only computed)
    int write_max = 0;
    /// Tiles() also counts the tiles of the levels count_min..write_min-1 that are computed but
    /// not written (TotK's hidden look counts its whole second pyramid); -1: not.
    int count_min = -1;
    /// A game with layers: the layer whose priority cells go first (Context::Priority(layer)).
    std::string priority_layer;
};

class Pyramid {
public:
    Pyramid(PyramidSpec spec, CellCache& cache);

    const PyramidSpec& Spec() const {
        return spec;
    }
    /// Reads what an earlier run finished (from ctx's resume state).
    void LoadState(Context& ctx);
    /// Builds the units not done yet; with priority_only those that cover a priority cell. The
    /// order follows ctx.Priority() as it changes.
    void BuildUnits(Context& ctx, bool priority_only);
    /// Builds the levels above the units (they need every unit; units not built yet are
    /// computed without being written).
    void BuildLow(Context& ctx);
    bool Done() const;
    /// Tiles written (all runs).
    u64 Tiles() const;
    /// The files (relative to the output folder) of the complete pyramid: every written tile,
    /// all runs together. nullopt while not Done(), or when a unit was built by a version that
    /// did not keep its tile mask (then nothing is pruned).
    std::optional<std::vector<std::string>> Files() const;

private:
    struct AxisSample {
        int cell; // -1: outside the map
        int px;
    };
    struct UnitResult {
        Image image; // the unit's own tile (empty when blank)
        u64 written = 0;
        TileMask mask; // over UnitTiles(unit)
    };
    struct TilePos {
        int z, x, y;
    };
    enum class UnitState { Pending, Running, Done };

    AxisSample Sample(int t, int i, double b0, double b1) const;
    UnitResult ProcessUnit(Context& ctx, int unit, bool write);
    void WriteTile(Context& ctx, int z, int x, int y, const Image& img) const;
    bool Touches(int unit, const std::vector<CellId>& cells) const;
    void SaveUnit(Context& ctx, int unit, u64 written, const TileMask& mask);
    /// The written-level tile positions of a unit, in the order ProcessUnit writes them.
    std::vector<TilePos> UnitTiles(int unit) const;
    void Report(Context& ctx, bool final);

    PyramidSpec spec;
    CellCache& cache;
    int unit_level = 0;
    int k = 1;                      // level tiles per unit side
    int cols_used = 0, rows_used = 0;
    int ucols = 0, urows = 0;
    double world_per_px = 0;
    bool needs_low = false;
    std::vector<std::vector<int>> unit_cols, unit_rows; // the cells each unit covers

    mutable std::mutex mutex;
    std::vector<UnitState> states;
    std::vector<u64> written;
    std::vector<std::optional<TileMask>> masks; // per unit, once done
    std::optional<std::vector<std::string>> low_files; // "z/x/y" written by BuildLow
    std::vector<Image> images;      // unit tiles kept for BuildLow
    std::vector<bool> have_image;
    bool low_done = false;
    u64 low_written = 0;
};

/// At the end of a complete build: removes from out/folder every file that the pyramids writing
/// there (all complete) did not produce, and the empty folders (prune.h). When a pyramid cannot
/// name its files (a unit built by an older version) nothing is removed. `extra`: more files of
/// the folder to keep (relative to the output folder).
void PrunePyramidFolder(Context& ctx, const std::string& folder,
                        const std::vector<const Pyramid*>& pyramids,
                        const std::set<std::string>& extra = {});

/// The same for a tiles_cells folder: every variant's tiles whose bit is set in masks
/// ({"<variant>": hex over CellVariantTiles(max_level, vmin)}); nothing when a mask is missing.
void PruneCellFolder(Context& ctx, const std::string& folder, const Json& masks,
                     const std::vector<std::string>& variants, int max_level, int vmin);

} // namespace CompanionAssets
