// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <cstdio>
#include <mutex>
#include <type_traits>

#include <QByteArrayView>
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QQmlApplicationEngine>

#include "controllers.h"
#include "common/fs/path_util.h"
#include "dialogs.h"
#include "file_browser_model.h"
#include "file_picker.h"
#include "game_folders.h"
#include "game_icon_provider.h"
#include "game_launcher.h"
#include "game_library.h"
#include "gamepad_navigator.h"
#include "game_properties.h"
#include "freedreno_model.h"
#include "gpu_devices.h"
#include "in_game_menu.h"
#include "navigation.h"
#include "settings_model.h"
#include "setup.h"
#include "shell.h"
#include "steam_keyboard.h"
#include "game_addons.h"
#include "profile_avatar_provider.h"
#include "profiles.h"
#include "save_data.h"
#include "saves.h"
#include "steam_library.h"
#include "game_mover.h"
#include "companion_offer.h"

// QML creates a singleton with its default constructor when it has one, ignoring create(); that
// gave the QML side its own empty Navigation/Shell/Dialogs (blank window). Keep them non-default.
static_assert(!std::is_default_constructible_v<JinxUi::Navigation>);
static_assert(!std::is_default_constructible_v<JinxUi::Shell>);
static_assert(!std::is_default_constructible_v<JinxUi::Dialogs>);
static_assert(!std::is_default_constructible_v<JinxUi::SteamKeyboard>);
static_assert(!std::is_default_constructible_v<JinxUi::GameFolders>);
static_assert(!std::is_default_constructible_v<JinxUi::FilePicker>);
static_assert(!std::is_default_constructible_v<JinxUi::GameLauncher>);
static_assert(!std::is_default_constructible_v<JinxUi::GameLibrary>);
static_assert(!std::is_default_constructible_v<JinxUi::Setup>);
static_assert(!std::is_default_constructible_v<JinxUi::GameProperties>);
static_assert(!std::is_default_constructible_v<JinxUi::GameAddons>);
static_assert(!std::is_default_constructible_v<JinxUi::Profiles>);
static_assert(!std::is_default_constructible_v<JinxUi::Saves>);
static_assert(!std::is_default_constructible_v<JinxUi::GpuDevices>);
static_assert(!std::is_default_constructible_v<JinxUi::InGameMenu>);
static_assert(!std::is_default_constructible_v<JinxUi::Controllers>);
static_assert(!std::is_default_constructible_v<JinxUi::SteamLibrary>);
static_assert(!std::is_default_constructible_v<JinxUi::GameMover>);

namespace {

// The touch app's own log, ~/.local/share/JiNX/log/JiNX-ui.txt (beside the emulator's
// eden_log.txt). Steam keeps our stderr, so this is the place to read what happened. The last
// run's log is kept as JiNX-ui.txt.old.
std::mutex touch_log_mutex;
QFile* touch_log = nullptr;
qint64 touch_log_written = 0;
QtMessageHandler previous_message_handler = nullptr;
constexpr qint64 kTouchLogLimit = 50ll << 20;

void TouchLogMessage(QtMsgType type, const QMessageLogContext& context, const QString& message) {
    if (previous_message_handler) {
        previous_message_handler(type, context, message); // stderr, as before
    } else {
        fprintf(stderr, "%s\n", qPrintable(message));
    }
    const char* level = "Info";
    switch (type) {
    case QtDebugMsg:
        level = "Debug";
        break;
    case QtWarningMsg:
        level = "Warning";
        break;
    case QtCriticalMsg:
        level = "Critical";
        break;
    case QtFatalMsg:
        level = "Fatal";
        break;
    default:
        break;
    }
    std::scoped_lock lock(touch_log_mutex);
    if (!touch_log || touch_log_written > kTouchLogLimit) {
        return;
    }
    const QByteArray line =
        QStringLiteral("%1 [%2] %3\n")
            .arg(QDateTime::currentDateTime().toString(Qt::ISODateWithMs),
                 QString::fromLatin1(level), message)
            .toUtf8();
    touch_log_written += touch_log->write(line);
    touch_log->flush();
}

void StartTouchLog() {
    const QString dir = QString::fromStdString(
        Common::FS::GetEdenPathString(Common::FS::EdenPath::LogDir));
    QDir().mkpath(dir);
    const QString path = dir + QStringLiteral("/JiNX-ui.txt");
    const QString old = path + QStringLiteral(".old");
    if (QFile::exists(path)) {
        QFile::remove(old);
        QFile::rename(path, old);
    }
    auto* file = new QFile(path); // lives as long as the process
    if (!file->open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        delete file;
        return;
    }
    touch_log = file;
    previous_message_handler = qInstallMessageHandler(TouchLogMessage);
}

} // namespace

int main(int argc, char* argv[]) {
    // Qt sends messages to journald when stderr is a journal stream (Steam's user service), so QML
    // warnings never reached steam_output.log. Always write them to stderr.
    qputenv("QT_FORCE_STDERR_LOGGING", "1");
    qputenv("QT_LOGGING_TO_CONSOLE", "1");

    // Developer check of the settings screen tables; needs no display, so no GUI application
    if (argc >= 2 && QByteArrayView(argv[1]) == "--check-settings") {
        QCoreApplication core_app(argc, argv);
        core_app.setOrganizationName(QStringLiteral("JiNX"));
        core_app.setApplicationName(QStringLiteral("JiNX"));
        QStringList problems = JinxUi::CheckSettingsLayout();
        problems += JinxUi::GameAddons::CheckRules();
        problems += JinxUi::CheckControllerLayout();
        if (argc >= 3 && QByteArrayView(argv[2]) == "--roundtrip") {
            problems += JinxUi::CheckSettingsRoundTrip();
            problems += JinxUi::CheckPerGameRoundTrip();
            problems += JinxUi::GameAddons::CheckRoundTrip();
            problems += JinxUi::SaveData::SelfCheck();
            problems += JinxUi::CheckControllerRoundTrip();
            problems += JinxUi::FileBrowserModel::SelfCheck();
            problems += JinxUi::GameLibrary::CheckRules();
            problems += JinxUi::GamepadNavigator::CheckLabels();
        }
        if (argc >= 3 && QByteArrayView(argv[argc - 1]) == "--freedreno") {
            problems += JinxUi::CheckFreedreno();
        }
        for (const QString& problem : problems) {
            fprintf(stderr, "settings layout: %s\n", qPrintable(problem));
        }
        fprintf(stderr, "settings layout: %d problem(s)\n", static_cast<int>(problems.size()));
        return problems.isEmpty() ? 0 : 1;
    }

    // Developer check of the GPU screen's list: what the Vulkan driver reports, no window
    if (argc >= 2 && QByteArrayView(argv[1]) == "--list-gpus") {
        QCoreApplication core_app(argc, argv);
        QString error;
        for (const QString& line : JinxUi::GpuDevices::DescribeDevices(&error)) {
            fprintf(stdout, "%s\n", qPrintable(line));
        }
        if (!error.isEmpty()) {
            fprintf(stderr, "gpu list: %s\n", qPrintable(error));
        }
        return error.isEmpty() ? 0 : 1;
    }

    QGuiApplication app(argc, argv);
    // The window is hidden while a game runs; that must not end the front end
    app.setQuitOnLastWindowClosed(false);
    // Same names as the emulator binary, so both use ~/.config/JiNX and ~/.local/share/JiNX
    QCoreApplication::setOrganizationName(QStringLiteral("JiNX"));
    QCoreApplication::setApplicationName(QStringLiteral("JiNX"));
    QGuiApplication::setDesktopFileName(QStringLiteral("dev.jinx.JiNX"));
    StartTouchLog();
    qInfo().noquote() << "JiNX touch front end started:" << QCoreApplication::arguments().join(QLatin1Char(' '));

    QCommandLineParser parser;
    parser.addHelpOption();
    // --touch: older shortcuts start `JiNX --touch`, which is passed on here; it changes nothing
    const QCommandLineOption touch(QStringLiteral("touch"), QStringLiteral("Accepted for older shortcuts; changes nothing."));
    const QCommandLineOption windowed(QStringLiteral("windowed"),
                                      QStringLiteral("Use a normal window (desktop testing)."));
    const QCommandLineOption demo(QStringLiteral("demo"),
                                  QStringLiteral("Show the shell test screen on the home screen."));
    // Started by a game that Steam launched directly: only its in-game menu (in_game_menu.h)
    const QCommandLineOption in_game_menu(QStringLiteral("in-game-menu"),
                                          QStringLiteral("Show the menu of the game that started this."));
    parser.addOptions({touch, windowed, demo});
    parser.addOption(in_game_menu);
    parser.process(app);

    JinxUi::Shell::instance()->configure(parser.isSet(windowed), parser.isSet(demo));
    // A save import, delete or user data import that was killed half way: put the old data back
    JinxUi::SaveData::RecoverInterrupted();
    JinxUi::Navigation::instance()->setRoot(QStringLiteral("ScreenHome"));
    // The menu-only process has one screen; the library and setup are not shown
    if (parser.isSet(in_game_menu)) {
        if (!JinxUi::InGameMenu::instance()->attachFromEnvironment()) {
            fprintf(stderr, "JiNX-ui --in-game-menu: no game to attach to\n");
            return 1;
        }
        JinxUi::Navigation::instance()->setRoot(QStringLiteral("ScreenInGameMenu"));
    } else {
        // Syncs the games into Steam after the first library scan and every rescan
        JinxUi::SteamLibrary::instance();
        // Keys or firmware missing and setup not finished yet: the wizard opens on top of the
        // home screen, once the first scan has looked for them elsewhere
        JinxUi::Setup::instance()->openWhenNeeded();
        // A game move that a crash or a power cut cut short is finished or put back
        JinxUi::GameMover::instance()->RecoverAtStart();
        // After each library scan: the offer to install JiNX Companion (two-screen devices)
        JinxUi::CompanionOffer::instance();
    }


    // Steam's "Exit game" (SIGINT) must reach a running game and end the front end cleanly
    JinxUi::GameLauncher::instance()->installSignalHandlers();

    QQmlApplicationEngine engine;
    engine.addImageProvider(QStringLiteral("gameicon"), new JinxUi::GameIconProvider);
    engine.addImageProvider(QStringLiteral("profileavatar"), new JinxUi::ProfileAvatarProvider);
    QObject::connect(
        &engine, &QQmlApplicationEngine::objectCreationFailed, &app,
        [] { QCoreApplication::exit(1); }, Qt::QueuedConnection);
    engine.loadFromModule("JiNX.UI", "Main");
    const int result = app.exec();
    JinxUi::Setup::instance()->join();
    JinxUi::Saves::instance()->join();
    JinxUi::GameMover::instance()->join();
    return result;
}
