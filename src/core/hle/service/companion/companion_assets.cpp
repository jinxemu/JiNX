// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <cstdlib>
#include <system_error>

#include <fmt/format.h>

#include "common/hex_util.h"
#include "common/logging.h"
#include "companion_assets/profiles.h"
#include "companion_assets/workers.h"
#include "core/core.h"
#include "core/file_sys/romfs.h"
#include "core/file_sys/vfs/vfs.h"
#include "core/hle/kernel/k_process.h"
#include "core/hle/result.h"
#include "core/hle/service/companion/companion_assets.h"
#include "core/hle/service/filesystem/filesystem.h"
#include "core/hle/service/filesystem/romfs_controller.h"
#include "core/hle/service/filesystem/save_data_controller.h"

namespace Service::Companion {

namespace CA = CompanionAssets;

// ---------------------------------------------------------------------------------------------
// The RomFS as a Source

VfsAssetSource::VfsAssetSource(FileSys::VirtualDir root_) : root{std::move(root_)} {}

std::optional<std::vector<u8>> VfsAssetSource::Read(std::string_view romfs_path) {
    std::scoped_lock lk{mutex};
    const auto file = root->GetFileRelative(romfs_path);
    if (file == nullptr) {
        return std::nullopt;
    }
    return file->ReadAllBytes();
}

std::vector<std::string> VfsAssetSource::List(std::string_view romfs_dir) {
    std::scoped_lock lk{mutex};
    std::vector<std::string> out;
    const auto dir = romfs_dir.empty() ? root : root->GetDirectoryRelative(romfs_dir);
    if (dir != nullptr) {
        for (const auto& file : dir->GetFiles()) {
            out.push_back(file->GetName());
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

bool VfsAssetSource::Exists(std::string_view romfs_path) {
    std::scoped_lock lk{mutex};
    return root->GetFileRelative(romfs_path) != nullptr ||
           root->GetDirectoryRelative(romfs_path) != nullptr;
}

std::string BuildIdHex(std::span<const u8> build_id) {
    std::size_t length = build_id.size();
    while (length > 8 && build_id[length - 1] == 0) {
        --length;
    }
    return Common::HexToString(build_id.first(length));
}

FileSys::VirtualDir OpenRunningRomFS(Core::System& system) {
    const auto* process = system.ApplicationProcess();
    if (process == nullptr) {
        return nullptr;
    }
    FileSystem::ProgramId program_id{};
    std::shared_ptr<FileSystem::SaveDataController> save;
    std::shared_ptr<FileSystem::RomFsController> romfs;
    if (system.GetFileSystemController().OpenProcess(&program_id, &save, &romfs,
                                                     process->GetProcessId()) != ResultSuccess ||
        romfs == nullptr) {
        return nullptr;
    }
    // The same call the game's own RomFS mount goes through: base, update and LayeredFS
    const auto file = romfs->OpenRomFSCurrentProcess();
    return file == nullptr ? nullptr : FileSys::ExtractRomFS(file);
}

// ---------------------------------------------------------------------------------------------
// The background build

struct AssetsJob::Run {
    std::string schema;
    std::filesystem::path out;
    std::mutex mutex;
    bool cancelled = false;
    bool finished = false;
    CA::BuildPriority priority;
    CA::Builder* builder = nullptr; // while it runs

    void Cancel() {
        std::scoped_lock lk{mutex};
        cancelled = true;
        if (builder != nullptr) {
            builder->Cancel();
        }
    }
};

AssetsJob::AssetsJob(Emit send_event_) : send_event{std::move(send_event_)} {}

AssetsJob::~AssetsJob() {
    Stop();
}

void AssetsJob::Stop() {
    std::thread t;
    {
        std::scoped_lock lk{mutex};
        if (current) {
            current->Cancel();
        }
        t = std::move(thread);
    }
    if (t.joinable()) {
        t.join();
    }
}

std::string AssetsJob::Start(const CA::Profile& profile, SourceFactory source, CA::GameIdentity game,
                             std::filesystem::path out, CA::BuildPriority priority) {
    std::scoped_lock lk{mutex};
    if (current) {
        std::scoped_lock rlk{current->mutex};
        if (!current->finished && !current->cancelled && current->schema == profile.schema &&
            current->out == out) {
            current->priority = priority;
            if (current->builder != nullptr) {
                current->builder->SetPriority(std::move(priority));
            }
            return "reprioritized";
        }
    }
    auto run = std::make_shared<Run>();
    run->schema = profile.schema;
    run->out = out;
    run->priority = priority;
    auto previous = current;
    if (previous) {
        previous->Cancel();
    }
    current = run;
    // The new thread waits for the previous build itself, so this never blocks its caller
    thread = std::thread([this, &profile, run, previous, old = std::move(thread),
                          source = std::move(source), game = std::move(game)]() mutable {
        if (old.joinable()) {
            old.join();
        }
        CA::LowerThreadPriority();
        const std::string schema = run->schema;
        try {
            const auto src = source();
            if (src == nullptr) {
                throw std::runtime_error("the game's files cannot be opened");
            }
            CA::BuildOptions options;
            options.out = run->out;
            options.game = std::move(game);
            options.low_priority = true;
            options.priority = run->priority;
            options.on_progress = [this, schema](const CA::ProgressEvent& e) {
                // Compaction is not building: its own kind, so a client showing the build's
                // progress does not take it for one
                const char* kind = e.part == "compact" ? "assets.compact" : "assets.progress";
                nlohmann::json ev{{"v", 1},          {"type", "event"},  {"kind", kind},
                                  {"schema", schema}, {"done", e.done},   {"total", e.total},
                                  {"stamp", e.stamp}};
                if (e.part != "compact") {
                    ev["part"] = e.part;
                }
                send_event(ev);
            };
            options.log = [](const std::string& line) {
                LOG_INFO(Service_Companion, "Assets: {}", line);
            };
            CA::Builder builder{profile, *src, options};
            {
                std::scoped_lock rlk{run->mutex};
                if (run->cancelled) {
                    throw CA::Cancelled{};
                }
                // A priority sent while the files were being opened
                builder.SetPriority(run->priority);
                run->builder = &builder;
            }
            const auto release = [&run] {
                std::scoped_lock rlk{run->mutex};
                run->builder = nullptr;
            };
            CA::BuildSummary summary;
            try {
                summary = builder.Run();
            } catch (...) {
                release();
                throw;
            }
            if (!summary.ok) {
                release();
            }
            if (summary.ok) {
                send_event({{"v", 1},
                      {"type", "event"},
                      {"kind", "assets.done"},
                      {"schema", schema},
                      {"out", run->out.string()},
                      {"skipped", summary.skipped},
                      {"parts", nlohmann::json::parse(summary.parts.dump())}});
                // Then, at idle priority and half duty, the output encoded again smaller. A stop
                // (game shutdown) is no failure: it goes on where it was next time.
                try {
                    const auto c = builder.Compact(true, 0.5);
                    if (c.ran) {
                        send_event({{"v", 1},
                                    {"type", "event"},
                                    {"kind", "assets.compacted"},
                                    {"schema", schema},
                                    {"files", c.files},
                                    {"rewritten", c.rewritten},
                                    {"bytesBefore", c.bytes_before},
                                    {"bytesAfter", c.bytes_after}});
                    }
                } catch (const CA::Cancelled&) {
                    LOG_INFO(Service_Companion, "Assets: compaction stopped, resumes next time");
                } catch (const std::exception& e) {
                    LOG_WARNING(Service_Companion, "Assets: compaction failed: {}", e.what());
                }
                release();
            } else {
                std::string message;
                for (const auto& f : summary.failed) {
                    message += (message.empty() ? "" : "; ") + f;
                }
                send_event({{"v", 1},          {"type", "event"}, {"kind", "assets.failed"},
                      {"schema", schema}, {"reason", "build"}, {"message", message}});
            }
        } catch (const CA::Cancelled&) {
            send_event({{"v", 1},          {"type", "event"}, {"kind", "assets.failed"},
                  {"schema", schema}, {"reason", "stopped"}, {"message", "The build was stopped."}});
        } catch (const std::exception& e) {
            LOG_ERROR(Service_Companion, "Assets: build failed: {}", e.what());
            send_event({{"v", 1},          {"type", "event"}, {"kind", "assets.failed"},
                  {"schema", schema}, {"reason", "build"}, {"message", e.what()}});
        }
        std::scoped_lock rlk{run->mutex};
        run->finished = true;
    });
    return "started";
}

// ---------------------------------------------------------------------------------------------
// The request

namespace {

nlohmann::json Refuse(const nlohmann::json& id, std::string_view reason, std::string_view message) {
    return {{"v", 1},          {"type", "result"}, {"id", id},
            {"status", "error"}, {"reason", reason}, {"message", message}};
}

// out must be absolute and inside $HOME (after resolving links); made when missing.
std::optional<std::filesystem::path> CheckOut(const nlohmann::json& value, std::string& why) {
    if (!value.is_string() || value.get<std::string>().empty()) {
        why = "\"out\" must be a folder path";
        return std::nullopt;
    }
    const std::filesystem::path out{value.get<std::string>()};
    if (!out.is_absolute()) {
        why = "\"out\" must be an absolute path";
        return std::nullopt;
    }
    const char* home = std::getenv("HOME");
    std::error_code ec;
    if (home == nullptr || home[0] == '\0') {
        why = "HOME is not set";
        return std::nullopt;
    }
    const auto home_dir = std::filesystem::weakly_canonical(home, ec);
    const auto resolved = std::filesystem::weakly_canonical(out, ec);
    if (ec) {
        why = "\"out\" cannot be resolved";
        return std::nullopt;
    }
    const auto rel = resolved.lexically_relative(home_dir);
    if (rel.empty() || rel.native().starts_with("..") || rel == ".") {
        why = "\"out\" must be inside the home folder";
        return std::nullopt;
    }
    std::filesystem::create_directories(resolved, ec);
    if (!std::filesystem::is_directory(resolved, ec)) {
        why = "\"out\" is not a folder and cannot be made";
        return std::nullopt;
    }
    return resolved;
}

} // Anonymous namespace

nlohmann::json HandleAssetsBuild(const nlohmann::json& request, const nlohmann::json& title,
                                 Core::System& system, AssetsJob& job) {
    const auto id = request.value("id", nlohmann::json{});
    const auto schema = request.value("schema", nlohmann::json{});
    const CA::Profile* found = schema.is_string() ? CA::ProfileForSchema(schema.get<std::string>()) : nullptr;
    if (found == nullptr) {
        return Refuse(id, "bad_schema", "Assets can be built for " + CA::SchemaList() + " only.");
    }
    const auto& profile = *found;
    if (!title.is_object() || title.value("id", "") != profile.title_id) {
        return Refuse(id, "wrong_game", "The running game is not the one of " + profile.schema + ".");
    }
    std::string why;
    const auto out = CheckOut(request.value("out", nlohmann::json{}), why);
    if (!out) {
        return Refuse(id, "bad_out", why);
    }
    CA::BuildPriority priority;
    const auto prio = request.value("priority", nlohmann::json::object());
    const auto cells_of = [&](const nlohmann::json& list, std::vector<CA::CellId>& cells,
                              std::string& error) {
        if (!list.is_array()) {
            error = "must be a list of cell names";
            return false;
        }
        for (const auto& name : list) {
            const auto cell = name.is_string() && profile.parse_cell
                                  ? profile.parse_cell(name.get<std::string>())
                                  : std::nullopt;
            if (!cell) {
                error = "not a map cell: " + name.dump();
                return false;
            }
            cells.push_back(*cell);
        }
        return true;
    };
    const auto known_layer = [&](const std::string& layer) {
        return std::find(profile.layers.begin(), profile.layers.end(), layer) != profile.layers.end();
    };
    if (prio.is_object()) {
        std::string error;
        if (prio.contains("cells") && !cells_of(prio["cells"], priority.cells, error)) {
            return Refuse(id, "bad_priority", "\"priority.cells\": " + error + ".");
        }
        if (prio.contains("layer")) {
            const auto& layer = prio["layer"];
            if (!layer.is_string() || !known_layer(layer.get<std::string>())) {
                return Refuse(id, "bad_priority",
                              "\"priority.layer\" must be a map layer of " + profile.schema + ".");
            }
            priority.layer = layer.get<std::string>();
        }
        if (prio.contains("layers")) {
            const auto& layers = prio["layers"];
            if (!layers.is_object()) {
                return Refuse(id, "bad_priority",
                              "\"priority.layers\" must be an object of layer -> cell names.");
            }
            for (const auto& [layer, list] : layers.items()) {
                if (!known_layer(layer)) {
                    return Refuse(id, "bad_priority", "Not a map layer of " + profile.schema + ": " + layer);
                }
                std::vector<CA::CellId> cells;
                if (!cells_of(list, cells, error)) {
                    return Refuse(id, "bad_priority", "\"priority.layers." + layer + "\": " + error + ".");
                }
                priority.layers.emplace_back(layer, std::move(cells));
            }
        }
    }
    CA::GameIdentity game;
    game.title_id = title.value("id", "");
    game.build = title.value("build", "");
    game.version = title.value("version", "");
    game.origin = "game " + game.title_id + " " + game.version + " (" + game.build + ")";
    const auto state = job.Start(
        profile,
        [&system]() -> std::shared_ptr<CA::Source> {
            auto dir = OpenRunningRomFS(system);
            return dir ? std::make_shared<VfsAssetSource>(std::move(dir)) : nullptr;
        },
        std::move(game), *out, std::move(priority));
    return {{"v", 1},
            {"type", "ack"},
            {"id", id},
            {"status", "ok"},
            {"state", state},
            {"schema", profile.schema},
            {"out", out->string()}};
}

} // namespace Service::Companion
