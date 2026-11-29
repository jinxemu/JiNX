// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <filesystem>
#include <memory>
#include <mutex>
#include <set>
#include <exception>
#include <vector>

#include <JlCompress.h>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QObject>
#include <QStandardPaths>
#include <QTemporaryDir>

#include "common/fs/fs.h"
#include "common/fs/path_util.h"
#include "content_finder/content_finder.h"
#include "content_install.h"
#include "core/core.h"
#include "core/crypto/key_manager.h"
#include "core/file_sys/registered_cache.h"
#include "core/file_sys/vfs/vfs_real.h"
#include "frontend_common/content_manager.h"
#include "frontend_common/firmware_manager.h"

namespace JinxUi::ContentInstall {

namespace fs = std::filesystem;

namespace {

constexpr const char* kStagingName = "registered.JiNX-new";
constexpr const char* kOldName = "registered.JiNX-old";
// The same names before the rename to JiNX (migration): a swap an older version left half done
constexpr const char* kOldStagingNameBeforeJinx = "registered.edinx-new";
constexpr const char* kOldNameBeforeJinx = "registered.edinx-old";

QString ToQ(const fs::path& path) {
    return QString::fromStdString(path.string());
}

fs::path KeysDir() {
    return Common::FS::GetEdenPath(Common::FS::EdenPath::KeysDir);
}

fs::path NandDir() {
    return Common::FS::GetEdenPath(Common::FS::EdenPath::NANDDir);
}

fs::path RegisteredDir() {
    return NandDir() / "system" / "Contents" / "registered";
}

/// The folder `registered` really is, with every symlink on the way resolved. If `registered`
/// itself is a symlink that is dangling (an interrupted swap), its target is returned.
fs::path RealPath(const fs::path& path) {
    std::error_code ec;
    fs::path p = path;
    if (fs::is_symlink(p, ec)) {
        fs::path target = fs::read_symlink(p, ec);
        if (!ec) {
            p = target.is_relative() ? p.parent_path() / target : target;
        }
    }
    const fs::path real = fs::weakly_canonical(p, ec);
    return ec ? p.lexically_normal() : real;
}

bool IsUnder(const fs::path& path, const fs::path& base) {
    const fs::path rel = path.lexically_relative(base);
    return !rel.empty() && *rel.begin() != "..";
}

/// True when the data is not inside JiNX's own folder: a symlink anywhere on the way (Eden's
/// data after an import), or a directory setting that points elsewhere.
bool IsExternal(const fs::path& path) {
    std::error_code ec;
    const fs::path own_lexical = fs::absolute(Common::FS::GetEdenPath(Common::FS::EdenPath::EdenDir),
                                              ec).lexically_normal();
    const fs::path own_real = fs::weakly_canonical(own_lexical, ec);
    if (!IsUnder(fs::absolute(path, ec).lexically_normal(), own_lexical)) {
        return true;
    }
    return !IsUnder(RealPath(path), own_real);
}

Outcome Failure(const QString& title, const QString& message) {
    Outcome out;
    out.title = title;
    out.message = message;
    return out;
}

Outcome Cancelled() {
    Outcome out;
    out.cancelled = true;
    return out;
}

/// The emulator core, started the first time firmware is installed or removed. It is only used to
/// reach the NAND and the registered-content caches; no game runs on it. Created once and never
/// destroyed on purpose: tearing a Core::System down at exit can crash or hang. Used by one worker
/// at a time (Setup refuses a second operation while one is running).
struct CoreSession {
    Core::System system;
    std::shared_ptr<FileSys::RealVfsFilesystem> vfs = std::make_shared<FileSys::RealVfsFilesystem>();
    std::unique_ptr<FileSys::ManualContentProvider> provider =
        std::make_unique<FileSys::ManualContentProvider>();

    CoreSession() {
        Common::FS::CreateEdenPaths();
        system.Initialize();
        system.SetFilesystem(vfs);
        system.SetContentProvider(std::make_unique<FileSys::ContentProviderUnion>());
        system.RegisterContentProvider(FileSys::ContentProviderUnionSlot::FrontendManual,
                                       provider.get());
        system.GetFileSystemController().CreateFactories(*vfs);
    }
};

std::mutex session_mutex;
CoreSession* session = nullptr;

CoreSession& Session() {
    std::scoped_lock lock(session_mutex);
    if (!session) {
        session = new CoreSession();
    }
    return *session;
}

CoreSession* ExistingSession() {
    std::scoped_lock lock(session_mutex);
    return session;
}

bool Stop(const ProgressFn& progress, double fraction, const QString& text, bool can_cancel) {
    return progress && progress(fraction, text, can_cancel) && can_cancel;
}

QString KeyResultText(FirmwareManager::KeyInstallResult result) {
    switch (result) {
    case FirmwareManager::Success:
        return QObject::tr("The keys are installed.");
    case FirmwareManager::InvalidDir:
        return QObject::tr("The folder of this file cannot be read.");
    case FirmwareManager::ErrorFailedCopy:
        return QObject::tr("One or more key files could not be copied. Check that the keys folder "
                           "is writable. Your old keys are still in place.");
    case FirmwareManager::ErrorWrongFilename:
        return QObject::tr("Pick the file called prod.keys.");
    case FirmwareManager::ErrorFailedInit:
        return QObject::tr("The keys are not complete. Use a prod.keys from the same console dump "
                           "as your firmware. Your old keys are still in place.");
    }
    return QObject::tr("The keys could not be installed.");
}

const char* const kKeyFiles[] = {"prod.keys", "title.keys", "key_retail.bin"};

/// Keeps the old key files so a failed install can put them back.
struct KeyBackup {
    QTemporaryDir dir;
    bool existed[3] = {false, false, false};
    bool ok = true;

    KeyBackup() {
        std::error_code ec;
        const fs::path cache = Common::FS::GetEdenPath(Common::FS::EdenPath::CacheDir);
        fs::create_directories(cache, ec);
        dir = QTemporaryDir(ToQ(cache / "keys-backup-XXXXXX"));
        ok = dir.isValid();
        for (int i = 0; ok && i < 3; ++i) {
            const fs::path src = KeysDir() / kKeyFiles[i];
            existed[i] = fs::exists(src, ec);
            if (existed[i]) {
                ok = fs::copy_file(src, fs::path(dir.path().toStdString()) / kKeyFiles[i],
                                   fs::copy_options::overwrite_existing, ec) &&
                     !ec;
            }
        }
    }

    void Restore() {
        std::error_code ec;
        for (int i = 0; i < 3; ++i) {
            const fs::path dst = KeysDir() / kKeyFiles[i];
            if (existed[i]) {
                fs::copy_file(fs::path(dir.path().toStdString()) / kKeyFiles[i], dst,
                              fs::copy_options::overwrite_existing, ec);
            } else {
                fs::remove(dst, ec);
            }
        }
        Core::Crypto::KeyManager::Instance().ReloadKeys();
    }
};

} // namespace

DataState Inspect(bool ask_core) {
    DataState state;
    const fs::path keys = KeysDir();
    const QDir keys_dir(ToQ(keys));
    state.prod_keys = keys_dir.exists(QStringLiteral("prod.keys"));
    state.title_keys = keys_dir.exists(QStringLiteral("title.keys"));
    state.retail_bin = keys_dir.exists(QStringLiteral("key_retail.bin"));
    state.any_keys = state.prod_keys || state.title_keys || state.retail_bin;
    state.keys_shared = IsExternal(keys);
    state.keys_where = ToQ(RealPath(keys));
    if (!ask_core) {
        state.keys_present = state.prod_keys;
    } else {
        // Without a prod.keys of JiNX's own, the core reads keys found elsewhere in place
        const auto external = Core::Crypto::KeyManager::Instance().ExternalKeysDir();
        state.keys_external = external.empty() ? QString{} : ToQ(external);
        state.keys_present =
            (state.prod_keys || !external.empty()) && ContentManager::AreKeysPresent();
    }

    const fs::path registered = RegisteredDir();
    state.firmware_shared = IsExternal(registered);
    state.nand_where = ToQ(RealPath(registered));
    const QStringList ncas = QDir(ToQ(RealPath(registered)))
                                 .entryList({QStringLiteral("*.nca")}, QDir::Files);
    state.firmware_present = !ncas.isEmpty();
    // Once the core has started, ask it too: .nca files alone do not make a usable firmware
    if (state.firmware_present && ask_core) {
        if (CoreSession* core = ExistingSession()) {
            state.firmware_present = FirmwareManager::CheckFirmwarePresence(core->system);
        }
    }
    return state;
}

FoundSources FindExistingSources() {
    // The same places and rules the core uses to read keys and firmware in place
    // (src/content_finder): home, then every mounted drive, then other emulators' folders
    namespace CF = Jinx::ContentFinder;
    const CF::Env env = CF::ProcessEnv();
    const auto drives = CF::FindDrives(env);
    FoundSources found;
    for (const CF::KeySet& set : CF::FindKeySets(env, drives)) {
        std::error_code ec;
        if (!fs::equivalent(set.dir, KeysDir(), ec)) {
            found.keys_files << ToQ(set.prod_keys);
        }
    }
    for (const auto& dir : CF::FindFirmware(env, drives, RealPath(RegisteredDir())).dirs) {
        found.firmware_dirs << ToQ(dir);
    }
    return found;
}

void RecoverInterrupted() {
    std::error_code ec;
    const fs::path real = RealPath(RegisteredDir());
    if (fs::exists(real.parent_path() / kOldNameBeforeJinx, ec) &&
        !fs::exists(real.parent_path() / kOldName, ec)) {
        fs::rename(real.parent_path() / kOldNameBeforeJinx, real.parent_path() / kOldName, ec);
    }
    fs::remove_all(real.parent_path() / kOldStagingNameBeforeJinx, ec);
    const fs::path old = real.parent_path() / kOldName;
    const fs::path staging = real.parent_path() / kStagingName;
    if (!fs::exists(real, ec) && fs::exists(old, ec)) {
        fs::rename(old, real, ec); // the swap stopped between its two renames: undo it
    } else if (fs::exists(old, ec)) {
        fs::remove_all(old, ec);   // the swap finished; the old set is no longer needed
    }
    fs::remove_all(staging, ec);
}

Outcome InstallKeys(const QString& prod_keys_path) {
    const fs::path source = prod_keys_path.toStdString();
    if (source.filename() != "prod.keys") {
        return Failure(QObject::tr("Keys not installed"), KeyResultText(FirmwareManager::ErrorWrongFilename));
    }
    std::error_code ec;
    const fs::path keys_dir = KeysDir();
    if (fs::exists(keys_dir / "prod.keys", ec) && fs::equivalent(source, keys_dir / "prod.keys", ec)) {
        Outcome out;
        out.ok = true;
        out.title = QObject::tr("Keys already installed");
        out.message = QObject::tr("This is the file JiNX already uses. Nothing was changed.");
        return out;
    }
    if (fs::equivalent(source.parent_path(), keys_dir, ec)) {
        return Failure(QObject::tr("Keys not installed"),
                       QObject::tr("Pick the keys from outside the keys folder."));
    }

    KeyBackup backup;
    if (!backup.ok) {
        return Failure(QObject::tr("Keys not installed"),
                       KeyResultText(FirmwareManager::ErrorFailedCopy));
    }
    FirmwareManager::KeyInstallResult result = FirmwareManager::ErrorFailedCopy;
    try {
        result = FirmwareManager::InstallKeys(source.string(), "keys");
    } catch (const std::exception&) {
        result = FirmwareManager::ErrorFailedCopy;
    }
    if (result != FirmwareManager::Success) {
        backup.Restore();
    }
    Outcome out;
    out.ok = result == FirmwareManager::Success;
    out.title = out.ok ? QObject::tr("Keys installed") : QObject::tr("Keys not installed");
    out.message = KeyResultText(result);
    return out;
}

Outcome InstallFirmware(const QString& source, bool is_zip, const ProgressFn& progress) {
    const QString failed = QObject::tr("Firmware not installed");
    if (!ContentManager::AreKeysPresent()) {
        return Failure(failed, QObject::tr("Install your keys first. Firmware needs them."));
    }
    std::error_code ec;

    // The core first: if it cannot start, nothing has been changed yet.
    if (Stop(progress, 0.01, QObject::tr("Starting"), true)) {
        return Cancelled();
    }
    CoreSession& core = Session();
    RecoverInterrupted();

    // Step 1: a folder of .nca files. A ZIP is checked, then unpacked beside the cache.
    std::unique_ptr<QTemporaryDir> unpacked;
    QString folder = source;
    if (is_zip) {
        const QStringList names = JlCompress::getFileList(source);
        if (names.isEmpty()) {
            return Failure(failed, QObject::tr("This ZIP file cannot be read."));
        }
        std::set<QString> seen;
        for (const QString& name : names) {
            if (name.endsWith(QLatin1Char('/'))) {
                continue; // a folder entry
            }
            const QStringList parts = name.split(QLatin1Char('/'));
            if (name.startsWith(QLatin1Char('/')) || name.contains(QLatin1Char('\\')) ||
                parts.contains(QStringLiteral(".."))) {
                return Failure(failed, QObject::tr("This ZIP file has an unsafe path in it, so it "
                                                   "was not opened."));
            }
            if (!name.endsWith(QStringLiteral(".nca"), Qt::CaseInsensitive)) {
                return Failure(failed, QObject::tr("This ZIP file holds more than firmware files "
                                                   "(%1). Use a ZIP with only .nca files.")
                                           .arg(name));
            }
            if (!seen.insert(parts.last().toLower()).second) {
                return Failure(failed, QObject::tr("This ZIP file holds two files called %1.")
                                           .arg(parts.last()));
            }
        }
        const fs::path cache = Common::FS::GetEdenPath(Common::FS::EdenPath::CacheDir);
        fs::create_directories(cache, ec);
        // Leftovers of an install that was killed
        for (const QString& old : QDir(ToQ(cache)).entryList({QStringLiteral("firmware-*")},
                                                              QDir::Dirs | QDir::NoDotAndDotDot)) {
            QDir(ToQ(cache) + QLatin1Char('/') + old).removeRecursively();
        }
        unpacked = std::make_unique<QTemporaryDir>(ToQ(cache / "firmware-XXXXXX"));
        if (!unpacked->isValid()) {
            return Failure(failed, QObject::tr("There is no room to unpack the ZIP file."));
        }
        if (Stop(progress, 0.02, QObject::tr("Unpacking the ZIP file"), true)) {
            return Cancelled();
        }
        QFile zip(source);
        if (JlCompress::extractDir(&zip, unpacked->path()).isEmpty()) {
            return Failure(failed, QObject::tr("This ZIP file cannot be unpacked."));
        }
        folder = unpacked->path();
    }

    // Step 2: collect the .nca files. A ZIP may hold them in a subfolder, so it is searched fully.
    std::vector<fs::path> ncas;
    const Common::FS::DirEntryCallable collect = [&ncas](const fs::directory_entry& entry) {
        if (entry.path().extension() == ".nca") {
            ncas.emplace_back(entry.path());
        }
        return true;
    };
    const fs::path source_dir = folder.toStdString();
    if (!Common::FS::IsDir(source_dir)) {
        return Failure(failed, QObject::tr("This is not a folder."));
    }
    if (is_zip) {
        Common::FS::IterateDirEntriesRecursively(source_dir, collect,
                                                 Common::FS::DirEntryFilter::File);
    } else {
        Common::FS::IterateDirEntries(source_dir, collect, Common::FS::DirEntryFilter::File);
    }
    if (ncas.empty()) {
        return Failure(failed, QObject::tr("No .nca files were found. Pick the firmware ZIP or the "
                                           "folder with the firmware files."));
    }
    std::set<std::string> names;
    std::uintmax_t total = 0;
    const fs::path source_real = fs::weakly_canonical(source_dir, ec);
    for (const fs::path& nca : ncas) {
        std::string lower = nca.filename().string();
        for (char& c : lower) {
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        if (!names.insert(lower).second) {
            return Failure(failed, QObject::tr("Two firmware files are called %1.")
                                       .arg(QString::fromStdString(nca.filename().string())));
        }
        if (is_zip && (fs::is_symlink(nca, ec) || !IsUnder(fs::weakly_canonical(nca, ec), source_real))) {
            return Failure(failed, QObject::tr("This ZIP file has an unsafe path in it, so it was "
                                               "not installed."));
        }
        total += fs::file_size(nca, ec);
    }

    // Step 3: the real registered folder (through any symlink) and room for a second copy of it.
    const fs::path registered = RegisteredDir();
    fs::create_directories(registered, ec);
    const fs::path real = RealPath(registered);
    if (!Common::FS::IsDir(real)) {
        return Failure(failed, QObject::tr("The firmware folder cannot be used."));
    }
    const fs::path parent = real.parent_path();
    const fs::path staging = parent / kStagingName;
    const fs::path old = parent / kOldName;
    const auto space = fs::space(parent, ec);
    constexpr std::uintmax_t margin = 64ULL * 1024 * 1024;
    if (ec || space.available < total + margin) {
        return Failure(failed, QObject::tr("There is not enough free space on the drive that holds "
                                           "the NAND (%1). The new firmware needs %2 MB free while "
                                           "the old one is kept.")
                                   .arg(ToQ(parent))
                                   .arg((total + margin) / (1024 * 1024)));
    }

    // Step 4: copy to the staging folder. The old firmware is untouched, so Cancel is safe.
    fs::remove_all(staging, ec);
    if (!fs::create_directory(staging, ec)) {
        return Failure(failed, QObject::tr("A working folder cannot be created next to the "
                                           "firmware. Check that the NAND folder is writable."));
    }
    const auto discard = [&] { fs::remove_all(staging, ec); };
    int done = 0;
    for (const fs::path& nca : ncas) {
        ++done;
        if (Stop(progress, 0.1 + 0.7 * done / static_cast<double>(ncas.size()),
                 QObject::tr("Copying firmware (%1 of %2)").arg(done).arg(ncas.size()), true)) {
            discard();
            return Cancelled();
        }
        const fs::path dst = staging / nca.filename();
        if (!fs::copy_file(nca, dst, ec) || ec || fs::file_size(dst, ec) != fs::file_size(nca, ec)) {
            discard();
            return Failure(failed, QObject::tr("A firmware file could not be copied. The old "
                                               "firmware is still in place."));
        }
    }
    if (Stop(progress, 0.85, QObject::tr("Ready to replace"), true)) {
        discard();
        return Cancelled();
    }

    // Step 5: the swap, two renames. From here Cancel is off; a quit waits for it to finish.
    progress(0.88, QObject::tr("Replacing the firmware"), false);
    fs::rename(real, old, ec);
    if (ec) {
        discard();
        return Failure(failed, QObject::tr("The old firmware could not be replaced. It is still in "
                                           "place."));
    }
    fs::rename(staging, real, ec);
    if (ec) {
        std::error_code undo;
        fs::rename(old, real, undo);
        discard();
        return Failure(failed, QObject::tr("The new firmware could not be put in place. The old "
                                           "firmware is still there."));
    }
    const auto restore_old = [&] {
        std::error_code undo;
        fs::remove_all(real, undo);
        fs::rename(old, real, undo);
        core.system.GetFileSystemController().CreateFactories(*core.vfs);
    };

    // Step 6: register the new files and check them, as the Widgets front end does. The NAND's
    // firmware only: the check and the version are about what was just installed.
    core.system.GetFileSystemController().CreateFactories(*core.vfs, true, true);
    const auto bad = ContentManager::VerifyInstalledContents(
        core.system, *core.provider,
        [&progress](size_t total_size, size_t processed) {
            progress(0.9 + 0.1 * static_cast<double>(processed) /
                               static_cast<double>(total_size ? total_size : 1),
                     QObject::tr("Checking the firmware"), false);
            return false;
        },
        true);
    if (!bad.empty()) {
        restore_old();
        QStringList list;
        for (const auto& name : bad) {
            list << QString::fromStdString(name);
        }
        return Failure(QObject::tr("Firmware is damaged"),
                       QObject::tr("These files failed the check:\n%1\n\nDump the firmware again. "
                                   "The old firmware is back in place.")
                           .arg(list.join(QLatin1Char('\n'))));
    }
    if (!FirmwareManager::CheckFirmwarePresence(core.system)) {
        restore_old();
        return Failure(failed, QObject::tr("No usable firmware was found in these files. The old "
                                           "firmware is back in place."));
    }
    fs::remove_all(old, ec);

    Outcome out;
    out.ok = true;
    out.title = QObject::tr("Firmware installed");
    const auto version = FirmwareManager::GetFirmwareVersion(core.system).first;
    // Back to the usual choice (newer firmware found elsewhere is read in place)
    core.system.GetFileSystemController().CreateFactories(*core.vfs);
    out.version = QString::fromStdString(std::string(version.display_version.data()));
    out.message = out.version.isEmpty()
                      ? QObject::tr("The firmware is installed.")
                      : QObject::tr("Firmware %1 is installed.").arg(out.version);
    return out;
}

Outcome RemoveFirmware() {
    CoreSession& core = Session();
    RecoverInterrupted();
    auto content_dir = core.system.GetFileSystemController().GetSystemNANDContentDirectory();
    if (!content_dir || !content_dir->IsWritable() ||
        !content_dir->CleanSubdirectoryRecursive("registered")) {
        return Failure(QObject::tr("Firmware not removed"),
                       QObject::tr("The firmware could not be removed. Check that the NAND folder "
                                   "is writable."));
    }
    core.system.GetFileSystemController().CreateFactories(*core.vfs);
    Outcome out;
    out.ok = true;
    out.title = QObject::tr("Firmware removed");
    out.message = QObject::tr("The firmware is removed.");
    return out;
}

} // namespace JinxUi::ContentInstall
