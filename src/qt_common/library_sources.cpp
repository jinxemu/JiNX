// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <set>
#include <string>

#include <QDir>
#include <QSet>
#include <QSettings>

#include "qt_common/library_sources.h"

namespace CF = Jinx::ContentFinder;

namespace LibrarySources {

namespace {

const QString kAuto = QStringLiteral("library/auto_folders");
const QString kHidden = QStringLiteral("library/auto_hidden");
const QString kRemoved = QStringLiteral("library/removed");

QSettings Prefs() {
    return QSettings(QSettings::IniFormat, QSettings::UserScope, QStringLiteral("JiNX"),
                     QStringLiteral("JiNX"));
}

QString Clean(const QString& path) {
    return QDir::cleanPath(path);
}

/// The drives mounted now; reads only the mount table and /dev/disk/by-uuid, never a drive.
std::vector<CF::Drive> Drives() {
    return CF::FindDrives(CF::ProcessEnv());
}

/// How a path is kept: on a drive by its file system's UUID and the path on it, so a card that
/// comes back under another folder (or another card with the same label) is told apart;
/// internal storage by its absolute path. An id passed back (an entry whose drive is out) stays.
QString IdOf(const QString& path, const std::vector<CF::Drive>& drives) {
    if (path.startsWith(QStringLiteral("uuid:"))) {
        return path;
    }
    return QString::fromStdString(CF::StableId(Clean(path).toStdString(), drives));
}

/// The entries of `key` as paths on the drives mounted now; an entry whose drive is out is
/// returned as its id.
QStringList ResolvedList(const QString& key) {
    const auto drives = Drives();
    QStringList out;
    for (const QString& id : Prefs().value(key).toStringList()) {
        const auto path = CF::ResolveStableId(id.toStdString(), drives);
        out.append(path ? Clean(QString::fromStdString(path->generic_string())) : id);
    }
    return out;
}

void SetInList(const QString& key, const QString& path, bool in) {
    QSettings prefs = Prefs();
    QStringList list = prefs.value(key).toStringList();
    const QString id = IdOf(path, Drives());
    list.removeAll(id);
    list.removeAll(Clean(path)); // an entry kept by absolute path before ids
    if (in) {
        list.append(id);
    }
    list.sort();
    prefs.setValue(key, list);
    prefs.sync();
}

} // namespace

bool AutoFoldersEnabled() {
    return Prefs().value(kAuto, true).toBool();
}

void SetAutoFoldersEnabled(bool on) {
    QSettings prefs = Prefs();
    prefs.setValue(kAuto, on);
    prefs.sync();
}

QStringList HiddenAutoFolders() {
    return ResolvedList(kHidden);
}

void SetAutoFolderHidden(const QString& path, bool hidden) {
    SetInList(kHidden, path, hidden);
}

QStringList RemovedGames() {
    return ResolvedList(kRemoved);
}

void SetGameRemoved(const QString& file, bool removed) {
    SetInList(kRemoved, file, removed);
}

void PathsMoved(const std::function<std::optional<QString>(const QString&)>& moved) {
    const auto drives = Drives();
    QSettings prefs = Prefs();
    for (const QString& key : {kRemoved, kHidden}) {
        QStringList entries = prefs.value(key).toStringList();
        bool changed = false;
        for (QString& id : entries) {
            const auto path = CF::ResolveStableId(id.toStdString(), drives);
            if (!path) {
                continue; // its drive is out: not what was moved
            }
            if (const auto to = moved(QString::fromStdString(path->generic_string()))) {
                id = IdOf(*to, drives);
                changed = true;
            }
        }
        if (changed) {
            entries.removeDuplicates();
            entries.sort();
            prefs.setValue(key, entries);
        }
    }
    prefs.sync();
}

std::vector<CF::AutoFolder> FindAutoFolders() {
    if (!AutoFoldersEnabled()) {
        return {};
    }
    const CF::Env env = CF::ProcessEnv();
    return CF::FindGameFolders(env, CF::FindDrives(env));
}

QVector<UISettings::GameDir> ScanDirs(const QVector<UISettings::GameDir>& manual) {
    std::vector<CF::ScanDir> mine;
    for (const auto& dir : manual) {
        mine.push_back(CF::ScanDir{dir.path, dir.deep_scan, false});
    }
    std::set<std::string> hidden;
    for (const QString& path : HiddenAutoFolders()) {
        hidden.insert(path.toStdString());
    }
    QVector<UISettings::GameDir> out;
    for (const auto& dir : CF::MergeScanDirs(mine, FindAutoFolders(), hidden)) {
        UISettings::GameDir game_dir;
        game_dir.path = dir.path;
        game_dir.deep_scan = dir.deep;
        game_dir.expanded = true;
        out.append(game_dir);
    }
    return out;
}

QList<ScannedGame> WithoutRemoved(const QList<ScannedGame>& games, QList<ScannedGame>* removed) {
    const QStringList list = RemovedGames();
    const QSet<QString> gone(list.begin(), list.end());
    QList<ScannedGame> out;
    for (const ScannedGame& game : games) {
        if (gone.contains(Clean(game.file))) {
            if (removed) {
                removed->append(game);
            }
        } else {
            out.append(game);
        }
    }
    return out;
}

} // namespace LibrarySources
