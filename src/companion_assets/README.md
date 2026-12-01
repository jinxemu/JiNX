# Companion assets (`src/companion_assets`)

Builds the runtime assets of the Wayfarer companion app (map tiles, the reveal pictures and
outlines) **on the player's device, straight from the game file**: from the RomFS the game runs
(base + update), no RomFS dump, nothing prebuilt. It is a C++ port of the app repo's Python
builder (`tools/assets/jinx_companion_assets`, docs in its `docs/ASSETS.md`), which stays the spec: the
output layout, file names, JSON (byte for byte) and pixels are the Python's; only the PNG bytes
differ (other filters and zlib settings, same pixels).

The library has no dependency on `core/` or `video_core/`: only std, `common/common_types.h`,
nlohmann::json, zlib and `externals/bc_decoder`. JiNX's side is thin:

- `core/hle/service/companion/companion_assets.{h,cpp}`: the running game's RomFS as a `Source`,
  and the background build behind the bridge's `assets.build` message
  (`docs/ports/companion-service.md`).
- `yuzu/companion_assets_cli.{h,cpp}`: `JiNX --companion-assets ...` (below).

## Layout

| File | What | Python |
|---|---|---|
| `source.h` | `Source` (Read/List/Exists of RomFS paths) and `DirectorySource` | `romfs.py` (part) |
| `game_files.h` | plain files and pack (SARC) members, Yaz0 or zstd undone (`<rel>.zs` in a zs game); `MissingFile` | `romfs.py` |
| `zstd.h` | zstd frames, the game's dictionaries of `Pack/ZsDic.pack.zs` (JiNX's zstd library) | `zstd.py` |
| `astc.h` | ASTC 2D LDR blocks, astc.py operation by operation (HDR and reserved modes: the error color) | `astc.py` |
| `formats.h` | Yaz0, SARC, BYML (to ordered JSON) | `formats.py` |
| `msbt.h` | MSBT label -> text | `msbt.py` |
| `bntx.h` | BNTX parse, block-linear deswizzle, decode (BC1-5, BC7 through bc_decoder; ASTC; plain formats) | `bntx.py`, `bcn.py` |
| `bflyt.h`, `bflan.h` | layouts (materials, panes, text boxes) and their animations (color curves, texture patterns) | `bflyt.py`, `bflan.py` |
| `bffnt.h`, `fonts.h` | the bitmap font traced to a TrueType font; the obfuscated OpenType font decoded | `bffnt.py`, `fonts.py` |
| `pymath.h` | Python's floor division, `round()`, `sum()` of floats (compensated), slice bounds | - |
| `image.h` | RGBA image, `Half`, `PremultipliedHalf`, `Resize`, crop/paste (same arithmetic) | `image.py` |
| `png.h` | PNG write (zlib, atomic) and read (checks, tests) | `image.py` |
| `pyjson.h` | JSON text exactly as Python's `json.dump` (key order, separators, indent, float repr, escapes), `PyRound` | - |
| `pyvalue.h` | Python's `strip`, `lower`, truth, `==` and `int()` on values, `crc32` (sorting and filtering names as the Python) | - |
| `trace.h` | raster -> rings, area, Douglas-Peucker (same ring and corner order) | `trace.py` |
| `pyramid.h` | the tile pyramid of a cell grid, per unit, parallel, prioritized, resumable | `pyramid.py`, `botw/tiles.py` |
| `workers.h` | worker threads (niced), `Cancelled` | - |
| `builder.h` | `Part`, `Profile`, `Context`, `Builder` (stages, manifest, progress, resume, extract) | `cli.py` |
| `cli.h` | the shared command line | `cli.py` |
| `profiles.h` | the games: profile by schema, title id or RomFS marker | - |
| `botw/` | the BotW profile (`botw/1`), parts `tiles`, `icons`, `points`, `items`, `theme`, `recipes`, `reveal` | `botw/` |
| `totk/` | the TotK profile (`totk/1`, layers `sky`, `surface`, `depths`), parts `points`, `items`, `icons`, `recipes`, `tiles`, `reveal`, `theme` | `totk/` |
| `mk8dx/` | the Mario Kart 8 Deluxe profile (`mk8dx/1`), parts `courses`, `racers`, `items`, `cups`, `theme`; `camera.cpp` reads the course camera record and projects it; `ui.cpp` has what the parts share (keys, texts, textures in the UI's layout packs, the cup table) | - (no Python builder) |
| `tests/` | standalone CMake project: self test, build/extract/compare tool, synthetic RomFS, the `mk8dx` check | - |

Ported: `tiles` (`tiles/`), `reveal` (`tiles_hidden/`, `tiles_cells/`, `regions.json`,
`labels.json`), `icons` (`icons/`), `points` (`points.json`), `items` (`items.json`), `theme`
(`theme/`: `theme.json`, the PNGs, `fonts/`), `recipes` (`recipes.json`). The last five do all
their work in the `Meta` stage (icons on all workers), so the app is usable before the map
arrives; `items` and `recipes` share the stock list and display names (`botw/items.h`).

TotK (`totk/`) is ported too, every part: a profile with `zs` (files stored as `<rel>.zs`) and
three map layers, each a folder of the output (`<layer>/tiles/`, `<layer>/tiles_hidden/`, and for
surface and sky `tiles_cells/` and `regions.json`, for the depths `reveal.json`, each with
`labels.json`). `totk/mapdata.cpp` finds the regions (the OpenMask placement search, the letters
of each cell) with the Python's arithmetic. The hidden look counts all the tiles of its second
pyramid (levels 6+ from the 3000 px pictures) as the Python does (`PyramidSpec::count_min`).
The priority is per layer (`BuildPriority`): the player's layer's tiles come first and whole,
then the other layers' priority cells; `tiles_hidden/` the player's layer first.

`theme` runs in the Meta stage (well under a second). Its fonts are the Python's byte for byte
(the TrueType writer, the tracing, the float arithmetic including Python 3.12+'s compensated
`sum()`), and a failing piece is recorded in `theme.json` "problems" with the message Python's
exception gives (`'blyt/X.bflyt'`, `max() iterable argument is empty` in Python 3.14's words, ...).
The unchosen category tab (`categoryTab`) is empty on purpose (the game draws no frame there): it is
marked `"blank": true` in theme.json, and the blank check skips it.

TotK's `theme` (`totk/theme.cpp`, totk/theme.py) draws its own layout and material names from
`UI/LayoutArchive/Common.Product.140.Nin_NX_NVN.blarc` (ASTC textures) with the helpers both games
share (`theme_kit.h`: the archive, tinting, 9-slice windows, icon pieces, markers, the image writer,
the check), and places the tile and description art with `totk/layout.h` (layout.py's pane tree: a
pane may own several pas1/pae1 blocks, so the parents are tracked as the game does). Its fonts are
the three OpenType fonts of `Font/Font.Nin_NX_NVN.bfarc`, decoded, with the family from the name
table. The made-up inputs for the comparison are `tests/synthetic_theme_totk.py` (called by
`synthetic_totk.py`; `SYNTHETIC_THEME_BROKEN=1` leaves pieces out for the problem messages).

Mario Kart 8 Deluxe (`mk8dx/`, title id `0100152000022000`, RomFS marker `Common/Mush/Course.bin`) has
no Python builder: the file formats and the checks are this library's own, and its output is
specified by the app repo's `docs/ASSETS-MK8DX.md`. Its files are plain (no `zs`, no pack for the
course data). The `courses` part (Meta stage, all workers) writes `courses.json`,
`courses/<course>/map.png` and `courses/<course>/camera.json`:

- The picture is `Course/<folder>/course_maptexture.bntx` (one BC3 texture, 480 or 512 px), decoded
  and then made 4 times larger (1920 or 2048 px, `CrispUpscale` in `upscale.cpp`), because the app
  shows it at 2x to 5x and the game's picture has 4 x 4 block steps at its edges. The picture has an
  opaque light road and around it a soft dark glow (alpha falling from the road outward over about ten
  pixels). The road's color is carried a few pixels outward and enlarged with a Catmull-Rom (bicubic)
  filter; the enlarged road indicator at one half is the outline, and its signed distance field (exact
  Euclidean distance in output pixels, smoothed with a Gaussian of sigma 2 source pixels so the 4 x 4 block sawtooth of the game's alpha is gone) gives the edge alpha, a
  smoothstep over 1.5 pixels, so the outline is an anti-aliased curve. The glow is the source's own
  alpha and color of the pixels that are not road, premultiplied and filtered, so it is as smooth as the
  game's and has no band; the result is the edge over the glow. Inside the outline the alpha is 255 and
  far from the course it is the source's (0). Deterministic. The camera is `Course/<folder>/course_mapcamera.bin`: 11
  little-endian f32 (position, target, up, width, height), then a line feed (some files have a carriage
  return too; bytes after the 44th are ignored). It is an orthographic camera, so `toMap` is exactly
  affine (`mk8dx.h` has the formula); numbers are written with 6 digits. `camera.json` is in the pixels
  of `map.png`: `width` and `height` are its size, `toMap` is made for that size and `fit` is the box
  of the source pixels with alpha above 0, grown by 2 percent of its larger side, made square around
  its center and moved inside the picture, times 4.
- The course key is the folder name lower-cased, every character outside `a-z0-9_` replaced by `_`
  (`Gu_MarioCircuit` -> `gu_mariocircuit`, `Cnsw_11` -> `cnsw_11`).
- Names come from the numbered labels of `Common.msbt` in `UI/USen/message.sarc` (`UI/EUen` when
  there is no USen). The four seasons of the Animal Crossing course share a label and a picture;
  the builder adds the season to their names (`Animal Crossing (summer)`).
- The course list, the cups and their order are a table in `mk8dx/courses.cpp`, not read from the
  game: the game's own list is a string in the executable and the cup tables are built in code, and
  a RomFS `Source` lists files, not folders. The table holds each course's folder, the label of its
  name and its cup; the cups' names are labels too (1301-1312, and 11601-11612 for the Booster
  cups). A course whose folder is not in the files is left out. The Booster courses run in the
  game's course id order and take consecutive labels; the 12 base cups' members were matched by
  name. `order` is the table's position (base cups, Booster cups, battle arenas).
- One course (`Bgc_LuigiMansion`, the multi-floor battle arena) has its `toMap` y coefficients
  (b and f) multiplied by 6.2: the game scales world height by that factor when it places map icons
  there. The per-course table is in `courses.cpp`; no other course is scaled.
- Battle arenas are in, marked `"battle": true`, cup `battle` and an empty `cupName` (no label for
  it was found in `Common.msbt`). A course without a usable map (no picture or camera, a camera with
  no direction, a blank picture) has no `map` and no `camera`, and no folder in the output.

The other parts (Meta stage) read the UI archives. Texture names carry a format mark
(`tc_Item_Star^l`); keys are made from the name without it, lower-cased, other characters `_`:

- `racers`: `racers.json` and `racers/<driver>_<variant>.png`. The 64x64 face icons are the
  `tc_MapChara_<Name>[NN]` textures of `UI/cmn/common.sarc` (`cm_L_CharaIcon_00.szs`, a Yaz0 pack
  whose one BNTX has a hash name). The driver key is `<Name>` without its color digits, the variant
  is the digits (0 when none): `tc_MapChara_Yoshi03` -> `yoshi`, 3. `LinkBotw` is its own driver (the
  game keeps two Link faces). Names are `Common.msbt` labels in a table in `racers.cpp` (matched
  by the face; one label per driver, not the colors'); the drivers come in the game's order. A Mii has
  no icon in the files, so `mii` is listed with empty `icons`. A driver with no label is named by the
  game's own spelling of the icon.
- `items`: `items.json` and `items/<item>.png`, the 192x192 `tc_Item_<Name>` textures of
  `rc_L_ItemBox_00.szs` in `UI/cmn/race.sarc` (triple items and the coins have their own). The game
  has no item texts, so there is no `name`.
- `cups`: `cups.json` and `cups/<cup>.png`, the 210x210 `ym_CupIcon<Name>_130x130^h.bntx` badge (the
  lit one; the `Nml` picture is a normal map and the `Line` ones outlines). The keys are the ones
  `courses.json` uses; the table in `ui.cpp` maps them to icon names (the four DLC base cups are
  `DLC02`-`DLC05`, the Booster cups `Charger00`-`11`) and to the name labels.
- `theme`: `player1`-`player4` are the middle pixel of the `tc_RC_<n>P_00` strips of
  `UI/USen/race.sarc` (`rc_L_Rank_00.szs`); `coin` is `ym_Coin_00` of `rc_L_LapCoin_00.szs`; the fonts
  are the BFFNTs of `UI/USen/font.sarc` traced with `Bffnt::Convert`: `race` = `turbo_PointNum`
  (digits), `title` = `turbo_MARIOFont`, `text` = `turbo_messageFontOutline_50`. These sheets have
  their cells one pixel wider than a cell apart (`ConvertOptions::pitch_x`), the number fonts hold
  full-width digits only (folded to ASCII too), and the two outlined fonts bake a half-coverage
  outline around full-coverage letters, so they are traced at 192 (the letter alone; their ink is
  wider than the width table, so that check is off for them). A piece that fails is left out and
  named in `problems`.

`BymlLoad` cuts a binary node whose stated length runs past the end of the file (this game's
`course_muunt.byaml` has one), as a Python slice does; nothing that parsed before changes.

## Parts and stages

A game is a `Profile` (schema, title id, the pack each packed file is in, a factory of its
`Part`s). A part implements:

```cpp
class Part {
    virtual std::string_view Name() const;                          // "tiles" (assets.json, --only)
    virtual std::vector<std::string> Required() const;              // must exist to build
    virtual std::vector<std::string> InputFiles(GameFiles&);        // exact files read (--companion-assets-extract)
    virtual Json Options() const;                                   // in the fingerprint, as cli.py has them
    virtual void Build(Context&, Stage);                            // called once per stage
    virtual Json Result() const;                                    // assets.json "result"
    virtual std::vector<std::string> Check(const fs::path&) const;  // problems (up-to-date check)
    virtual u64 Bytes(const fs::path&) const;
};
```

`Builder::Run()` calls every part's `Build()` for each stage in turn:

1. `Meta`: cheap files and the layouts: `tiles/meta.json`, `tiles_hidden/meta.json`,
   `tiles_cells/meta.json` (with every cell's mask and the list of pictures), `regions.json`,
   `labels.json`. A new small part (points, items, recipes, theme, icons) does all its work here.
2. `Priority`: what covers the priority cells. `tiles` writes every tile over them at every
   level; the levels above the units need the whole map, which is computed then without writing.
3. `Main`: `tiles_hidden/` everywhere.
4. `Rest`: the other `tiles/` and `tiles_cells/` (priority cells' pictures first).

The `Context` gives the files, the worker count (`RunWorkers`/`ParallelFor`, niced when the game
runs), the current priority (it can change while the build runs; pyramids reorder their pending
units), progress (`Progress(part, done, total)`, throttled, each event with a rising stamp), and a
resume state per part (`StateCopy`/`UpdateState`), kept in `<out>/assets-progress.json`.

## Output, up to date, resume

- Files go into `<out>` (the app's `dataDir/botw-1`) in place, each one atomically (`.tmp` +
  rename); the folders fill while the app may be showing them. Unlike the Python builder no folder
  is swapped at the end, so the `meta.json` files are written first. `theme/` is written the same way, `theme.json`
  last, and the files the build did not make are removed after it (theme.py swaps in a new folder).
- `<out>/assets.json` is the Python's manifest (`version`, `tool`, `romfs`, `parts.<part>`:
  `fingerprint`, `builtAt`, `seconds`, `bytes`, `result`, `problems`), plus `title`. A part's
  fingerprint is `JiNX/<BuilderVersion>|<title id>|<build id>|<version>|<options>`: the game's
  identity, not file times. Raise `BuilderVersion` (`builder.h`) whenever the output changes.
- A stopped build (game closed) leaves `assets-progress.json` with the units, pictures and stamp
  done; the next build with the same fingerprint goes on from there.

## Speed

A pyramid is built per unit (a level-4 tile with its 8 x 8 level-7 tiles): a unit decodes only
the part of each cell picture it samples, so a tile is never partial and nothing is held per row.
Units run on all cores in priority order. On a 10-core Apple M-series Mac the synthetic full-size
map (tests below) takes 7 s for `tiles` and 4 s for `reveal`, 11 s in all; the Python builder
takes 209 s and 353 s on the same input. Half of the time is zlib: PNGs are written at level 3
(`--png-level`, 6 is about twice as slow for ~10% smaller files). The float arithmetic is the
Python's operation by operation, so the library is built with `-ffp-contract=off` (a fused
multiply-add changes the area-resize results).

## Pruning

The pyramid folders (`tiles/`, `tiles_hidden/`, `tiles_cells/`, per layer) fill in place, so when
a part's build is complete (the end of its last stage, also after a resume) every file in them that
the build did not produce is removed, with the folders left empty (`prune.h`): old zoom levels,
cells and variants of other options or game versions, leftover `.tmp`/`.cpt` files. What a build
produces is its final tile set: the tile positions of its layout that are not blank. Which are
blank is found while building and kept per unit (a bit mask over the unit's tiles; per cell
picture for `tiles_cells`) in the resume state, so a build resumed in another process still knows
its whole set. A pyramid whose units were built by a version without masks is not pruned (logged).
Only the part's own folders are touched; each folder's `meta.json` stays.

## Compaction

After a complete build `Builder::Compact()` (`compact.h`) encodes every PNG of the output again,
losslessly: per image the row filters (none, sub, up, average, Paeth, and the per-row choice) are
ranked at zlib level 1, the best one is deflated at level 9 with both zlib strategies, and the file
is replaced only when the result is smaller and decodes to the same rows. One file at a time:
`<name>.png.cpt` next to it, then a rename over it, so the app never sees a partial file and the
extra space is one file. Leftover `.cpt` files of an interrupted run are removed first. A cursor
(the last file done, in sorted order) is saved to `assets-progress.json` (`compact`) every 64 files
and every 2 s; a stopped run goes on from it, and files done after the last save carry the `wfCp`
chunk and are skipped at once. It is recorded as finished for the build it ran on (the parts'
fingerprints and build times), so it runs once per build; at the end `assets.json`'s `bytes` are
measured again (fingerprints and `Check()` are untouched). In a running game it works on one
thread at `SCHED_IDLE`, nice 19 and the idle I/O class, half of the time; the CLI runs it at full
speed after a build (`--no-compact` leaves it out, `--compact-only` runs only it).

On the synthetic BotW output (3815 PNGs, 183.6 MB, zoom levels reduced) it took 70 s on one Apple
M-series core at full speed (about 0.3-0.6 s per MB depending on the folder) and made it 14.5%
smaller on disk. Per folder, the compacted size against the Python writer's encoding of the same
pixels (no filter, level 6): tiles 25.1 vs 26.4 MB, tiles_hidden 15.0 vs 17.5, tiles_cells 36.3 vs
38.3, icons 9.9 vs 12.1 (the Python writes icons at level 9; this estimate used 6).

## Command line

```
JiNX --companion-assets --game <file> --out <dir> [--priority H-4,G-4] [--jobs N]   # botw/1, totk/1, mk8dx/1
      [--priority surface:H-4,G-4/depths:A-1] [--layer surface]       # totk/1
      [--only tiles,reveal] [--force] [--max-zoom 3..7] [--hidden-zoom 3..7] [--cells-zoom 0..3]
      [--png-level 1..9] [--no-compact | --compact-only]
JiNX --companion-assets --romfs-dir <extracted RomFS> --out <dir> ...
JiNX --companion-assets-extract <dir> --game <file>     # copies the files the builder reads
```

`--game` opens the file through JiNX's loader with the installed update and the user's keys
(the same patched RomFS the running game gets) and prints the timings per part. The extract
folder is a RomFS layout the Python builder reads too, for comparisons on the device:
`jinx-companion-assets build --romfs <dir> --out <dir2> --only tiles,reveal`.

## Tests (standalone, any desktop)

```
cmake -S src/companion_assets/tests -B build-ca -DNLOHMANN_JSON_INCLUDE=<dir holding nlohmann/>
cmake --build build-ca
build-ca/companion_assets_tool selftest   # includes the MK8DX camera record, projection, height scale, fit and keys, and the BYML binary nodes
build-ca/companion_assets_tool mk8dx      # the mk8dx/1 build of a made-up RomFS, verified (below)
# also with -DCA_SANITIZE=ON (ASan + UBSan): a lifetime bug that clang builds survive crashes GCC builds
python3 src/companion_assets/tests/make_synthetic_romfs.py --companion <app repo>/tools/assets --out /tmp/romfs
build-ca/companion_assets_tool build --romfs /tmp/romfs --out /tmp/out-cpp --priority H-4
(cd <app repo>/tools/assets && python3 -m jinx_companion_assets.cli build --romfs /tmp/romfs --out /tmp/out-py --only tiles,theme,reveal)
build-ca/companion_assets_tool compare /tmp/out-py /tmp/out-cpp     # JSON bytes, PNG pixels
```

The synthetic RomFS has the game's layout and sizes (3000 and 840 px BC1 cells, block-linear,
15 towers, cells with up to four towers, a missing cell, transparent blocks, labels with
non-ASCII names) and made-up patterns only. The theme's inputs (`tests/synthetic_theme.py`) are a
made-up `Layout/Common.sblarc` (the layouts, animations and textures theme.py names, in both byte
orders and every plain and BCn format, random BC7 blocks included), a BFFNT of drawn glyphs whose
sheet the layout search has to find, and an obfuscated stand-in for the OpenType font;
`--theme-broken` leaves pieces out so the problem messages are compared too.

TotK the same way (made-up data only, `tests/synthetic_totk.py`: a trained and two raw made-up
dictionaries, the three layers' pictures at the game's sizes and ASTC block sizes, void extents and
random valid blocks, regions with borders inside the cells, A/B and nested states, the masks, the
LocationArea, message, pouch, tag and cooking tables, icons; `tests/synthetic_theme_totk.py` the
theme's archive and fonts):

```
python3 src/companion_assets/tests/synthetic_totk.py --companion <app repo>/tools/assets --out /tmp/totk
build-ca/companion_assets_tool build --romfs /tmp/totk --out /tmp/totk-cpp --priority surface:H-4/depths:A-1 --layer surface
(cd <app repo>/tools/assets && python3 -m jinx_companion_assets.cli build --game totk --romfs /tmp/totk --out /tmp/totk-py)
build-ca/companion_assets_tool compare /tmp/totk-py /tmp/totk-cpp
python3 src/companion_assets/tests/astc_blocks.py --companion <app repo>/tools/assets --out /tmp/astc.bin
build-ca/companion_assets_tool astc /tmp/astc.bin       # 560,000 blocks, every 2D size, sRGB and linear
```

On the 10-core Mac the TotK synthetic build takes 11 s in C++ (tiles 7 s, reveal 4 s) and about
22 minutes in Python (tiles 161 s, reveal 1166 s); 38,607 PNGs and 22 other files compare equal.

Mario Kart 8 Deluxe has no Python to compare with, so its whole build is checked against a made-up
RomFS with the game's layout and formats (`tests/synthetic_mk8dx.py`, needs numpy; no game data):

```
build-ca/companion_assets_tool mk8dx          # generates, builds with the profile (found by its marker file), verifies
build-ca/companion_assets_tool mk8dx --keep   # leaves the RomFS, expected.json and output in a temp folder
python3 src/companion_assets/tests/synthetic_mk8dx.py --out /tmp/mk --expect /tmp/mk.json
build-ca/companion_assets_tool mk8dx --romfs /tmp/mk --expect /tmp/mk.json --out /tmp/mk-out
```

The RomFS has 11 course folders (normal, Booster-style `Cnsw_*`, a battle arena, a 46-byte camera
record with a CR, a course with no map picture, one with a blank picture, one whose camera has no
direction, one with no name label, the two seasons that share a label, and a folder the course
table does not list), BC3 block-linear maps of 480 and 512 px with a transparent background,
`Common.msbt` in UTF-16 (an inline tag, non-ASCII text; a second language and a second message file
that must not be used), the layout packs as Yaz0 SARCs with unnamed members inside plain SARCs
(driver icons, items with a duplicate key and a texture that is not an item, the coin, the player
color strips), 210 px cup badges (not a multiple of the block) with a normal map that is not read,
and three small BFFNT fonts of drawn glyphs (full-width digits only, outlined letters, all three
code map kinds, a code shared by two letters). Pictures are drawn in 4 x 4 blocks of one color with
exact BC3 endpoints, so every decoded pixel is known; the blocks around the course have alpha 96, standing in
for the glow of the real pictures. The built `map.png` is 4x (1920 and 2048 px): the check reads each block's
color at a pixel where the bicubic filter stays inside the block, checks `toMap` and `fit` times 4, and that
the alpha across one outline falls from opaque to the glow within three pixels and does not rise going
outward (the game's blocks would make steps). The self test also checks that a long slanted edge stays
under 0.6 output pixel RMS from a straight line. The generator's `expected.json` holds the
files, the results in `assets.json`, keys, names, orders, sizes, `toMap` (computed from the camera for the 4x size,
to 2.5e-6), `fit`, a few pixels per picture, world points that must land on a marker block through
the built `camera.json`, and per font the glyph count and each code's contour count. Not covered:
the pixels of real BC3 encoders' blocks (the colors are exact, the picture is blocky), the Mii
face (the game has none), and the problem messages of a missing piece.

The self test checks the camera record (45 and
46 bytes, short and broken records refused), the projection against the matrices of three real
cameras (a straight-down view turned by its up vector, an oblique view where height moves the
picture, and an up vector of -y), the height scale and the fit. The real output is checked by projecting each
course's start line and AI path points through `toMap` onto `map.png`:

```
build-ca/companion_assets_tool build --romfs <extracted RomFS> --out <dir>      # --game mk8dx is detected
```

On the 4.0.1 RomFS (107 courses, every one with a map) the courses part takes 4.8 s on 12 cores
with the 4x pictures (0.8 s at 1x); the output is 83 MB (8 MB at 1x) and 68 MB after compaction (177 s,
one core; 6.6 MB and 20 s at 1x). The other parts take 0.3 s together
(52 drivers with 79 icons, 29 items, 24 cups, 4 colors, the coin and 3 fonts: 2.5 MB); the whole
build is 9.1 MB after compaction.
