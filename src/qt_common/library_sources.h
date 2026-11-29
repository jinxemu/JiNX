// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <functional>
#include <optional>
#include <vector>

#include <QList>
#include <QString>
#include <QStringList>
#include <QVector>

#include "content_finder/content_finder.h"
#include "qt_common/config/uisettings.h"
#include "qt_common/game_scanner.h"

/// Where the Library's games come from besides the user's own game folders: the folders the
/// content finder finds (EmuDeck, RetroDECK, every drive), used in place and never written into
/// game_dirs, so a card taken out leaves nothing behind. Shared by the touch Library and
/// `--list-games`, so both list the same games.
///
/// The choices are kept in the touch front end's preferences (JiNX/JiNX.ini) and read
/// fresh on every call, so every process and thread sees the newest:
/// library/auto_folders (on by default), library/auto_hidden (found folders the user hid) and
/// library/removed (games the user removed from the Library). Folders and files on a drive are
/// kept as uuid:<file system UUID>/<path on the drive> (Jinx::ContentFinder::StableId), so a
/// card mounted again under another folder keeps its choices and two cards with the same label
/// do not share them; internal storage by absolute path. The lists below return paths on the
/// drives mounted now, and the id of an entry whose drive is out.
namespace LibrarySources {

bool AutoFoldersEnabled();
void SetAutoFoldersEnabled(bool on);

QStringList HiddenAutoFolders();
void SetAutoFolderHidden(const QString& path, bool hidden);

QStringList RemovedGames();
void SetGameRemoved(const QString& file, bool removed);

/// A game was moved (Game settings > Move): the removed games and hidden folders stored by path
/// follow it, so they still match. `moved` gives a path's new place, or nullopt when the move did
/// not touch it.
void PathsMoved(const std::function<std::optional<QString>(const QString&)>& moved);

/// The found game folders, hidden ones included; empty when finding is off. Touches drives:
/// call it from a worker thread.
std::vector<Jinx::ContentFinder::AutoFolder> FindAutoFolders();

/// The folders to scan: the user's (built-in entries too) and the found ones that are not
/// hidden, each folder once. Touches drives: call it from a worker thread.
QVector<UISettings::GameDir> ScanDirs(const QVector<UISettings::GameDir>& manual);

/// `games` without the ones the user removed from the Library; those go to `removed`.
QList<ScannedGame> WithoutRemoved(const QList<ScannedGame>& games,
                                  QList<ScannedGame>* removed = nullptr);

} // namespace LibrarySources
