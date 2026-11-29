// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include <fmt/format.h>
#include <QCoreApplication>

#include "common/fs/path_util.h"
#include "common/settings.h"
#include "companion_assets/profiles.h"
#include "companion_assets/cli.h"
#include "core/core.h"
#include "core/crypto/key_manager.h"
#include "core/file_sys/content_archive.h"
#include "core/file_sys/control_metadata.h"
#include "core/file_sys/patch_manager.h"
#include "core/file_sys/registered_cache.h"
#include "core/file_sys/romfs.h"
#include "core/file_sys/vfs/vfs_real.h"
#include "core/hle/service/companion/companion_assets.h"
#include "core/hle/service/filesystem/filesystem.h"
#include "core/loader/loader.h"
#include "core/loader/nso.h"
#include "frontend_common/content_manager.h"
#include "qt_common/config/qt_config.h"
#include "yuzu/companion_assets_cli.h"

namespace {

namespace CA = CompanionAssets;

constexpr const char* Usage =
    "usage: JiNX --companion-assets (--game <file> | --romfs-dir <dir>) --out <dir>\n"
    "             [--priority H-4,G-4] [--jobs N] [--only tiles,reveal] [--force]\n"
    "             [--priority surface:H-4,G-4/depths:A-1] [--layer surface]   (totk/1)\n"
    "             [--max-zoom 3..7] [--hidden-zoom 3..7] [--cells-zoom 0..3] [--png-level 1..9]\n"
    "             [--no-compact | --compact-only]   (compaction: the PNGs encoded again, smaller)\n"
    "       JiNX --companion-assets-extract <dir> (--game <file> | --romfs-dir <dir>)\n";

// The game as the running emulator sees it: the system with the user's NAND/SD content (so the
// installed update applies), the game file added like the game list adds it.
struct OpenedGame {
    std::unique_ptr<Core::System> system;
    std::unique_ptr<FileSys::ManualContentProvider> provider;
    FileSys::VirtualDir romfs;
    CA::GameIdentity identity;
};

std::optional<OpenedGame> OpenGame(const std::string& path, std::string& error) {
    OpenedGame g;
    auto vfs = std::make_shared<FileSys::RealVfsFilesystem>();
    g.provider = std::make_unique<FileSys::ManualContentProvider>();
    g.system = std::make_unique<Core::System>();
    auto& system = *g.system;
    system.Initialize();
    system.SetContentProvider(std::make_unique<FileSys::ContentProviderUnion>());
    system.RegisterContentProvider(FileSys::ContentProviderUnionSlot::FrontendManual,
                                   g.provider.get());
    system.SetFilesystem(vfs);
    system.GetFileSystemController().CreateFactories(*vfs);
    Core::Crypto::KeyManager::Instance().ReloadKeys();
    if (!ContentManager::AreKeysPresent()) {
        error = "decryption keys are missing. Import prod.keys (and title.keys) first.";
        return std::nullopt;
    }
    const auto file = vfs->OpenFile(path, FileSys::OpenMode::Read);
    if (file == nullptr) {
        error = "cannot open " + path;
        return std::nullopt;
    }
    const auto loader = Loader::GetLoader(system, file);
    if (loader == nullptr) {
        error = path + " is not a game file JiNX can load";
        return std::nullopt;
    }
    u64 title_id = 0;
    if (loader->ReadProgramId(title_id) != Loader::ResultStatus::Success || title_id == 0) {
        error = "cannot read the program id of " + path;
        return std::nullopt;
    }
    const auto type = loader->GetFileType();
    if (type == Loader::FileType::NCA) {
        g.provider->AddEntry(FileSys::TitleType::Application,
                             FileSys::GetCRTypeFromNCAType(FileSys::NCA{file}.GetType()), title_id,
                             file);
    } else if (type == Loader::FileType::XCI || type == Loader::FileType::NSP) {
        void(g.provider->AddEntriesFromContainer(file));
    }

    FileSys::VirtualFile base_romfs;
    if (loader->ReadRomFS(base_romfs) != Loader::ResultStatus::Success || base_romfs == nullptr) {
        error = "the game has no RomFS";
        return std::nullopt;
    }
    FileSys::VirtualFile packed_update;
    loader->ReadUpdateRaw(packed_update);
    const auto& content = system.GetContentProvider();
    const auto base_nca = content.GetEntry(title_id, FileSys::ContentRecordType::Program);
    const FileSys::PatchManager pm{title_id, system.GetFileSystemController(), content};
    // As the game's own mount does it (RomFSFactory::OpenCurrentProcess): update and LayeredFS
    const auto romfs = loader->IsRomFSUpdatable()
                           ? pm.PatchRomFS(base_nca.get(), base_romfs,
                                           FileSys::ContentRecordType::Program, packed_update)
                           : base_romfs;
    if (base_nca == nullptr) {
        std::fprintf(stderr, "JiNX: the game's program is not known to the content list; "
                             "no update is applied\n");
    }
    g.romfs = FileSys::ExtractRomFS(romfs);
    if (g.romfs == nullptr) {
        error = "cannot read the game's RomFS";
        return std::nullopt;
    }

    // The identity the running game reports (companion hello: id, version, build)
    std::string build = "unknown";
    if (base_nca != nullptr) {
        if (const auto exefs = pm.PatchExeFS(base_nca->GetExeFS()); exefs != nullptr) {
            if (const auto main = exefs->GetFile("main"); main != nullptr) {
                Loader::NSOHeader header{};
                if (main->ReadObject(&header) == sizeof(header)) {
                    build = Service::Companion::BuildIdHex(header.build_id);
                }
            }
        }
    }
    const auto metadata = pm.GetControlMetadata();
    g.identity.title_id = fmt::format("{:016X}", title_id);
    g.identity.build = build;
    g.identity.version = metadata.first != nullptr ? metadata.first->GetVersionString() : "";
    g.identity.origin = "game " + g.identity.title_id + " " + g.identity.version + " (" + build + ")";
    return g;
}

} // Anonymous namespace

bool IsCompanionAssetsRequested(int argc, char* argv[]) {
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--companion-assets") == 0 ||
            std::strcmp(argv[i], "--companion-assets-extract") == 0) {
            return true;
        }
    }
    return false;
}

int RunCompanionAssets(int argc, char* argv[]) {
    std::vector<std::string> args;
    for (int i = 1; i < argc; ++i) {
        args.emplace_back(argv[i]);
    }
    std::string error;
    auto parsed = CA::ParseCliArgs(args, error);
    if (!parsed) {
        std::fprintf(stderr, "JiNX: %s\n%s", error.c_str(), Usage);
        return 2;
    }
    std::string game_file, romfs_dir;
    for (std::size_t i = 0; i < parsed->rest.size(); ++i) {
        const auto& a = parsed->rest[i];
        const bool has_value = i + 1 < parsed->rest.size();
        if (a == "--companion-assets") {
            continue;
        } else if (a == "--companion-assets-extract" && has_value) {
            parsed->extract_to = parsed->rest[++i];
        } else if ((a == "--game" || a == "-g") && has_value) {
            game_file = parsed->rest[++i];
        } else if (a == "--romfs-dir" && has_value) {
            romfs_dir = parsed->rest[++i];
        } else {
            std::fprintf(stderr, "JiNX: unknown or incomplete argument '%s'\n%s", a.c_str(), Usage);
            return 2;
        }
    }
    if (game_file.empty() == romfs_dir.empty()) {
        std::fprintf(stderr, "JiNX: give one of --game or --romfs-dir\n%s", Usage);
        return 2;
    }

    // Core code logs through the log backend, which is not started here
    QCoreApplication app{argc, argv};
    Common::FS::CreateEdenPaths();
    // Intentionally leaked: the destructor would write the config file back
    [[maybe_unused]] auto* config = new QtConfig();

    int code = 0;
    if (!romfs_dir.empty()) {
        CA::DirectorySource source{romfs_dir};
        const auto* profile = CA::ProfileForRomFS(source);
        if (profile == nullptr) {
            std::fprintf(stderr, "JiNX: --companion-assets: %s is no RomFS of %s\n",
                         romfs_dir.c_str(), CA::SchemaList().c_str());
            return 3;
        }
        CA::GameIdentity game;
        game.title_id = profile->title_id;
        game.build = "dir:" + romfs_dir;
        game.origin = romfs_dir;
        code = CA::RunCli(*profile, source, game, *parsed);
    } else {
        auto opened = OpenGame(game_file, error);
        if (!opened) {
            std::fprintf(stderr, "JiNX: --companion-assets: %s\n", error.c_str());
            return 3;
        }
        const auto* profile = CA::ProfileForTitle(opened->identity.title_id);
        if (profile == nullptr) {
            std::fprintf(stderr, "JiNX: --companion-assets: %s is title %s, not one of %s\n",
                         game_file.c_str(), opened->identity.title_id.c_str(),
                         CA::SchemaList().c_str());
            return 3;
        }
        std::printf("game: %s (%s)\n", opened->identity.origin.c_str(), profile->schema.c_str());
        Service::Companion::VfsAssetSource source{opened->romfs};
        code = CA::RunCli(*profile, source, opened->identity, *parsed);
    }
    std::fflush(stdout);
    std::fflush(stderr);
    // Skip the core's teardown, which expects a running emulator
    std::_Exit(code);
}
