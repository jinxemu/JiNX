// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <cstdio>
#include <cstring>

#include <QByteArray>
#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QString>

#include "common/fs/fs.h"
#include "common/fs/path_util.h"
#include "qt_common/config/qt_config.h"
#include "qt_common/config/uisettings.h"
#include "qt_common/game_scanner.h"
#include "qt_common/library_sources.h"
#include "list_games.h"

namespace {

constexpr const char* NO_KEYS_MESSAGE =
    "JiNX: --list-games: decryption keys are missing. Import prod.keys (and title.keys) first.";

// How a game is started directly: the AppImage when running from one, else this binary.
QString ExePath() {
    const QByteArray appimage = qgetenv("APPIMAGE");
    if (!appimage.isEmpty()) {
        return QString::fromLocal8Bit(appimage);
    }
    return QCoreApplication::applicationFilePath();
}

QJsonArray PatchesToJson(const QList<ScannedPatch>& patches) {
    QJsonArray out;
    for (const auto& p : patches) {
        QJsonObject item;
        item[QStringLiteral("version")] = p.version;
        item[QStringLiteral("enabled")] = p.enabled;
        out.append(item);
    }
    return out;
}

// The scan itself is shared with the touch Library (qt_common/game_scanner.cpp).
QJsonArray ToJson(const QList<ScannedGame>& games) {
    QJsonArray out;
    for (const auto& g : games) {
        QJsonObject game;
        game[QStringLiteral("emulator")] = QStringLiteral("JiNX");
        game[QStringLiteral("system")] = QStringLiteral("switch");
        game[QStringLiteral("id")] = g.title_id;
        game[QStringLiteral("title_id")] = g.title_id;
        game[QStringLiteral("title")] = g.title;
        game[QStringLiteral("version")] =
            g.version.isEmpty() ? QJsonValue{} : QJsonValue{g.version};
        game[QStringLiteral("file")] = g.file;
        game[QStringLiteral("format")] = g.format;
        game[QStringLiteral("icon")] = g.icon.isEmpty() ? QJsonValue{} : QJsonValue{g.icon};

        QJsonObject launch;
        launch[QStringLiteral("exe")] = ExePath();
        // --program-id: the game's own Freedreno variables apply before its file is read
        launch[QStringLiteral("args")] =
            QJsonArray{QStringLiteral("--program-id"), g.title_id, QStringLiteral("-f"),
                       QStringLiteral("-g"), g.file};
        game[QStringLiteral("launch")] = launch;

        game[QStringLiteral("updates")] = PatchesToJson(g.updates);
        game[QStringLiteral("dlc")] = PatchesToJson(g.dlc);
        out.append(game);
    }
    return out;
}

} // Anonymous namespace

bool IsListGamesRequested(int argc, char* argv[]) {
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--list-games") == 0) {
            return true;
        }
    }
    return false;
}

int RunListGames(int argc, char* argv[]) {
    // --json is the only output format; accepted so callers can say what they want.
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--list-games") != 0 && std::strcmp(argv[i], "--json") != 0) {
            std::fprintf(stderr, "JiNX: --list-games: unknown argument '%s'\n", argv[i]);
            return 2;
        }
    }

    // Core and config code only logs through the log backend, which is never started here, so
    // stdout carries nothing but the JSON.
    QCoreApplication app{argc, argv};

    Common::FS::CreateEdenPaths();
    // Intentionally leaked: the destructor would write the config file back.
    [[maybe_unused]] auto* config = new QtConfig();

    GameScanner scanner;
    if (!scanner.KeysPresent()) {
        std::fprintf(stderr, "%s\n", NO_KEYS_MESSAGE);
        return 3;
    }

    // The same folders and the same removed games as the touch Library
    const QJsonArray games = ToJson(LibrarySources::WithoutRemoved(
        scanner.Scan(LibrarySources::ScanDirs(UISettings::values.game_dirs))));
    const QByteArray out = QJsonDocument{games}.toJson(QJsonDocument::Indented);
    std::fwrite(out.constData(), 1, static_cast<size_t>(out.size()), stdout);
    std::fflush(stdout);

    // Skip the core's teardown, which expects a running emulator.
    std::_Exit(0);
}
