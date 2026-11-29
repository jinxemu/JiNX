// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

// The asset builder: runs a game profile's parts in stages (cheap files first, then the map the
// player has unlocked, then the rest), on all cores, resumable, with progress reports.
// See src/companion_assets/README.md.

#pragma once

#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#include "companion_assets/compact.h"
#include "companion_assets/formats.h"
#include "companion_assets/game_files.h"
#include "companion_assets/source.h"

namespace CompanionAssets {

/// Changes whenever the output of any part changes: a new version rebuilds everything.
inline constexpr std::string_view BuilderVersion = "1.1.0";

/// The game the files come from. The fingerprint of every part is made of this, the builder
/// version and the part's options, so an update of the game (or of JiNX) rebuilds.
struct GameIdentity {
    std::string title_id; // 16 hex digits
    std::string build;    // main NSO build id (hex), or anything that names the files
    std::string version;  // the update's version (display string or number)
    std::string origin;   // what the files were read from (for assets.json "romfs")
};

/// A map cell by grid column and row (BotW: column 0..11 = Z, A..K, row 0..9).
struct CellId {
    int c = 0;
    int r = 0;
    bool operator==(const CellId&) const = default;
};

/// What to build first. A game with one map layer (BotW) uses `cells`; a game with layers (TotK:
/// sky, surface, depths) has a list per layer, and the layer the player is on is built first.
struct BuildPriority {
    /// One layer's cells, most important first: the game's only layer, or in a game with layers
    /// the cells of `layer` (the profile's main layer when `layer` is empty) unless `layers`
    /// lists that layer too.
    std::vector<CellId> cells;
    /// A game with layers: layer -> its cells, most important first.
    std::vector<std::pair<std::string, std::vector<CellId>>> layers;
    /// The layer the player is on; empty: not known (the profile's main layer then).
    std::string layer;

    bool Empty() const {
        return cells.empty() &&
               std::all_of(layers.begin(), layers.end(),
                           [](const auto& l) { return l.second.empty(); });
    }
};

struct ProgressEvent {
    std::string part; // the folder or file being made ("tiles", "tiles_hidden", "regions", ...)
    u64 done = 0;
    u64 total = 0;
    u64 stamp = 0; // rises whenever new files landed since the last event
};

/// The order of work. Every part's Build() is called once per stage, all parts per stage.
enum class Stage {
    Meta,     // cheap files and the layout files (meta.json) the app needs first
    Priority, // what covers the priority cells (the map the player has unlocked)
    Main,     // the bulk that is needed everywhere
    Rest,     // everything else
};

struct BuildOptions {
    std::filesystem::path out;  // the game's data folder (the app's dataDir/botw-1)
    GameIdentity game;
    int jobs = 0;               // worker threads; 0 = all cores
    bool low_priority = false;  // nice the workers (in a running game)
    int png_level = 3;          // zlib level of the PNGs (3: about twice as fast as 6, ~10% larger)
    bool force = false;         // rebuild parts that are up to date
    std::vector<std::string> only; // parts to build; empty = all
    Json part_options = Json::object(); // {"<part>": {...}}, e.g. {"tiles": {"maxZoom": 7}}
    BuildPriority priority;             // cells to do first, most important first
    std::function<void(const ProgressEvent&)> on_progress;
    std::function<void(const std::string&)> log;
};

class Context;

/// One part of a game's assets (tiles, reveal, icons, ...). A new part implements this and is
/// added to its game profile.
class Part {
public:
    virtual ~Part() = default;

    /// The part's name in assets.json and --only ("tiles").
    virtual std::string_view Name() const = 0;
    /// Files and folders that must exist for the part to be built.
    virtual std::vector<std::string> Required() const = 0;
    /// The exact plain RomFS files the part reads (the packs by their own path), for
    /// `--companion-assets-extract`.
    virtual std::vector<std::string> InputFiles(GameFiles& files) = 0;
    /// The options that change its output (part of the fingerprint), as cli.py has them.
    virtual Json Options() const = 0;
    /// Does the stage's share of the work. Called for every stage in order; may do nothing.
    /// Throws FormatError/MissingFile when the data is not what it expects.
    virtual void Build(Context& ctx, Stage stage) = 0;
    /// The "result" of assets.json, after the last stage.
    virtual Json Result() const = 0;
    /// Problems with what is in out (empty: fine). Used for "up to date" as cli.py does.
    virtual std::vector<std::string> Check(const std::filesystem::path& out) const = 0;
    /// Bytes on disk of the part's output.
    virtual u64 Bytes(const std::filesystem::path& out) const = 0;
};

/// A game: what the builder knows of it, and its parts.
struct Profile {
    std::string game;     // "botw"
    std::string schema;   // "botw/1": the app's protocol schema, and dataDir/<schema with "-">
    std::string title_id; // the base title
    std::map<std::string, std::string, std::less<>> packed; // member -> pack
    std::function<std::vector<std::unique_ptr<Part>>(const Json& part_options)> make_parts;
    /// Cell names for priority lists ("H-4" -> {c, r}); nullopt for an unknown name.
    std::function<std::optional<CellId>(std::string_view)> parse_cell;
    /// The game's files are zstd compressed as "<name>.zs" (GameFiles).
    bool zs = false;
    /// A file every RomFS of the game has (romfs.find_root's marker).
    std::string root_marker;
    /// The map's layers ("sky", "surface", "depths"), each a folder of the output; empty: one
    /// layer, no folder.
    std::vector<std::string> layers;
    /// The layer a priority names no layer for: the one the player is most likely on.
    std::string main_layer;
};

/// What a part sees while it builds.
class Context {
public:
    Context(GameFiles& files_, const BuildOptions& options_, const std::atomic<bool>& cancel_);

    GameFiles& Files() {
        return files;
    }
    const std::filesystem::path& Out() const {
        return options.out;
    }
    int Jobs() const {
        return jobs;
    }
    bool LowPriority() const {
        return options.low_priority;
    }
    int PngLevel() const {
        return options.png_level;
    }
    const std::atomic<bool>& CancelFlag() const {
        return cancel;
    }
    /// Throws Cancelled when the build is being stopped.
    void CheckCancel() const;

    /// The current priority cells (they may change while the build runs) and a number that
    /// changes with them. A game with one layer: Priority(); with layers: Priority(layer) and the
    /// layer the player is on, PriorityLayer().
    std::vector<CellId> Priority() const;
    std::vector<CellId> Priority(std::string_view layer) const;
    std::string PriorityLayer() const;
    u64 PriorityVersion() const {
        return priority_version.load();
    }
    void SetPriority(BuildPriority p);

    /// Reports progress of `part`; throttled (about two events a second) unless final is set.
    void Progress(std::string_view part, u64 done, u64 total, bool final = false);
    void Log(const std::string& line) const;

    /// The resume state of the current part (kept in <out>/assets-progress.json): a JSON
    /// object the part reads at its first stage and changes under Update().
    Json StateCopy();
    void UpdateState(const std::function<void(Json&)>& fn);
    /// Writes assets-progress.json now (also done with every progress event).
    void SaveState();

private:
    friend class Builder;

    GameFiles& files;
    const BuildOptions& options;
    const std::atomic<bool>& cancel;
    int jobs;

    mutable std::mutex priority_mutex;
    BuildPriority priority;
    std::atomic<u64> priority_version{0};

    std::mutex state_mutex;
    Json progress_doc = Json::object(); // the whole assets-progress.json
    std::string current_part;
    u64 stamp = 0;
    std::chrono::steady_clock::time_point last_event{};
};

struct CompactSummary {
    bool ran = false;      // false: nothing to do (no complete build, or compacted before)
    bool finished = false; // every PNG looked at (Cancelled is thrown when stopped)
    u64 files = 0;
    u64 rewritten = 0;
    u64 bytes_before = 0; // of the files rewritten
    u64 bytes_after = 0;
    double seconds = 0;
};

struct BuildSummary {
    bool ok = false;
    std::vector<std::string> failed;  // "part: message"
    std::vector<std::string> skipped; // up to date
    Json parts = Json::object();      // part -> {"seconds", "result", "problems"}
};

/// Runs a profile's parts into options.out. One Builder per build; Run() blocks until done,
/// failed or cancelled (Cancelled is thrown then, the resume state stays on disk).
class Builder {
public:
    Builder(const Profile& profile, Source& source, BuildOptions options);

    BuildSummary Run();
    /// After a complete Run() (or on its own over a built output): the compaction stage
    /// (compact.h), resumed from assets-progress.json's "compact" cursor. Its progress goes to
    /// on_progress as part "compact" (the stamp does not move: no new files). Recorded as finished
    /// for the build it ran on, so it runs once per build; at the end assets.json's "bytes" are
    /// measured again. Throws Cancelled when stopped.
    CompactSummary Compact(bool idle, double duty);
    /// From any thread: stop at the next check.
    void Cancel() {
        cancel = true;
    }
    /// From any thread: new priority cells, used from the next unit of work on.
    void SetPriority(BuildPriority p);

    /// The fingerprint of a part as assets.json records it.
    std::string Fingerprint(const Part& part) const;
    /// Copies every file the selected parts read into dir (a RomFS layout), plus the folders the
    /// Python builder expects. Returns the number of files.
    std::size_t Extract(const std::filesystem::path& dir);

private:
    /// A game with layers: `cells` moved to the list of their layer, the layer named.
    BuildPriority Normalized(BuildPriority p) const;

    const Profile& profile;
    Source& source;
    BuildOptions options;
    std::atomic<bool> cancel{false};
    GameFiles files;
    Context ctx;
};

/// Disk use of a folder (files only).
u64 FolderBytes(const std::filesystem::path& dir);
u64 FileBytes(const std::filesystem::path& file);

/// Reads a JSON file into an ordered document; null when it is missing or not JSON.
Json ReadJsonFile(const std::filesystem::path& path);

} // namespace CompanionAssets
