// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <atomic>
#include <memory>

#include <QFutureWatcher>
#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QThreadPool>
#include <QTimer>
#include <QtQml/qqmlregistration.h>

#include "singleton.h"

namespace JinxUi {

/// The games of the Library as non-Steam shortcuts of the Steam account that is running
/// (src/steam_shortcuts). Syncs after every finished library scan (so at start and after a
/// rescan) and on "Sync now", on a worker thread; a sync running when JiNX quits is cancelled.
/// What it remembers (the switches, the take-over answer, the last result) is in the front end's
/// own preferences (TouchPrefs), so it follows the JiNX config; the shortcut records are the
/// module's state file.
class SteamLibrary : public QObject {
    Q_OBJECT
    QML_NAMED_ELEMENT(SteamLibrary)
    QML_SINGLETON
    JINX_QML_SINGLETON(SteamLibrary)
    /// "Add games to Steam": off, JiNX stops changing Steam (shortcuts already there stay)
    Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY enabledChanged)
    /// "Nintendo Switch collection": every game's shortcut in Steam's "Nintendo Switch"
    /// collection. Off: JiNX leaves the collection alone (it is not deleted)
    Q_PROPERTY(bool collectionEnabled READ collectionEnabled WRITE setCollectionEnabled NOTIFY
                   collectionEnabledChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    /// "12 games in Steam, 2 renamed", or why the last sync did not run; with its time
    Q_PROPERTY(QString lastResult READ lastResult NOTIFY resultChanged)
    /// Set when the last sync could not reach Steam: what is wrong and what to do
    Q_PROPERTY(QString problem READ problem NOTIFY resultChanged)
    /// Where the art comes from (ArtSet::credit)
    Q_PROPERTY(QString credit READ credit CONSTANT)
    /// The user said "no" to taking over hand-made shortcuts: Settings offers "Take over now"
    Q_PROPERTY(bool takeOverDeclined READ takeOverDeclined NOTIFY takeOverChanged)
    /// Bumped when a game's "Show in Steam" switch changes
    Q_PROPERTY(int revision READ revision NOTIFY revisionChanged)

public:
    explicit SteamLibrary(QObject* parent);
    ~SteamLibrary() override;

    bool enabled() const;
    void setEnabled(bool on);
    bool collectionEnabled() const;
    void setCollectionEnabled(bool on);
    bool busy() const {
        return running;
    }
    QString lastResult() const;
    QString problem() const {
        return last_problem;
    }
    QString credit() const;
    bool takeOverDeclined() const;
    int revision() const {
        return revision_;
    }

    /// Syncs now (the Settings button); runs once more after a sync already running.
    Q_INVOKABLE void syncNow();
    /// Takes over the hand-made shortcuts the user said "no" to before, then syncs.
    Q_INVOKABLE void takeOverNow();
    /// The game's "Show in Steam" switch (on unless switched off).
    Q_INVOKABLE bool isShown(const QString& titleId) const;
    Q_INVOKABLE void setShown(const QString& titleId, bool shown);

    struct Outcome; ///< what the worker hands back

signals:
    void enabledChanged();
    void collectionEnabledChanged();
    void busyChanged();
    void resultChanged();
    void takeOverChanged();
    void revisionChanged();

private:
    void Start();
    void OnDone();
    void OnAnswered(int id, bool accepted);
    QSet<QString> Hidden() const;

    bool running = false;
    bool again = false; ///< a sync was asked for while one ran
    QString last_problem;
    QString exe_note; ///< StableExe's note for the sync running
    int revision_ = 0;
    int ask_id = 0; ///< the take-over question on screen
    std::shared_ptr<std::atomic_bool> cancel;
    QTimer debounce; ///< switches flipped in a row give one sync
    QThreadPool pool;
    QFutureWatcher<std::shared_ptr<Outcome>> watcher;
};

} // namespace JinxUi
