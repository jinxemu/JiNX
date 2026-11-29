// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <exception>
#include <filesystem>
#include <optional>
#include <set>
#include <utility>
#include <vector>

#include <unistd.h>

#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QLocale>
#include <QMetaObject>
#include <QStringList>

#include "common/fs/path_util.h"
#include "common/settings.h"
#include "content_finder/content_finder.h"
#include "core/file_sys/card_image.h"
#include "core/file_sys/submission_package.h"
#include "core/file_sys/vfs/vfs_real.h"
#include "dialogs.h"
#include "drive_watcher.h"
#include "game_addons.h"
#include "game_folders.h"
#include "game_launcher.h"
#include "game_library.h"
#include "game_move/game_move.h"
#include "game_mover.h"
#include "game_properties.h"
#include "qt_common/config/uisettings.h"
#include "qt_common/library_sources.h"

namespace JinxUi {

namespace fs = std::filesystem;
namespace CF = Jinx::ContentFinder;
namespace GM = Jinx::GameMove;

struct GameMover::Survey {
    QString title_id;
    QString title;
    QString file;
    QVector<UISettings::GameDir> manual; ///< the user's game folders when the move started
    QString error;                       ///< why there is nothing to offer (a message)
    CF::Env env;
    std::vector<CF::Drive> drives;
    std::vector<GM::Storage> storages;
    GM::GameItem game;
    std::vector<GM::Choice> choices;
    std::vector<GM::Plan> plans;                    ///< one per choice
    std::vector<std::vector<std::size_t>> clashes;  ///< per choice: the items already there
    std::vector<std::vector<uint64_t>> clash_bytes; ///< per choice: the size of what is there
    std::vector<bool> same_fs;                      ///< per choice
    std::vector<std::optional<uint64_t>> free_bytes;     ///< per choice: free bytes there
};

struct GameMover::Outcome {
    GM::Result result;
    QString error;  ///< a message that is not about the move itself (a file open elsewhere)
    bool covered = true; ///< the new place is in a folder the Library scans
    // The stored paths, as they were when the move started (GUI thread) ...
    QStringList stored;
    QString roms_path;
    // ... and their new values, worked out on the worker thread (it looks at the disk)
    QHash<QString, QString> rewrites;
    QString new_game_file;
    QString recovery_note; ///< a move cut short was recovered first
};

namespace {

QString ToQ(const fs::path& path) {
    return QString::fromStdString(Common::FS::PathToUTF8String(path));
}

fs::path ToPath(const QString& path) {
    return fs::path{Common::FS::ToU8String(path.toStdString())};
}

QString Size(uint64_t bytes) {
    return QLocale().formattedDataSize(static_cast<qint64>(bytes), 1, QLocale::DataSizeTraditionalFormat);
}

/// The title ids of an NSP's or XCI's content (what the emulator files it under), read with the
/// core; empty when it cannot be read (no keys, NSZ / XCZ, a broken file).
std::vector<uint64_t> ReadTitleIds(FileSys::VfsFilesystem& vfs, const fs::path& path) {
    std::vector<uint64_t> out;
    try {
        const QString ext = QFileInfo(ToQ(path)).suffix().toLower();
        if (ext != QStringLiteral("nsp") && ext != QStringLiteral("xci")) {
            return out;
        }
        const auto file = vfs.OpenFile(Common::FS::PathToUTF8String(path), FileSys::OpenMode::Read);
        if (file == nullptr) {
            return out;
        }
        std::shared_ptr<FileSys::NSP> nsp;
        if (ext == QStringLiteral("xci")) {
            const FileSys::XCI xci{file};
            nsp = xci.GetSecurePartitionNSP();
        } else {
            nsp = std::make_shared<FileSys::NSP>(file);
        }
        if (nsp == nullptr) {
            return out;
        }
        for (const auto& item : nsp->GetNCAs()) {
            out.push_back(item.first);
        }
    } catch (const std::exception& e) {
        qWarning().noquote() << "Move: could not read" << ToQ(path) << e.what();
        out.clear();
    }
    return out;
}

/// The folders the Library scans (the user's and the found ones), without built-in entries.
std::vector<UISettings::GameDir> ScannedFolders(const QVector<UISettings::GameDir>& manual) {
    std::vector<UISettings::GameDir> out;
    for (const auto& dir : LibrarySources::ScanDirs(manual)) {
        if (!dir.path.empty() && fs::path{dir.path}.is_absolute()) {
            out.push_back(dir);
        }
    }
    return out;
}

/// Containers directly in `dir`, or below it when it is scanned with its subfolders: the files
/// the Library's scan reads updates and DLC from.
std::vector<fs::path> ContainersIn(const UISettings::GameDir& dir, const std::atomic_bool* cancel) {
    if (dir.deep_scan) {
        return GM::ListContainers({fs::path{dir.path}}, cancel);
    }
    std::vector<fs::path> out;
    std::error_code ec;
    for (fs::directory_iterator it{fs::path{dir.path}, ec}, end; !ec && it != end; it.increment(ec)) {
        std::error_code ec2;
        if (GM::IsContainer(it->path()) && !it->is_symlink(ec2) && it->is_regular_file(ec2)) {
            out.push_back(it->path());
        }
    }
    return out;
}

/// Worker thread: where the game and its add-ons are and where they can go.
void RunSurvey(GameMover::Survey& s, const std::atomic_bool& cancel) {
    FileSys::RealVfsFilesystem vfs;
    const GM::Identify identify = [&vfs](const fs::path& p) { return ReadTitleIds(vfs, p); };
    const uint64_t id = s.title_id.toULongLong(nullptr, 16);

    s.env = CF::ProcessEnv();
    s.drives = CF::FindDrives(s.env);
    s.storages = GM::Storages(s.env.home, s.drives);
    const auto folders = ScannedFolders(s.manual);
    std::vector<fs::path> roots;
    for (const auto& dir : folders) {
        roots.emplace_back(dir.path);
    }
    // Never moved as the game's folder: home, a drive's root, a standard folder
    std::vector<fs::path> never{s.env.home};
    for (const auto& storage : s.storages) {
        never.push_back(storage.root);
        never.push_back(GM::StandardFolder(storage));
    }
    s.game = GM::FindGameItem(ToPath(s.file), id, roots, identify, never);
    if (s.game.refusal == GM::Refusal::Link) {
        s.error = GameMover::tr("The game's file is a link to another place. Move the file it "
                                "points to instead, then add that folder.");
        return;
    }
    if (s.game.refusal == GM::Refusal::SharedFolder) {
        s.error = GameMover::tr("This unpacked game shares its folder with other files, so it "
                                "can't be moved on its own.");
        return;
    }

    // The update and DLC files the game is started with: the game folders' (when "Find updates
    // and DLC in game folders" is on) and the external content folders'. With that setting off,
    // files from the game folders are not the game's add-ons, and files moved out of an
    // external content folder would no longer be read: then the add-ons stay where they are.
    std::vector<fs::path> add_ons;
    if (id != 0 && Settings::values.ext_content_from_game_dirs.GetValue()) {
        std::vector<fs::path> candidates;
        for (const auto& dir : folders) {
            for (auto& file : ContainersIn(dir, &cancel)) {
                candidates.push_back(std::move(file));
            }
        }
        std::vector<fs::path> external;
        for (const auto& dir : Settings::values.external_content_dirs) {
            external.emplace_back(dir);
        }
        for (auto& file : GM::ListContainers(external, &cancel)) {
            candidates.push_back(std::move(file));
        }
        if (cancel) {
            return;
        }
        add_ons = GM::AddOnFiles(candidates, id, identify);
    }
    if (cancel) {
        return;
    }
    s.choices = GM::Choices(s.game, s.storages);
    for (const auto& choice : s.choices) {
        GM::Plan plan = GM::MakePlan(s.game, add_ons, choice.folder);
        s.clashes.push_back(GM::Clashes(plan));
        std::vector<uint64_t> there;
        for (const std::size_t c : s.clashes.back()) {
            std::error_code ec;
            const auto size = plan.items[c].folder ? 0 : fs::file_size(plan.items[c].to, ec);
            there.push_back(ec ? 0 : size);
        }
        s.clash_bytes.push_back(std::move(there));
        s.same_fs.push_back(GM::SameFileSystem(s.game.item, choice.folder));
        std::optional<uint64_t> available;
        for (fs::path at = choice.folder; !at.empty(); at = at.parent_path()) {
            std::error_code ec;
            if (fs::exists(at, ec)) {
                const auto info = fs::space(at, ec);
                if (!ec) {
                    available = info.available;
                }
                break;
            }
            if (at.parent_path() == at) {
                break;
            }
        }
        s.free_bytes.push_back(available);
        s.plans.push_back(std::move(plan));
    }
}

QString ChoiceText(const GameMover::Survey& s, const GM::Choice& c) {
    if (c.same_storage) {
        return GameMover::tr("Move to the standard folder");
    }
    const GM::Storage& storage = s.storages[c.storage];
    return storage.internal ? GameMover::tr("Move to internal storage")
                            : GameMover::tr("Move to %1").arg(QString::fromStdString(storage.label));
}

QString Where(const GameMover::Survey& s, const fs::path& path) {
    return QString::fromStdString(CF::DescribeLocation(path, s.env, s.drives));
}

/// The move journal and the move lock, together in JiNX's data folder.
fs::path JournalPath() {
    const fs::path dir = GM::DefaultMoveDir();
    return dir.empty() ? fs::path{} : dir / "journal";
}

fs::path FlockPath() {
    const fs::path dir = GM::DefaultMoveDir();
    return dir.empty() ? fs::path{} : dir / "lock";
}

/// The move lock (flock, for the whole move or recovery) and the info the game runner reads
/// (which game, which files); both go however the work ends, the info first.
struct HeldLock {
    GM::MoveFlock flock{FlockPath()};
    bool taken = false;

    bool Take() {
        taken = flock.TryLock();
        return taken;
    }
    void Tell(const GM::MoveLock& info) const {
        GM::WriteLockInfo(GM::DefaultLockPath(), info);
    }
    ~HeldLock() {
        if (taken) {
            GM::RemoveLockInfo(GM::DefaultLockPath());
        }
    }
};

/// Recovers the journal while `lock` is held: the game runner is told the journal's files.
GM::Recovery RecoverHeld(const HeldLock& lock) {
    GM::MoveLock info;
    info.paths = GM::JournalPaths(JournalPath());
    lock.Tell(info);
    const CF::Env env = CF::ProcessEnv();
    return GM::RecoverJournal(JournalPath(), CF::FindDrives(env));
}

QString Paths(const std::vector<fs::path>& paths) {
    QStringList names;
    for (const auto& p : paths) {
        names << ToQ(p);
    }
    return names.join(QLatin1Char('\n'));
}

/// The note after a recovery; it never says "undone" while anything is left.
QString RecoveryText(const GM::Recovery& r) {
    if (r.pending) {
        QStringList cards;
        for (const auto& m : r.missing) {
            cards << (m.uuid.empty() ? GameMover::tr("%1 (at %2)")
                                           .arg(QString::fromStdString(m.label), ToQ(m.root))
                                     : GameMover::tr("%1 %2 (at %3)")
                                           .arg(QString::fromStdString(m.label),
                                                QString::fromStdString(m.uuid), ToQ(m.root)));
        }
        return GameMover::tr("A game move that was cut short needs this card to be finished. "
                             "Insert it; nothing was changed:\n%1")
            .arg(cards.join(QLatin1Char('\n')));
    }
    QString text = r.finished ? GameMover::tr("A game move that was cut short has been finished.")
                   : r.complete()
                       ? GameMover::tr("A game move that was cut short has been undone.")
                       : GameMover::tr("A game move that was cut short was undone as far as it could be.");
    if (!r.result.stranded.empty()) {
        text += QLatin1Char('\n') + GameMover::tr("These files could not be put back and stay here:") +
                QLatin1Char('\n') + Paths(r.result.stranded);
    }
    if (!r.result.leftovers.empty()) {
        text += QLatin1Char('\n') +
                GameMover::tr("These files were at the new place and are not the game's; they were kept:") +
                QLatin1Char('\n') + Paths(r.result.leftovers);
    }
    return text;
}

} // namespace

GameMover::GameMover(QObject* parent) : QObject(parent) {
    Dialogs* dialogs = Dialogs::instance();
    connect(dialogs, &Dialogs::answered, this, [this](int id, bool accepted) {
        const auto it = confirms.find(id);
        if (it == confirms.end()) {
            return;
        }
        auto then = std::move(it->second);
        confirms.erase(it);
        // After the dialog has closed: the next one may open at once
        QMetaObject::invokeMethod(
            this, [then = std::move(then), accepted] { then(accepted); }, Qt::QueuedConnection);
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
        if (worker) {
            cancel_flag = true;
        }
    });
    connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, this, [this] { join(); });
    // A recovery waiting for a card tries again when drives come or go
    connect(DriveWatcher::instance(), &DriveWatcher::changed, this, [this] {
        if (recovery_pending) {
            RecoverAtStart();
        }
    });
}

GameMover::~GameMover() = default;

void GameMover::join() {
    if (worker) {
        cancel_flag = true;
        worker->wait();
    }
}

void GameMover::SetBusy(bool on) {
    if (is_busy != on) {
        is_busy = on;
        emit busyChanged();
    }
    if (!on && std::exchange(recover_again, false)) {
        QMetaObject::invokeMethod(this, [this] { RecoverAtStart(); }, Qt::QueuedConnection);
    }
}

void GameMover::Work(bool progress, std::function<void()> work, std::function<void()> done) {
    cancel_flag = false;
    QThread* thread = QThread::create([this, progress, work = std::move(work), done = std::move(done)] {
        QString error;
        try {
            work();
        } catch (const std::exception& e) {
            error = QString::fromUtf8(e.what());
        } catch (...) {
            error = tr("an unknown error");
        }
        QMetaObject::invokeMethod(
            this,
            [this, progress, done, error] {
                worker = nullptr;
                if (progress) {
                    Dialogs::instance()->endProgress();
                }
                if (!error.isEmpty()) {
                    SetBusy(false);
                    Dialogs::instance()->showMessage(tr("Move"), tr("Something went wrong: %1").arg(error));
                    return;
                }
                done();
            },
            Qt::QueuedConnection);
    });
    worker = thread;
    connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    thread->start();
}

void GameMover::start(const QString& titleId) {
    if (is_busy || GameProperties::RefuseWhileRunning()) {
        return;
    }
    if (GameAddons::instance()->changingContent()) {
        Dialogs::instance()->showMessage(tr("Move"), tr("Add-ons are being changed. Try again when that is done."));
        return;
    }
    const QVariantMap detail = GameLibrary::instance()->detail(titleId);
    auto survey = std::make_shared<Survey>();
    survey->title_id = titleId;
    survey->title = detail.value(QStringLiteral("title")).toString();
    survey->file = detail.value(QStringLiteral("file")).toString();
    if (survey->file.isEmpty() || !fs::path{survey->file.toStdString()}.is_absolute()) {
        Dialogs::instance()->showMessage(tr("Move"), tr("This game can't be moved."));
        return;
    }
    survey->manual = UISettings::values.game_dirs;
    SetBusy(true);
    Dialogs::instance()->beginProgress(tr("Move"), tr("Looking for the game's updates and DLC"), true);
    Dialogs::instance()->updateProgress(-1.0);
    Work(true, [this, survey] { RunSurvey(*survey, cancel_flag); },
         [this, survey] {
             if (cancel_flag) {
                 SetBusy(false);
                 return;
             }
             Choose(survey);
         });
}

void GameMover::Choose(std::shared_ptr<Survey> survey) {
    if (!survey->error.isEmpty()) {
        SetBusy(false);
        Dialogs::instance()->showMessage(tr("Move"), survey->error);
        return;
    }
    if (survey->choices.empty()) {
        SetBusy(false);
        Dialogs::instance()->showMessage(
            tr("Move"), tr("There is no other place for this game. Insert an SD card to move it there."));
        return;
    }
    QStringList options;
    for (const auto& c : survey->choices) {
        options << ChoiceText(*survey, c);
    }
    const int id = Dialogs::instance()->askChoice(tr("Move %1").arg(survey->title), options, -1);
    edits[id] = [this, survey](const QVariant& value) {
        if (!value.isValid()) {
            SetBusy(false);
            return;
        }
        Confirm(survey, value.toInt());
    };
}

void GameMover::Confirm(std::shared_ptr<Survey> survey, int choice) {
    const auto i = static_cast<std::size_t>(choice);
    const GM::Plan& plan = survey->plans[i];
    const bool same = survey->same_fs[i];
    if (!same && survey->free_bytes[i] && *survey->free_bytes[i] < GM::SpaceNeeded(plan.bytes)) {
        SetBusy(false);
        Dialogs::instance()->showMessage(
            tr("Not enough space"),
            tr("The game needs %1 there, and %2 is free.")
                .arg(Size(GM::SpaceNeeded(plan.bytes)), Size(*survey->free_bytes[i])));
        return;
    }
    const int add_ons = static_cast<int>(plan.items.size()) - 1;
    QStringList text;
    text << (add_ons > 0 ? tr("The game and %n update or DLC file(s) go to:", "", add_ons)
                         : tr("The game goes to:"));
    text << Where(*survey, plan.folder);
    text << QString{};
    text << (same ? tr("This takes a moment.")
                  : tr("%1 is copied and checked, then deleted here.").arg(Size(plan.bytes)));
    text << tr("Settings, saves and play time stay as they are.");
    const int id = Dialogs::instance()->askConfirm(ChoiceText(*survey, survey->choices[i]) + QLatin1Char('?'),
                                                   text.join(QLatin1Char('\n')), tr("Move"), tr("Cancel"));
    confirms[id] = [this, survey, choice](bool accepted) {
        if (!accepted) {
            SetBusy(false);
            return;
        }
        AskClash(survey, choice);
    };
}

void GameMover::AskClash(std::shared_ptr<Survey> survey, int choice) {
    const auto i = static_cast<std::size_t>(choice);
    const auto& clashes = survey->clashes[i];
    if (clashes.empty()) {
        Run(survey, choice, false);
        return;
    }
    // Files may be replaced; a folder never is (it may hold other things): it is kept, and the
    // game's folder gets a new name next to it
    QStringList files, folders;
    for (std::size_t n = 0; n < clashes.size(); ++n) {
        const GM::Item& item = survey->plans[i].items[clashes[n]];
        if (item.folder) {
            folders << ToQ(item.to);
        } else {
            files << tr("%1\n  there now: %2, the game's: %3")
                         .arg(ToQ(item.to), Size(survey->clash_bytes[i][n]), Size(item.bytes));
        }
    }
    QStringList text;
    if (!files.isEmpty()) {
        text << tr("These files are already there:") << files;
    }
    if (!folders.isEmpty()) {
        text << tr("These folders are already there. They stay, and the game's folder gets a new "
                   "name next to them:")
             << folders;
    }
    if (files.isEmpty()) {
        const int id = Dialogs::instance()->askConfirm(tr("Already there"), text.join(QLatin1Char('\n')),
                                                       tr("Keep both"), tr("Cancel"));
        confirms[id] = [this, survey, choice](bool accepted) {
            if (!accepted) {
                SetBusy(false);
                return;
            }
            Run(survey, choice, false);
        };
        return;
    }
    const int id = Dialogs::instance()->askOptions(
        tr("Already there"), text.join(QLatin1Char('\n')),
        {tr("Replace the files"), tr("Keep both")}, 1);
    edits[id] = [this, survey, choice](const QVariant& value) {
        if (!value.isValid()) {
            SetBusy(false);
            return;
        }
        Run(survey, choice, value.toInt() == 0);
    };
}

QString GameMover::BlocksStart(const QString& titleId, const QString& file) {
    if (instance()->busy()) {
        return tr("A game is being moved. Start the game when that is done.");
    }
    const auto lock = GM::ReadLock(GM::DefaultLockPath(), FlockPath());
    if (lock && GM::LockBlocks(*lock, titleId.toStdString(), ToPath(file))) {
        return tr("This game is being moved. Start it when that is done.");
    }
    return {};
}

void GameMover::Run(std::shared_ptr<Survey> survey, int choice, bool replace) {
    // The game may have been started from Steam while the questions were up
    if (GameProperties::RefuseWhileRunning()) {
        SetBusy(false);
        return;
    }
    const auto i = static_cast<std::size_t>(choice);
    auto outcome = std::make_shared<Outcome>();
    // The stored paths that may follow the game, as they are now; the worker works out their
    // new values (that looks at the disk), the GUI thread only writes them
    for (const auto& dir : UISettings::values.game_dirs) {
        outcome->stored << ToQ(dir.path);
    }
    for (const auto& dir : Settings::values.external_content_dirs) {
        outcome->stored << ToQ(dir);
    }
    outcome->stored << UISettings::values.recent_files;
    outcome->roms_path = QDir::cleanPath(ToQ(UISettings::values.roms_path));
    qInfo().noquote() << "Move:" << survey->title_id << ToQ(survey->game.item) << "->"
                      << ToQ(survey->plans[i].folder);
    Dialogs::instance()->beginProgress(ChoiceText(*survey, survey->choices[i]), tr("Starting"), true);
    Work(
        true,
        [this, survey, i, outcome, replace] {
            GM::Plan& plan = survey->plans[i];
            // Clashing folders are always kept both; files as the user chose
            GM::ResolveClashes(plan, replace ? GM::ClashChoice::Replace : GM::ClashChoice::KeepBoth);
            std::vector<fs::path> sources;
            GM::MoveLock lock_info;
            lock_info.title_id = survey->title_id.toStdString();
            for (const auto& item : plan.items) {
                sources.push_back(item.from);
                lock_info.paths.push_back(item.from);
                lock_info.paths.push_back(item.to);
            }
            lock_info.paths.push_back(ToPath(survey->file));
            // First the lock: from here on no JiNX process starts this game (a Steam shortcut
            // too), and no other move or recovery runs
            HeldLock lock;
            if (!lock.Take()) {
                outcome->error = tr("Another game is being moved. Try again when that is done.");
                return;
            }
            // A move another JiNX left cut short is finished or put back first
            std::error_code ec;
            if (fs::exists(JournalPath(), ec)) {
                const GM::Recovery recovery = RecoverHeld(lock);
                outcome->recovery_note = RecoveryText(recovery);
                if (recovery.pending) {
                    outcome->error = outcome->recovery_note;
                    outcome->recovery_note.clear();
                    return;
                }
            }
            lock.Tell(lock_info);
            const auto open = GM::OpenElsewhere(sources, "/proc", static_cast<int>(::getpid()));
            if (!open.empty()) {
                outcome->error = tr("%1 is open in another program. Close it, then try again.")
                                     .arg(QString::fromStdString(open.front().filename().string()));
                return;
            }
            GM::Options options;
            options.cancel = &cancel_flag;
            options.journal = JournalPath();
            options.drives = CF::FindDrives(CF::ProcessEnv());
            int last_percent = -1;
            std::size_t last_item = static_cast<std::size_t>(-1);
            bool last_undoing = false;
            options.progress = [this, &last_percent, &last_item, &last_undoing](const GM::Progress& p) {
                const double fraction =
                    p.total > 0 ? static_cast<double>(p.done) / static_cast<double>(p.total)
                                : (p.items > 0 ? static_cast<double>(p.item) / static_cast<double>(p.items)
                                               : 0.0);
                const int percent = static_cast<int>(fraction * 100.0);
                if (percent == last_percent && p.item == last_item && p.undoing == last_undoing) {
                    return;
                }
                last_percent = percent;
                last_item = p.item;
                last_undoing = p.undoing;
                const QString text =
                    p.undoing ? tr("Putting the files back")
                    : p.total > 0
                        ? tr("%1\n%2 of %3").arg(ToQ(p.file.filename()), Size(p.done), Size(p.total))
                        : ToQ(p.file.filename());
                QMetaObject::invokeMethod(
                    this,
                    [fraction, text, undoing = p.undoing] {
                        Dialogs::instance()->updateProgress(undoing ? -1.0 : std::clamp(fraction, 0.0, 1.0),
                                                            text);
                    },
                    Qt::QueuedConnection);
            };
            outcome->result = GM::Execute(plan, options);
            if (!outcome->result.ok()) {
                return;
            }
            outcome->new_game_file = ToQ(plan.new_game_file);

            // Where the stored paths go now
            std::vector<std::pair<fs::path, fs::path>> moves;
            for (const auto& item : plan.items) {
                moves.emplace_back(item.from, item.to);
            }
            // The Library may know the game by a path through a linked folder
            moves.emplace_back(ToPath(survey->file), plan.new_game_file);
            const auto moved = [&moves](const QString& path) -> std::optional<QString> {
                if (path.isEmpty()) {
                    return std::nullopt;
                }
                if (const auto to = GM::MovedPath(ToPath(path), moves)) {
                    return ToQ(*to);
                }
                return std::nullopt;
            };
            for (const QString& path : outcome->stored) {
                if (const auto to = moved(path)) {
                    outcome->rewrites.insert(path, *to);
                }
            }
            if (!outcome->roms_path.isEmpty()) {
                if (outcome->roms_path == QFileInfo(survey->file).absolutePath()) {
                    outcome->rewrites.insert(outcome->roms_path,
                                             QFileInfo(outcome->new_game_file).absolutePath());
                } else if (const auto to = moved(outcome->roms_path)) {
                    outcome->rewrites.insert(outcome->roms_path, *to);
                }
            }
            // Removed games and hidden folders stored by path (Library preferences)
            LibrarySources::PathsMoved(moved);

            // Is the new place one the Library scans? (finding folders off, or a standard folder
            // the user hid)
            const fs::path game = plan.new_game_file;
            QVector<UISettings::GameDir> manual = survey->manual;
            for (auto& dir : manual) {
                if (const auto to = GM::MovedPath(fs::path{dir.path}, moves)) {
                    dir.path = to->string();
                }
            }
            outcome->covered = false;
            for (const auto& dir : ScannedFolders(manual)) {
                const fs::path root = fs::path{dir.path}.lexically_normal();
                const fs::path rel = game.lexically_relative(root);
                const bool below = !rel.empty() && *rel.begin() != "..";
                if (below && (dir.deep_scan || game.parent_path() == root)) {
                    outcome->covered = true;
                    break;
                }
            }
        },
        [this, survey, choice, outcome] { Finish(survey, choice, outcome); });
}

void GameMover::Finish(std::shared_ptr<Survey> survey, int choice, std::shared_ptr<Outcome> outcome) {
    SetBusy(false);
    const auto i = static_cast<std::size_t>(choice);
    const GM::Plan& plan = survey->plans[i];
    const GM::Result& r = outcome->result;
    if (!outcome->recovery_note.isEmpty()) {
        Dialogs::instance()->showMessage(tr("Move"), outcome->recovery_note);
        GameLibrary::instance()->refresh();
    }
    if (!outcome->error.isEmpty()) {
        Dialogs::instance()->showMessage(tr("Not moved"), outcome->error);
        return;
    }
    if (!r.ok()) {
        const QString file = ToQ(r.path.filename());
        QString text;
        switch (r.error) {
        case GM::Error::Cancelled:
            text = tr("The game is where it was.");
            break;
        case GM::Error::Missing:
            text = tr("%1 is gone. The Library is updating.").arg(file);
            GameLibrary::instance()->refresh();
            break;
        case GM::Error::NotWritable:
            text = tr("JiNX can't delete files in %1, so nothing was moved. Is the card locked?")
                       .arg(Where(*survey, r.path));
            break;
        case GM::Error::NoSpace:
            text = tr("The game needs %1 there, and %2 is free.").arg(Size(r.needed), Size(r.available));
            break;
        case GM::Error::Exists:
            text = tr("%1 is already there. Nothing was moved.").arg(ToQ(r.path));
            break;
        case GM::Error::Symlink:
            text = tr("%1 is a link to another place. Links are not moved; nothing was moved.")
                       .arg(ToQ(r.path));
            break;
        case GM::Error::NotRegular:
            text = tr("%1 is not a normal file. Nothing was moved.").arg(ToQ(r.path));
            break;
        case GM::Error::JournalExists:
            text = tr("Another game move was cut short and is not finished yet. Restart JiNX to "
                      "finish it, then try again.");
            break;
        case GM::Error::Io:
        case GM::Error::None:
            text = tr("Moving %1 failed: %2.\nThe game is where it was.")
                       .arg(file, QString::fromStdString(r.detail));
            break;
        }
        if (!r.stranded.empty()) {
            text += QLatin1Char('\n') + tr("These files could not be put back and stay here:") +
                    QLatin1Char('\n') + Paths(r.stranded);
            GameLibrary::instance()->refresh();
        }
        if (!r.leftovers.empty()) {
            text += QLatin1Char('\n') +
                    tr("These files were at the new place and are not the game's; they were kept:") +
                    QLatin1Char('\n') + Paths(r.leftovers);
        }
        qWarning().noquote() << "Move: stopped," << static_cast<int>(r.error) << ToQ(r.path)
                             << QString::fromStdString(r.detail);
        Dialogs::instance()->showMessage(
            r.error == GM::Error::Cancelled ? tr("Move canceled") : tr("Not moved"), text);
        return;
    }

    // The stored paths follow the game (worked out on the worker thread); the rescan shows it at
    // its new place, and the Steam sync that follows it gives the shortcut the new -g path (same
    // appid, wrapper kept)
    const QString error = GameFolders::instance()->PathsMoved(
        outcome->rewrites, outcome->covered ? QString{} : ToQ(plan.folder));
    qInfo().noquote() << "Move: done," << outcome->new_game_file
                      << (outcome->covered ? "" : "(its folder added to the game folders)");
    GameLibrary::instance()->refresh();
    QString text = tr("%1 is now in %2.").arg(survey->title, Where(*survey, plan.folder));
    if (!error.isEmpty()) {
        text += QLatin1Char('\n') + error;
    }
    Dialogs::instance()->showMessage(tr("Moved"), text);
}

void GameMover::RecoverAtStart() {
    if (is_busy) {
        recover_again = true; // after the running work
        return;
    }
    auto recovery = std::make_shared<GM::Recovery>();
    SetBusy(true);
    Work(
        false,
        [recovery] {
            std::error_code ec;
            if (JournalPath().empty() || !fs::exists(JournalPath(), ec)) {
                return;
            }
            // Another JiNX is moving or recovering right now: the journal is its own
            HeldLock lock;
            if (!lock.Take()) {
                return;
            }
            *recovery = RecoverHeld(lock);
        },
        [this, recovery] {
            SetBusy(false);
            const bool was_pending = recovery_pending;
            recovery_pending = recovery->found && recovery->pending;
            // A card still missing is said once, not at every drive change
            if (!recovery->found || (recovery->pending && was_pending)) {
                return;
            }
            const QString text = RecoveryText(*recovery);
            qInfo().noquote() << "Move:" << text;
            Dialogs::instance()->showMessage(tr("Move"), text);
            if (!recovery->pending) {
                GameLibrary::instance()->refresh();
            }
        });
}

} // namespace JinxUi
