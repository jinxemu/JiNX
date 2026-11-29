// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>
#include <QProcess>
#include <QSocketNotifier>
#include <QString>
#include <QTimer>
#include <QtQml/qqmlregistration.h>

#include "singleton.h"

namespace JinxUi {

/// Starts a game the same way `-g <file>` does: it runs the emulator binary next to this one as a
/// child process (`JiNX -f -g <file>`, the arguments `--list-games` hands to Steam shortcuts), so
/// the game gets the exact direct-launch defaults (Handheld, SDL input, Deck HID gyro) and its own
/// orderly shutdown. A separate process also keeps a crash or a hang of the emulator out of the
/// menus. While the game runs the menu window is hidden and the controllers are released; when the
/// game ends the window comes back and the library is shown again.
///
/// This class also owns SIGINT / SIGTERM for the whole front end. Steam's "Exit game" sends SIGINT
/// to the front end; with a game running it is passed on to the game (which shuts down in order),
/// else the front end quits. Steam kills the process tree about 3 s after the signal, so a game
/// that has not ended after 2.6 s is stopped for good.
class GameLauncher : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    JINX_QML_SINGLETON(GameLauncher)
    Q_PROPERTY(bool running READ running NOTIFY runningChanged)

public:
    explicit GameLauncher(QObject* parent);
    ~GameLauncher() override;

    bool running() const {
        return process.state() != QProcess::NotRunning;
    }

    /// Hands the controllers to a new game process. Returns false when one already runs.
    /// `globalConfig` starts it without the game's own settings file (`--global-config`).
    /// `titleId` (16 hex digits) tells the game process which game it is before it has read the
    /// file, for the game's own Freedreno variables (`--program-id`).
    Q_INVOKABLE bool start(const QString& file, bool globalConfig = false,
                           const QString& titleId = {});

    /// Stops the game at once (the in-game menu's Exit when the game does not close by itself).
    void kill();

    /// Installs the SIGINT / SIGTERM handling. Call once, after the application object exists.
    void installSignalHandlers();

    /// The JiNX binary next to this one, else $APPIMAGE.
    static QString EmulatorPath();

signals:
    void runningChanged();
    /// The game ended. `problem` is empty after a normal exit, else a message ready to show.
    void finished(const QString& problem);

private:
    void OnSignal();
    void OnStarted();
    void OnFinished(int exit_code, QProcess::ExitStatus status);
    void OnError(QProcess::ProcessError error);
    void Resume();

    QProcess process;
    QSocketNotifier* signal_notifier = nullptr;
    QTimer force_stop;
    bool quit_after_game = false;
    bool stopping = false;
    bool stop_when_started = false;
};

} // namespace JinxUi
