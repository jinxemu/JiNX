// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <array>
#include <exception>
#include <filesystem>
#include <optional>
#include <system_error>

#include <fcntl.h>
#include <unistd.h>

#include <fmt/format.h>

#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMetaObject>
#include <QSettings>
#include <QStorageInfo>

#include "common/jinx_env.h"
#include "common/fs/fs.h"
#include "common/fs/path_util.h"
#include "common/settings.h"
#include "core/core.h"
#include "core/crypto/key_manager.h"
#include "core/file_sys/common_funcs.h"
#include "core/file_sys/content_archive.h"
#include "core/file_sys/nca_metadata.h"
#include "core/file_sys/patch_manager.h"
#include "core/file_sys/registered_cache.h"
#include "core/file_sys/submission_package.h"
#include "core/file_sys/vfs/vfs_real.h"
#include "core/hle/service/filesystem/filesystem.h"
#include "core/loader/loader.h"
#include "dialogs.h"
#include "file_browser_model.h"
#include "file_picker.h"
#include "frontend_common/content_manager.h"
#include "game_addons.h"
#include "game_library.h"
#include "game_properties.h"
#include "qt_common/config/qt_config.h"
#include "ui_config.h"

namespace JinxUi {

namespace fs = std::filesystem;

struct GameAddons::Addon {
    QString name;     ///< the patch manager's name (also the mod's folder name)
    QString version;  ///< version text, or the mod's kinds ("IPSwitch, LayeredFS")
    FileSys::PatchType type = FileSys::PatchType::Mod;
    FileSys::PatchSource source = FileSys::PatchSource::Unknown;
    std::string key;  ///< its entry in the disabled list when it is off
    QString location; ///< mods and cheats: the folder or file
    u32 numeric_version = 0;
    bool enabled = true;
};

struct GameAddons::ModCandidate {
    fs::path dir;               ///< the folder that holds the parts
    std::vector<fs::path> parts; ///< its exefs / romfs / ... folders (only these are copied)
    QString name;               ///< mod name (folder under the game's mod folder)
    bool other_game = false;    ///< an Atmosphere layout for another program id
};

namespace {

constexpr std::array<const char*, 5> kModParts = {"exefs", "romfs", "romfs_ext", "romfslite",
                                                  "cheats"};
constexpr const char* kStagingName = ".JiNX-staging";
// The staging folder's name before the rename to JiNX (migration)
constexpr const char* kStagingNameBeforeJinx = ".edinx-staging";

QString ToQ(const fs::path& path) {
    return QString::fromStdString(Common::FS::PathToUTF8String(path));
}

fs::path ToPath(const QString& path) {
    return fs::path{Common::FS::ToU8String(path.toStdString())};
}

/// The emulator core of the add-ons. Only the worker thread uses it, one job at a time. Created
/// once and never destroyed on purpose (tearing a Core::System down at exit can crash or hang).
struct Session {
    Core::System system;
    std::shared_ptr<FileSys::RealVfsFilesystem> vfs = std::make_shared<FileSys::RealVfsFilesystem>();
    std::unique_ptr<FileSys::ManualContentProvider> provider =
        std::make_unique<FileSys::ManualContentProvider>();

    Session() {
        Common::FS::CreateEdenPaths();
        system.Initialize();
        system.SetFilesystem(vfs);
        system.SetContentProvider(std::make_unique<FileSys::ContentProviderUnion>());
        system.RegisterContentProvider(FileSys::ContentProviderUnionSlot::FrontendManual,
                                       provider.get());
        system.GetFileSystemController().CreateFactories(*vfs);
    }

    /// The content caches read the disk when made: make them again, so installs and removals by
    /// this or another core (the Library, the emulator) are seen. Keys installed since the start
    /// are loaded too.
    void Reread() {
        if (!ContentManager::AreKeysPresent()) {
            Core::Crypto::KeyManager::Instance().ReloadKeys();
        }
        system.GetFileSystemController().CreateFactories(*vfs);
    }
};

Session& GetSession() {
    static Session* session = new Session();
    return *session;
}

/// The entry the emulator looks for in the disabled list (patch_manager.cpp): an update from an
/// external content folder by its version, everything else by its name. Same as Eden's
/// desktop and Android front ends.
std::string DisabledKey(const FileSys::Patch& patch) {
    // Also for version 0: a plain "Update" would turn every update off
    if (patch.type == FileSys::PatchType::Update &&
        patch.source == FileSys::PatchSource::External) {
        return fmt::format("Update@{}", patch.numeric_version);
    }
    return patch.name;
}

/// The new disabled list: entries of add-ons that are not listed now (a mod on a removed drive,
/// a version in an unplugged external folder) stay; each listed add-on that is off gets its entry.
/// The plain "Update" entry (older configs) turns every update off, so it goes once any update
/// is listed.
std::vector<std::string> NewDisabledList(const std::vector<std::string>& old,
                                         const std::vector<std::string>& listed_keys,
                                         const std::vector<std::string>& listed_names,
                                         const std::vector<std::string>& off_keys,
                                         bool has_updates) {
    const auto contains = [](const std::vector<std::string>& list, const std::string& item) {
        return std::find(list.begin(), list.end(), item) != list.end();
    };
    std::vector<std::string> out;
    for (const auto& entry : old) {
        if (contains(listed_keys, entry) || contains(listed_names, entry) ||
            (has_updates && entry == "Update") || contains(out, entry)) {
            continue;
        }
        out.push_back(entry);
    }
    for (const auto& key : off_keys) {
        if (!contains(out, key)) {
            out.push_back(key);
        }
    }
    return out;
}

/// Empty when the name can be a folder in the game's mod folder, else why not.
QString ModNameProblem(const QString& name) {
    if (name.trimmed().isEmpty()) {
        return GameAddons::tr("The name is empty.");
    }
    if (name != name.trimmed()) {
        return GameAddons::tr("The name starts or ends with a space.");
    }
    if (name.startsWith(QLatin1Char('.'))) {
        return GameAddons::tr("The name cannot start with a dot.");
    }
    if (name.contains(QLatin1Char('/')) || name.contains(QLatin1Char('\\')) ||
        name.contains(QChar(0))) {
        return GameAddons::tr("The name cannot hold / or \\.");
    }
    if (name.toUtf8().size() > 200) {
        return GameAddons::tr("The name is too long.");
    }
    // Names the disabled list already uses for other add-ons; a mod with one of them would be
    // switched together with them
    if (name.compare(QLatin1String("DLC"), Qt::CaseInsensitive) == 0 ||
        name.compare(QLatin1String("SDMC"), Qt::CaseInsensitive) == 0 ||
        name.startsWith(QLatin1String("Update"), Qt::CaseInsensitive) ||
        name.startsWith(QLatin1String("cheat_"), Qt::CaseInsensitive)) {
        return GameAddons::tr("This name is used for updates, DLC or cheats.");
    }
    return {};
}

bool IsModPart(const fs::path& name) {
    const QString lower = ToQ(name).toLower();
    return std::any_of(kModParts.begin(), kModParts.end(),
                       [&lower](const char* part) { return lower == QLatin1String(part); });
}

bool IsHexId(const QString& name) {
    if (name.size() != 16) {
        return false;
    }
    bool ok = false;
    name.toULongLong(&ok, 16);
    return ok;
}

/// The parts of a mod folder (its exefs, romfs, ... sub folders); empty when it is none.
std::vector<fs::path> ModParts(const fs::path& dir) {
    std::vector<fs::path> parts;
    std::error_code ec;
    for (auto it = fs::directory_iterator(dir, ec); !ec && it != fs::directory_iterator();
         it.increment(ec)) {
        std::error_code type_ec;
        if (it->is_directory(type_ec) && IsModPart(it->path().filename())) {
            parts.push_back(it->path());
        }
    }
    return parts;
}

/// Mod folders at or below `dir`, a few levels deep (Atmosphere's atmosphere/contents/<id>/ is
/// three). A mod folder's own content is not searched; hidden folders are skipped.
void FindModDirs(const fs::path& dir, int depth, std::vector<fs::path>& out) {
    if (out.size() >= 64) {
        return;
    }
    if (!ModParts(dir).empty()) {
        out.push_back(dir);
        return;
    }
    if (depth == 0) {
        return;
    }
    std::vector<fs::path> subdirs;
    std::error_code ec;
    for (auto it = fs::directory_iterator(dir, ec); !ec && it != fs::directory_iterator();
         it.increment(ec)) {
        std::error_code type_ec;
        if (it->is_directory(type_ec) && !ToQ(it->path().filename()).startsWith(QLatin1Char('.'))) {
            subdirs.push_back(it->path());
        }
    }
    std::sort(subdirs.begin(), subdirs.end());
    for (const auto& sub : subdirs) {
        FindModDirs(sub, depth - 1, out);
    }
}

/// What the user picked, as mods: the folder itself, a part folder inside a mod (its parent is the
/// mod, only that part is copied), or every mod folder found below it.
std::vector<GameAddons::ModCandidate> FindMods(const fs::path& picked, u64 program_id) {
    std::vector<GameAddons::ModCandidate> out;
    const auto name_of = [&picked](const fs::path& dir) {
        // Atmosphere layout (atmosphere/contents/<id>): the id is no name; use the first folder
        // above it that is one, at most the picked one
        fs::path at = dir;
        while (at != picked && at.has_parent_path() && at.parent_path() != at) {
            const QString name = ToQ(at.filename());
            if (!IsHexId(name) && name.compare(QLatin1String("contents"), Qt::CaseInsensitive) != 0 &&
                name.compare(QLatin1String("atmosphere"), Qt::CaseInsensitive) != 0) {
                return name;
            }
            at = at.parent_path();
        }
        return ToQ(at.filename());
    };
    const auto other_game = [program_id](const fs::path& dir) {
        const QString name = ToQ(dir.filename());
        return IsHexId(name) && FileSys::GetBaseTitleID(name.toULongLong(nullptr, 16)) !=
                                    FileSys::GetBaseTitleID(program_id);
    };

    if (IsModPart(picked.filename()) && picked.has_parent_path()) {
        const fs::path dir = picked.parent_path();
        out.push_back({dir, {picked}, ToQ(dir.filename()), other_game(dir)});
        return out;
    }
    std::vector<fs::path> dirs;
    FindModDirs(picked, 4, dirs);
    for (const auto& dir : dirs) {
        out.push_back({dir, ModParts(dir), name_of(dir), other_game(dir)});
    }
    return out;
}

u64 TreeSize(const fs::path& dir) {
    u64 total = 0;
    std::error_code ec;
    for (auto it = fs::recursive_directory_iterator(dir, ec);
         !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        std::error_code size_ec;
        if (it->is_regular_file(size_ec)) {
            const auto size = it->file_size(size_ec);
            total += size_ec ? 0 : size;
        }
    }
    return total;
}

/// Copies one file in pieces, so a large romfs file shows progress and can be stopped, and syncs
/// it to the disk. False on any error or when `step` asks to stop.
bool CopyFile(const fs::path& from, const fs::path& to, const std::function<bool(u64)>& step) {
    QFile in(ToQ(from));
    QFile out(ToQ(to));
    if (!in.open(QIODevice::ReadOnly) || !out.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return false;
    }
    QByteArray buffer(4 << 20, Qt::Uninitialized);
    while (true) {
        const qint64 read = in.read(buffer.data(), buffer.size());
        if (read < 0) {
            return false;
        }
        if (read == 0) {
            break;
        }
        if (out.write(buffer.constData(), read) != read || !step(static_cast<u64>(read))) {
            return false;
        }
    }
    return out.flush() && ::fsync(out.handle()) == 0;
}

/// Copies a folder tree. Symlinked files are copied as files; symlinked folders are not entered.
bool CopyTree(const fs::path& from, const fs::path& to, const std::function<bool(u64)>& step) {
    std::error_code ec;
    fs::create_directories(to, ec);
    if (ec) {
        return false;
    }
    for (auto it = fs::recursive_directory_iterator(from, ec);
         it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (ec) {
            return false;
        }
        // Lexical: fs::relative resolves symlinks, which could point the copy outside `to`
        const fs::path rel = it->path().lexically_relative(from);
        if (rel.empty() || *rel.begin() == "..") {
            return false;
        }
        const fs::path target = to / rel;
        std::error_code type_ec;
        if (it->is_directory(type_ec)) {
            fs::create_directories(target, ec);
            if (ec) {
                return false;
            }
        } else if (it->is_regular_file(type_ec)) {
            if (!CopyFile(it->path(), target, step)) {
                return false;
            }
        }
    }
    return !ec;
}

/// Syncs a folder's entry list (after a rename into it), so the swap survives a power loss.
void SyncDir(const fs::path& dir) {
    const int fd = ::open(dir.c_str(), O_RDONLY | O_DIRECTORY);
    if (fd >= 0) {
        ::fsync(fd);
        ::close(fd);
    }
}

/// The title ids of an NSP's content meta (.cnmt.nca): what the NAND files it under.
std::vector<u64> ContentTitleIds(const FileSys::NSP& nsp) {
    std::vector<u64> out;
    for (const auto& item : nsp.GetNCAs()) {
        for (const auto& nca_details : item.second) {
            if (nca_details.second->GetName().ends_with(".cnmt.nca")) {
                const u64 id = nca_details.second->GetTitleId();
                if (std::find(out.begin(), out.end(), id) == out.end()) {
                    out.push_back(id);
                }
            }
        }
    }
    return out;
}

/// One title in a picked NSP, from its content meta (CNMT), and what is installed of it.
struct ContentEntry {
    u64 title = 0;
    bool update = false; ///< else DLC
    u32 version = 0;
    bool installed = false; ///< some source the game uses has this title
    std::optional<u32> installed_version; ///< the newest of them; unknown for packed DLC
};

/// A picked NSP: its update and DLC titles. No entries: unreadable (keys, a damaged file) or a
/// base game; the install itself says why then.
struct PickedContent {
    QString path;
    std::vector<ContentEntry> entries;
};

/// What to do with picked NSPs before anything is installed.
struct ContentPlan {
    QStringList install;  ///< missing or newer than installed: installed without asking
    QStringList ask;      ///< already installed (the same version, or older than installed)
    QStringList older;    ///< those of `ask` that are older than what is installed
    QStringList left_out; ///< a newer update of the same game was picked too
    bool ask_updates = false;
    bool ask_dlc = false;
};

/// The rules of an install (no files): several updates of one game, only the newest one counts;
/// a file that adds a missing title or a newer version installs; the rest is asked about.
ContentPlan PlanContent(const std::vector<PickedContent>& picked) {
    ContentPlan plan;
    const auto first_update = [](const PickedContent& file) -> const ContentEntry* {
        for (const ContentEntry& e : file.entries) {
            if (e.update) {
                return &e;
            }
        }
        return nullptr;
    };
    for (std::size_t i = 0; i < picked.size(); ++i) {
        const PickedContent& file = picked[i];
        // An older update of a game when a newer one of it is picked too (the first of equals)
        if (const ContentEntry* mine = first_update(file)) {
            bool newer_picked = false;
            for (std::size_t j = 0; j < picked.size() && !newer_picked; ++j) {
                const ContentEntry* other = j == i ? nullptr : first_update(picked[j]);
                newer_picked = other && other->title == mine->title &&
                               (other->version > mine->version ||
                                (other->version == mine->version && j < i));
            }
            if (newer_picked) {
                plan.left_out << file.path;
                continue;
            }
        }
        bool adds = file.entries.empty();
        bool older = false;
        for (const ContentEntry& e : file.entries) {
            if (!e.installed) {
                adds = true;
            } else if (e.installed_version) {
                adds = adds || e.version > *e.installed_version;
                older = older || e.version < *e.installed_version;
            }
        }
        if (adds) {
            plan.install << file.path;
            continue;
        }
        plan.ask << file.path;
        if (older) {
            plan.older << file.path;
        }
        (first_update(file) ? plan.ask_updates : plan.ask_dlc) = true;
    }
    return plan;
}

/// The files to install after the "Already installed" question.
QStringList ContentToInstall(const ContentPlan& plan, bool replace) {
    return replace ? plan.install + plan.ask : plan.install;
}

/// The options of the "Already installed" question: Skip first, then Replace.
QStringList AlreadyInstalledOptions(const ContentPlan& plan) {
    if (plan.ask_updates && plan.ask_dlc) {
        return {GameAddons::tr("Skip updates and DLC that are already installed."),
                GameAddons::tr("Replace updates and DLC that are already installed.")};
    }
    if (plan.ask_updates) {
        return {GameAddons::tr("Skip updates that are already installed."),
                GameAddons::tr("Replace updates that are already installed.")};
    }
    return {GameAddons::tr("Skip DLC that are already installed."),
            GameAddons::tr("Replace DLC that are already installed.")};
}

/// The update and DLC titles of an NSP from its content meta. Empty when it cannot be read.
std::vector<ContentEntry> ReadContentMeta(FileSys::VfsFilesystem& vfs, const std::string& path) {
    std::vector<ContentEntry> out;
    const auto file = vfs.OpenFile(path, FileSys::OpenMode::Read);
    if (file == nullptr) {
        return out;
    }
    const FileSys::NSP nsp{file};
    for (const auto& item : nsp.GetNCAs()) {
        for (const auto& nca_details : item.second) {
            const auto& nca = nca_details.second;
            if (nca_details.first.second != FileSys::ContentRecordType::Meta || nca == nullptr ||
                nca->GetSubdirectories().empty()) {
                continue;
            }
            for (const auto& meta : nca->GetSubdirectories()[0]->GetFiles()) {
                if (meta->GetExtension() != "cnmt") {
                    continue;
                }
                const FileSys::CNMT cnmt{meta};
                const bool update = cnmt.GetType() == FileSys::TitleType::Update;
                const bool dlc = cnmt.GetType() == FileSys::TitleType::AOC;
                const bool seen = std::any_of(out.begin(), out.end(), [&cnmt](const ContentEntry& e) {
                    return e.title == cnmt.GetTitleID();
                });
                if ((update || dlc) && !seen) {
                    out.push_back({cnmt.GetTitleID(), update, cnmt.GetTitleVersion()});
                }
                break;
            }
        }
    }
    return out;
}

/// Fills in what the game already has of `entry`, from every source the emulator reads: the
/// NAND, the SD card, the external content folders, and the session's manual provider (the
/// game file's own content, when the caller put it there). The newest version wins.
void FindInstalled(Session& s, ContentEntry& entry) {
    const auto& sources = s.system.GetContentProviderUnion();
    const auto take = [&entry](std::optional<u32> version) {
        entry.installed = true;
        if (version && (!entry.installed_version || *version > *entry.installed_version)) {
            entry.installed_version = version;
        }
    };
    for (int slot = 0; slot < static_cast<int>(FileSys::ContentProviderUnionSlot::Count); ++slot) {
        const auto* source = sources.GetSlotProvider(static_cast<FileSys::ContentProviderUnionSlot>(slot));
        if (source == nullptr) {
            continue;
        }
        if (const auto version = source->GetEntryVersion(entry.title)) {
            take(version);
        } else if (source->HasEntry(entry.title, FileSys::ContentRecordType::Meta) ||
                   source->HasEntry(entry.title, FileSys::ContentRecordType::Data) ||
                   source->HasEntry(entry.title, FileSys::ContentRecordType::Program)) {
            take(std::nullopt);
        }
    }
    if (entry.update) {
        // Folders and game files can hold several versions of one update
        for (const auto& other : s.provider->ListUpdateVersions(entry.title)) {
            take(other.version);
        }
        if (const auto* external = sources.GetExternalProvider()) {
            for (const auto& other : external->ListUpdateVersions(entry.title)) {
                take(other.version);
            }
        }
    }
}

/// The folder the picked files came from: the one they share, or (ticked in several folders) the
/// first file's.
QString PickedFolder(const QStringList& paths) {
    return paths.isEmpty() ? QString{} : QFileInfo(paths.first()).absolutePath();
}

constexpr const char* kLastContentFolder = "install/lastContentFolder";

/// Where the update / DLC picker starts: the remembered folder while it can be opened (an
/// unplugged SD card cannot), else the list of places. The remembered value stays either way.
QString ContentStartFolder(const QString& remembered) {
    return FileBrowserModel::CanOpen(remembered) ? remembered : QString{};
}

/// The message after an install: "Installed N · Skipped, already installed M", then each file's
/// result, the skipped files and the updates left out for a newer one of the same game.
QString InstallSummary(int installed, const QStringList& results, const QStringList& skipped,
                       const QStringList& left_out) {
    const auto names = [](const QStringList& paths) {
        QStringList out;
        for (const QString& path : paths) {
            out << QFileInfo(path).fileName();
        }
        return out;
    };
    QStringList text;
    text << (skipped.isEmpty() ? GameAddons::tr("Installed %1").arg(installed)
                               : GameAddons::tr("Installed %1 \u00B7 Skipped, already installed %2")
                                     .arg(installed)
                                     .arg(skipped.size()));
    if (!results.isEmpty()) {
        text << QString{} << results;
    }
    if (!skipped.isEmpty()) {
        text << QString{} << GameAddons::tr("Skipped, already installed:") << names(skipped);
    }
    if (!left_out.isEmpty()) {
        text << QString{} << GameAddons::tr("Left out, a newer update of the same game was picked:")
             << names(left_out);
    }
    return text.join(QLatin1Char('\n'));
}

/// Installs one NSP into the user NAND, like ContentManager::InstallNSP but never stopped half
/// way and with every write checked. The NAND deletes the installed version of the same title
/// before it copies (RegisteredCache::InstallEntry); if the copy then fails, what it left is
/// removed too, so no part-copied entry stays. `replaced` tells whether a version was installed
/// before (and so is gone now, also on failure). `step` gets 0..1 of this file.
FileSys::InstallResult InstallOneNsp(Session& s, const std::string& path, qint64 size,
                                     const std::function<void(double)>& step, bool& replaced,
                                     std::vector<u64>& updates) {
    replaced = false;
    auto* nand = s.system.GetFileSystemController().GetUserNANDContents();
    const auto file = s.vfs->OpenFile(path, FileSys::OpenMode::Read);
    if (nand == nullptr || file == nullptr ||
        !QString::fromStdString(file->GetName()).endsWith(QStringLiteral(".nsp"), Qt::CaseInsensitive)) {
        return FileSys::InstallResult::ErrorMetaFailed;
    }
    const FileSys::NSP nsp{file};
    if (nsp.IsExtractedType() || nsp.GetStatus() != Loader::ResultStatus::Success) {
        return FileSys::InstallResult::ErrorMetaFailed;
    }
    const auto titles = ContentTitleIds(nsp);
    bool had_entry = false;
    for (const u64 title : titles) {
        had_entry = had_entry || nand->HasEntry(title, FileSys::ContentRecordType::Meta);
    }
    u64 copied_before = 0;
    const auto copy = [&](const FileSys::VirtualFile& src, const FileSys::VirtualFile& dest,
                          std::size_t) {
        if (src == nullptr || dest == nullptr) {
            return false;
        }
        const std::size_t total = src->GetSize();
        if (!dest->Resize(total)) {
            return false;
        }
        std::vector<u8> buffer(std::size_t{1} << 20);
        for (std::size_t offset = 0; offset < total;) {
            const std::size_t want = std::min(buffer.size(), total - offset);
            const std::size_t read = src->Read(buffer.data(), want, offset);
            if (read == 0 || dest->Write(buffer.data(), read, offset) != read) {
                return false; // a read error, or the disk is full
            }
            offset += read;
            if (size > 0) {
                step(std::min(1.0, static_cast<double>(copied_before + offset) /
                                       static_cast<double>(size)));
            }
        }
        copied_before += total;
        return true;
    };
    const auto result = nand->InstallEntry(nsp, true, copy);
    // These two return before anything in the NAND was touched
    if (result == FileSys::InstallResult::ErrorBaseInstall ||
        result == FileSys::InstallResult::ErrorMetaFailed) {
        return result;
    }
    replaced = had_entry;
    if (result != FileSys::InstallResult::Success &&
        result != FileSys::InstallResult::OverwriteExisting) {
        for (const u64 title : titles) {
            nand->RemoveExistingEntry(title);
        }
        return result;
    }
    for (const u64 title : titles) {
        if ((title & 0xFFF) == 0x800) {
            updates.push_back(FileSys::GetBaseTitleID(title)); // the game's program id
        }
    }
    return FileSys::InstallResult::Success;
}

/// A game's add-ons as the emulator sees them when it starts the game: the patch manager over the
/// NAND, the SD card, the external content folders and, when "Find updates and DLC in game
/// folders" is on, the content packed in the game's own file (the emulator's game list adds that
/// to its manual provider at start, and an update from there wins over the NAND one). Updates
/// first, then DLC, then mods; on/off as the emulator reads them. Worker thread only.
QString ReadAddons(Session& s, u64 id, const std::string& file,
                   std::vector<GameAddons::Addon>& out) {
    out.clear();
    s.Reread();
    s.provider->ClearAllEntries();
    FileSys::VirtualFile vfile;
    if (!file.empty()) {
        vfile = Core::GetGameFileFromPath(s.vfs, file);
        if (!vfile) {
            return GameAddons::tr("The game file is missing:\n%1").arg(QString::fromStdString(file));
        }
        if (Settings::values.ext_content_from_game_dirs.GetValue()) {
            void(s.provider->AddEntriesFromContainer(vfile, true));
        }
    }
    const FileSys::PatchManager pm{id, s.system.GetFileSystemController(),
                                   s.system.GetContentProvider()};
    FileSys::VirtualFile update_raw;
    if (vfile) {
        if (const auto loader = Loader::GetLoader(s.system, vfile)) {
            loader->ReadUpdateRaw(update_raw);
        }
    }
    QSet<QString> seen;
    std::vector<GameAddons::Addon> updates, dlc, mods;
    for (const auto& p : pm.GetPatches(update_raw)) {
        GameAddons::Addon a;
        a.name = QString::fromStdString(p.name);
        a.version = QString::fromStdString(p.version);
        a.type = p.type;
        a.source = p.source;
        a.key = DisabledKey(p);
        a.location = QString::fromStdString(p.location);
        a.numeric_version = p.numeric_version;
        a.enabled = p.enabled;
        // The same add-on can be listed twice (Android drops these too)
        const QString dedupe = a.name + QLatin1Char('|') + a.version + QLatin1Char('|') +
                               QString::number(static_cast<int>(a.type));
        if (seen.contains(dedupe)) {
            continue;
        }
        seen.insert(dedupe);
        if (a.type == FileSys::PatchType::Update) {
            updates.push_back(a);
        } else if (a.type == FileSys::PatchType::DLC) {
            dlc.push_back(a);
        } else {
            mods.push_back(a);
        }
    }
    for (auto* part : {&updates, &dlc, &mods}) {
        out.insert(out.end(), part->begin(), part->end());
    }
    return {};
}

/// The update that should be the only one on when several are: the NAND one (what the user
/// installed), else the newest. -1 when at most one update is on.
int UpdateToKeep(const std::vector<GameAddons::Addon>& list) {
    int on = 0;
    int keep = -1;
    for (int i = 0; i < static_cast<int>(list.size()); ++i) {
        const auto& a = list[i];
        if (a.type != FileSys::PatchType::Update) {
            continue;
        }
        on += a.enabled ? 1 : 0;
        const bool nand = a.source == FileSys::PatchSource::NAND;
        if (keep < 0 || (nand && list[keep].source != FileSys::PatchSource::NAND) ||
            (nand == (list[keep].source == FileSys::PatchSource::NAND) &&
             a.numeric_version > list[keep].numeric_version)) {
            keep = i;
        }
    }
    return on > 1 ? keep : -1;
}

fs::path ModRoot(u64 program_id) {
    return Common::FS::GetEdenPath(Common::FS::EdenPath::LoadDir) /
           fmt::format("{:016X}", program_id);
}

/// An interrupted mod swap (power loss, a kill) leaves <staging>/<ID>-<name>.old, the old mod,
/// and maybe <ID>-<name>, a part copy. The old mod goes back where it was when nothing took its
/// place; part copies are deleted. Worker thread only.
void RecoverModSwaps(u64 program_id) {
    const fs::path staging_root =
        Common::FS::GetEdenPath(Common::FS::EdenPath::LoadDir) / kStagingName;
    const std::string prefix = fmt::format("{:016X}-", program_id);
    std::error_code ec;
    if (const fs::path before = staging_root.parent_path() / kStagingNameBeforeJinx;
        fs::is_directory(before, ec) && !fs::exists(staging_root, ec)) {
        fs::rename(before, staging_root, ec);
    }
    if (!fs::is_directory(staging_root, ec)) {
        return;
    }
    std::vector<fs::path> entries;
    for (auto it = fs::directory_iterator(staging_root, ec); !ec && it != fs::directory_iterator();
         it.increment(ec)) {
        entries.push_back(it->path());
    }
    for (const auto& entry : entries) {
        const std::string file = Common::FS::PathToUTF8String(entry.filename());
        if (!file.starts_with(prefix)) {
            continue;
        }
        std::error_code op;
        if (file.ends_with(".old")) {
            const std::string name = file.substr(prefix.size(), file.size() - prefix.size() - 4);
            const fs::path target = ModRoot(program_id) / name;
            if (!name.empty() && !fs::exists(target, op)) {
                fs::create_directories(ModRoot(program_id), op);
                fs::rename(entry, target, op);
            } else {
                fs::remove_all(entry, op); // the new mod is in place: the swap had finished
            }
        } else {
            fs::remove_all(entry, op);
        }
    }
    fs::remove(staging_root, ec); // only when empty
}

/// True when `path` lies inside the game's mod folder (a mod folder or a cheat file there).
bool InsideModRoot(const fs::path& path, u64 program_id) {
    std::error_code ec;
    const fs::path root = fs::weakly_canonical(ModRoot(program_id), ec);
    const fs::path target = fs::weakly_canonical(path, ec);
    if (ec) {
        return false;
    }
    const fs::path rel = target.lexically_relative(root);
    return !rel.empty() && *rel.begin() != ".." && rel != ".";
}

QString PatchKindText(FileSys::PatchType type, const QString& name) {
    switch (type) {
    case FileSys::PatchType::Update:
        return GameAddons::tr("Update");
    case FileSys::PatchType::DLC:
        return GameAddons::tr("DLC");
    default:
        return name.startsWith(QStringLiteral("cheat_")) ? GameAddons::tr("Cheats")
                                                         : GameAddons::tr("Mod");
    }
}

} // namespace

GameAddons::GameAddons(QObject* parent) : QObject(parent) {
    Dialogs* dialogs = Dialogs::instance();
    connect(dialogs, &Dialogs::dismissed, this, [this](int id) {
        if (confirms.contains(id)) {
            dismissed_ids.insert(id);
        }
    });
    connect(dialogs, &Dialogs::answered, this, [this](int id, bool accepted) {
        const auto it = confirms.find(id);
        if (it == confirms.end()) {
            return;
        }
        auto then = std::move(it->second);
        confirms.erase(it);
        const bool dismissed = dismissed_ids.remove(id);
        // After the dialog has fully closed (focus, modal state): a follow-up may open a screen
        QMetaObject::invokeMethod(
            this, [then = std::move(then), accepted, dismissed] { then(accepted, dismissed); },
            Qt::QueuedConnection);
    });
    connect(dialogs, &Dialogs::edited, this, [this](int id, const QVariant& value) {
        const auto it = edits.find(id);
        if (it == edits.end()) {
            return;
        }
        auto then = std::move(it->second);
        edits.erase(it);
        QMetaObject::invokeMethod(
            this, [then = std::move(then), value] { then(value); }, Qt::QueuedConnection);
    });
    connect(dialogs, &Dialogs::progressCancelled, this, [this] {
        if (is_working) {
            cancel_flag = true;
        }
    });
    FilePicker* picker = FilePicker::instance();
    const auto picked = [this](int id, const QStringList& paths) {
        const auto it = picks.find(id);
        if (it == picks.end()) {
            return;
        }
        const auto then = std::move(it->second);
        picks.erase(it);
        then(paths);
    };
    connect(picker, &FilePicker::picked, this,
            [picked](int id, const QString& path) { picked(id, {path}); });
    connect(picker, &FilePicker::pickedFiles, this, picked);
    connect(picker, &FilePicker::cancelled, this, [this](int id) { picks.erase(id); });
    connect(GameLibrary::instance(), &GameLibrary::scanningChanged, this, [this] {
        if (GameLibrary::instance()->scanning() || deferred.empty()) {
            return;
        }
        auto steps = std::move(deferred);
        deferred.clear();
        waiting = false;
        Changed();
        for (auto& step : steps) {
            step();
        }
    });
    // A quit (Steam's exit, SIGTERM) while an install runs: a mod copy stops at its next piece,
    // an NSP install finishes the file it is on; then the quit goes on. Nothing half-copied stays
    connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, this, [this] { Stop(); });
}

GameAddons::~GameAddons() = default;

int GameAddons::count() const {
    return static_cast<int>(addons.size());
}

void GameAddons::Changed() {
    ++rev;
    emit changed();
    if (shown_count != count()) {
        shown_count = count();
        emit countChanged();
    }
}

QVariantMap GameAddons::item(int index) const {
    const QVariantList list = items();
    return index >= 0 && index < list.size() ? list.at(index).toMap() : QVariantMap{};
}

void GameAddons::Stop() {
    cancel_flag = true;
    if (worker) {
        worker->wait();
    }
}

QVariantList GameAddons::items() const {
    QVariantList out;
    for (const Addon& a : addons) {
        QString kind;
        switch (a.type) {
        case FileSys::PatchType::Update:
            kind = QStringLiteral("update");
            break;
        case FileSys::PatchType::DLC:
            kind = QStringLiteral("dlc");
            break;
        default:
            kind = a.name.startsWith(QStringLiteral("cheat_")) ? QStringLiteral("cheat")
                                                                : QStringLiteral("mod");
            break;
        }
        QString note;
        bool removable = true;
        if (a.source == FileSys::PatchSource::External) {
            removable = false;
            note = tr("From the game file or an external content folder. It can be switched off, not "
                      "removed here.");
        } else if (a.source == FileSys::PatchSource::Packed) {
            removable = false;
            note = tr("Packed in the game file.");
        } else if (a.source == FileSys::PatchSource::BuiltIn) {
            removable = false;
            note = tr("Built into JiNX, for JiNX Companion. It can be switched off, not removed.");
        } else if (a.type == FileSys::PatchType::Mod && a.location.isEmpty()) {
            removable = false;
            note = tr("From the SD card's mod folder.");
        }
        QString detail = a.version;
        if (a.type == FileSys::PatchType::DLC && !a.version.isEmpty()) {
            detail = tr("Content %1").arg(a.version);
        }
        out.push_back(QVariantMap{{QStringLiteral("name"), a.name},
                                  {QStringLiteral("detail"), detail},
                                  {QStringLiteral("kind"), kind},
                                  {QStringLiteral("kindText"), PatchKindText(a.type, a.name)},
                                  {QStringLiteral("enabled"), a.enabled},
                                  {QStringLiteral("removable"), removable},
                                  {QStringLiteral("note"), note}});
    }
    return out;
}

bool GameAddons::CheckIdle() {
    return !busy();
}

QString GameAddons::BusyReason() const {
    if (waiting) {
        return tr("The game library is being scanned. Try again when it is done.");
    }
    if (is_loading) {
        return tr("The add-ons list is still being read. Try again in a moment.");
    }
    if (is_working) {
        return tr("Other add-on work is still running.");
    }
    return {};
}

void GameAddons::Explain(const char* where, const QString& title, const QString& text) {
    qWarning().noquote() << "Add-ons:" << where << "-" << text;
    Dialogs::instance()->showMessage(title, text);
}

void GameAddons::WhenFree(std::function<void()> step) {
    if (!busy()) {
        step();
        return;
    }
    qInfo() << "Add-ons: a step waits for the running job";
    after_work.push_back(std::move(step));
}

bool GameAddons::RefuseBusy(const char* where) {
    if (CheckIdle()) {
        return false;
    }
    Explain(where, tr("Please wait"), BusyReason());
    return true;
}

bool GameAddons::RefuseNoGame(const char* where) {
    if (program_id != 0) {
        return false;
    }
    Explain(where, tr("No game"),
            tr("This screen has no game with a program id (%1), so nothing can be installed for "
               "it. Go back to the game and open Add-ons again.")
                .arg(title_id.isEmpty() ? tr("none") : title_id));
    return true;
}

void GameAddons::WhenIdle(std::function<void()> step) {
    if (!GameLibrary::instance()->scanning()) {
        step();
        return;
    }
    deferred.push_back(std::move(step));
    waiting = true;
    Changed();
}

int GameAddons::AskConfirm(const QString& title, const QString& text, const QString& accept,
                           const QString& reject, std::function<void(bool, bool)> then) {
    const int id = Dialogs::instance()->askConfirm(title, text, accept, reject);
    confirms[id] = std::move(then);
    return id;
}

void GameAddons::Progress(double fraction, const QString& text) {
    QMetaObject::invokeMethod(
        this,
        [fraction, text] { Dialogs::instance()->updateProgress(std::clamp(fraction, 0.0, 1.0), text); },
        Qt::QueuedConnection);
}

bool GameAddons::Cancelled() const {
    return cancel_flag.load();
}

void GameAddons::Work(bool show_progress, const QString& title, bool cancellable, bool writes,
                      std::function<void()> work, std::function<void()> done) {
    is_working = true;
    writing = writes;
    cancel_flag = false;
    Changed();
    if (show_progress) {
        Dialogs::instance()->beginProgress(title, tr("Starting"), cancellable);
    }
    QThread* thread = QThread::create([this, show_progress, work = std::move(work),
                                       done = std::move(done)] {
        QString error;
        try {
            work();
        } catch (const std::exception& e) {
            error = tr("The step stopped with an error: %1").arg(QString::fromUtf8(e.what()));
        } catch (...) {
            error = tr("The step stopped with an unknown error.");
        }
        QMetaObject::invokeMethod(
            this,
            [this, show_progress, done, error] {
                if (show_progress) {
                    Dialogs::instance()->endProgress();
                }
                is_working = false;
                writing = false;
                worker = nullptr;
                Changed();
                if (!error.isEmpty()) {
                    Dialogs::instance()->showMessage(tr("Something went wrong"), error);
                    Refresh();
                } else {
                    done();
                }
                // A step that waited for this job (a pick made while the list was read)
                if (!busy() && !after_work.empty()) {
                    auto step = std::move(after_work.front());
                    after_work.erase(after_work.begin());
                    step();
                }
            },
            Qt::QueuedConnection);
    });
    worker = thread;
    connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    thread->start();
}

// ---- The list ----

void GameAddons::open(const QString& titleId) {
    qInfo().noquote() << "Add-ons: open" << titleId;
    // Only a different game makes late results stale and empties the list. The screen stack can
    // make a screen again when another one is pushed (a picker); its questions and list stay then.
    const bool other_game = titleId != title_id;
    if (other_game) {
        ++generation;
    }
    screen_open = true;
    title_id = titleId;
    program_id = GameProperties::ProgramId(titleId);
    const QVariantMap detail = GameLibrary::instance()->detail(titleId);
    game_file = detail.value(QStringLiteral("file")).toString();
    game_title = detail.value(QStringLiteral("title")).toString();
    if (other_game) {
        addons.clear();
        UpdateProblem();
        status_text.clear();
    }
    Changed();
    Refresh();
}

void GameAddons::close() {
    qInfo().noquote() << "Add-ons: close" << title_id;
    screen_open = false;
    if (dirty) {
        dirty = false;
        // The Info part of Game properties shows updates and DLC from the Library's scan
        GameLibrary::instance()->refresh();
    }
}

void GameAddons::Refresh() {
    if (program_id == 0 || game_file.isEmpty()) {
        addons.clear();
        UpdateProblem();
        status_text = tr("This game has no add-ons.");
        Changed();
        return;
    }
    if (is_loading) {
        return;
    }
    is_loading = true;
    status_text = tr("Reading add-ons");
    Changed();
    WhenIdle([this] {
        if (is_working) {
            // Another job runs; its end reads the list again
            is_loading = false;
            Changed();
            return;
        }
        struct Result {
            std::vector<Addon> list;
            QString error;
        };
        auto result = std::make_shared<Result>();
        const u64 id = program_id;
        const std::string file = game_file.toStdString();
        const int gen = generation;
        // Before the worker starts: the GUI thread does not write the list while it runs
        Config().ReloadDisabledAddOns();
        Work(
            false, {}, false, false,
            [result, id, file] {
                RecoverModSwaps(id);
                result->error = ReadAddons(GetSession(), id, file, result->list);
            },
            [this, result, gen] {
                is_loading = false;
                if (gen != generation) {
                    // The screen closed, or shows another game now: read that game's list
                    if (screen_open && program_id != 0) {
                        Refresh();
                    } else {
                        Changed();
                    }
                    return;
                }
                addons = result->list;
                UpdateProblem();
                status_text = !result->error.isEmpty() ? result->error
                              : addons.empty() ? tr("No updates, DLC or mods are installed for this game.")
                                               : QString{};
                Changed();
            });
    });
}

// ---- On / off ----

void GameAddons::setEnabled(int index, bool on) {
    if (index < 0 || index >= static_cast<int>(addons.size()) || busy() ||
        GameProperties::RefuseWhileRunning()) {
        Changed(); // the switch shows the old state again
        return;
    }
    const int gen = generation;
    WhenIdle([this, index, on, gen] {
        if (gen == generation && !is_working && index < static_cast<int>(addons.size()) &&
            !GameProperties::RefuseWhileRunning()) {
            ApplyEnabled(index, on);
        }
    });
}

void GameAddons::ApplyEnabled(int index, bool on) {
    std::vector<Addon> next = addons;
    next[index].enabled = on;
    if (on && next[index].type == FileSys::PatchType::Update) {
        for (int i = 0; i < static_cast<int>(next.size()); ++i) {
            if (i != index && next[i].type == FileSys::PatchType::Update) {
                next[i].enabled = false;
            }
        }
    }
    if (!SaveRows(program_id, next)) {
        Dialogs::instance()->showMessage(
            tr("Not saved"),
            tr("The settings file could not be written, so nothing was changed. Check that the "
               "disk is not full or read-only."));
        Changed();
        return;
    }
    addons = std::move(next);
    dirty = true;
    UpdateProblem();
    Changed();
}

bool GameAddons::SaveRows(u64 id, const std::vector<Addon>& rows) {
    std::vector<std::string> keys, names, off;
    bool has_updates = false;
    for (const Addon& a : rows) {
        keys.push_back(a.key);
        names.push_back(a.name.toStdString());
        has_updates = has_updates || a.type == FileSys::PatchType::Update;
        if (!a.enabled) {
            off.push_back(a.key);
        }
    }
    QtConfig& config = Config();
    config.ReloadDisabledAddOns(); // what the file says now, also what another program wrote
    const auto it = Settings::values.disabled_addons.find(id);
    const std::vector<std::string> old =
        it != Settings::values.disabled_addons.end() ? it->second : std::vector<std::string>{};
    const auto list = NewDisabledList(old, keys, names, off, has_updates);
    if (!config.SaveDisabledAddOns(id, list)) {
        return false;
    }
    // The desktop game list caches what each game has on; it must be made again
    std::error_code ec;
    fs::remove(Common::FS::GetEdenPath(Common::FS::EdenPath::CacheDir) / "game_list" /
                   fmt::format("{:016X}.pv.txt", id),
               ec);
    return true;
}

QString GameAddons::UpdateText(const Addon& a) {
    return a.version.isEmpty() ? a.name : tr("%1 %2").arg(a.name, a.version);
}

void GameAddons::UpdateProblem() {
    fix_index = UpdateToKeep(addons);
    update_problem =
        fix_index < 0
            ? QString{}
            : tr("More than one update is switched on. The game can then take its code from one "
                 "update and its data from another, and mods made for one version fail. Keep only "
                 "%1 on?")
                  .arg(UpdateText(addons[fix_index]));
}

void GameAddons::fixUpdates() {
    qInfo() << "Add-ons: keep one update, row" << fix_index;
    if (fix_index >= 0) {
        setEnabled(fix_index, true);
    }
}

void GameAddons::KeepOnlyInstalledUpdates(std::vector<u64> ids,
                                          std::function<void(const QStringList&)> then) {
    struct Game {
        u64 id = 0;
        std::string file;
        QString title;
        std::vector<Addon> list;
    };
    auto games = std::make_shared<std::vector<Game>>();
    for (const u64 id : ids) {
        const QString tid = QStringLiteral("%1").arg(id, 16, 16, QLatin1Char('0')).toUpper();
        const QVariantMap detail = GameLibrary::instance()->detail(tid);
        Game game;
        game.id = id;
        game.file = detail.value(QStringLiteral("file")).toString().toStdString();
        game.title = detail.value(QStringLiteral("title")).toString();
        if (game.title.isEmpty()) {
            game.title = tid;
        }
        games->push_back(std::move(game));
    }
    WhenIdle([this, games, then] {
        if (GameProperties::RefuseWhileRunning()) {
            then({tr("The other updates were not switched off: a game is running.")});
            return;
        }
        Work(
            false, {}, false, true,
            [games] {
                for (Game& game : *games) {
                    ReadAddons(GetSession(), game.id, game.file, game.list);
                }
            },
            [this, games, then] {
                QStringList lines;
                for (Game& game : *games) {
                    int nand = -1;
                    QStringList others;
                    for (int i = 0; i < static_cast<int>(game.list.size()); ++i) {
                        Addon& a = game.list[i];
                        if (a.type != FileSys::PatchType::Update) {
                            continue;
                        }
                        if (a.source == FileSys::PatchSource::NAND && nand < 0) {
                            nand = i;
                            a.enabled = true;
                        } else {
                            if (a.enabled) {
                                others << UpdateText(a);
                            }
                            a.enabled = false;
                        }
                    }
                    if (nand < 0) {
                        lines << tr("%1: the installed update was not found to switch it on; check "
                                    "its Add-ons.")
                                     .arg(game.title);
                        continue;
                    }
                    if (!SaveRows(game.id, game.list)) {
                        lines << tr("%1: the other updates could not be switched off (the settings "
                                    "file could not be written). Check its Add-ons.")
                                     .arg(game.title);
                        continue;
                    }
                    dirty = true;
                    lines << (others.isEmpty()
                                  ? tr("%1: %2 is the update the game uses.")
                                        .arg(game.title, UpdateText(game.list[nand]))
                                  : tr("%1: %2 is now the only update switched on. Switched off: "
                                       "%3.")
                                        .arg(game.title, UpdateText(game.list[nand]),
                                             others.join(QStringLiteral(", "))));
                }
                then(lines);
            });
    });
}

// ---- Remove ----

void GameAddons::remove(int index) {
    if (index < 0 || index >= static_cast<int>(addons.size()) || RefuseBusy("remove")) {
        return;
    }
    const QVariantMap item = items().at(index).toMap();
    if (!item.value(QStringLiteral("removable")).toBool()) {
        Dialogs::instance()->showMessage(tr("Cannot remove this"),
                                         item.value(QStringLiteral("note")).toString());
        return;
    }
    if (GameProperties::RefuseWhileRunning()) {
        return;
    }
    const Addon& a = addons[index];
    QString title;
    QString text;
    switch (a.type) {
    case FileSys::PatchType::Update:
        title = tr("Remove the update?");
        text = tr("Update %1 is deleted from JiNX's storage. The game starts at its base version "
                  "until you install the update again.")
                   .arg(a.version);
        break;
    case FileSys::PatchType::DLC:
        title = tr("Remove the DLC?");
        text = tr("All DLC of this game installed in JiNX's storage is deleted. DLC in an external "
                  "content folder stays.");
        break;
    default:
        title = tr("Remove %1?").arg(a.name);
        text = tr("This is deleted:\n%1").arg(a.location);
        break;
    }
    const int gen = generation;
    const QString name = a.name;
    AskConfirm(title, text, tr("Remove"), tr("Keep"), [this, index, gen, name](bool yes, bool) {
        if (yes && gen == generation && index < static_cast<int>(addons.size()) &&
            addons[index].name == name && CheckIdle()) {
            StartRemove(index);
        }
    });
}

void GameAddons::StartRemove(int index) {
    if (GameProperties::RefuseWhileRunning()) {
        return;
    }
    const Addon a = addons[index];
    const u64 id = program_id;
    auto ok = std::make_shared<bool>(false);
    const int gen = generation;
    WhenIdle([this, a, id, ok, gen] {
        // The Library scan this waited for may have ended with a game starting
        if (gen != generation || GameProperties::RefuseWhileRunning()) {
            return;
        }
        Work(
            true, tr("Removing"), false, true,
            [a, id, ok] {
                Session& s = GetSession();
                s.Reread();
                const auto& fsc = s.system.GetFileSystemController();
                switch (a.type) {
                case FileSys::PatchType::Update: {
                    const u64 update_id = FileSys::GetBaseTitleID(id) | 0x800;
                    auto* cache = a.source == FileSys::PatchSource::SDMC ? fsc.GetSDMCContents()
                                                                         : fsc.GetUserNANDContents();
                    *ok = cache && cache->RemoveExistingEntry(update_id);
                    break;
                }
                case FileSys::PatchType::DLC:
                    *ok = ContentManager::RemoveAllDLC(s.system, id) > 0;
                    break;
                default: {
                    const fs::path path = ToPath(a.location);
                    if (InsideModRoot(path, id)) {
                        std::error_code ec;
                        fs::remove_all(path, ec);
                        *ok = !ec;
                    }
                    break;
                }
                }
                s.Reread();
            },
            [this, ok, a] {
                dirty = true;
                if (!*ok) {
                    Dialogs::instance()->showMessage(
                        tr("Not removed"),
                        tr("%1 could not be removed. Check that the folder is writable.").arg(a.name));
                }
                Refresh();
            });
    });
}

// ---- Install ----

void GameAddons::install() {
    qInfo().noquote() << "Add-ons: install for" << title_id;
    if (RefuseBusy("install") || RefuseNoGame("install") || GameProperties::RefuseWhileRunning()) {
        return;
    }
    const int id = Dialogs::instance()->askChoice(
        tr("Install"), {tr("Updates and DLC (NSP files)"), tr("Mods and cheats (a folder)")}, -1);
    edits[id] = [this](const QVariant& value) {
        if (!value.isValid()) {
            qInfo() << "Add-ons: install choice cancelled";
            return;
        }
        qInfo() << "Add-ons: install choice" << value.toInt();
        if (value.toInt() == 0) {
            installContent();
        } else {
            installMod();
        }
    };
}

void GameAddons::installContent() {
    PickContent(true);
}

void GameAddons::installContentAnyGame() {
    PickContent(false);
}

void GameAddons::PickContent(bool for_game) {
    qInfo() << "Add-ons: pick NSP files, for this game:" << for_game;
    if (RefuseBusy("pick NSP") || (for_game && RefuseNoGame("pick NSP")) ||
        GameProperties::RefuseWhileRunning()) {
        return;
    }
    const QString game = title_id;
    // One folder for all games: where the last update or DLC files were picked
    const QString remembered =
        TouchPrefs().value(QString::fromLatin1(kLastContentFolder)).toString();
    const QString start = ContentStartFolder(remembered);
    qInfo().noquote() << "Add-ons: the picker starts at"
                      << (start.isEmpty() ? QStringLiteral("the places") : start)
                      << (remembered.isEmpty() || start == remembered
                              ? QString{}
                              : QStringLiteral("(%1 cannot be opened now)").arg(remembered));
    const int id = FilePicker::instance()->pickFiles(tr("Choose update and DLC files (NSP)"),
                                                     {QStringLiteral("nsp")}, start);
    picks[id] = [this, for_game, game](const QStringList& paths) {
        qInfo() << "Add-ons: picked" << paths.size() << "NSP file(s)";
        if (paths.isEmpty()) {
            return;
        }
        // Also when the install is cancelled later: the user did go there
        TouchPrefs().setValue(QString::fromLatin1(kLastContentFolder), PickedFolder(paths));
        if (GameProperties::RefuseWhileRunning()) {
            return;
        }
        // The list may still be read (the screen was shown again): go on once it is done
        WhenFree([this, paths, for_game, game] {
            if (for_game && game != title_id) {
                Explain("NSP picked", tr("Not installed"),
                        tr("The Add-ons screen shows another game now. Open the game's Add-ons "
                           "and install again."));
                return;
            }
            // Manage Data: any game's content (the Add-ons game, if one is open, stays as it
            // is); a base game is refused by the install itself
            CheckContent(paths, for_game);
        });
    };
}

void GameAddons::CheckContent(const QStringList& paths, bool for_game) {
    struct Check {
        QStringList other; ///< not this game's content (for_game only)
        std::vector<PickedContent> picked;
    };
    auto check = std::make_shared<Check>();
    const u64 id = for_game ? program_id : 0;
    const int gen = generation;
    WhenIdle([this, paths, for_game, check, id, gen] {
        if ((for_game && gen != generation) || GameProperties::RefuseWhileRunning()) {
            return;
        }
        // The games' files, for the updates and DLC packed in them; the Library is not scanning
        auto files = std::make_shared<QHash<QString, QString>>(GameLibrary::instance()->gameFiles());
        if (for_game && !game_file.isEmpty()) {
            files->insert(QStringLiteral("%1").arg(id, 16, 16, QLatin1Char('0')).toUpper(), game_file);
        }
        Work(
            true, tr("Checking the files"), false, false,
            [paths, for_game, check, id, files] {
                Session& s = GetSession();
                s.Reread();
                for (const QString& path : paths) {
                    const std::string file = path.toStdString();
                    if (for_game && !ContentManager::DoesUpdateMatchProgram(*s.vfs, id, file)) {
                        check->other.push_back(path);
                    }
                    check->picked.push_back({path, ReadContentMeta(*s.vfs, file)});
                }
                // Game by game: the manual provider holds one game file's packed content at a time
                std::map<u64, std::vector<ContentEntry*>> by_game;
                for (PickedContent& picked : check->picked) {
                    for (ContentEntry& entry : picked.entries) {
                        by_game[FileSys::GetBaseTitleID(entry.title)].push_back(&entry);
                    }
                }
                for (const auto& [base, entries] : by_game) {
                    s.provider->ClearAllEntries();
                    const QString game =
                        files->value(QStringLiteral("%1").arg(base, 16, 16, QLatin1Char('0')).toUpper());
                    if (!game.isEmpty() && Settings::values.ext_content_from_game_dirs.GetValue()) {
                        if (const auto vfile = Core::GetGameFileFromPath(s.vfs, game.toStdString())) {
                            void(s.provider->AddEntriesFromContainer(vfile, true));
                        }
                    }
                    for (ContentEntry* entry : entries) {
                        FindInstalled(s, *entry);
                    }
                }
                s.provider->ClearAllEntries();
            },
            [this, paths, for_game, check, gen] {
                if (for_game && gen != generation) {
                    return;
                }
                const auto names = [](const QStringList& list) {
                    QStringList out;
                    for (const QString& path : list) {
                        out << QFileInfo(path).fileName();
                    }
                    return out.join(QLatin1Char('\n'));
                };
                // Second question, only for what is installed already (the same version, or a
                // newer one): skip it (selected first) or replace it. The rest installs.
                const auto ask_installed = [this, check, gen, for_game](const QStringList& files) {
                    std::vector<PickedContent> chosen;
                    for (const PickedContent& picked : check->picked) {
                        if (files.contains(picked.path)) {
                            chosen.push_back(picked);
                        }
                    }
                    const ContentPlan plan = PlanContent(chosen);
                    qInfo() << "Add-ons: NSP plan, install" << plan.install.size() << "ask"
                            << plan.ask.size() << "(older" << plan.older.size() << ") left out"
                            << plan.left_out.size();
                    if (plan.ask.isEmpty()) {
                        StartInstallContent(plan.install, for_game, {}, plan.left_out);
                        return;
                    }
                    QStringList list;
                    for (const QString& path : plan.ask) {
                        const QString name = QFileInfo(path).fileName();
                        list << (plan.older.contains(path) ? tr("%1 (older than installed)").arg(name)
                                                           : name);
                    }
                    const int ask = Dialogs::instance()->askOptions(
                        tr("Already installed"), list.join(QLatin1Char('\n')),
                        AlreadyInstalledOptions(plan), 0);
                    edits[ask] = [this, plan, gen, for_game](const QVariant& value) {
                        if (!value.isValid()) {
                            qInfo() << "Add-ons: install cancelled at the already-installed question";
                            return;
                        }
                        if (for_game && gen != generation) {
                            return;
                        }
                        const bool replace = value.toInt() == 1;
                        qInfo() << "Add-ons: already installed:" << (replace ? "replace" : "skip");
                        StartInstallContent(ContentToInstall(plan, replace), for_game,
                                            replace ? QStringList{} : plan.ask, plan.left_out);
                    };
                };
                if (!for_game || check->other.isEmpty()) {
                    ask_installed(paths);
                    return;
                }
                const bool all = check->other.size() == paths.size();
                QStringList rest = paths;
                for (const QString& path : check->other) {
                    rest.removeAll(path);
                }
                const QString text =
                    tr("These files are not an update or DLC of %1 (or cannot be read with your "
                       "keys):\n%2\n\nInstall them anyway?")
                        .arg(game_title, names(check->other));
                AskConfirm(tr("Not for this game"), text, tr("Install anyway"),
                           all ? tr("Cancel") : tr("Skip them"),
                           [paths, rest, all, ask_installed](bool yes, bool dismissed) {
                               if (yes) {
                                   ask_installed(paths);
                               } else if (!all && !dismissed) {
                                   ask_installed(rest);
                               }
                           });
            });
    });
}

void GameAddons::StartInstallContent(const QStringList& paths, bool for_game,
                                     const QStringList& skipped, const QStringList& left_out) {
    if (paths.isEmpty()) {
        // Everything picked is installed already and was skipped
        Dialogs::instance()->showMessage(tr("Nothing installed"),
                                         InstallSummary(0, {}, skipped, left_out));
        return;
    }
    if (GameProperties::RefuseWhileRunning()) {
        return;
    }
    auto lines = std::make_shared<QStringList>();
    auto installed = std::make_shared<int>(0);
    auto stopped = std::make_shared<bool>(false);
    auto updates = std::make_shared<std::vector<u64>>();
    const int gen = generation;
    WhenIdle([this, paths, lines, installed, stopped, updates, gen, for_game, skipped, left_out] {
        // The Library scan that this waited for may have ended with a game starting
        if ((for_game && gen != generation) || GameProperties::RefuseWhileRunning()) {
            return;
        }
        // Cancel stops before the next file: an NSP is never stopped half way, because the NAND
        // deletes the installed version first and a part-copied one would be left in its place
        Work(
            true, tr("Installing updates and DLC"), true, true,
            [this, paths, lines, installed, stopped, updates] {
                Session& s = GetSession();
                s.Reread();
                if (!ContentManager::AreKeysPresent()) {
                    lines->push_back(tr("The keys are missing. Install them in Manage Data first."));
                    return;
                }
                const QString nand = ToQ(Common::FS::GetEdenPath(Common::FS::EdenPath::NANDDir));
                const int count = static_cast<int>(paths.size());
                for (int i = 0; i < count; ++i) {
                    const QString& path = paths[i];
                    const QString name = QFileInfo(path).fileName();
                    if (Cancelled()) {
                        *stopped = true;
                        lines->push_back(tr("Stopped. These were not installed:"));
                        for (int j = i; j < count; ++j) {
                            lines->push_back(QFileInfo(paths[j]).fileName());
                        }
                        break;
                    }
                    const qint64 size = QFileInfo(path).size();
                    const qint64 free_bytes = QStorageInfo(nand).bytesAvailable();
                    if (free_bytes >= 0 && free_bytes < size + (64ll << 20)) {
                        lines->push_back(tr("%1: not enough free space (it needs %2 MB).")
                                             .arg(name)
                                             .arg((size >> 20) + 64));
                        continue;
                    }
                    const QString text =
                        count > 1 ? tr("%1 (%2 of %3)").arg(name).arg(i + 1).arg(count) : name;
                    Progress(static_cast<double>(i) / count, text);
                    const auto step = [&](double in_file) {
                        const QString shown = Cancelled() ? tr("%1 - stopping after this file").arg(text)
                                                          : text;
                        Progress((i + in_file) / count, shown);
                    };
                    bool replaced = false;
                    const auto result = InstallOneNsp(s, path.toStdString(), size, step, replaced, *updates);
                    s.Reread();
                    switch (result) {
                    case FileSys::InstallResult::Success:
                        ++*installed;
                        lines->push_back(replaced ? tr("%1: installed, it replaced the one installed "
                                                       "before.")
                                                        .arg(name)
                                                  : tr("%1: installed.").arg(name));
                        break;
                    case FileSys::InstallResult::ErrorBaseInstall:
                        lines->push_back(tr("%1: this is a game, not an update or DLC. Put games in "
                                            "a games folder instead.")
                                             .arg(name));
                        break;
                    default:
                        lines->push_back(
                            replaced
                                ? tr("%1: could not be installed, and the version installed before "
                                     "was removed. Install a good file again.")
                                      .arg(name)
                                : tr("%1: could not be installed. The file may be damaged, the disk "
                                     "full, or your keys cannot read it.")
                                      .arg(name));
                        break;
                    }
                }
            },
            [this, lines, installed, stopped, updates, for_game, skipped, left_out] {
                // Also a failed install can have removed the version installed before
                dirty = true;
                const QString title =
                    *stopped ? tr("Install stopped")
                    : *installed == static_cast<int>(lines->size()) ? tr("Installed")
                                                                     : tr("Install finished");
                const int count = *installed;
                const auto finish = [this, lines, title, for_game, count, skipped,
                                     left_out](const QStringList& more) {
                    QString text = InstallSummary(count, *lines, skipped, left_out);
                    if (!more.isEmpty()) {
                        text += QStringLiteral("\n\n") + more.join(QLatin1Char('\n'));
                    }
                    if (!for_game || !screen_open) {
                        // Manage Data: no Add-ons screen closes afterwards to scan again
                        dirty = false;
                        GameLibrary::instance()->refresh();
                    }
                    Dialogs::instance()->showMessage(title, text);
                    if (screen_open && program_id != 0) {
                        Refresh();
                    }
                };
                std::vector<u64> ids;
                for (const u64 id : *updates) {
                    if (std::find(ids.begin(), ids.end(), id) == ids.end()) {
                        ids.push_back(id);
                    }
                }
                if (ids.empty()) {
                    finish({});
                    return;
                }
                // A new update is only used when it is the one update on: an update packed in the
                // game file or in an external folder wins over the NAND one otherwise, and both
                // can end up applied in parts
                KeepOnlyInstalledUpdates(std::move(ids), finish);
            });
    });
}

// ---- Mods ----

void GameAddons::installMod() {
    qInfo().noquote() << "Add-ons: pick a mod folder for" << title_id;
    if (RefuseBusy("pick mod") || RefuseNoGame("pick mod") || GameProperties::RefuseWhileRunning()) {
        return;
    }
    const QString game = title_id;
    const int id = FilePicker::instance()->pickFolder(tr("Choose the mod folder"));
    picks[id] = [this, game](const QStringList& paths) {
        qInfo().noquote() << "Add-ons: mod folder picked" << paths.value(0);
        if (paths.isEmpty() || GameProperties::RefuseWhileRunning()) {
            return;
        }
        const QString folder = paths.front();
        WhenFree([this, game, folder] {
            if (game != title_id) {
                Explain("mod picked", tr("Not installed"),
                        tr("The Add-ons screen shows another game now. Open the game's Add-ons "
                           "and install again."));
                return;
            }
            PickedModFolder(folder);
        });
    };
}

void GameAddons::PickedModFolder(const QString& path) {
    auto mods = std::make_shared<std::vector<ModCandidate>>();
    const u64 id = program_id;
    Work(
        true, tr("Looking for mods"), false, false,
        [mods, path, id] { *mods = FindMods(ToPath(path), id); },
        [this, mods, path] {
            std::vector<ModCandidate> ours;
            QStringList others;
            for (const auto& mod : *mods) {
                if (mod.other_game) {
                    others << ToQ(mod.dir.filename());
                } else {
                    ours.push_back(mod);
                }
            }
            if (ours.empty()) {
                Dialogs::instance()->showMessage(
                    tr("No mod found"),
                    others.isEmpty()
                        ? tr("A mod folder holds a folder called exefs, romfs, romfs_ext, romfslite "
                             "or cheats. None was found in:\n%1")
                              .arg(path)
                        : tr("The mods in this folder are for another game (%1).")
                              .arg(others.join(QStringLiteral(", "))));
                return;
            }
            *mods = std::move(ours);
            if (mods->size() == 1) {
                ChooseModName(mods);
                return;
            }
            QStringList options{tr("All %n mods", "", static_cast<int>(mods->size()))};
            for (const auto& mod : *mods) {
                options << mod.name;
            }
            const int ask = Dialogs::instance()->askChoice(tr("Which mod?"), options, -1);
            edits[ask] = [this, mods](const QVariant& value) {
                if (!value.isValid()) {
                    return;
                }
                const int choice = value.toInt();
                if (choice == 0) {
                    ConfirmModInstall(mods);
                    return;
                }
                auto one = std::make_shared<std::vector<ModCandidate>>();
                one->push_back((*mods)[choice - 1]);
                ChooseModName(one);
            };
        });
}

void GameAddons::ChooseModName(std::shared_ptr<std::vector<ModCandidate>> mods) {
    const QString suggested = mods->front().name;
    const int ask = Dialogs::instance()->askText(
        tr("Mod name"), tr("The name it is listed under. It is also its folder name."), suggested,
        suggested);
    edits[ask] = [this, mods](const QVariant& value) {
        if (!value.isValid()) {
            return;
        }
        mods->front().name = value.toString().trimmed();
        ConfirmModInstall(mods);
    };
}

void GameAddons::ConfirmModInstall(std::shared_ptr<std::vector<ModCandidate>> mods) {
    QStringList replaced;
    QSet<QString> names;
    for (const auto& mod : *mods) {
        // Folder names: the same name twice (any case, for drives that ignore case) would copy
        // one mod over the other
        if (names.contains(mod.name.toLower())) {
            Dialogs::instance()->showMessage(
                tr("Two mods with one name"),
                tr("Two of these mods are called %1. Install them one at a time and give each its "
                   "own name.")
                    .arg(mod.name));
            return;
        }
        names.insert(mod.name.toLower());
        if (const QString problem = ModNameProblem(mod.name); !problem.isEmpty()) {
            Dialogs::instance()->showMessage(tr("Choose another name"),
                                             tr("%1: %2").arg(mod.name, problem));
            return;
        }
        std::error_code ec;
        if (fs::exists(ModRoot(program_id) / ToPath(mod.name), ec)) {
            replaced << mod.name;
        }
    }
    if (replaced.isEmpty()) {
        StartInstallMods(mods);
        return;
    }
    AskConfirm(tr("Replace?"),
               tr("This game already has a mod with this name:\n%1\n\nThe old one is replaced once "
                  "the new one is copied.")
                   .arg(replaced.join(QLatin1Char('\n'))),
               tr("Replace"), tr("Cancel"), [this, mods](bool yes, bool) {
                   if (yes && CheckIdle()) {
                       StartInstallMods(mods);
                   }
               });
}

void GameAddons::StartInstallMods(std::shared_ptr<std::vector<ModCandidate>> mods) {
    if (GameProperties::RefuseWhileRunning()) {
        return;
    }
    auto lines = std::make_shared<QStringList>();
    auto copied = std::make_shared<int>(0);
    const u64 id = program_id;
    Work(
        true, tr("Installing mods"), true, true,
        [this, mods, lines, copied, id] {
            RecoverModSwaps(id);
            const fs::path game_dir = ModRoot(id);
            // Copies land beside the mod folders first (same disk, so the swap is a rename); the
            // emulator only reads folders named after a program id, so it never sees these
            const fs::path staging_root =
                Common::FS::GetEdenPath(Common::FS::EdenPath::LoadDir) / kStagingName;
            const std::string prefix = fmt::format("{:016X}-", id);
            u64 total = 0;
            for (const auto& mod : *mods) {
                for (const auto& part : mod.parts) {
                    total += TreeSize(part);
                }
            }
            const qint64 free_bytes =
                QStorageInfo(ToQ(Common::FS::GetEdenPath(Common::FS::EdenPath::LoadDir))).bytesAvailable();
            if (free_bytes >= 0 && static_cast<u64>(free_bytes) < total + (16ull << 20)) {
                lines->push_back(tr("Not enough free space (it needs %1 MB).").arg((total >> 20) + 16));
                return;
            }
            u64 done = 0;
            const auto step = [&](u64 bytes) {
                done += bytes;
                Progress(total > 0 ? static_cast<double>(done) / static_cast<double>(total) : 1.0,
                         tr("Copying"));
                return !Cancelled();
            };
            for (const auto& mod : *mods) {
                if (Cancelled()) {
                    break;
                }
                const fs::path name = ToPath(mod.name);
                const fs::path staging = staging_root / (prefix + Common::FS::PathToUTF8String(name));
                const fs::path old = staging_root / (prefix + Common::FS::PathToUTF8String(name) + ".old");
                const fs::path target = game_dir / name;
                std::error_code ec;
                fs::remove_all(staging, ec);
                fs::create_directories(staging, ec);
                bool ok = !ec;
                for (const auto& part : mod.parts) {
                    ok = ok && CopyTree(part, staging / part.filename(), step);
                }
                if (!ok) {
                    fs::remove_all(staging, ec);
                    lines->push_back(Cancelled() ? tr("%1: stopped, not installed.").arg(mod.name)
                                                 : tr("%1: could not be copied.").arg(mod.name));
                    continue;
                }
                // The swap: the old mod is moved aside, the new one put in place, the old deleted
                fs::create_directories(game_dir, ec);
                const bool had_old = fs::exists(target, ec);
                if (had_old) {
                    fs::rename(target, old, ec);
                    if (ec) {
                        fs::remove_all(staging, ec);
                        lines->push_back(tr("%1: the old mod could not be replaced. It is still "
                                            "there.")
                                             .arg(mod.name));
                        continue;
                    }
                }
                fs::rename(staging, target, ec);
                if (ec) {
                    std::error_code undo;
                    if (had_old) {
                        fs::rename(old, target, undo);
                    }
                    fs::remove_all(staging, undo);
                    lines->push_back(tr("%1: could not be put in place.").arg(mod.name));
                    continue;
                }
                SyncDir(game_dir);
                fs::remove_all(old, ec);
                ++*copied;
                lines->push_back(tr("%1: installed.").arg(mod.name));
            }
            std::error_code ec;
            fs::remove(staging_root, ec); // only when empty
        },
        [this, lines, copied] {
            if (*copied > 0) {
                dirty = true;
            }
            Dialogs::instance()->showMessage(*copied > 0 && *copied == static_cast<int>(lines->size())
                                                 ? tr("Mods installed")
                                                 : tr("Install finished"),
                                             lines->join(QLatin1Char('\n')));
            Refresh();
        });
}

// ---- Self-checks ----

QStringList GameAddons::CheckRules() {
    QStringList problems;
    const auto expect = [&problems](bool ok, const QString& what) {
        if (!ok) {
            problems.push_back(QStringLiteral("add-ons: ") + what);
        }
    };
    FileSys::Patch external{.enabled = true, .name = "Update", .version = "1.9.0",
                            .type = FileSys::PatchType::Update, .program_id = 1, .title_id = 0x801,
                            .source = FileSys::PatchSource::External, .numeric_version = 0x90000};
    expect(DisabledKey(external) == "Update@589824", QStringLiteral("external update key"));
    FileSys::Patch nand = external;
    nand.name = "Update (NAND)";
    nand.source = FileSys::PatchSource::NAND;
    expect(DisabledKey(nand) == "Update (NAND)", QStringLiteral("NAND update key"));
    FileSys::Patch external_zero = external;
    external_zero.numeric_version = 0;
    expect(DisabledKey(external_zero) == "Update@0", QStringLiteral("external update key, version 0"));
    FileSys::Patch mod{.enabled = true, .name = "60fps", .version = "IPSwitch",
                       .type = FileSys::PatchType::Mod, .program_id = 1, .title_id = 1,
                       .source = FileSys::PatchSource::Unknown};
    expect(DisabledKey(mod) == "60fps", QStringLiteral("mod key"));

    // An unlisted mod stays off, the old plain "Update" goes, a listed mod that is on now leaves
    const auto list = NewDisabledList({"Gone mod", "Update", "60fps"},
                                      {"Update (NAND)", "Update@589824", "60fps"},
                                      {"Update (NAND)", "Update", "60fps"}, {"Update (NAND)"}, true);
    expect(list == std::vector<std::string>{"Gone mod", "Update (NAND)"},
           QStringLiteral("disabled list merge"));
    const auto no_updates = NewDisabledList({"Update"}, {"60fps"}, {"60fps"}, {}, false);
    expect(no_updates == std::vector<std::string>{"Update"},
           QStringLiteral("plain Update kept when no update is listed"));

    expect(ModNameProblem(QStringLiteral("60fps")).isEmpty(), QStringLiteral("good mod name"));
    for (const char* bad : {"", " x", ".hidden", "a/b", "a\\b", "..", "DLC", "sdmc", "Update",
                            "Update (NAND)", "Update@65536", "cheat_1.txt"}) {
        expect(!ModNameProblem(QString::fromUtf8(bad)).isEmpty(),
               QStringLiteral("bad mod name accepted: %1").arg(QString::fromUtf8(bad)));
    }
    expect(IsModPart("ExeFS") && IsModPart("romfs_ext") && !IsModPart("exefs2"),
           QStringLiteral("mod part names"));
    expect(IsHexId(QStringLiteral("01007EF00011E000")) && !IsHexId(QStringLiteral("01007EF00011E00")),
           QStringLiteral("program id folder names"));

    // Already installed or not, with made-up version tables (paths stand for the files)
    constexpr u64 game_a = 0x0100EDE0000A0000ULL;
    constexpr u64 game_b = 0x0100EDE0000B0000ULL;
    const auto update = [](u64 game, u32 version, std::optional<u32> installed) {
        return ContentEntry{game | 0x800, true, version, installed.has_value(), installed};
    };
    const auto dlc = [](u64 game, u32 version, bool installed, std::optional<u32> at) {
        return ContentEntry{game + 0x1001, false, version, installed, at};
    };
    const std::vector<PickedContent> picked{
        {QStringLiteral("same"), {update(game_a, 0x90000, 0x90000)}},
        {QStringLiteral("older"), {update(game_b, 0x60000, 0x90000)}},
        {QStringLiteral("newer"), {update(0x0100EDE0000C0000ULL, 0x50000, 0x40000)}},
        {QStringLiteral("missing"), {update(0x0100EDE0000D0000ULL, 0x10000, std::nullopt)}},
        {QStringLiteral("two-old"), {update(0x0100EDE0000E0000ULL, 0x60000, std::nullopt)}},
        {QStringLiteral("two-new"), {update(0x0100EDE0000E0000ULL, 0x90000, std::nullopt)}},
        {QStringLiteral("dlc-same"), {dlc(game_a, 0x10000, true, 0x10000)}},
        {QStringLiteral("dlc-packed"), {dlc(game_b, 0, true, std::nullopt)}},
        {QStringLiteral("dlc-missing"), {dlc(game_b + 0x2000, 0, false, std::nullopt)}},
        {QStringLiteral("unreadable"), {}},
        {QStringLiteral("old-of-installed"), {update(game_a, 0x60000, 0x90000)}},
    };
    const ContentPlan plan = PlanContent(picked);
    const QStringList want_install{QStringLiteral("newer"), QStringLiteral("missing"),
                                   QStringLiteral("two-new"), QStringLiteral("dlc-missing"),
                                   QStringLiteral("unreadable")};
    const QStringList want_ask{QStringLiteral("same"), QStringLiteral("older"),
                               QStringLiteral("dlc-same"), QStringLiteral("dlc-packed")};
    expect(plan.install == want_install,
           QStringLiteral("install plan: %1").arg(plan.install.join(QLatin1Char(','))));
    expect(plan.ask == want_ask, QStringLiteral("ask plan: %1").arg(plan.ask.join(QLatin1Char(','))));
    expect(plan.older == QStringList{QStringLiteral("older")},
           QStringLiteral("older than installed: %1").arg(plan.older.join(QLatin1Char(','))));
    // Two updates of one game: only the newest counts, also when it is the installed one
    expect(plan.left_out == QStringList({QStringLiteral("two-old"), QStringLiteral("old-of-installed")}),
           QStringLiteral("left out: %1").arg(plan.left_out.join(QLatin1Char(','))));
    expect(ContentToInstall(plan, false) == want_install, QStringLiteral("Skip installs more"));
    expect(ContentToInstall(plan, true) == want_install + want_ask,
           QStringLiteral("Replace does not install the asked ones"));
    expect(AlreadyInstalledOptions(plan).value(0) ==
                   QStringLiteral("Skip updates and DLC that are already installed.") &&
               AlreadyInstalledOptions(plan).value(1) ==
                   QStringLiteral("Replace updates and DLC that are already installed."),
           QStringLiteral("options wording, updates and DLC"));
    const ContentPlan only_dlc = PlanContent({picked[6]});
    expect(only_dlc.ask_dlc && !only_dlc.ask_updates &&
               AlreadyInstalledOptions(only_dlc).value(0) ==
                   QStringLiteral("Skip DLC that are already installed."),
           QStringLiteral("options wording, DLC"));
    const ContentPlan only_update = PlanContent({picked[1]});
    expect(AlreadyInstalledOptions(only_update).value(1) ==
               QStringLiteral("Replace updates that are already installed."),
           QStringLiteral("options wording, updates"));
    // Replace with the older file installs it (a deliberate downgrade)
    expect(ContentToInstall(only_update, true) == QStringList{QStringLiteral("older")},
           QStringLiteral("Replace does not downgrade"));
    expect(ContentToInstall(only_update, false).isEmpty(), QStringLiteral("Skip downgrades"));
    expect(InstallSummary(6, {}, {QStringLiteral("/a/x.nsp")}, {}).startsWith(
               QStringLiteral("Installed 6 \u00B7 Skipped, already installed 1")),
           QStringLiteral("summary first line"));
    expect(PickedFolder({QStringLiteral("/m/u/a.nsp"), QStringLiteral("/m/u/b.nsp")}) ==
               QStringLiteral("/m/u"),
           QStringLiteral("picked folder"));
    return problems;
}

QStringList GameAddons::CheckRoundTrip() {
    QStringList problems;
    QtConfig& config = Config();
    const QByteArray scratch = QByteArray(Common::GetJinxEnv("JINX_CHECK_SCRATCH_DIR", "EDINX_CHECK_SCRATCH_DIR"));
    if (scratch.isEmpty() ||
        !QString::fromStdString(config.GetConfigFilePath()).startsWith(QString::fromLocal8Bit(scratch))) {
        problems.push_back(QStringLiteral("add-ons: refusing to write %1: set JINX_CHECK_SCRATCH_DIR")
                               .arg(QString::fromStdString(config.GetConfigFilePath())));
        return problems;
    }
    // A made-up program id that no game has
    constexpr u64 id = 0x0100EDE0000A0000ULL;
    const std::vector<std::string> want{"Update@65536", "My mod", "cheat_x.txt"};
    if (!config.SaveDisabledAddOns(id, want)) {
        problems.push_back(QStringLiteral("add-ons: saving the disabled list failed"));
        return problems;
    }
    Settings::values.disabled_addons.erase(id);
    config.ReloadDisabledAddOns();
    const auto it = Settings::values.disabled_addons.find(id);
    if (it == Settings::values.disabled_addons.end() || it->second != want) {
        problems.push_back(QStringLiteral("add-ons: the disabled list did not read back"));
    }
    // A shorter list must not keep the old entries
    if (!config.SaveDisabledAddOns(id, {"My mod"})) {
        problems.push_back(QStringLiteral("add-ons: saving the shorter list failed"));
    }
    Settings::values.disabled_addons.erase(id);
    config.ReloadDisabledAddOns();
    if (Settings::values.disabled_addons[id] != std::vector<std::string>{"My mod"}) {
        problems.push_back(QStringLiteral("add-ons: the shorter list did not read back"));
    }
    if (!config.SaveDisabledAddOns(id, {})) {
        problems.push_back(QStringLiteral("add-ons: clearing the list failed"));
    }

    // The last install folder: kept in the front end's preferences, and a folder that cannot be
    // opened now starts the picker at the places (the value stays)
    QSettings& prefs = TouchPrefs();
    if (!prefs.fileName().startsWith(QString::fromLocal8Bit(scratch))) {
        problems.push_back(QStringLiteral("add-ons: refusing to write %1: not in the scratch folder")
                               .arg(prefs.fileName()));
        return problems;
    }
    const QString key = QString::fromLatin1(kLastContentFolder);
    const QVariant before = prefs.value(key);
    const QString folder = QDir(QString::fromLocal8Bit(scratch)).filePath(QStringLiteral("updates"));
    QDir().mkpath(folder);
    prefs.setValue(key, folder);
    prefs.sync();
    QSettings reread(prefs.fileName(), QSettings::IniFormat);
    if (reread.value(key).toString() != folder) {
        problems.push_back(QStringLiteral("add-ons: the last install folder did not read back"));
    }
    if (ContentStartFolder(folder) != folder) {
        problems.push_back(QStringLiteral("add-ons: the picker does not start at %1").arg(folder));
    }
    const QString gone = folder + QStringLiteral("/unplugged");
    prefs.setValue(key, gone);
    if (!ContentStartFolder(prefs.value(key).toString()).isEmpty() ||
        prefs.value(key).toString() != gone) {
        problems.push_back(QStringLiteral("add-ons: a missing folder does not fall back to the places"));
    }
    if (!ContentStartFolder(QStringLiteral("/proc")).isEmpty()) {
        problems.push_back(QStringLiteral("add-ons: a folder outside the places opens"));
    }
    if (before.isValid()) {
        prefs.setValue(key, before);
    } else {
        prefs.remove(key);
    }
    QDir(folder).removeRecursively();
    return problems;
}

} // namespace JinxUi
