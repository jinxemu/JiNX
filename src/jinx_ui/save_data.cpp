// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <system_error>

#include <fmt/format.h>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include <quazip.h>
#include <quazipfile.h>
#include <quazipnewinfo.h>

#include "common/fs/fs_util.h"
#include "common/fs/path_util.h"
#include "core/hle/service/acc/profile_adopt.h"
#include "save_data.h"

namespace JinxUi::SaveData {

namespace fs = std::filesystem;

namespace {

constexpr int BackupsKept = 5;
fs::path AccountRoot(const Common::UUID& user);
constexpr char ImportTag[] = ".JiNX-import-";
constexpr char OldTag[] = ".JiNX-old-";
// The same tags before the rename to JiNX (migration): left by an older version that was killed
constexpr char ImportTagBeforeJinx[] = ".edinx-import-";
constexpr char OldTagBeforeJinx[] = ".edinx-old-";

QString Tr(const char* text, int n = -1) {
    return QCoreApplication::translate("JinxUi::SaveData", text, nullptr, n);
}

fs::path ToPath(const QString& path) {
    return fs::path{Common::FS::ToU8String(path.toStdString())};
}

QString FromPath(const fs::path& path) {
    return QString::fromStdString(Common::FS::PathToUTF8String(path));
}

QString IdText(u64 program_id) {
    return QString::fromStdString(fmt::format("{:016X}", program_id));
}

bool IsTitleFolder(const QString& name) {
    static const QRegularExpression pattern(QStringLiteral("^[0-9A-Fa-f]{16}$"));
    return pattern.match(name).hasMatch();
}

Outcome Fail(const QString& title, const QString& message) {
    Outcome out;
    out.title = title;
    out.message = message;
    return out;
}

Outcome FailOrStop(const QString& title, const QString& error) {
    Outcome out = Fail(title, error);
    out.cancelled = error == Tr("Stopped.");
    return out;
}

bool HasFiles(const fs::path& dir) {
    std::error_code ec;
    for (auto it = fs::recursive_directory_iterator(dir, ec);
         !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        std::error_code file_ec;
        if (it->is_regular_file(file_ec)) {
            return true;
        }
    }
    return false;
}

/// The entries of a folder. Never throws: a disk error ends the list early.
std::vector<fs::path> ListDir(const fs::path& dir) {
    std::vector<fs::path> out;
    std::error_code ec;
    for (auto it = fs::directory_iterator(dir, ec); !ec && it != fs::directory_iterator();
         it.increment(ec)) {
        out.push_back(it->path());
    }
    return out;
}

bool IsDir(const fs::path& path) {
    std::error_code ec;
    return fs::is_directory(path, ec);
}

/// The part of backup names that tells profiles apart: the first 8 digits of the save folder name.
QString UserTag(const Common::UUID& user) {
    return QString::fromStdString(Service::Account::SaveFolderName(user)).left(8);
}

fs::path FreeName(const fs::path& dir, const QString& base);

/// A user folder name of the newer layout (UUID::RawString, 32 hex digits). Invalid when it is not.
Common::UUID ParseRawUuid(const QString& raw) {
    static const QRegularExpression pattern(QStringLiteral("^[0-9a-fA-F]{32}$"));
    return pattern.match(raw).hasMatch() ? Common::UUID{raw.toLower().toStdString()}
                                         : Common::InvalidUUID;
}

/// Puts back what an import or delete left behind when it was killed in the middle. A save that
/// was moved aside but not replaced goes back. When its place is taken again (the game made a new
/// save meanwhile), the leftover is zipped into `backup_dir` as "<title> <user> <date>
/// recovered.zip" and only removed once that worked. Temporary unpack folders hold only imported
/// copies and are removed. `title` empty = the original folder name.
void Recover(const fs::path& parent, const QString& title, const QString& user_tag,
             const fs::path& backup_dir) {
    if (!IsDir(parent)) {
        return;
    }
    std::error_code ec;
    for (const fs::path& path : ListDir(parent)) {
        const std::string name = Common::FS::PathToUTF8String(path.filename());
        if (name.starts_with(ImportTag) || name.starts_with(ImportTagBeforeJinx)) {
            fs::remove_all(path, ec);
            continue;
        }
        auto at = name.find(OldTag);
        if (at == std::string::npos) {
            at = name.find(OldTagBeforeJinx);
        }
        if (at == std::string::npos || at == 0) {
            continue;
        }
        const fs::path original = parent / Common::FS::ToU8String(name.substr(0, at));
        if (!fs::exists(original, ec)) {
            fs::rename(path, original, ec);
            continue;
        }
        const QString what = title.isEmpty() ? QString::fromStdString(name.substr(0, at)) : title;
        fs::create_directories(backup_dir, ec);
        const QString base = user_tag.isEmpty()
                                 ? QStringLiteral("%1 %2 recovered").arg(what, DateStamp())
                                 : QStringLiteral("%1 %2 %3 recovered").arg(what, user_tag, DateStamp());
        const fs::path zip = FreeName(backup_dir, base);
        if (Zip::Pack(FromPath(zip), {{FromPath(path), what}}, {}).isEmpty()) {
            fs::remove_all(path, ec);
        }
    }
}

/// A file name in `dir` that does not exist yet: "<base>.zip", else "<base> (2).zip" and so on.
fs::path FreeName(const fs::path& dir, const QString& base) {
    std::error_code ec;
    fs::path path = dir / ToPath(base + QStringLiteral(".zip"));
    for (int n = 2; fs::exists(path, ec); ++n) {
        path = dir / ToPath(QStringLiteral("%1 (%2).zip").arg(base).arg(n));
    }
    return path;
}

/// Keeps the newest `BackupsKept` files of `dir` whose name starts with `prefix`.
void Prune(const fs::path& dir, const QString& prefix) {
    QDir folder(FromPath(dir));
    QStringList names = folder.entryList({prefix + QStringLiteral("*.zip")}, QDir::Files,
                                         QDir::Name | QDir::Reversed);
    for (int i = BackupsKept; i < names.size(); ++i) {
        folder.remove(names.at(i));
    }
}

/// "<program id> <user tag> ": backups are named and pruned per game and profile.
QString BackupPrefix(u64 program_id, const Common::UUID& user) {
    return IdText(program_id) + QLatin1Char(' ') + UserTag(user) + QLatin1Char(' ');
}

/// The classic save folder of a game (GamePath prefers the newer account folder when it exists).
fs::path ClassicPath(u64 program_id, const Common::UUID& user) {
    return UserRoot(user) / fmt::format("{:016X}", program_id);
}

/// Every game folder of a user, by program id, at the place GamePath() gives (the classic
/// folders under UserRoot and the newer user/save/account/<uuid>/<id>/0 ones). Each place once.
std::vector<std::pair<u64, fs::path>> GameFolders(const Common::UUID& user) {
    std::vector<std::pair<u64, fs::path>> out;
    const auto add = [&out, &user](const QString& name) {
        if (!IsTitleFolder(name)) {
            return;
        }
        const u64 program_id = name.toULongLong(nullptr, 16);
        const fs::path path = GamePath(program_id, user);
        for (const auto& known : out) {
            if (known.second == path) {
                return;
            }
        }
        if (IsDir(path)) {
            out.emplace_back(program_id, path);
        }
    };
    for (const fs::path& path : ListDir(UserRoot(user))) {
        add(FromPath(path.filename()));
    }
    for (const fs::path& path : ListDir(AccountRoot(user))) {
        add(FromPath(path.filename()));
    }
    return out;
}

/// Zips the game's save in `folder` to the backup folder. Empty error text on success.
QString BackupGame(const fs::path& folder, u64 program_id, const Common::UUID& user,
                   fs::path& written, const Progress& progress) {
    std::error_code ec;
    fs::create_directories(BackupDir(), ec);
    written = FreeName(BackupDir(), BackupPrefix(program_id, user) + DateStamp());
    return Zip::Pack(FromPath(written), {{FromPath(folder), IdText(program_id)}}, progress);
}

/// The copy of a game's save in use and the root it is in; else where a new one goes.
struct Located {
    fs::path path;
    Jinx::SaveSync::Root root;
};

Located Locate(const Place& place, u64 program_id, const Common::UUID& user) {
    const std::string profile = Service::Account::SaveFolderName(user);
    // With the data folder: a save the user chose (pinned) stays the one in use
    if (auto in_use = Jinx::SaveSync::CopyInUse(
            program_id, profile, place.target, place.roots,
            Common::FS::GetEdenPath(Common::FS::EdenPath::EdenDir))) {
        return {in_use->path, in_use->root};
    }
    return {Jinx::SaveSync::EffectivePath(place.target.nand, profile, program_id), place.target};
}

/// The swap: `fresh` takes the place of `dest`, the old folder is kept until the new one is in.
QString Swap(const fs::path& fresh, const fs::path& dest) {
    std::error_code ec;
    const fs::path parent = dest.parent_path();
    const fs::path old = parent / ToPath(FromPath(dest.filename()) + QLatin1String(OldTag) +
                                         DateStamp().replace(QLatin1Char(' '), QLatin1Char('_')));
    const bool had_old = fs::exists(dest, ec);
    if (had_old) {
        fs::rename(dest, old, ec);
        if (ec) {
            return Tr("The current save could not be moved aside: %1")
                .arg(QString::fromStdString(ec.message()));
        }
    }
    fs::rename(fresh, dest, ec);
    if (ec) {
        const QString why = QString::fromStdString(ec.message());
        if (had_old) {
            std::error_code back_ec;
            fs::rename(old, dest, back_ec);
        }
        return Tr("The new save could not be put in place: %1").arg(why);
    }
    Zip::SyncPath(FromPath(parent));
    if (had_old) {
        fs::remove_all(old, ec);
    }
    return {};
}

/// Finds the folder for `program_id` in the ZIP; empty when there is none.
QString FolderInZip(const QList<Zip::Entry>& entries, u64 program_id) {
    const QString wanted = IdText(program_id);
    for (const Zip::Entry& entry : entries) {
        const QString top = entry.name.section(QLatin1Char('/'), 0, 0);
        if (entry.name.contains(QLatin1Char('/')) && top.compare(wanted, Qt::CaseInsensitive) == 0) {
            return top;
        }
    }
    return {};
}

fs::path AccountRoot(const Common::UUID& user) {
    return Common::FS::GetEdenPath(Common::FS::EdenPath::SaveDir) / "user" / "save" / "account" /
           user.RawString();
}

} // namespace

fs::path UserRoot(const Common::UUID& user) {
    return Common::FS::GetEdenPath(Common::FS::EdenPath::SaveDir) / "user" / "save" /
           "0000000000000000" / Service::Account::SaveFolderName(user);
}

fs::path GamePath(u64 program_id, const Common::UUID& user) {
    // Same choice as SaveDataFactory::GetFullPath for an account save of this game
    const fs::path future = AccountRoot(user) / fmt::format("{:016X}", program_id & ~0xFFULL) / "0";
    std::error_code ec;
    if (fs::is_directory(future, ec)) {
        return future;
    }
    return ClassicPath(program_id, user);
}

Place NandPlace() {
    Place place;
    place.target = {Common::FS::GetEdenPath(Common::FS::EdenPath::SaveDir), "internal storage", "JiNX"};
    return place;
}

Place PlaceForGame(const QString& game_file) {
    if (game_file.isEmpty()) {
        return NandPlace();
    }
    namespace CF = Jinx::ContentFinder;
    const fs::path own = Common::FS::GetEdenPath(Common::FS::EdenPath::SaveDir);
    const auto env = CF::ProcessEnv();
    return Jinx::SaveSync::UsablePlace(
        Jinx::SaveSync::FindPlace(ToPath(game_file), own, env, CF::FindDrives(env)), own, false);
}

fs::path GamePath(const Place& place, u64 program_id, const Common::UUID& user) {
    return Locate(place, program_id, user).path;
}

QString WhereText(const Place& place, u64 program_id, const Common::UUID& user) {
    return QString::fromStdString(Locate(place, program_id, user).root.label);
}

bool HasSave(const Place& place, u64 program_id, const Common::UUID& user) {
    return program_id != 0 && HasFiles(GamePath(place, program_id, user));
}

bool HasOlderSave(const Place& place, u64 program_id, const Common::UUID& user) {
    // The classic folder hidden by the newer one, in the root of the copy in use
    const Located found = Locate(place, program_id, user);
    const fs::path classic = Jinx::SaveSync::ClassicPath(
        found.root.nand, Service::Account::SaveFolderName(user), program_id);
    return program_id != 0 && found.path != classic && HasFiles(classic);
}

QStringList OtherCopies(const Place& place, u64 program_id, const Common::UUID& user) {
    const std::string profile = Service::Account::SaveFolderName(user);
    const fs::path in_use = GamePath(place, program_id, user);
    QStringList out;
    std::vector<Jinx::SaveSync::Root> roots{place.target};
    roots.insert(roots.end(), place.roots.begin(), place.roots.end());
    std::vector<fs::path> seen{in_use};
    for (const auto& root : roots) {
        const fs::path path = Jinx::SaveSync::EffectivePath(root.nand, profile, program_id);
        std::error_code ec;
        if (std::any_of(seen.begin(), seen.end(),
                        [&](const fs::path& p) { return p == path || fs::equivalent(p, path, ec); }) ||
            !HasFiles(path)) {
            continue;
        }
        seen.push_back(path);
        out.push_back(QString::fromStdString(root.label));
    }
    out.removeDuplicates();
    return out;
}

std::vector<SaveChoice> ListChoices(const Place& place, u64 program_id, const Common::UUID& user) {
    std::vector<SaveChoice> out;
    const auto copies = Jinx::SaveSync::ListCopies(
        program_id, Service::Account::SaveFolderName(user), place,
        Common::FS::GetEdenPath(Common::FS::EdenPath::EdenDir));
    for (const auto& copy : copies) {
        SaveChoice choice{copy, QDateTime::fromSecsSinceEpoch(copy.newest_unix), copy.bytes,
                          static_cast<int>(copy.files)};
        if (copy.kind == Jinx::SaveSync::Candidate::Kind::BackupZip) {
            // The game's folder in the ZIP: its files, size and last save
            QList<Zip::Entry> entries;
            if (!Zip::List(FromPath(copy.path), entries).isEmpty()) {
                continue;
            }
            const QString folder = FolderInZip(entries, program_id);
            if (folder.isEmpty()) {
                continue;
            }
            choice.bytes = 0;
            choice.files = 0;
            choice.newest = {};
            for (const Zip::Entry& entry : entries) {
                if (entry.symlink || entry.name.endsWith(QLatin1Char('/')) ||
                    !entry.name.startsWith(folder + QLatin1Char('/'))) {
                    continue;
                }
                ++choice.files;
                choice.bytes += entry.size;
                if (!choice.newest.isValid() || entry.modified > choice.newest) {
                    choice.newest = entry.modified;
                }
            }
            if (choice.files == 0) {
                continue;
            }
        }
        out.push_back(std::move(choice));
    }
    return out;
}

QString DestinationText(const QString& game_file) {
    if (game_file.isEmpty()) {
        return QStringLiteral("internal storage");
    }
    namespace CF = Jinx::ContentFinder;
    const auto env = CF::ProcessEnv();
    const auto place = Jinx::SaveSync::FindPlace(
        ToPath(game_file), Common::FS::GetEdenPath(Common::FS::EdenPath::SaveDir), env,
        CF::FindDrives(env));
    return QString::fromStdString(place.target.label);
}

Outcome UseChoice(const QString& game_file, u64 program_id, const Common::UUID& user,
                  const SaveChoice& choice, const Progress& progress) {
    namespace SS = Jinx::SaveSync;
    namespace CF = Jinx::ContentFinder;
    const QString title = Tr("Save not changed");
    const fs::path data = Common::FS::GetEdenPath(Common::FS::EdenPath::EdenDir);
    const fs::path own = Common::FS::GetEdenPath(Common::FS::EdenPath::SaveDir);
    // Where the game's saves go, made on its drive when needed (as the game's start does)
    Place place = NandPlace();
    if (!game_file.isEmpty()) {
        const auto env = CF::ProcessEnv();
        place = SS::UsablePlace(SS::FindPlace(ToPath(game_file), own, env, CF::FindDrives(env)), own, true);
    }

    fs::path source = choice.copy.path;
    fs::path temp;
    std::error_code ec;
    if (choice.copy.kind == SS::Candidate::Kind::BackupZip) {
        QList<Zip::Entry> entries;
        if (QString error = Zip::List(FromPath(source), entries); !error.isEmpty()) {
            return Fail(title, error);
        }
        const QString folder = FolderInZip(entries, program_id);
        if (folder.isEmpty()) {
            return Fail(title, Tr("The backup ZIP holds no save of this game."));
        }
        // A new folder of JiNX's own for the unpacked copy
        const QString base = QStringLiteral(".JiNX-choose-") +
                             DateStamp().replace(QLatin1Char(' '), QLatin1Char('_'));
        temp = data / ToPath(base);
        for (int n = 2; fs::exists(temp, ec); ++n) {
            temp = data / ToPath(base + QStringLiteral("-%1").arg(n));
        }
        if (QString error = Zip::Unpack(FromPath(source), FromPath(temp), folder + QLatin1Char('/'), progress);
            !error.isEmpty()) {
            fs::remove_all(temp, ec);
            return FailOrStop(title, error + QLatin1Char('\n') + Tr("Your save was not changed."));
        }
        source = temp / ToPath(folder);
    }
    const auto result = SS::ApplyChosen(program_id, Service::Account::SaveFolderName(user),
                                        place.target, source, data);
    if (!temp.empty()) {
        fs::remove_all(temp, ec); // only the unpacked copy; the ZIP stays
    }
    if (!result.ok) {
        return Fail(title, QString::fromStdString(result.error) + QLatin1Char('\n') +
                               Tr("Nothing was lost."));
    }
    Outcome out;
    out.ok = true;
    out.title = Tr("Save in use");
    out.backup = FromPath(result.backup);
    out.message = Tr("The chosen save is in use now, on %1. It stays in use, even when other copies "
                     "are newer, until the game saves.")
                      .arg(QString::fromStdString(place.target.label));
    if (!result.backup.empty()) {
        out.message += QLatin1Char('\n') + Tr("The save that was there is backed up in %1.").arg(out.backup);
    }
    return out;
}

Outcome DeleteChosen(const Place& place, u64 program_id, const Common::UUID& user,
                     const std::vector<std::pair<SaveChoice, QString>>& checked,
                     const Progress& progress) {
    namespace SS = Jinx::SaveSync;
    std::vector<fs::path> paths;
    for (const auto& [choice, label] : checked) {
        paths.push_back(choice.copy.path);
    }
    // The delete backup rule: "<program id> <first 8 digits of the copy's profile> <date>.zip"
    const SS::BackupCopy backup = [&](const SS::Candidate& copy, fs::path& written) -> std::string {
        std::error_code ec;
        fs::create_directories(BackupDir(), ec);
        const QString tag = QString::fromStdString(copy.profile).left(8).toUpper();
        written = FreeName(BackupDir(), IdText(program_id) + QLatin1Char(' ') + tag +
                                            QLatin1Char(' ') + DateStamp());
        return Zip::Pack(FromPath(written), {{FromPath(copy.path), IdText(program_id)}}, progress)
            .toStdString();
    };
    const auto result = SS::DeleteCopies(program_id, Service::Account::SaveFolderName(user), place,
                                         Common::FS::GetEdenPath(Common::FS::EdenPath::EdenDir),
                                         paths, backup);
    const auto label_of = [&checked](const fs::path& path) {
        for (const auto& [choice, label] : checked) {
            if (choice.copy.path == path) {
                return label.section(QLatin1Char('\n'), 0, 0);
            }
        }
        return FromPath(path);
    };
    QStringList removed;
    QStringList failed;
    for (const auto& item : result.items) {
        if (item.ok) {
            removed.push_back(QStringLiteral("• ") + label_of(item.path));
        } else {
            failed.push_back(QStringLiteral("• ") + label_of(item.path) + QStringLiteral(": ") +
                             QString::fromStdString(item.error));
        }
    }
    Outcome out;
    out.ok = failed.isEmpty();
    out.title = out.ok ? Tr("Saves deleted") : Tr("Some copies were not deleted");
    out.backup = FromPath(BackupDir());
    QStringList parts;
    if (!removed.isEmpty()) {
        parts.push_back(Tr("Deleted:") + QLatin1Char('\n') + removed.join(QLatin1Char('\n')));
    }
    if (!failed.isEmpty()) {
        parts.push_back(Tr("Not deleted (left as they are):") + QLatin1Char('\n') +
                        failed.join(QLatin1Char('\n')));
    }
    if (std::any_of(result.items.begin(), result.items.end(), [](const SS::DeletedItem& i) {
            return i.ok && !i.backup.empty();
        })) {
        parts.push_back(Tr("The deleted saves are backed up in %1.").arg(FromPath(BackupDir())));
    }
    if (result.in_use_deleted) {
        parts.push_back(result.next_in_use
                            ? Tr("The game's next start uses the newest copy left: %1.")
                                  .arg(QString::fromStdString(result.next_in_use->root.label))
                            : Tr("No copy is left: the game starts without a save."));
    }
    out.message = parts.join(QStringLiteral("\n\n"));
    return out;
}

u64 DirSize(const fs::path& dir) {
    std::error_code ec;
    u64 total = 0;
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

bool HasSave(u64 program_id, const Common::UUID& user) {
    return program_id != 0 && HasFiles(GamePath(program_id, user));
}

bool HasOlderSave(u64 program_id, const Common::UUID& user) {
    const fs::path classic = ClassicPath(program_id, user);
    return program_id != 0 && GamePath(program_id, user) != classic && HasFiles(classic);
}

void RecoverInterrupted() {
    const fs::path save_root = Common::FS::GetEdenPath(Common::FS::EdenPath::SaveDir) / "user" / "save";
    for (const fs::path& user_dir : ListDir(save_root / "0000000000000000")) {
        Recover(user_dir, {}, FromPath(user_dir.filename()).left(8).toUpper(), BackupDir());
    }
    for (const fs::path& user_dir : ListDir(save_root / "account")) {
        const Common::UUID user = ParseRawUuid(FromPath(user_dir.filename()));
        for (const fs::path& title_dir : ListDir(user_dir)) {
            Recover(title_dir, FromPath(title_dir.filename()),
                    user.IsValid() ? UserTag(user) : QString{}, BackupDir());
        }
    }
    fs::path config = Common::FS::GetEdenPath(Common::FS::EdenPath::ConfigDir);
    while (config.has_parent_path() && config.filename().empty()) {
        config = config.parent_path();
    }
    Recover(config.parent_path(), QStringLiteral("user data"), {}, UserDataBackupDir());
}

Summary UserSummary(const Common::UUID& user) {
    Summary out;
    for (const auto& folder : GameFolders(user)) {
        if (HasFiles(folder.second)) {
            ++out.games;
            out.bytes += DirSize(folder.second);
        }
    }
    return out;
}

fs::path BackupDir() {
    return Common::FS::GetEdenPath(Common::FS::EdenPath::EdenDir) / "save-backups";
}

fs::path UserDataBackupDir() {
    return Common::FS::GetEdenPath(Common::FS::EdenPath::EdenDir) / "user-data-backups";
}

QString DateStamp() {
    return QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH-mm-ss"));
}

QString SafeFileName(const QString& name) {
    QString out = name;
    static const QRegularExpression bad(QStringLiteral("[/\\\\:*?\"<>|\\x00-\\x1f]"));
    out.replace(bad, QStringLiteral(" "));
    out = out.simplified();
    if (out.startsWith(QLatin1Char('.'))) {
        out.remove(0, 1);
    }
    return out.isEmpty() ? QStringLiteral("Save") : out.left(100);
}

QString Inspect(const QString& zip_path, QStringList& program_ids, u64& bytes) {
    program_ids.clear();
    bytes = 0;
    QList<Zip::Entry> entries;
    if (QString error = Zip::List(zip_path, entries); !error.isEmpty()) {
        return error;
    }
    for (const Zip::Entry& entry : entries) {
        const QString top = entry.name.section(QLatin1Char('/'), 0, 0);
        if (!entry.name.contains(QLatin1Char('/')) || !IsTitleFolder(top)) {
            continue;
        }
        bytes += entry.size;
        if (!program_ids.contains(top.toUpper())) {
            program_ids.push_back(top.toUpper());
        }
    }
    return {};
}

Outcome ExportGame(u64 program_id, const Common::UUID& user, const QString& zip_path,
                   const Progress& progress) {
    return ExportGame(NandPlace(), program_id, user, zip_path, progress);
}

Outcome ExportGame(const Place& place, u64 program_id, const Common::UUID& user,
                   const QString& zip_path, const Progress& progress) {
    const QString title = Tr("Cannot export the save");
    if (!HasSave(place, program_id, user)) {
        return Fail(title, Tr("This profile has no save data for this game."));
    }
    if (QString error = Zip::Pack(zip_path, {{FromPath(GamePath(place, program_id, user)), IdText(program_id)}},
                                  progress);
        !error.isEmpty()) {
        return FailOrStop(title, error);
    }
    Outcome out;
    out.ok = true;
    out.title = Tr("Save exported");
    out.message = Tr("Saved to %1").arg(zip_path);
    return out;
}

Outcome ExportUser(const Common::UUID& user, const QString& zip_path, const Progress& progress) {
    const QString title = Tr("Cannot export the saves");
    std::vector<Zip::Source> sources;
    for (const auto& folder : GameFolders(user)) {
        if (HasFiles(folder.second)) {
            sources.push_back({FromPath(folder.second), IdText(folder.first)});
        }
    }
    if (sources.empty()) {
        return Fail(title, Tr("This profile has no save data."));
    }
    if (QString error = Zip::Pack(zip_path, sources, progress); !error.isEmpty()) {
        return FailOrStop(title, error);
    }
    Outcome out;
    out.ok = true;
    out.title = Tr("Saves exported");
    out.message = Tr("The saves of %n game(s) are in %1", static_cast<int>(sources.size()))
                      .arg(zip_path);
    return out;
}

Outcome ImportGame(u64 program_id, const Common::UUID& user, const QString& zip_path,
                   const Progress& progress) {
    return ImportGame(NandPlace(), program_id, user, zip_path, progress);
}

Outcome ImportGame(const Place& place, u64 program_id, const Common::UUID& user,
                   const QString& zip_path, const Progress& progress) {
    const QString title = Tr("Save not imported");
    QList<Zip::Entry> entries;
    if (QString error = Zip::List(zip_path, entries); !error.isEmpty()) {
        return Fail(title, error);
    }
    const QString folder = FolderInZip(entries, program_id);
    if (folder.isEmpty()) {
        QStringList ids;
        u64 bytes = 0;
        Inspect(zip_path, ids, bytes);
        return Fail(title, ids.isEmpty()
                               ? Tr("The ZIP has no game folder (a folder named by the game's "
                                    "program id). Your save was not changed.")
                               : Tr("The ZIP holds the save of another game (%1), not of %2. Your "
                                    "save was not changed.")
                                     .arg(ids.join(QStringLiteral(", ")), IdText(program_id)));
    }

    // The game's own root, never a copy elsewhere (that one stays as it is)
    const fs::path dest = Jinx::SaveSync::EffectivePath(
        place.target.nand, Service::Account::SaveFolderName(user), program_id);
    const fs::path parent = dest.parent_path();
    Recover(parent, IdText(program_id), UserTag(user), BackupDir());
    std::error_code ec;
    fs::create_directories(parent, ec);
    const fs::path temp = parent / ToPath(QLatin1String(ImportTag) + IdText(program_id));
    fs::remove_all(temp, ec);

    // 1. Unpack and check, beside the save (same disk, so the swap is a rename)
    if (QString error = Zip::Unpack(zip_path, FromPath(temp), folder + QLatin1Char('/'), progress);
        !error.isEmpty()) {
        fs::remove_all(temp, ec);
        Outcome out = FailOrStop(title, error + QLatin1Char('\n') + Tr("Your save was not changed."));
        return out;
    }
    const fs::path fresh = temp / ToPath(folder);
    if (!fs::is_directory(fresh, ec) || !HasFiles(fresh)) {
        fs::remove_all(temp, ec);
        return Fail(title, Tr("The game folder in the ZIP is empty. Your save was not changed."));
    }

    // 2. Back up the current save
    Outcome out;
    if (HasFiles(dest)) {
        fs::path backup;
        if (QString error = BackupGame(dest, program_id, user, backup, {}); !error.isEmpty()) {
            fs::remove_all(temp, ec);
            return Fail(title, Tr("The current save could not be backed up, so it was left as "
                                  "it is.\n%1").arg(error));
        }
        out.backup = FromPath(backup);
    }

    // 3. Swap
    if (QString error = Swap(fresh, dest); !error.isEmpty()) {
        fs::remove_all(temp, ec);
        out.title = title;
        out.message = error + QLatin1Char('\n') + Tr("Your save was not changed.");
        return out;
    }
    fs::remove_all(temp, ec);
    Prune(BackupDir(), BackupPrefix(program_id, user));
    // A ZIP keeps old file times: the next start must not take an older copy elsewhere for newer
    Jinx::SaveSync::MarkNewest(dest);

    out.ok = true;
    out.title = Tr("Save imported");
    out.message = out.backup.isEmpty()
                      ? Tr("There was no save before, so no backup was needed.")
                      : Tr("The save that was there before is backed up in %1").arg(out.backup);
    return out;
}

Outcome ImportUser(const Common::UUID& user, const QString& zip_path, const Progress& progress) {
    QStringList ids;
    u64 bytes = 0;
    if (QString error = Inspect(zip_path, ids, bytes); !error.isEmpty()) {
        return Fail(Tr("Saves not imported"), error);
    }
    if (ids.isEmpty()) {
        return Fail(Tr("Saves not imported"),
                    Tr("The ZIP has no game folders (folders named by a program id)."));
    }
    QStringList done;
    QStringList failed;
    QStringList backups;
    for (int i = 0; i < ids.size(); ++i) {
        const u64 program_id = ids.at(i).toULongLong(nullptr, 16);
        const Outcome one = ImportGame(program_id, user, zip_path, [&](u64 d, u64 t) {
            return progress && progress(static_cast<u64>(i) * 1000 + (t > 0 ? d * 1000 / t : 0),
                                        static_cast<u64>(ids.size()) * 1000);
        });
        if (one.cancelled) {
            failed.push_back(ids.at(i) + QStringLiteral(": ") + Tr("stopped"));
            break;
        }
        (one.ok ? done : failed).push_back(one.ok ? ids.at(i) : ids.at(i) + QStringLiteral(": ") + one.message);
        if (!one.backup.isEmpty()) {
            backups.push_back(one.backup);
        }
    }
    Outcome out;
    out.ok = failed.isEmpty();
    out.title = out.ok ? Tr("Saves imported") : Tr("Some saves were not imported");
    out.message = Tr("Imported: %n game(s).", static_cast<int>(done.size()));
    if (!failed.isEmpty()) {
        out.message += QLatin1Char('\n') + Tr("Not imported (their saves were not changed):") +
                       QLatin1Char('\n') + failed.join(QLatin1Char('\n'));
    }
    if (!backups.isEmpty()) {
        out.message += QLatin1Char('\n') + Tr("Saves that were there before are backed up in %1")
                                               .arg(FromPath(BackupDir()));
        out.backup = FromPath(BackupDir());
    }
    return out;
}

Outcome DeleteGame(u64 program_id, const Common::UUID& user, const Progress& progress) {
    return DeleteGame(NandPlace(), program_id, user, progress);
}

Outcome DeleteGame(const Place& place, u64 program_id, const Common::UUID& user,
                   const Progress& progress) {
    const QString title = Tr("Save not deleted");
    if (!HasSave(place, program_id, user)) {
        return Fail(title, Tr("This profile has no save data for this game."));
    }
    // Only this one copy: the one the game uses
    const fs::path dest = GamePath(place, program_id, user);
    Recover(dest.parent_path(), IdText(program_id), UserTag(user), BackupDir());
    fs::path backup;
    if (QString error = BackupGame(dest, program_id, user, backup, progress); !error.isEmpty()) {
        return FailOrStop(title, Tr("The backup failed, so nothing was deleted.\n%1").arg(error));
    }
    std::error_code ec;
    fs::remove_all(dest, ec);
    Outcome out;
    out.backup = FromPath(backup);
    if (ec) {
        out.title = title;
        out.message = Tr("The save could not be deleted: %1").arg(QString::fromStdString(ec.message()));
        return out;
    }
    Prune(BackupDir(), BackupPrefix(program_id, user));
    out.ok = true;
    out.title = Tr("Save deleted");
    out.message = Tr("A backup is in %1").arg(out.backup);
    if (HasSave(place, program_id, user)) {
        // The newer account folder was deleted (the older classic one is found now), or another
        // place holds a copy, which the next start takes
        out.message += QLatin1Char('\n') +
                       Tr("Another save of this game is still in %1 (%2). The game uses that one "
                          "now; delete again to remove it too.")
                           .arg(FromPath(GamePath(place, program_id, user)),
                                WhereText(place, program_id, user));
    }
    return out;
}

Outcome ExportUserData(const QString& zip_path, const Progress& progress) {
    const fs::path config = Common::FS::GetEdenPath(Common::FS::EdenPath::ConfigDir);
    if (QString error = Zip::Pack(zip_path, {{FromPath(config), {}}}, progress); !error.isEmpty()) {
        return FailOrStop(Tr("Cannot export user data"), error);
    }
    Outcome out;
    out.ok = true;
    out.title = Tr("User data exported");
    out.message = Tr("Saved to %1").arg(zip_path);
    return out;
}

Outcome ImportUserData(const QString& zip_path, const Progress& progress) {
    const QString title = Tr("User data not imported");
    fs::path config = Common::FS::GetEdenPath(Common::FS::EdenPath::ConfigDir);
    // GetEdenPath may end in a separator; the swap needs the folder's own name
    while (config.has_parent_path() && config.filename().empty()) {
        config = config.parent_path();
    }
    std::error_code ec;
    if (fs::is_symlink(config, ec)) {
        return Fail(title, Tr("The settings folder %1 is a link to another folder (shared with "
                              "another emulator), so JiNX does not replace it.")
                               .arg(FromPath(config)));
    }
    QList<Zip::Entry> entries;
    if (QString error = Zip::List(zip_path, entries); !error.isEmpty()) {
        return Fail(title, error);
    }
    QString prefix;
    bool found = false;
    for (const Zip::Entry& entry : entries) {
        if (entry.name == QStringLiteral("qt-config.ini")) {
            prefix.clear();
            found = true;
            break;
        }
        if (entry.name.count(QLatin1Char('/')) == 1 && entry.name.endsWith(QStringLiteral("/qt-config.ini"))) {
            prefix = entry.name.section(QLatin1Char('/'), 0, 0) + QLatin1Char('/');
            found = true;
        }
    }
    if (!found) {
        return Fail(title, Tr("The ZIP holds no qt-config.ini, so it is not JiNX user data. "
                              "Nothing was changed."));
    }

    const fs::path parent = config.parent_path();
    Recover(parent, QStringLiteral("user data"), {}, UserDataBackupDir()); // only JiNX's own tags
    const QString name = FromPath(config.filename());
    const fs::path temp = parent / ToPath(name + QLatin1String(ImportTag) + QStringLiteral("data"));
    fs::remove_all(temp, ec);
    if (QString error = Zip::Unpack(zip_path, FromPath(temp), prefix, progress); !error.isEmpty()) {
        fs::remove_all(temp, ec);
        return FailOrStop(title, error + QLatin1Char('\n') + Tr("Nothing was changed."));
    }
    const fs::path fresh = prefix.isEmpty() ? temp : temp / ToPath(prefix.chopped(1));
    if (!fs::is_regular_file(fresh / "qt-config.ini", ec)) {
        fs::remove_all(temp, ec);
        return Fail(title, Tr("qt-config.ini could not be unpacked. Nothing was changed."));
    }

    Outcome out;
    fs::create_directories(UserDataBackupDir(), ec);
    const fs::path backup = FreeName(UserDataBackupDir(), QStringLiteral("user data ") + DateStamp());
    if (fs::is_directory(config, ec)) {
        if (QString error = Zip::Pack(FromPath(backup), {{FromPath(config), {}}}, {});
            !error.isEmpty()) {
            fs::remove_all(temp, ec);
            return Fail(title, Tr("The current settings could not be backed up, so nothing was "
                                  "changed.\n%1").arg(error));
        }
        out.backup = FromPath(backup);
    }
    if (QString error = Swap(fresh, config); !error.isEmpty()) {
        fs::remove_all(temp, ec);
        out.title = title;
        out.message = error + QLatin1Char('\n') + Tr("Nothing was changed.");
        return out;
    }
    fs::remove_all(temp, ec);
    Prune(UserDataBackupDir(), QStringLiteral("user data "));
    out.ok = true;
    out.title = Tr("User data imported");
    out.message = out.backup.isEmpty()
                      ? Tr("The settings from the ZIP are in use now.")
                      : Tr("The settings from the ZIP are in use now. The settings from before are "
                           "backed up in %1").arg(out.backup);
    return out;
}

QStringList SelfCheck() {
    QStringList problems;
    // A scratch user and a program id no game has; both are removed at the end
    const Common::UUID user{std::array<u8, 16>{0xED, 0x1A, 0x5E, 0x1F, 0xC4, 0xEC, 0x4B, 0x00,
                                               0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01}};
    const u64 program_id = 0x01FFEDEDEDED0000ULL;
    const QString id = IdText(program_id);
    const fs::path root = UserRoot(user);
    const fs::path save = GamePath(program_id, user);
    const QString scratch = QDir::tempPath() + QStringLiteral("/JiNX-save-check");
    QDir(scratch).removeRecursively();
    QDir().mkpath(scratch);
    std::error_code ec;

    const auto write_file = [](const fs::path& file, const QByteArray& data) {
        QDir().mkpath(FromPath(file.parent_path()));
        QFile out(FromPath(file));
        return out.open(QIODevice::WriteOnly | QIODevice::Truncate) && out.write(data) == data.size();
    };
    const auto read_file = [](const fs::path& file) {
        QFile in(FromPath(file));
        return in.open(QIODevice::ReadOnly) ? in.readAll() : QByteArray{};
    };
    const auto check = [&problems](bool ok, const QString& what) {
        if (!ok) {
            problems.push_back(QStringLiteral("saves: ") + what);
        }
    };
    const auto backups = [&id] {
        return QDir(FromPath(BackupDir())).entryList({id + QStringLiteral(" *.zip")}, QDir::Files);
    };
    const QStringList backups_before = backups();

    check(write_file(save / "data" / "slot.bin", "one"), QStringLiteral("scratch save not written"));
    const QString good_zip = scratch + QStringLiteral("/good.zip");
    check(ExportGame(program_id, user, good_zip, {}).ok, QStringLiteral("export failed"));
    QStringList ids;
    u64 bytes = 0;
    check(Inspect(good_zip, ids, bytes).isEmpty() && ids == QStringList{id} && bytes == 3,
          QStringLiteral("export holds the wrong folders"));

    check(write_file(save / "data" / "slot.bin", "two"), QStringLiteral("scratch save not changed"));
    const Outcome imported = ImportGame(program_id, user, good_zip, {});
    check(imported.ok, QStringLiteral("import failed: ") + imported.message);
    check(read_file(save / "data" / "slot.bin") == "one", QStringLiteral("import did not replace the save"));
    check(!imported.backup.isEmpty() && QFile::exists(imported.backup),
          QStringLiteral("import made no backup"));

    // A ZIP for another game and a ZIP that escapes its folder must leave the save alone
    const auto make_zip = [](const QString& path, const QString& entry) {
        QuaZip zip(path);
        if (!zip.open(QuaZip::mdCreate)) {
            return false;
        }
        QuaZipFile file(&zip);
        const bool ok = file.open(QIODevice::WriteOnly, QuaZipNewInfo(entry)) && file.write("bad") == 3;
        file.close();
        zip.close();
        return ok;
    };
    const QString other_zip = scratch + QStringLiteral("/other.zip");
    check(make_zip(other_zip, QStringLiteral("0100000000000001/x.bin")), QStringLiteral("zip not made"));
    check(!ImportGame(program_id, user, other_zip, {}).ok, QStringLiteral("wrong game was imported"));
    const QString evil_zip = scratch + QStringLiteral("/evil.zip");
    check(make_zip(evil_zip, id + QStringLiteral("/../../escaped.bin")), QStringLiteral("zip not made"));
    check(!ImportGame(program_id, user, evil_zip, {}).ok, QStringLiteral("escaping path was imported"));
    check(!fs::exists(root / "escaped.bin", ec) && !fs::exists(root.parent_path() / "escaped.bin", ec),
          QStringLiteral("escaping path was written"));
    check(read_file(save / "data" / "slot.bin") == "one", QStringLiteral("a refused import changed the save"));

    // A swap killed half way: the save sits beside its place under the "old" name
    const fs::path aside = save.parent_path() / (id.toStdString() + OldTag + "check");
    fs::rename(save, aside, ec);
    Recover(save.parent_path(), id, UserTag(user), BackupDir());
    check(read_file(save / "data" / "slot.bin") == "one", QStringLiteral("an interrupted swap was not put back"));
    // The same, but the game made a new save meanwhile: the leftover goes into the backups
    const QStringList before_recover = backups();
    fs::copy(save, aside, fs::copy_options::recursive, ec);
    Recover(save.parent_path(), id, UserTag(user), BackupDir());
    check(!fs::exists(aside, ec) && backups().size() == before_recover.size() + 1,
          QStringLiteral("a leftover beside a new save was not kept in the backups"));

    const Outcome deleted = DeleteGame(program_id, user, {});
    check(deleted.ok && !fs::exists(save, ec), QStringLiteral("delete failed"));
    QList<Zip::Entry> entries;
    check(Zip::List(deleted.backup, entries).isEmpty() && !entries.isEmpty(),
          QStringLiteral("delete made no usable backup"));

    // Clean up: the scratch user, its backups, the ZIPs
    fs::remove_all(root, ec);
    for (const QString& name : backups()) {
        if (!backups_before.contains(name)) {
            QFile::remove(FromPath(BackupDir()) + QLatin1Char('/') + name);
        }
    }
    QDir(scratch).removeRecursively();
    return problems;
}

} // namespace JinxUi::SaveData
