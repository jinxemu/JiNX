// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <utility>

#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QSet>
#include <QVariantMap>
#include <QtConcurrent/QtConcurrentRun>

#include "common/settings.h"
#include "drive_watcher.h"
#include "game_folders.h"
#include "game_library.h"
#include "qt_common/config/qt_config.h"
#include "qt_common/config/uisettings.h"
#include "qt_common/library_sources.h"
#include "ui_config.h"

namespace JinxUi {

namespace {

bool IsBuiltIn(const std::string& path) {
    return path == "SDMC" || path == "UserNAND" || path == "SysNAND";
}

QString ToQ(const std::string& s) {
    return QString::fromStdString(s);
}

} // namespace

GameFolders::GameFolders(QObject* parent) : QAbstractListModel(parent) {
    Config();
    Rebuild();
    connect(&auto_watcher, &QFutureWatcher<std::vector<Jinx::ContentFinder::AutoFolder>>::finished,
            this, [this] {
                beginResetModel();
                auto_folders = auto_watcher.result();
                Rebuild();
                endResetModel();
                emit countChanged();
                if (std::exchange(auto_again, false)) {
                    RefreshAuto();
                }
            });
    connect(DriveWatcher::instance(), &DriveWatcher::changed, this, &GameFolders::RefreshAuto);
    RefreshAuto();
}

void GameFolders::RefreshAuto() {
    if (auto_watcher.isRunning()) {
        auto_again = true;
        return;
    }
    auto_watcher.setFuture(QtConcurrent::run([] { return LibrarySources::FindAutoFolders(); }));
}

std::string GameFolders::PathOf(const Row& row) const {
    if (row.automatic) {
        return auto_folders[static_cast<size_t>(row.index)].path.string();
    }
    return row.games ? UISettings::values.game_dirs[row.index].path
                     : Settings::values.external_content_dirs[row.index];
}

void GameFolders::Rebuild() {
    rows.clear();
    const auto& dirs = UISettings::values.game_dirs;
    QSet<QString> mine;
    for (int i = 0; i < dirs.size(); ++i) {
        if (!IsBuiltIn(dirs[i].path)) {
            rows.push_back({true, i, QFileInfo(ToQ(dirs[i].path)).isDir()});
            mine.insert(QDir::cleanPath(ToQ(dirs[i].path)));
        }
    }
    const auto& content = Settings::values.external_content_dirs;
    for (int i = 0; i < static_cast<int>(content.size()); ++i) {
        rows.push_back({false, i, QFileInfo(ToQ(content[i])).isDir()});
    }
    // Found folders: one the user also added is shown once, as theirs
    const QStringList hidden_list = LibrarySources::HiddenAutoFolders();
    const QSet<QString> hidden(hidden_list.begin(), hidden_list.end());
    for (size_t i = 0; i < auto_folders.size(); ++i) {
        const QString path = QDir::cleanPath(ToQ(auto_folders[i].path.string()));
        if (!mine.contains(path)) {
            rows.push_back({true, static_cast<int>(i), true, true, hidden.contains(path)});
        }
    }
}

void GameFolders::Refresh() {
    beginResetModel();
    Config().ReloadPathValues();
    Rebuild();
    endResetModel();
}

int GameFolders::Find(const QString& path, bool games) const {
    for (int i = 0; i < rows.size(); ++i) {
        if (!rows[i].automatic && rows[i].games == games && ToQ(PathOf(rows[i])) == path) {
            return i;
        }
    }
    return -1;
}

int GameFolders::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : static_cast<int>(rows.size());
}

QVariant GameFolders::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= rows.size()) {
        return {};
    }
    const Row& row = rows[index.row()];
    const std::string& path = PathOf(row);
    switch (role) {
    case PathRole:
        return ToQ(path);
    case IsGamesRole:
        return row.games;
    case DeepScanRole:
        return row.automatic ? auto_folders[static_cast<size_t>(row.index)].deep
                             : row.games && UISettings::values.game_dirs[row.index].deep_scan;
    case ExistsRole:
        return row.exists;
    case KindRole:
        if (row.automatic) {
            return tr("Found automatically on %1")
                .arg(QString::fromStdString(auto_folders[static_cast<size_t>(row.index)].where));
        }
        return row.games ? tr("Games") : tr("External content");
    case AutomaticRole:
        return row.automatic;
    case WhereRole:
        return row.automatic
                   ? QString::fromStdString(auto_folders[static_cast<size_t>(row.index)].where)
                   : QString{};
    case HiddenRole:
        return row.hidden;
    default:
        return {};
    }
}

QHash<int, QByteArray> GameFolders::roleNames() const {
    return {{PathRole, "path"},
            {IsGamesRole, "isGames"},
            {DeepScanRole, "deepScan"},
            {ExistsRole, "exists"},
            {KindRole, "kind"},
            {AutomaticRole, "automatic"},
            {WhereRole, "where"},
            {HiddenRole, "hidden"}};
}

QString GameFolders::Commit() {
    beginResetModel();
    Rebuild();
    endResetModel();
    emit countChanged();
    if (!Config().SavePathValuesOnly()) {
        return tr("The settings file could not be saved. Check that the disk is not full or read-only.");
    }
    return {};
}

QString GameFolders::PathsMoved(const QHash<QString, QString>& rewrites, const QString& add) {
    // From the file: the game window writes the recent files
    Refresh();
    const auto lookup = [&rewrites](const QString& path) {
        return rewrites.value(path, rewrites.value(QDir::cleanPath(path), path));
    };
    for (auto& dir : UISettings::values.game_dirs) {
        if (!IsBuiltIn(dir.path)) {
            dir.path = lookup(ToQ(dir.path)).toStdString();
        }
    }
    for (auto& dir : Settings::values.external_content_dirs) {
        dir = lookup(ToQ(dir)).toStdString();
    }
    for (QString& file : UISettings::values.recent_files) {
        file = lookup(file);
    }
    UISettings::values.recent_files.removeDuplicates();
    if (!UISettings::values.roms_path.empty()) {
        UISettings::values.roms_path = lookup(ToQ(UISettings::values.roms_path)).toStdString();
    }
    if (!add.isEmpty()) {
        QString clean;
        if (CheckNew(add, clean).isEmpty()) {
            UISettings::GameDir dir;
            dir.path = clean.toStdString();
            dir.deep_scan = true;
            dir.expanded = true;
            UISettings::values.game_dirs.append(dir);
        }
    }
    const QString error = Commit();
    RefreshAuto();
    return error;
}

void GameFolders::SaveConfig() {
    Config().SaveAllValues();
}

QString GameFolders::CheckNew(const QString& path, QString& clean) const {
    const QFileInfo info(path);
    if (path.isEmpty() || !info.isDir()) {
        return tr("This is not a folder.");
    }
    clean = QDir::cleanPath(info.absoluteFilePath());
    for (const Row& row : rows) {
        if (!row.automatic && QDir::cleanPath(ToQ(PathOf(row))) == clean) {
            return tr("This folder is already in the list.");
        }
    }
    return {};
}

QString GameFolders::Add(const QString& path, bool games, bool deep_scan) {
    Refresh();
    QString clean;
    if (const QString error = CheckNew(path, clean); !error.isEmpty()) {
        return error;
    }
    if (games) {
        UISettings::GameDir dir;
        dir.path = clean.toStdString();
        dir.deep_scan = deep_scan;
        dir.expanded = true;
        UISettings::values.game_dirs.append(dir);
    } else {
        Settings::values.external_content_dirs.push_back(clean.toStdString());
    }
    return Commit();
}

QString GameFolders::addGamesFolder(const QString& path, bool deepScan) {
    return Add(path, true, deepScan);
}

QString GameFolders::addContentFolder(const QString& path) {
    return Add(path, false, false);
}

QString GameFolders::setDeepScan(int row, bool deepScan) {
    if (row < 0 || row >= rows.size() || !rows[row].games) {
        return tr("Deep scan only applies to game folders.");
    }
    if (rows[row].automatic) {
        return tr("A folder found automatically is always scanned with its subfolders.");
    }
    const QString path = ToQ(PathOf(rows[row]));
    Refresh();
    const int now = Find(path, true);
    if (now < 0) {
        return tr("This folder is no longer in the list.");
    }
    UISettings::values.game_dirs[rows[now].index].deep_scan = deepScan;
    return Commit();
}

QString GameFolders::removeAt(int row) {
    if (row < 0 || row >= rows.size()) {
        return {};
    }
    if (rows[row].automatic) {
        return setHidden(row, true);
    }
    const bool games = rows[row].games;
    const QString path = ToQ(PathOf(rows[row]));
    Refresh();
    const int now = Find(path, games);
    if (now < 0) {
        return {}; // already gone
    }
    if (games) {
        UISettings::values.game_dirs.removeAt(rows[now].index);
    } else {
        auto& content = Settings::values.external_content_dirs;
        content.erase(content.begin() + rows[now].index);
    }
    return Commit();
}

QString GameFolders::setHidden(int row, bool hidden) {
    if (row < 0 || row >= rows.size() || !rows[row].automatic) {
        return tr("Only folders found automatically can be hidden.");
    }
    LibrarySources::SetAutoFolderHidden(ToQ(PathOf(rows[row])), hidden);
    beginResetModel();
    Rebuild();
    endResetModel();
    emit countChanged();
    return {};
}

void GameFolders::restoreGame(const QString& file) {
    GameLibrary::instance()->restoreGame(file);
    emit hiddenGamesChanged();
}

bool GameFolders::findAutomatically() const {
    return LibrarySources::AutoFoldersEnabled();
}

void GameFolders::setFindAutomatically(bool on) {
    if (on == findAutomatically()) {
        return;
    }
    LibrarySources::SetAutoFoldersEnabled(on);
    emit findAutomaticallyChanged();
    RefreshAuto();
}

QVariantList GameFolders::hiddenGames() const {
    QHash<QString, QString> titles;
    for (const ScannedGame& game : GameLibrary::instance()->removedGames()) {
        titles.insert(QDir::cleanPath(game.file), game.title.isEmpty() ? game.title_id : game.title);
    }
    QVariantList out;
    for (const QString& file : LibrarySources::RemovedGames()) {
        out.append(QVariantMap{{QStringLiteral("file"), file},
                               {QStringLiteral("title"),
                                titles.value(file, QFileInfo(file).fileName())}});
    }
    return out;
}

bool GameFolders::hasGamesFolder() const {
    return std::any_of(rows.begin(), rows.end(),
                       [](const Row& r) { return r.games && !r.hidden; });
}

QStringList GameFolders::gamesPaths() const {
    QStringList out;
    for (const Row& row : rows) {
        if (row.games && !row.hidden) {
            out.push_back(ToQ(PathOf(row)));
        }
    }
    return out;
}

} // namespace JinxUi
