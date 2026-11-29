// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <filesystem>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include <fmt/format.h>

#include <QDir>
#include <QFileInfo>
#include <QImage>
#include <QSaveFile>

#include "common/fs/fs.h"
#include "common/fs/path_util.h"
#include "common/settings.h"
#include "content_finder/content_finder.h"
#include "core/core.h"
#include "core/crypto/key_manager.h"
#include "core/file_sys/content_archive.h"
#include "core/file_sys/control_metadata.h"
#include "core/file_sys/patch_manager.h"
#include "core/file_sys/registered_cache.h"
#include "core/file_sys/vfs/vfs_real.h"
#include "core/hle/service/filesystem/filesystem.h"
#include "core/loader/loader.h"
#include "frontend_common/content_manager.h"
#include "frontend_common/firmware_manager.h"
#include "qt_common/game_scanner.h"

namespace {

bool QtSupportedExtension(const QString& suffix) {
    static const QStringList extensions = {QStringLiteral("nro"), QStringLiteral("nso"),
                                           QStringLiteral("nca"), QStringLiteral("xci"),
                                           QStringLiteral("nsp"), QStringLiteral("kip")};
    return extensions.contains(suffix, Qt::CaseInsensitive);
}

QString IconDir() {
    const auto dir = Common::FS::GetEdenPath(Common::FS::EdenPath::CacheDir) / "icons";
    return QString::fromStdString(Common::FS::PathToUTF8String(dir));
}

// The NACP icon is a JPEG; Qt re-encodes it as PNG into <cache>/icons/<title_id>.png.
QString WriteIcon(const QString& title_id, const std::vector<u8>& icon) {
    if (icon.empty()) {
        return {};
    }
    QImage image;
    if (!image.loadFromData(icon.data(), static_cast<int>(icon.size()))) {
        return {};
    }
    QDir{}.mkpath(IconDir());
    const QString out = GameScanner::IconPath(title_id);
    QSaveFile file{out};
    if (!file.open(QIODevice::WriteOnly) || !image.save(&file, "PNG")) {
        return {};
    }
    return file.commit() ? out : QString{};
}

} // Anonymous namespace

struct GameScanner::Impl {
    Impl() {
        vfs = std::make_shared<FileSys::RealVfsFilesystem>();
        provider = std::make_unique<FileSys::ManualContentProvider>();
        system = std::make_unique<Core::System>();
        system->Initialize();
        system->SetContentProvider(std::make_unique<FileSys::ContentProviderUnion>());
        system->RegisterContentProvider(FileSys::ContentProviderUnionSlot::FrontendManual,
                                        provider.get());
        system->GetFileSystemController().CreateFactories(*vfs);

        if (Settings::values.use_dev_keys.GetValue()) {
            Core::Crypto::KeyManager::Instance().ReloadKeys();
        }
        keys_present = ContentManager::AreKeysPresent();
    }

    QList<ScannedGame> Run(const QVector<UISettings::GameDir>& game_dirs, bool* keys_out,
                           const std::atomic_bool* cancel_flag) {
        games.clear();
        seen.clear();
        cancel = cancel_flag;
        // Keys may have been installed since the last check, or the drive with the keys in use
        // may have come or gone (they are read where they were found)
        auto& keys = Core::Crypto::KeyManager::Instance();
        if (!keys_present || keys.ExternalKeysDir() != ChosenKeysDir()) {
            keys.ReloadKeys();
        }
        keys_present = ContentManager::AreKeysPresent();
        if (keys_out) {
            *keys_out = keys_present;
        }
        if (!keys_present) {
            return {};
        }
        // Updates and DLC can be installed or removed between two scans (by another core: the
        // touch front end's add-ons), and the content caches only read the NAND when made; the
        // firmware in use may now be another one (a drive came or went)
        system->GetFileSystemController().CreateFactories(*vfs);
        // Firmware can be installed between two scans
        firmware_present = FirmwareManager::CheckFirmwarePresence(*system);
        provider->ClearAllEntries();
        for (const auto& dir : game_dirs) {
            if (dir.path == "SDMC" || dir.path == "UserNAND" || dir.path == "SysNAND") {
                continue;
            }
            Scan(true, dir);
        }
        for (const auto& dir : game_dirs) {
            if (dir.path == "SDMC") {
                AddInstalled(FileSys::ContentProviderUnionSlot::SDMC);
            } else if (dir.path == "UserNAND") {
                AddInstalled(FileSys::ContentProviderUnionSlot::UserNAND);
            } else if (dir.path == "SysNAND") {
                AddInstalled(FileSys::ContentProviderUnionSlot::SysNAND);
            } else {
                Scan(false, dir);
            }
        }
        return games;
    }

    // Same two passes as the game list: first collect loose NCAs and packed updates/DLC into the
    // manual content provider, then list the programs.
    void Scan(bool fill_provider, const UISettings::GameDir& dir) {
        const auto callback = [&](const std::filesystem::path& path) -> bool {
            const auto name = Common::FS::PathToUTF8String(path);
            if (Cancelled()) {
                return false;
            }
            if (Common::FS::IsDir(path)) {
                return true;
            }
            const QFileInfo info{QString::fromStdString(name)};
            const bool extracted_main = info.fileName() == QStringLiteral("main");
            if (!extracted_main && !QtSupportedExtension(info.suffix())) {
                return true;
            }
            const auto file = vfs->OpenFile(name, FileSys::OpenMode::Read);
            if (!file) {
                return true;
            }
            auto loader = Loader::GetLoader(*system, file);
            if (!loader) {
                return true;
            }
            const auto type = loader->GetFileType();
            if (type == Loader::FileType::Unknown || type == Loader::FileType::Error) {
                return true;
            }
            if (!fill_provider && (type == Loader::FileType::XCI || type == Loader::FileType::NSP) &&
                !Loader::IsBootableGameContainer(file, type)) {
                return true;
            }

            u64 program_id = 0;
            const auto res = loader->ReadProgramId(program_id);
            if (fill_provider) {
                if (res == Loader::ResultStatus::Success && type == Loader::FileType::NCA) {
                    provider->AddEntry(FileSys::TitleType::Application,
                                       FileSys::GetCRTypeFromNCAType(FileSys::NCA{file}.GetType()),
                                       program_id, file);
                } else if (Settings::values.ext_content_from_game_dirs.GetValue() &&
                           (type == Loader::FileType::XCI || type == Loader::FileType::NSP)) {
                    void(provider->AddEntriesFromContainer(file));
                }
                return true;
            }

            std::vector<u64> program_ids;
            loader->ReadProgramIds(program_ids);
            if (res == Loader::ResultStatus::Success && program_ids.size() > 1 &&
                (type == Loader::FileType::XCI || type == Loader::FileType::NSP)) {
                for (const auto id : program_ids) {
                    // Sub-programs are not games of their own.
                    if ((id & 0xFFF) != 0) {
                        continue;
                    }
                    if (auto sub = Loader::GetLoader(*system, file, id)) {
                        AddGame(name, *sub, id);
                    }
                }
            } else {
                AddGame(name, *loader, program_id);
            }
            return true;
        };

        if (dir.deep_scan) {
            Common::FS::IterateDirEntriesRecursively(dir.path, callback,
                                                     Common::FS::DirEntryFilter::All);
        } else {
            Common::FS::IterateDirEntries(dir.path, callback, Common::FS::DirEntryFilter::File);
        }
    }

    void AddInstalled(FileSys::ContentProviderUnionSlot slot) {
        const auto& cache = system->GetContentProviderUnion();
        const auto installed = cache.ListEntriesFilterOrigin(
            slot, FileSys::TitleType::Application, FileSys::ContentRecordType::Program);
        for (const auto& [entry_slot, game] : installed) {
            if (Cancelled()) {
                return;
            }
            if (entry_slot == FileSys::ContentProviderUnionSlot::FrontendManual) {
                continue;
            }
            const auto file = cache.GetEntryUnparsed(game.title_id, game.type);
            if (!file) {
                continue;
            }
            auto loader = Loader::GetLoader(*system, file);
            u64 program_id = 0;
            if (!loader || loader->ReadProgramId(program_id) != Loader::ResultStatus::Success) {
                continue;
            }
            AddGame(file->GetFullPath(), *loader, program_id);
        }
    }

    void AddGame(const std::string& path, Loader::AppLoader& loader, u64 program_id) {
        const std::string title_id = fmt::format("{:016X}", program_id);
        if (!seen.insert(title_id).second) {
            return;
        }

        std::string title;
        std::string version;
        std::vector<u8> icon;

        // The control data of the installed update wins over the base game's.
        const FileSys::PatchManager patch{program_id, system->GetFileSystemController(),
                                          system->GetContentProvider()};
        const auto control = patch.GetControlMetadata();
        if (control.first != nullptr) {
            title = control.first->GetApplicationName();
            version = control.first->GetVersionString();
        }
        if (control.second != nullptr) {
            icon = control.second->ReadAllBytes();
        }
        if (title.empty()) {
            loader.ReadTitle(title);
        }
        if (version.empty()) {
            FileSys::NACP nacp{};
            if (loader.ReadControlData(nacp) == Loader::ResultStatus::Success) {
                version = nacp.GetVersionString();
            }
        }
        if (icon.empty()) {
            loader.ReadIcon(icon);
        }

        ScannedGame game;
        game.title_id = QString::fromStdString(title_id);
        game.title = QString::fromStdString(title).trimmed();
        game.version = QString::fromStdString(version);
        game.file = QFileInfo{QString::fromStdString(path)}.absoluteFilePath();
        game.format = QString::fromStdString(Loader::GetFileTypeString(loader.GetFileType())).toLower();
        game.icon = WriteIcon(game.title_id, icon);
        game.requires_firmware =
            !firmware_present && FirmwareManager::GameRequiresFirmware(program_id);

        FileSys::VirtualFile update_raw;
        loader.ReadUpdateRaw(update_raw);
        for (const auto& p : patch.GetPatches(update_raw)) {
            const ScannedPatch item{QString::fromStdString(p.version), p.enabled};
            if (p.type == FileSys::PatchType::Update) {
                game.updates.append(item);
            } else if (p.type == FileSys::PatchType::DLC) {
                game.dlc.append(item);
            }
        }
        games.append(game);
    }

    /// The found keys folder KeyManager would use now (empty: its own or none).
    static std::filesystem::path ChosenKeysDir() {
        namespace CF = Jinx::ContentFinder;
        if (Settings::values.use_dev_keys.GetValue()) {
            return {};
        }
        const auto env = CF::ProcessEnv();
        const auto set = CF::ChooseKeys(env, CF::FindDrives(env),
                                        Common::FS::GetEdenPath(Common::FS::EdenPath::KeysDir));
        return set ? set->dir : std::filesystem::path{};
    }

    bool Cancelled() const {
        return cancel && cancel->load();
    }

    const std::atomic_bool* cancel = nullptr;
    FileSys::VirtualFilesystem vfs;
    std::unique_ptr<FileSys::ManualContentProvider> provider;
    std::unique_ptr<Core::System> system;
    bool keys_present = false;
    bool firmware_present = false;
    QList<ScannedGame> games;
    std::set<std::string> seen;
};

GameScanner::GameScanner() : impl{std::make_unique<Impl>()} {}

GameScanner::~GameScanner() = default;

bool GameScanner::KeysPresent() const {
    return impl->keys_present;
}

QList<ScannedGame> GameScanner::Scan(const QVector<UISettings::GameDir>& game_dirs, bool* keys_present,
                  const std::atomic_bool* cancel) {
    return impl->Run(game_dirs, keys_present, cancel);
}

QString GameScanner::ExternalKeysDir() const {
    return QString::fromStdString(Common::FS::PathToUTF8String(
        Core::Crypto::KeyManager::Instance().ExternalKeysDir()));
}

QString GameScanner::ExternalFirmwareDir() const {
    return QString::fromStdString(impl->system->GetFileSystemController().GetExternalFirmwarePath());
}

QString GameScanner::ExternalFirmwareVersion() const {
    return QString::fromStdString(
        impl->system->GetFileSystemController().GetExternalFirmwareVersion());
}

QString GameScanner::IconPath(const QString& title_id) {
    return IconDir() + u'/' + title_id + QStringLiteral(".png");
}
