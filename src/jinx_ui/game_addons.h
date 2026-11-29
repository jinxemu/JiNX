// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include <QObject>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QThread>
#include <QVariant>
#include <QVariantList>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

#include "common/common_types.h"
#include "singleton.h"

namespace JinxUi {

/// The backend of the Add-ons screen (spec 2.6) and of the "Updates and DLC" row of Manage Data
/// (spec 2.3): a game's updates, DLC, mods and cheats as the emulator's patch manager sees them,
/// switching them on and off, removing them, and installing NSP files into the NAND and mod
/// folders into the game's mod folder. Every rule and every file operation is here; QML shows
/// `items` and calls the functions. Slow work runs on a worker thread with its own emulator core.
///
/// The on / off state is written into qt-config.ini at every switch (not when the screen closes):
/// the emulator reads [DisabledAddOns] from the global file only, also for a game that has its
/// own settings file.
class GameAddons : public QObject {
    Q_OBJECT
    QML_NAMED_ELEMENT(Addons)
    QML_SINGLETON
    JINX_QML_SINGLETON(GameAddons)
    Q_PROPERTY(QString titleId READ titleId NOTIFY changed)
    /// One map per add-on: {name, detail, kind ("update", "dlc", "mod", "cheat"), kindText,
    /// enabled, removable, note (why it cannot be removed, or empty)}
    Q_PROPERTY(QVariantList items READ items NOTIFY changed)
    /// The number of rows; it changes only when the list does, so a switch keeps its row (focus)
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    /// Changes with any row; item(i) is read again then
    Q_PROPERTY(int revision READ revision NOTIFY changed)
    /// The list is being read.
    Q_PROPERTY(bool loading READ loading NOTIFY changed)
    /// Any work runs (reading, installing, removing); the buttons wait.
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    /// What the list area says when it has no rows (loading, nothing installed, an error).
    Q_PROPERTY(QString status READ status NOTIFY changed)
    /// Not empty when more than one update is switched on (the game can mix them): what is wrong
    /// and which update fixUpdates() keeps.
    Q_PROPERTY(QString updateProblem READ updateProblem NOTIFY changed)

public:
    explicit GameAddons(QObject* parent);
    ~GameAddons() override;

    QString titleId() const {
        return title_id;
    }
    QVariantList items() const;
    int count() const;
    int revision() const {
        return rev;
    }
    /// Row `index` of `items` (an empty map when out of range).
    Q_INVOKABLE QVariantMap item(int index) const;
    bool loading() const {
        return is_loading;
    }
    bool busy() const {
        return is_loading || is_working || waiting;
    }
    QString status() const {
        return status_text;
    }
    QString updateProblem() const {
        return update_problem;
    }
    /// True while add-on work changes the NAND, the mod folder or the settings file, or waits to:
    /// a game must not start then (GameLauncher refuses).
    bool changingContent() const {
        return (is_working && writing) || !deferred.empty();
    }

    /// The Add-ons screen opened for a game (a Library title id): reads its add-ons.
    Q_INVOKABLE void open(const QString& titleId);
    /// The screen closed. The Library is scanned again if anything changed here.
    Q_INVOKABLE void close();
    /// Switches an add-on on or off and saves it at once. Turning an update on turns the other
    /// updates off (the emulator uses one). Not while a game runs.
    Q_INVOKABLE void setEnabled(int index, bool on);
    /// The one-tap fix of updateProblem: keeps one update on, switches the others off.
    Q_INVOKABLE void fixUpdates();
    /// Asks, then deletes the add-on (an installed update, the installed DLC, a mod folder or a
    /// cheat file). Add-ons from an external content folder or packed in the game file stay.
    Q_INVOKABLE void remove(int index);
    /// The Install button: asks "Updates and DLC" or "Mods and cheats".
    Q_INVOKABLE void install();
    /// Pick NSP files (several at once), check each belongs to this game, install into the NAND.
    Q_INVOKABLE void installContent();
    /// Pick a folder that holds a mod (exefs, romfs, romfs_ext, romfslite or cheats inside) and
    /// copy it to <load folder>/<program id>/<mod name>/.
    Q_INVOKABLE void installMod();
    /// Manage Data: pick NSP files of any game and install them into the NAND.
    Q_INVOKABLE void installContentAnyGame();

    /// Rules that need no files (the disabled list, mod names). For `--check-settings`.
    static QStringList CheckRules();
    /// Writes the disabled list of a made-up game and reads it back. Scratch folder only, like
    /// CheckSettingsRoundTrip.
    static QStringList CheckRoundTrip();

    struct Addon;
    struct ModCandidate;

signals:
    void changed();
    void countChanged();

private:

    void Refresh();
    void Changed();
    void ApplyEnabled(int index, bool on);
    /// Writes the disabled list of a game from these rows (the switches as they are in `rows`).
    bool SaveRows(u64 id, const std::vector<Addon>& rows);
    static QString UpdateText(const Addon& a);
    void UpdateProblem();
    /// After an update NSP install: the installed (NAND) update becomes the only update on for
    /// each of these programs. `then` gets lines for the result message.
    void KeepOnlyInstalledUpdates(std::vector<u64> ids,
                                  std::function<void(const QStringList&)> then);
    void StartRemove(int index);
    void PickContent(bool for_game);
    void CheckContent(const QStringList& paths, bool for_game);
    /// Installs `paths`; the result message also names the `skipped` files (already installed)
    /// and the `left_out` ones (an older update of a game a newer one was picked for).
    void StartInstallContent(const QStringList& paths, bool for_game,
                             const QStringList& skipped = {}, const QStringList& left_out = {});
    void PickedModFolder(const QString& path);
    void ChooseModName(std::shared_ptr<std::vector<ModCandidate>> mods);
    void ConfirmModInstall(std::shared_ptr<std::vector<ModCandidate>> mods);
    void StartInstallMods(std::shared_ptr<std::vector<ModCandidate>> mods);
    bool CheckIdle();
    /// Why busy() is true, for the user.
    QString BusyReason() const;
    /// Logs (qWarning) and shows why an action did nothing.
    void Explain(const char* where, const QString& title, const QString& text);
    /// True (after saying why) when busy, or when there is no game.
    bool RefuseBusy(const char* where);
    bool RefuseNoGame(const char* where);
    /// Runs `step` now, or after the running job (the list being read) has ended.
    void WhenFree(std::function<void()> step);
    /// Runs `step` now, or once the Library scan has ended (its core reads the same settings).
    void WhenIdle(std::function<void()> step);
    /// `work` runs on the worker thread, `done` on the GUI thread afterwards.
    void Work(bool show_progress, const QString& title, bool cancellable, bool writes,
              std::function<void()> work, std::function<void()> done);
    void Progress(double fraction, const QString& text);
    bool Cancelled() const;
    void Stop();

    int AskConfirm(const QString& title, const QString& text, const QString& accept,
                   const QString& reject, std::function<void(bool accepted, bool dismissed)> then);

    QString title_id;
    u64 program_id = 0;
    QString game_file;
    QString game_title;
    std::vector<Addon> addons;
    QString status_text;
    QString update_problem;
    int fix_index = -1;
    bool is_loading = false;
    bool is_working = false;
    bool writing = false; ///< the running job changes files
    bool waiting = false; ///< a step waits for the Library scan
    bool dirty = false;   ///< something changed: the Library scans again on close
    int rev = 0;
    int shown_count = 0;  ///< count() when countChanged was last sent
    bool screen_open = false;
    int generation = 0;   ///< open() count, so a late list of another game is dropped

    std::vector<std::function<void()>> deferred;
    std::vector<std::function<void()>> after_work;
    std::map<int, std::function<void(bool, bool)>> confirms;
    std::map<int, std::function<void(const QVariant&)>> edits;
    std::map<int, std::function<void(const QStringList&)>> picks;
    QSet<int> dismissed_ids;

    std::atomic_bool cancel_flag{false};
    QPointer<QThread> worker;
};

} // namespace JinxUi
