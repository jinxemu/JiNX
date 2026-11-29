// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <cerrno>
#include <csignal>
#include <cstdlib>

#include <sys/prctl.h>
#include <sys/socket.h>
#include <unistd.h>

#include <QCoreApplication>
#include <QDebug>
#include <QFileInfo>
#include <QGuiApplication>
#include <QProcessEnvironment>

#include "frontend_common/freedreno_config.h"
#include "game_addons.h"
#include "game_launcher.h"
#include "game_mover.h"
#include "in_game_menu.h"
#include "qt_common/in_game_menu_channel.h"
#include "setup.h"
#include "shell.h"

namespace JinxUi {

namespace {

/// Steam kills the process tree about 3 s after its exit signal; the game's own shutdown waits at
/// most 2 s for a game that locked its exit (main_window.cpp ShutdownGame).
constexpr int kForceStopMs = 2600;

int signal_fds[2] = {-1, -1};

void HandleSignal(int sig) {
    // Only async-signal-safe work: wake the QSocketNotifier with the signal number
    const int saved_errno = errno;
    const char byte = static_cast<char>(sig);
    const ssize_t ret = write(signal_fds[0], &byte, 1);
    (void)ret;
    errno = saved_errno;
}

} // namespace

GameLauncher::GameLauncher(QObject* parent) : QObject(parent) {
    // The game's output goes into the same log Steam keeps for this app
    process.setProcessChannelMode(QProcess::ForwardedChannels);
    connect(&process, &QProcess::started, this, &GameLauncher::OnStarted);
    connect(&process, &QProcess::finished, this, &GameLauncher::OnFinished);
    connect(&process, &QProcess::errorOccurred, this, &GameLauncher::OnError);
    force_stop.setSingleShot(true);
    force_stop.setInterval(kForceStopMs);
    connect(&force_stop, &QTimer::timeout, this, [this] {
        qWarning() << "The game did not end in time, stopping it";
        process.kill();
        QGuiApplication::quit();
    });
}

GameLauncher::~GameLauncher() {
    if (process.state() != QProcess::NotRunning) {
        process.kill();
        process.waitForFinished(500);
    }
}

QString GameLauncher::EmulatorPath() {
    // The binary beside this one: inside an AppImage both live in the same usr/bin, and the
    // environment the AppImage set up is already inherited. Mounting the AppImage a second time
    // would only add time.
    const QString sibling = QCoreApplication::applicationDirPath() + QStringLiteral("/JiNX");
    if (QFileInfo(sibling).isExecutable()) {
        return sibling;
    }
    return QString::fromLocal8Bit(qgetenv("APPIMAGE"));
}

bool GameLauncher::start(const QString& file, bool globalConfig, const QString& titleId) {
    if (running()) {
        return false;
    }
    // An update, DLC or mod being installed or removed, or an add-on switch waiting to be saved
    if (GameAddons::instance()->changingContent()) {
        emit finished(tr("Add-ons are being changed. Start the game when that is done."));
        return false;
    }
    // Its files may be half way to another storage (a move here, or in another JiNX)
    if (const QString moving = GameMover::BlocksStart(titleId, file); !moving.isEmpty()) {
        emit finished(moving);
        return false;
    }
    const QString emulator = EmulatorPath();
    if (emulator.isEmpty()) {
        emit finished(tr("The emulator program was not found next to the front end."));
        return false;
    }
    stopping = false;
    stop_when_started = false;
    // If this process dies without a chance to clean up, the game gets SIGINT, not an orphan's
    // life. The parent could already be gone between fork and prctl: then the game must not run.
    const pid_t parent = getpid();
    // The game's end of the in-game menu link (in_game_menu.h); -1 starts it without the menu
    const int menu_fd = InGameMenu::instance()->prepareChild();
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    if (menu_fd >= 0) {
        environment.insert(QString::fromLatin1(QtCommon::InGameMenuChannel::kEnvName), QString::number(menu_fd));
    }
    // The id now goes on the command line (below); don't pass on one this process inherited
    environment.remove(QString::fromLatin1(FrontendCommon::Freedreno::PROGRAM_ID_ENV));
    process.setProcessEnvironment(environment);
    process.setChildProcessModifier([parent, menu_fd] {
        prctl(PR_SET_PDEATHSIG, SIGINT);
        if (getppid() != parent) {
            _exit(1);
        }
        if (menu_fd >= 0) {
            QtCommon::InGameMenuChannel::KeepAcrossExec(menu_fd);
        }
    });
    // Same arguments as `launch.args` of --list-games
    QStringList arguments{QStringLiteral("-f"), QStringLiteral("-g"), file};
    if (globalConfig) {
        arguments.prepend(QStringLiteral("--global-config"));
    }
    // The game reads its Freedreno variables before it knows which game the file is
    if (!titleId.isEmpty()) {
        arguments.prepend(titleId);
        arguments.prepend(QString::fromLatin1(FrontendCommon::Freedreno::PROGRAM_ID_ARG));
    }
    Shell::instance()->releaseGamepads();
    process.start(emulator, arguments);
    InGameMenu::instance()->childStarted();
    emit runningChanged();
    return true;
}

void GameLauncher::Resume() {
    Shell::instance()->resumeGamepads();
    emit runningChanged();
}

void GameLauncher::OnStarted() {
    // An exit signal came in while the process was still starting
    if (stop_when_started) {
        ::kill(static_cast<pid_t>(process.processId()), SIGINT);
    }
}

void GameLauncher::kill() {
    if (running()) {
        stopping = true; // asked for: not "closed unexpectedly"
        process.kill();
    }
}

void GameLauncher::OnFinished(int exit_code, QProcess::ExitStatus status) {
    force_stop.stop();
    InGameMenu::instance()->childEnded();
    qInfo() << "Game ended, exit code" << exit_code
            << (status == QProcess::CrashExit ? "(crashed)" : "");
    if (quit_after_game) {
        QGuiApplication::quit();
        return;
    }
    Resume();
    const bool bad = status == QProcess::CrashExit || exit_code != 0;
    emit finished(bad && !stopping ? tr("The game closed unexpectedly.") : QString{});
}

void GameLauncher::OnError(QProcess::ProcessError error) {
    if (error != QProcess::FailedToStart) {
        return; // a crash is reported by finished()
    }
    InGameMenu::instance()->childEnded();
    if (quit_after_game) {
        QGuiApplication::quit();
        return;
    }
    Resume();
    emit finished(tr("The emulator could not be started."));
}

void GameLauncher::installSignalHandlers() {
    if (signal_notifier) {
        return;
    }
    if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, signal_fds) != 0) {
        qWarning() << "Cannot set up signal handling";
        return;
    }
    struct sigaction action {};
    action.sa_handler = &HandleSignal;
    sigemptyset(&action.sa_mask);
    sigaction(SIGINT, &action, nullptr);
    sigaction(SIGTERM, &action, nullptr);
    signal_notifier = new QSocketNotifier(signal_fds[1], QSocketNotifier::Read, this);
    connect(signal_notifier, &QSocketNotifier::activated, this, &GameLauncher::OnSignal);
}

void GameLauncher::OnSignal() {
    signal_notifier->setEnabled(false);
    char byte = 0;
    const ssize_t ret = read(signal_fds[1], &byte, 1);
    (void)ret;
    signal_notifier->setEnabled(true);

    if (!running()) {
        // Setup quits now, or after a running install stops in a safe place
        qInfo() << "Exit signal in the library, quitting";
        Setup::instance()->terminate();
        return;
    }
    if (quit_after_game) {
        return; // repeated signal while the game is shutting down
    }
    // The game does its own orderly shutdown; once it is gone the front end quits too
    qInfo() << "Exit signal while a game runs, passing it on";
    quit_after_game = true;
    stopping = true;
    const qint64 pid = process.processId();
    if (pid > 0) {
        ::kill(static_cast<pid_t>(pid), SIGINT);
    } else {
        stop_when_started = true; // OnStarted() passes the signal on
    }
    force_stop.start();
}

} // namespace JinxUi
