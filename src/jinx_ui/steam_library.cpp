// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "steam_library.h"

#include <optional>
#include <set>
#include <string>
#include <vector>

#include <QCoreApplication>
#include <QDateTime>
#include <QFileInfo>
#include <QLocale>
#include <QRegularExpression>
#include <QSettings>
#include <QtConcurrent/QtConcurrentRun>

#include "dialogs.h"
#include "game_launcher.h"
#include "game_library.h"
#include "steam_shortcuts/app_art.h"
#include "steam_shortcuts/art.h"
#include "steam_shortcuts/live_backend.h"
#include "steam_shortcuts/steam_paths.h"
#include "steam_shortcuts/sync.h"

namespace SS = Jinx::SteamShortcuts;

namespace JinxUi {

namespace {

const QString kEnabled = QStringLiteral("steam/add_games");
const QString kCollection = QStringLiteral("steam/switch_collection");
const QString kHidden = QStringLiteral("steam/hidden");
const QString kTakeOver = QStringLiteral("steam/take_over"); ///< "", "yes" or "no"
const QString kLastResult = QStringLiteral("steam/last_result");
const QString kLastTime = QStringLiteral("steam/last_time");

std::string Std(const QString& s) {
    return s.toStdString();
}

// The exe every shortcut starts, and a note when that path is not one the user keeps.
QString StableExe(QString& note) {
    const QString appimage = QString::fromLocal8Bit(qgetenv("APPIMAGE"));
    const QString exe = QString::fromStdString(
        SS::StableExePath(SS::ProcessEnv, Std(GameLauncher::EmulatorPath())));
    note.clear();
    if (appimage.isEmpty()) {
        note = SteamLibrary::tr("JiNX is not running from an AppImage; the shortcuts start %1.")
                   .arg(exe);
    } else if (QFileInfo(appimage).fileName().contains(
                   QRegularExpression(QStringLiteral("[0-9a-fA-F]{10,}")))) {
        // A build's copy (JiNX.AppImage.<hash>, JiNX-arm64-<hash>.AppImage) goes away with
        // the next build, and the shortcuts with it
        note = SteamLibrary::tr("JiNX runs from %1, a name that looks like one build's copy. The "
                                "shortcuts start that file; keep JiNX at one path (for example "
                                "~/Applications/JiNX.AppImage) so they keep working.")
                   .arg(QFileInfo(appimage).fileName());
    }
    return exe;
}

} // namespace

struct SteamLibrary::Outcome {
    SS::SyncResult result;
    bool unreachable = false; ///< the DevTools port did not answer
};

namespace {

// The whole sync, on the worker thread: nothing here touches a QObject.
std::shared_ptr<SteamLibrary::Outcome> RunWorker(std::vector<SS::Game> games,
                                                 std::set<std::string> hidden, std::string exe,
                                                 SS::TakeOverChoice choice, bool collection,
                                                 std::shared_ptr<std::atomic_bool> cancel) {
    auto out = std::make_shared<SteamLibrary::Outcome>();
    std::string why;
    const auto account = SS::FindRunningAccount(SS::ProcessEnv, &why);
    if (!account) {
        out->result.error = "No Steam account found" + (why.empty() ? std::string{} : ": " + why);
        return out;
    }
    SS::LiveOptions live_options;
    live_options.cancel = cancel.get();
    SS::LiveBackend live{live_options};
    if (!live.Connect()) {
        out->unreachable = !cancel->load();
        out->result.cancelled = cancel->load();
        out->result.error = live.LastError();
        return out;
    }

    const std::filesystem::path state_dir = SS::StateDir(SS::ProcessEnv);
    const std::filesystem::path art_dir = state_dir / "art";
    SS::SyncRequest request;
    request.games = std::move(games);
    request.options.exe = std::move(exe);
    request.options.hidden = std::move(hidden);
    request.take_over = choice;
    if (collection) {
        request.collection = std::string{SS::SwitchCollection};
    }
    // The art folder is part of the hash: the icon is a path in the shortcut, so when the folder
    // moves (the move from the old edinx folders, a new data home) every shortcut gets its art
    // and icon path again, once
    request.art_hash = [&art_dir](const SS::Game& g) -> std::optional<std::string> {
        auto hash = SS::ArtInputHash(g);
        if (!hash) {
            return std::nullopt;
        }
        return *hash + "@" + art_dir.string();
    };
    request.build_art = [&art_dir](const SS::Game& g) {
        std::string error;
        auto set = SS::BuildArt(g, art_dir, {}, &error);
        if (!set) {
            qWarning("Steam library: no art for %s: %s", g.title_id.c_str(), error.c_str());
        }
        return set;
    };
    // JiNX's own art on its "JiNX" shortcut, copied out of the AppImage to the art folder (the
    // icon is a path, and the AppImage's folder changes every start)
    const std::filesystem::path app_art = SS::DefaultAppArtDir();
    request.app_art_hash = [&app_art, &art_dir]() -> std::optional<std::string> {
        auto hash = SS::AppArtHash(app_art);
        if (!hash) {
            return std::nullopt;
        }
        return *hash + "@" + art_dir.string();
    };
    request.build_app_art = [&app_art, &art_dir] {
        std::string error;
        auto set = SS::CopyAppArt(app_art, art_dir, &error);
        if (!set) {
            qWarning("Steam library: no art for the JiNX shortcut: %s", error.c_str());
        }
        return set;
    };
    request.backend_error = [&live] { return live.LastError(); };
    request.running_account = [&live] { return live.RunningAccountId(); };
    request.cancel = cancel.get();
    out->result = SS::RunSync(request, live, *account, state_dir);
    return out;
}

} // namespace

SteamLibrary::SteamLibrary(QObject* parent) : QObject(parent) {
    pool.setMaxThreadCount(1);
    debounce.setSingleShot(true);
    debounce.setInterval(1500);
    connect(&debounce, &QTimer::timeout, this, &SteamLibrary::Start);
    connect(&watcher, &QFutureWatcher<std::shared_ptr<Outcome>>::finished, this,
            &SteamLibrary::OnDone);
    // At start and after every rescan
    connect(GameLibrary::instance(), &GameLibrary::scanFinished, this, &SteamLibrary::Start);
    // Not while a game runs: once it has ended
    connect(GameLauncher::instance(), &GameLauncher::finished, this, [this] {
        if (again && !running) {
            Start();
        }
    });
    connect(Dialogs::instance(), &Dialogs::answered, this, &SteamLibrary::OnAnswered);
    connect(Dialogs::instance(), &Dialogs::dismissed, this, [this](int id) {
        if (id == ask_id) {
            ask_id = 0; // asked again after the next sync
        }
    });
    connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, this, [this] {
        debounce.stop();
        again = false;
        if (cancel) {
            cancel->store(true);
        }
    });
}

SteamLibrary::~SteamLibrary() {
    if (cancel) {
        cancel->store(true);
    }
    watcher.waitForFinished();
}

bool SteamLibrary::enabled() const {
    return TouchPrefs().value(kEnabled, true).toBool();
}

void SteamLibrary::setEnabled(bool on) {
    if (on == enabled()) {
        return;
    }
    TouchPrefs().setValue(kEnabled, on);
    TouchPrefs().sync();
    emit enabledChanged();
    if (on) {
        Start();
    }
}

bool SteamLibrary::collectionEnabled() const {
    return TouchPrefs().value(kCollection, true).toBool();
}

void SteamLibrary::setCollectionEnabled(bool on) {
    if (on == collectionEnabled()) {
        return;
    }
    TouchPrefs().setValue(kCollection, on);
    TouchPrefs().sync();
    emit collectionEnabledChanged();
    if (on) {
        syncNow();
    }
}

QString SteamLibrary::lastResult() const {
    const QString text = TouchPrefs().value(kLastResult).toString();
    const QDateTime when = TouchPrefs().value(kLastTime).toDateTime();
    if (text.isEmpty()) {
        return tr("Not synced yet.");
    }
    return when.isValid() ? tr("%1 (%2)").arg(text, QLocale().toString(when, QLocale::ShortFormat))
                          : text;
}

QString SteamLibrary::credit() const {
    return QString::fromUtf8(SS::ArtCredit);
}

bool SteamLibrary::takeOverDeclined() const {
    return TouchPrefs().value(kTakeOver).toString() == QStringLiteral("no");
}

QSet<QString> SteamLibrary::Hidden() const {
    const QStringList list = TouchPrefs().value(kHidden).toStringList();
    return QSet<QString>(list.begin(), list.end());
}

bool SteamLibrary::isShown(const QString& titleId) const {
    return !Hidden().contains(titleId.toUpper());
}

void SteamLibrary::setShown(const QString& titleId, bool shown) {
    QSet<QString> hidden = Hidden();
    const QString id = titleId.toUpper();
    if (shown == !hidden.contains(id)) {
        return;
    }
    if (shown) {
        hidden.remove(id);
    } else {
        hidden.insert(id);
    }
    QStringList list(hidden.begin(), hidden.end());
    list.sort();
    TouchPrefs().setValue(kHidden, list);
    TouchPrefs().sync();
    ++revision_;
    emit revisionChanged();
    debounce.start();
}

void SteamLibrary::syncNow() {
    debounce.stop();
    Start();
}

void SteamLibrary::takeOverNow() {
    TouchPrefs().setValue(kTakeOver, QStringLiteral("yes"));
    TouchPrefs().sync();
    emit takeOverChanged();
    syncNow();
}

void SteamLibrary::Start() {
    if (!enabled() || !GameLibrary::instance()->loaded()) {
        return;
    }
    if (running || GameLauncher::instance()->running()) {
        again = true;
        return;
    }
    again = false;

    std::vector<SS::Game> games;
    for (const ScannedGame& g : GameLibrary::instance()->scannedGames()) {
        games.push_back(SS::Game{Std(g.title_id.toUpper()), Std(g.title), Std(g.file), Std(g.icon),
                                 Std(g.version)});
    }
    std::set<std::string> hidden;
    for (const QString& id : Hidden()) {
        hidden.insert(Std(id));
    }
    // A game removed from the Library loses its shortcut (only one JiNX made) and leaves the
    // collection, like a game whose "Show in Steam" is off; unless another copy is still shown
    std::set<std::string> shown_ids;
    for (const auto& g : games) {
        shown_ids.insert(g.title_id);
    }
    for (const ScannedGame& g : GameLibrary::instance()->removedGames()) {
        const std::string id = Std(g.title_id.toUpper());
        if (!shown_ids.contains(id)) {
            games.push_back(SS::Game{id, Std(g.title), Std(g.file), Std(g.icon), Std(g.version)});
            hidden.insert(id);
        }
    }
    QString note;
    const QString exe = StableExe(note);
    const QString answer = TouchPrefs().value(kTakeOver).toString();
    const SS::TakeOverChoice choice = answer == QStringLiteral("yes")  ? SS::TakeOverChoice::Yes
                                      : answer == QStringLiteral("no") ? SS::TakeOverChoice::No
                                                                       : SS::TakeOverChoice::Ask;
    exe_note = note;
    cancel = std::make_shared<std::atomic_bool>(false);
    running = true;
    emit busyChanged();
    qInfo().noquote() << "Steam library: sync of" << games.size() << "game(s) started, exe" << exe;
    watcher.setFuture(QtConcurrent::run(&pool, RunWorker, std::move(games), std::move(hidden),
                                        Std(exe), choice, collectionEnabled(), cancel));
}

void SteamLibrary::OnDone() {
    const std::shared_ptr<Outcome> outcome = watcher.result();
    running = false;
    emit busyChanged();
    if (!outcome || outcome->result.cancelled) {
        qInfo("Steam library: sync stopped");
        if (!QCoreApplication::closingDown() && again) {
            Start();
        }
        return;
    }
    const SS::SyncResult& r = outcome->result;
    for (const auto& line : r.failures) {
        qWarning("Steam library: %s", line.c_str());
    }
    for (const auto& line : r.notes) {
        qInfo("Steam library: %s", line.c_str());
    }
    if (!r.collection_error.empty()) {
        qWarning("Steam library: %s", r.collection_error.c_str());
    }
    if (!r.backup.empty()) {
        qInfo("Steam library: shortcuts.vdf backed up to %s", r.backup.c_str());
    }
    QString text = QString::fromStdString(SS::DescribeResult(r));
    if (r.ok && !exe_note.isEmpty()) {
        text += QLatin1Char('\n') + exe_note;
    }
    last_problem.clear();
    if (outcome->unreachable) {
        last_problem =
            tr("JiNX can't reach Steam, so games are not added to it: %1.")
                .arg(QString::fromStdString(r.error));
        text = tr("Steam not reachable");
    } else if (!r.ok) {
        last_problem = QString::fromStdString(r.error);
        text = tr("Not synced");
    }
    qInfo().noquote() << "Steam library:" << (last_problem.isEmpty() ? text : last_problem);
    TouchPrefs().setValue(kLastResult, text);
    TouchPrefs().setValue(kLastTime, QDateTime::currentDateTime());
    TouchPrefs().sync();
    emit resultChanged();

    // Hand-made "JiNX – <game>" shortcuts: asked once
    if (!r.take_over_names.empty() && TouchPrefs().value(kTakeOver).toString().isEmpty() &&
        ask_id == 0) {
        QStringList names;
        for (const auto& n : r.take_over_names) {
            names << QString::fromStdString(n);
        }
        ask_id = Dialogs::instance()->askConfirm(
            tr("JiNX shortcuts found in Steam"),
            tr("Take over: keep play time and links, rename to the game's title.") +
                QStringLiteral("\n\n") + names.join(QLatin1Char('\n')),
            tr("Take over"), tr("Leave them"));
    }
    if (again) {
        Start();
    }
}

void SteamLibrary::OnAnswered(int id, bool accepted) {
    if (id != ask_id || ask_id == 0) {
        return;
    }
    ask_id = 0;
    TouchPrefs().setValue(kTakeOver, accepted ? QStringLiteral("yes") : QStringLiteral("no"));
    TouchPrefs().sync();
    emit takeOverChanged();
    // Yes: taken over now. No: their games get shortcuts of their own
    syncNow();
}

} // namespace JinxUi
