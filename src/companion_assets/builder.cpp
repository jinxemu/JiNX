// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <ctime>
#include <system_error>
#include <thread>

#include "companion_assets/builder.h"
#include "companion_assets/png.h"
#include "companion_assets/pyjson.h"
#include "companion_assets/workers.h"

namespace CompanionAssets {

namespace {

constexpr auto EventInterval = std::chrono::milliseconds(500);
constexpr std::string_view ProgressFile = "assets-progress.json";
constexpr std::string_view ManifestFile = "assets.json";

double Seconds(std::chrono::steady_clock::duration d) {
    return std::chrono::duration<double>(d).count();
}

// Python's json.dumps(options, sort_keys=True) (default separators), for the fingerprint.
std::string SortedOptions(const Json& options) {
    if (!options.is_object()) {
        return PyJsonDump(options, JsonStyle::Indent1, true);
    }
    std::vector<std::string> keys;
    for (const auto& [k, v] : options.items()) {
        keys.push_back(k);
    }
    std::sort(keys.begin(), keys.end());
    std::string out = "{";
    for (std::size_t i = 0; i < keys.size(); ++i) {
        out += (i ? ", " : "") + PyJsonDump(keys[i], JsonStyle::Compact, true) + ": " +
               PyJsonDump(options.at(keys[i]), JsonStyle::Compact, true);
    }
    return out + "}";
}

} // Anonymous namespace

u64 FileBytes(const std::filesystem::path& file) {
    std::error_code ec;
    const auto size = std::filesystem::file_size(file, ec);
    return ec ? 0 : static_cast<u64>(size);
}

u64 FolderBytes(const std::filesystem::path& dir) {
    u64 total = 0;
    std::error_code ec;
    for (std::filesystem::recursive_directory_iterator it{dir, ec}, end; !ec && it != end;
         it.increment(ec)) {
        if (it->is_regular_file(ec)) {
            total += FileBytes(it->path());
        }
    }
    return total;
}

Json ReadJsonFile(const std::filesystem::path& path) {
    const auto data = ReadHostFile(path);
    if (!data) {
        return nullptr;
    }
    auto doc = Json::parse(data->begin(), data->end(), nullptr, false);
    return doc.is_discarded() ? Json(nullptr) : doc;
}

// ---------------------------------------------------------------------------------------------
// Context

Context::Context(GameFiles& files_, const BuildOptions& options_, const std::atomic<bool>& cancel_)
    : files{files_}, options{options_}, cancel{cancel_},
      jobs{options_.jobs > 0 ? options_.jobs
                             : static_cast<int>(std::max(1u, std::thread::hardware_concurrency()))},
      priority{options_.priority} {}

void Context::CheckCancel() const {
    if (cancel) {
        throw Cancelled{};
    }
}

std::vector<CellId> Context::Priority() const {
    std::scoped_lock lk{priority_mutex};
    return priority.cells;
}

std::vector<CellId> Context::Priority(std::string_view layer) const {
    std::scoped_lock lk{priority_mutex};
    for (const auto& [name, cells] : priority.layers) {
        if (name == layer) {
            return cells;
        }
    }
    return {};
}

std::string Context::PriorityLayer() const {
    std::scoped_lock lk{priority_mutex};
    return priority.layer;
}

void Context::SetPriority(BuildPriority p) {
    std::scoped_lock lk{priority_mutex};
    priority = std::move(p);
    ++priority_version;
}

void Context::Log(const std::string& line) const {
    if (options.log) {
        options.log(line);
    }
}

Json Context::StateCopy() {
    std::scoped_lock lk{state_mutex};
    return progress_doc["parts"][current_part]["state"];
}

void Context::UpdateState(const std::function<void(Json&)>& fn) {
    std::scoped_lock lk{state_mutex};
    fn(progress_doc["parts"][current_part]["state"]);
}

void Context::SaveState() {
    std::scoped_lock lk{state_mutex};
    progress_doc["stamp"] = stamp;
    WritePyJson(options.out / ProgressFile, progress_doc, JsonStyle::Compact, false);
}

void Context::Progress(std::string_view part, u64 done, u64 total, bool final) {
    std::scoped_lock lk{state_mutex};
    const auto now = std::chrono::steady_clock::now();
    if (!final && now - last_event < EventInterval) {
        return;
    }
    last_event = now;
    ++stamp;
    progress_doc["stamp"] = stamp;
    WritePyJson(options.out / ProgressFile, progress_doc, JsonStyle::Compact, false);
    if (options.on_progress) {
        options.on_progress(ProgressEvent{std::string{part}, done, total, stamp});
    }
}

// ---------------------------------------------------------------------------------------------
// Builder

Builder::Builder(const Profile& profile_, Source& source_, BuildOptions options_)
    : profile{profile_}, source{source_}, options{std::move(options_)},
      files{source_, profile_.packed, profile_.zs}, ctx{files, options, cancel} {
    ctx.SetPriority(Normalized(options.priority));
}

BuildPriority Builder::Normalized(BuildPriority p) const {
    if (profile.layers.empty()) {
        return p;
    }
    const auto known = [&](const std::string& l) {
        return std::find(profile.layers.begin(), profile.layers.end(), l) != profile.layers.end();
    };
    if (!known(p.layer)) {
        p.layer = profile.main_layer;
    }
    // Only the profile's layers, each once (the first list wins)
    std::vector<std::pair<std::string, std::vector<CellId>>> layers;
    for (auto& [name, cells] : p.layers) {
        if (known(name) && std::none_of(layers.begin(), layers.end(),
                                        [&](const auto& l) { return l.first == name; })) {
            layers.emplace_back(name, std::move(cells));
        }
    }
    if (!p.cells.empty() && std::none_of(layers.begin(), layers.end(),
                                         [&](const auto& l) { return l.first == p.layer; })) {
        layers.emplace_back(p.layer, std::move(p.cells));
    }
    p.cells.clear();
    p.layers = std::move(layers);
    return p;
}

void Builder::SetPriority(BuildPriority p) {
    ctx.SetPriority(Normalized(std::move(p)));
}

std::string Builder::Fingerprint(const Part& part) const {
    // "edinx/" (the old name) stays: a new prefix would rebuild every game's Wayfarer art
    return "edinx/" + std::string{BuilderVersion} + "|" + options.game.title_id + "|" +
           options.game.build + "|" + options.game.version + "|" + SortedOptions(part.Options());
}

std::size_t Builder::Extract(const std::filesystem::path& dir) {
    auto parts = profile.make_parts(options.part_options);
    std::vector<std::string> wanted;
    for (const auto& part : parts) {
        if (!options.only.empty() &&
            std::find(options.only.begin(), options.only.end(), part->Name()) ==
                options.only.end()) {
            continue;
        }
        for (auto& rel : part->InputFiles(files)) {
            if (std::find(wanted.begin(), wanted.end(), rel) == wanted.end()) {
                wanted.push_back(std::move(rel));
            }
        }
        for (const auto& rel : part->Required()) {
            // Folders the Python builder checks for exist even when no file in them is read
            if (rel.find('.') == std::string::npos) {
                std::error_code ec;
                std::filesystem::create_directories(dir / rel, ec);
            }
        }
    }
    std::atomic<std::size_t> copied{0};
    std::mutex error_mutex;
    std::string error;
    ParallelFor(ctx.Jobs(), false, cancel, static_cast<int>(wanted.size()), [&](int i) {
        const auto& rel = wanted[static_cast<std::size_t>(i)];
        const auto data = source.Read(rel);
        if (!data) {
            return;
        }
        if (!WriteFileAtomic(dir / rel, *data)) {
            std::scoped_lock lk{error_mutex};
            error = "cannot write " + (dir / rel).string();
            return;
        }
        ++copied;
    });
    if (!error.empty()) {
        throw std::runtime_error(error);
    }
    return copied;
}

BuildSummary Builder::Run() {
    BuildSummary summary;
    std::error_code ec;
    std::filesystem::create_directories(options.out, ec);
    const auto& out = options.out;

    Json manifest = ReadJsonFile(out / ManifestFile);
    if (!manifest.is_object()) {
        manifest = Json::object();
    }
    {
        Json doc = ReadJsonFile(out / ProgressFile);
        if (!doc.is_object()) {
            doc = Json::object();
        }
        if (!doc.contains("parts") || !doc["parts"].is_object()) {
            doc["parts"] = Json::object();
        }
        ctx.stamp = static_cast<u64>(JsonInt(doc.value("stamp", Json(0))));
        doc["version"] = 1;
        ctx.progress_doc = std::move(doc);
    }
    ctx.Log("companion assets " + std::string{BuilderVersion} + ": " + options.game.origin +
            " -> " + out.string() + " (" + std::to_string(ctx.Jobs()) + " threads)");

    struct Active {
        Part* part;
        std::string fingerprint;
        std::chrono::steady_clock::duration elapsed{};
        bool failed = false;
    };
    auto parts = profile.make_parts(options.part_options);
    for (const auto& name : options.only) {
        if (std::none_of(parts.begin(), parts.end(),
                         [&](const auto& p) { return p->Name() == name; })) {
            summary.failed.push_back(name + ": unknown part");
        }
    }
    std::vector<Active> active;
    for (const auto& part : parts) {
        const std::string name{part->Name()};
        if (!options.only.empty() &&
            std::find(options.only.begin(), options.only.end(), name) == options.only.end()) {
            continue;
        }
        const auto fp = Fingerprint(*part);
        const auto& old = manifest.value("parts", Json::object()).value(name, Json::object());
        if (!options.force && old.value("fingerprint", "") == fp && part->Check(out).empty()) {
            ctx.Log(name + ": up to date");
            summary.skipped.push_back(name);
            continue;
        }
        std::vector<std::string> missing;
        for (const auto& rel : part->Required()) {
            if (!files.Exists(rel)) {
                missing.push_back(rel);
            }
        }
        if (!missing.empty()) {
            std::string list;
            for (const auto& m : missing) {
                list += (list.empty() ? "" : ", ") + m;
            }
            summary.failed.push_back(name + ": missing " + list);
            ctx.Log(name + ": FAILED, missing " + list);
            continue;
        }
        auto& entry = ctx.progress_doc["parts"][name];
        if (!entry.is_object() || entry.value("fingerprint", "") != fp) {
            entry = Json{{"fingerprint", fp}, {"state", Json::object()}};
        }
        active.push_back({part.get(), fp});
    }

    for (const Stage stage : {Stage::Meta, Stage::Priority, Stage::Main, Stage::Rest}) {
        for (auto& a : active) {
            if (a.failed) {
                continue;
            }
            {
                std::scoped_lock lk{ctx.state_mutex};
                ctx.current_part = a.part->Name();
            }
            const auto t0 = std::chrono::steady_clock::now();
            try {
                a.part->Build(ctx, stage);
            } catch (const Cancelled&) {
                ctx.SaveState();
                throw;
            } catch (const std::exception& e) {
                a.failed = true;
                summary.failed.push_back(std::string{a.part->Name()} + ": " + e.what());
                ctx.Log(std::string{a.part->Name()} + ": FAILED: " + e.what());
            }
            a.elapsed += std::chrono::steady_clock::now() - t0;
        }
        ctx.SaveState();
    }

    for (auto& a : active) {
        if (a.failed) {
            continue;
        }
        const std::string name{a.part->Name()};
        const auto problems = a.part->Check(out);
        const double seconds = PyRound(Seconds(a.elapsed), 1);
        Json probs = Json::array();
        for (const auto& p : problems) {
            probs.push_back(p);
        }
        manifest["version"] = 1;
        manifest["tool"] = "JiNX " + std::string{BuilderVersion};
        manifest["romfs"] = options.game.origin;
        manifest["title"] = Json{{"id", options.game.title_id},
                                 {"build", options.game.build},
                                 {"version", options.game.version}};
        if (!manifest.contains("parts") || !manifest["parts"].is_object()) {
            manifest["parts"] = Json::object();
        }
        manifest["parts"][name] = Json{{"fingerprint", a.fingerprint},
                                       {"builtAt", static_cast<s64>(std::time(nullptr))},
                                       {"seconds", seconds},
                                       {"bytes", a.part->Bytes(out)},
                                       {"result", a.part->Result()},
                                       {"problems", probs}};
        WritePyJson(out / ManifestFile, manifest, JsonStyle::Indent1, true);
        {
            std::scoped_lock lk{ctx.state_mutex};
            ctx.progress_doc["parts"].erase(name);
        }
        summary.parts[name] = Json{{"seconds", seconds}, {"result", a.part->Result()},
                                   {"problems", probs}};
        ctx.Log(name + ": done in " + PyFloatRepr(seconds) + " s" +
                (problems.empty() ? "" : ", " + std::to_string(problems.size()) + " problem(s)"));
        if (!problems.empty()) {
            summary.failed.push_back(name + ": " + problems.front());
        }
    }
    ctx.Progress("all", active.size(), active.size(), true);
    summary.ok = summary.failed.empty();
    return summary;
}

CompactSummary Builder::Compact(bool idle, double duty) {
    CompactSummary summary;
    const auto& out = options.out;
    Json manifest = ReadJsonFile(out / ManifestFile);
    if (!manifest.is_object() || !manifest.value("parts", Json(nullptr)).is_object() ||
        manifest["parts"].empty()) {
        return summary;
    }
    // The build compacted: its parts' fingerprints and build times. A part built again later
    // makes a new generation and compaction runs again (already compacted files are skipped fast).
    std::string generation;
    const Json parts_doc = manifest["parts"];
    for (const auto& [name, entry] : parts_doc.items()) {
        generation += name + "=" + entry.value("fingerprint", "") + "@" +
                      std::to_string(JsonInt(entry.value("builtAt", Json(0)))) + ";";
    }
    Json state;
    {
        std::scoped_lock lk{ctx.state_mutex};
        Json doc = ReadJsonFile(out / ProgressFile);
        if (doc.is_object()) {
            ctx.progress_doc = std::move(doc);
            ctx.stamp = static_cast<u64>(JsonInt(ctx.progress_doc.value("stamp", Json(0))));
        }
        state = ctx.progress_doc.value("compact", Json::object());
    }
    if (!state.is_object() || state.value("generation", "") != generation) {
        state = Json{{"generation", generation}};
    }
    if (state.value("finished", false)) {
        return summary;
    }
    summary.ran = true;
    const auto t0 = std::chrono::steady_clock::now();
    const auto save = [&](const Json& s) {
        std::scoped_lock lk{ctx.state_mutex};
        ctx.progress_doc["compact"] = s;
        WritePyJson(out / ProgressFile, ctx.progress_doc, JsonStyle::Compact, false);
    };
    auto last = std::chrono::steady_clock::time_point{};
    const auto report = [&](const CompactProgress& p) {
        const auto now = std::chrono::steady_clock::now();
        if (!options.on_progress || (!p.finished && now - last < std::chrono::seconds(1))) {
            return;
        }
        last = now;
        options.on_progress(ProgressEvent{"compact", p.done, p.total, ctx.stamp});
    };
    CompactSettings settings;
    settings.idle = idle;
    settings.duty = duty;
    const auto p = CompactFolder(out, settings, state, cancel, save, report);
    summary.finished = p.finished;
    summary.files = p.total;
    summary.rewritten = p.rewritten;
    summary.bytes_before = p.bytes_before;
    summary.bytes_after = p.bytes_after;
    summary.seconds = Seconds(std::chrono::steady_clock::now() - t0);
    // The parts' sizes on disk, measured again
    auto parts = profile.make_parts(options.part_options);
    for (const auto& part : parts) {
        const std::string name{part->Name()};
        if (manifest["parts"].contains(name) && manifest["parts"][name].is_object()) {
            manifest["parts"][name]["bytes"] = part->Bytes(out);
        }
    }
    WritePyJson(out / ManifestFile, manifest, JsonStyle::Indent1, true);
    ctx.Log("compact: " + std::to_string(p.rewritten) + " of " + std::to_string(p.total) +
            " PNGs smaller, " + std::to_string(p.bytes_before) + " -> " +
            std::to_string(p.bytes_after) + " bytes");
    return summary;
}

} // namespace CompanionAssets
