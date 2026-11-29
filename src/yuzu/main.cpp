// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <QApplication>
#include "startup_checks.h"

#if YUZU_ROOM
#include <cstring>
#include "dedicated_room/yuzu_room.h"
#endif
#ifdef __unix__
#include "qt_common/config/uisettings.h"
#include "qt_common/gui_settings.h"
#endif

#ifndef _WIN32
#include <sys/resource.h>
#endif

#if defined(__APPLE__)
#include <climits>
#include <cstdlib>
#include <cstring>
#endif

#include <cstdio>
#include <fstream>
#include <iostream>
#include <string>

#ifdef __linux__
#include <unistd.h>
#include <climits>
#include <cstring>
#endif

#include "companion_assets_cli.h"
#include "core/hle/service/ldn/lan_direct_self_test.h"
#include "list_games.h"
#include "common/fs/path_util.h"
#include "common/vulkan_layer_env.h"
#include "core/hle/service/acc/profile_adopt.h"
#include "core/hle/service/acc/profile_manager.h"
#include "core/file_sys/external_firmware.h"
#include "core/launch_params.h"
#include "frontend_common/freedreno_config.h"
#include "qt_common/config/uisettings.h"
#include "main_window.h"
#ifdef JINX_HAS_GAME_MOVE
#include <filesystem>
#include <QMessageBox>
#include "game_move/game_move.h"
#endif

#ifdef _WIN32
#include <QScreen>

static void OverrideWindowsFont() {
    // Qt5 chooses these fonts on Windows and they have fairly ugly alphanumeric/cyrillic characters
    // Asking to use "MS Shell Dlg 2" gives better other chars while leaving the Chinese Characters.
    const QString startup_font = QApplication::font().family();
    const QStringList ugly_fonts = {QStringLiteral("SimSun"), QStringLiteral("PMingLiU")};
    if (ugly_fonts.contains(startup_font)) {
        QApplication::setFont(QFont(QStringLiteral("MS Shell Dlg 2"), 9, QFont::Normal));
    }
}
#endif

static Qt::HighDpiScaleFactorRoundingPolicy GetHighDpiRoundingPolicy() {
#ifdef _WIN32
    // For Windows, we want to avoid scaling artifacts on fractional scaling ratios.
    // This is done by setting the optimal scaling policy for the primary screen.

    // Create a temporary QApplication.
    int temp_argc = 0;
    char** temp_argv = nullptr;
    QApplication temp{temp_argc, temp_argv};

    // Get the current screen geometry.
    const QScreen* primary_screen = QGuiApplication::primaryScreen();
    if (primary_screen == nullptr) {
        return Qt::HighDpiScaleFactorRoundingPolicy::PassThrough;
    }

    const QRect screen_rect = primary_screen->geometry();
    const qreal real_ratio = primary_screen->devicePixelRatio();
    const qreal real_width = std::trunc(screen_rect.width() * real_ratio);
    const qreal real_height = std::trunc(screen_rect.height() * real_ratio);

    // Recommended minimum width and height for proper window fit.
    // Any screen with a lower resolution than this will still have a scale of 1.
    constexpr qreal minimum_width = 1350.0;
    constexpr qreal minimum_height = 900.0;

    const qreal width_ratio = std::max(1.0, real_width / minimum_width);
    const qreal height_ratio = std::max(1.0, real_height / minimum_height);

    // Get the lower of the 2 ratios and truncate, this is the maximum integer scale.
    const qreal max_ratio = std::trunc(std::min(width_ratio, height_ratio));
    return max_ratio > real_ratio ? Qt::HighDpiScaleFactorRoundingPolicy::Round
                                  : Qt::HighDpiScaleFactorRoundingPolicy::Floor;
#else
    // Other OSes should be better than Windows at fractional scaling.
    return Qt::HighDpiScaleFactorRoundingPolicy::PassThrough;
#endif
}

// The NAND and save folders as qt-config.ini sets them. Read directly: QtConfig would write the
// whole file back when it goes out of scope.
static void LoadDataStorageDirs() {
    namespace FS = Common::FS;
    std::ifstream in(FS::GetEdenPath(FS::EdenPath::ConfigDir) / "qt-config.ini");
    const auto trim = [](std::string v) {
        const auto first = v.find_first_not_of(" \t\r\"");
        const auto last = v.find_last_not_of(" \t\r\"");
        return first == std::string::npos ? std::string{} : v.substr(first, last - first + 1);
    };
    std::string line, section, nand, save;
    while (std::getline(in, line)) {
        line = trim(line);
        if (line.starts_with('[')) {
            section = line;
            continue;
        }
        if (section != "[Data%20Storage]" && section != "[Data Storage]") {
            continue;
        }
        const auto eq = line.find('=');
        if (eq == std::string::npos) {
            continue;
        }
        const auto key = trim(line.substr(0, eq));
        if (key == "nand_directory") {
            nand = trim(line.substr(eq + 1));
        } else if (key == "save_directory") {
            save = trim(line.substr(eq + 1));
        }
    }
    if (!nand.empty()) {
        FS::SetEdenPath(FS::EdenPath::NANDDir, nand);
    }
    FS::SetEdenPath(FS::EdenPath::SaveDir,
                    save.empty() ? FS::GetEdenPath(FS::EdenPath::NANDDir) : std::filesystem::path{save});
}

// JiNX --adopt-profile <steamid64> --from <uuid> [--titles <tid,...>] [--dry-run]
static int RunAdoptProfileCommand(int argc, char* argv[]) {
    std::string error;
    const auto options = Service::Account::ParseAdoptProfileArgs(argc, argv, error);
    if (!options) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 2;
    }
    LoadDataStorageDirs();
    Service::Account::ProfileManager manager;
    return Service::Account::RunAdoptProfile(*options, manager, std::cout);
}

#ifdef __linux__
// JiNX is its touch interface: started without a game (no arguments, or `--touch` from older
// shortcuts, which changes nothing) this process is replaced with JiNX-ui, the Qt Quick front end
// next to it. Returns only when it could not start it.
static void DispatchTouchFrontEnd(char* argv[]) {
    char self[PATH_MAX];
    const ssize_t length = readlink("/proc/self/exe", self, sizeof(self) - 1);
    if (length <= 0) {
        return;
    }
    std::string target(self, static_cast<size_t>(length));
    target.erase(target.rfind('/') + 1);
    target += "JiNX-ui";
    execv(target.c_str(), argv);
}

// The Qt window below is only the game runner (fullscreen, its menus never shown). Everything
// that does not start a game opens the touch interface instead; its own options (--windowed,
// --help, ...) pass through.
static bool OpensTouchFrontEnd(int argc, char* argv[]) {
    return !Core::IsDirectLaunch(argc, argv);
}

// `JiNX <file>` (the desktop entry's %f, a file manager's "Open with") runs that game like
// `JiNX -g <file>`.
static void PositionalGameToRunner(int& argc, char**& argv) {
    if (argc != 2 || argv[1][0] == '-') {
        return;
    }
    static char game_flag[] = "-g";
    static char* runner_argv[] = {argv[0], game_flag, argv[1], nullptr};
    argc = 3;
    argv = runner_argv;
}
#endif

#ifdef JINX_HAS_GAME_MOVE
// Game settings > Move holds a lock naming the game and its files while it moves them: a start
// of that game (a Steam shortcut's -g too) waits, its update and DLC files may be half way.
static bool RefuseWhileMoving(int argc, char* argv[]) {
    // Only while a move or recovery holds the move lock (an flock next to the journal); the
    // runtime folder's file says which game and files
    const auto dir = Jinx::GameMove::DefaultMoveDir();
    if (dir.empty()) {
        return false;
    }
    const auto lock = Jinx::GameMove::ReadLock(Jinx::GameMove::DefaultLockPath(), dir / "lock");
    if (!lock) {
        return false;
    }
    std::string title_id;
    for (int i = 1; i + 1 < argc; ++i) {
        if (strcmp(argv[i], FrontendCommon::Freedreno::PROGRAM_ID_ARG) == 0) {
            title_id = argv[i + 1];
        }
    }
    const std::string file = Core::DirectLaunchFile(argc, argv);
    if (!Jinx::GameMove::LockBlocks(*lock, title_id, std::filesystem::path{file})) {
        return false;
    }
    fprintf(stderr, "JiNX: this game is being moved; start it when that is done\n");
    QApplication app(argc, argv);
    QMessageBox::information(nullptr, QStringLiteral("JiNX"),
                             QObject::tr("This game is being moved to another place. Start it "
                                         "when that is done."));
    return true;
}
#endif

int main(int argc, char* argv[]) {
#ifdef __linux__
    PositionalGameToRunner(argc, argv);
#endif

    // The local wireless (LDN) lan-direct transport on loopback addresses; prints and exits.
    if (argc >= 2 && strcmp(argv[1], "--ldn-self-test") == 0) {
        return Service::LDN::RunLanDirectSelfTest();
    }

    // Builds the companion app's assets from a game file and exits; needs no display. Before the
    // game-start code below, which --game would otherwise trigger.
    if (IsCompanionAssetsRequested(argc, argv)) {
        return RunCompanionAssets(argc, argv);
    }

    // A game start: the user's Freedreno / Turnip variables (freedreno.conf, or the game's own
    // file), before anything can load the Vulkan driver, and before JiNX's own fixes below so
    // those still apply on top. Not for JiNX-ui: its game children read the files themselves.
    if (Core::IsDirectLaunch(argc, argv)) {
#ifdef JINX_HAS_GAME_MOVE
        if (RefuseWhileMoving(argc, argv)) {
            return 1;
        }
#endif
        bool global_only = false;
        for (int i = 1; i < argc; ++i) {
            global_only = global_only || strcmp(argv[i], "--global-config") == 0;
        }
        FrontendCommon::Freedreno::ApplyForGameProcess(argc, argv, global_only);
        // Before the file system is set up: the firmware is chosen for a running game
        FileSys::SetRunningGameFile(Core::DirectLaunchFile(argc, argv));
    }

    // Before anything can create a Vulkan instance (startup checks, the renderer, and JiNX-ui,
    // which inherits this environment when JiNX starts without a game).
    Common::StripSteamVrLayer();

    // One-off save migration tool; runs without a window and exits.
    if (Service::Account::HasAdoptProfileArg(argc, argv)) {
        return RunAdoptProfileCommand(argc, argv);
    }

#if YUZU_ROOM
    bool launch_room = false;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--room") == 0) {
            launch_room = true;
        }
    }

    if (launch_room) {
        LaunchRoom(argc, argv, true);
        return 0;
    }
#endif

    // Prints the game list as JSON and exits; needs no display, so it runs before any GUI exists.
    if (IsListGamesRequested(argc, argv)) {
        return RunListGames(argc, argv);
    }

    bool has_broken_vulkan = false;
    bool is_child = false;
    if (CheckEnvVars(&is_child)) {
        return 0;
    }

#ifdef __linux__
    // After CheckEnvVars: the Vulkan check child starts this binary without arguments
    if (OpensTouchFrontEnd(argc, argv)) {
        DispatchTouchFrontEnd(argv);
        fprintf(stderr, "JiNX: cannot start JiNX-ui\n");
        return 1;
    }
#endif

    if (StartupChecks(argv[0], &has_broken_vulkan,
                      Settings::values.perform_vulkan_check.GetValue())) {
        return 0;
    }

#ifdef YUZU_CRASH_DUMPS
    Breakpad::InstallCrashHandler();
#endif

    // Init settings params
    QCoreApplication::setOrganizationName(QStringLiteral("JiNX"));
    QCoreApplication::setApplicationName(QStringLiteral("JiNX"));

    // Increases the maximum open file limit.
    // TODO: This should be common to all frontends.
#ifdef _WIN32
    // MSVCRT limits this to 2048 for some inexplicable (and likely arcane) reason,
    // so we have to account for that as well.
#ifdef __MSVCRT__
    _setmaxstdio(2048);
#else
    _setmaxstdio(8192);
#endif // __MSVCRT__
#elif defined(__unix__) || defined(__APPLE__)
    // Set the max open file limit to 8192, or the hard limit.
    // Most sane systems should not hit the hard limit here.
    struct rlimit rl;
    if (getrlimit(RLIMIT_NOFILE, &rl) == 0) {
        rl.rlim_cur = std::min<rlim_t>(8192, rl.rlim_max);
        setrlimit(RLIMIT_NOFILE, &rl);
    }
#endif // _WIN32

#if defined(__APPLE__)
    // Convert the relative path to an absolute path before the chdir
    char resolved[PATH_MAX];
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "-u") == 0 || strcmp(argv[i], "-input-profile") == 0) {
            ++i;
        } else if (argv[i][0] != '-' && argv[i][0] != '/' && realpath(argv[i], resolved)) {
            argv[i] = strdup(resolved);
        }
    }

    // If you start a bundle (binary) on OSX without the Terminal, the working directory is "/".
    // But since we require the working directory to be the executable path for the location of
    // the user folder in the Qt Frontend, we need to cd into that working directory
    const auto bin_path = Common::FS::GetBundleDirectory() / "..";
    chdir(Common::FS::PathToUTF8String(bin_path).c_str());
#endif

#ifdef __unix__
    // Set the DISPLAY variable in order to open web browsers
    // TODO (lat9nq): Find a better solution for AppImages to start external applications
    if (QString::fromLocal8Bit(qgetenv("DISPLAY")).isEmpty()) {
        qputenv("DISPLAY", ":0");
    }

    if (GraphicsBackend::GetForceX11() && qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "xcb");

    // Game Mode runs under gamescope: use its Xwayland (xcb), not native Wayland, now that the
    // Wayland plugin is bundled. KDE Desktop keeps Wayland; an explicit QT_QPA_PLATFORM wins.
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM") &&
        (qgetenv("XDG_CURRENT_DESKTOP") == "gamescope" ||
         !qEnvironmentVariableIsEmpty("GAMESCOPE_WAYLAND_DISPLAY")))
        qputenv("QT_QPA_PLATFORM", "xcb");

    // Fix the Wayland appId. This needs to match the name of the .desktop file without the .desktop
    // suffix.
    QGuiApplication::setDesktopFileName(QStringLiteral("dev.jinx.JiNX"));
#endif

    auto rounding_policy = GetHighDpiRoundingPolicy();
    QApplication::setHighDpiScaleFactorRoundingPolicy(rounding_policy);

#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
    // Disables the "?" button on all dialogs. Disabled by default on Qt6.
    QCoreApplication::setAttribute(Qt::AA_DisableWindowContextHelpButton);
#endif

    // Enables the core to make the qt created contexts current on std::threads
    QCoreApplication::setAttribute(Qt::AA_DontCheckOpenGLContextThreadAffinity);

#ifdef _WIN32
    QApplication::setStyle(QStringLiteral("windowsvista"));
#endif

    QApplication app(argc, argv);

#ifdef _WIN32
    OverrideWindowsFont();
#endif

    // Workaround for QTBUG-85409, for Suzhou numerals the number 1 is actually \u3021
    // so we can see if we get \u3008 instead
    // TL;DR all other number formats are consecutive in unicode code points
    // This bug is fixed in Qt6, specifically 6.0.0-alpha1
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
    const QLocale locale = QLocale::system();
    if (QStringLiteral("\u3008") == locale.toString(1)) {
        QLocale::setDefault(QLocale::system().name());
    }
#endif

    // Qt changes the locale and causes issues in float conversion using std::to_string() when
    // generating shaders
    setlocale(LC_ALL, "C");

    // Must be known before the main window is built: it decides which start-up dialogs are skipped
    UISettings::values.direct_launch = Core::IsDirectLaunch(argc, argv);
    if (UISettings::values.direct_launch) {
        // Steam can end the process tree right after "Exit game": keep the log tail on disk
        // (the config load re-applies this in MainWindow, the logger reads it per message)
        Settings::values.log_flush_line = true;
    }

    MainWindow main_window{has_broken_vulkan};
    // After settings have been loaded by GMainWindow, apply the filter
    main_window.show();

    app.connect(&app, &QGuiApplication::applicationStateChanged, &main_window, &MainWindow::OnAppFocusStateChanged);
    return app.exec();
}
