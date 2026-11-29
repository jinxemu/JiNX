// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QAbstractListModel>
#include <QFutureWatcher>
#include <QHash>
#include <QList>
#include <string>
#include <vector>
#include <QString>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

#include "content_finder/content_finder.h"

#include "singleton.h"

namespace JinxUi {

/// The folders scanned for games and for external content (updates, DLC). It reads and writes the
/// same qt-config.ini as the Qt Widgets front end: `[Paths] gamedirs\N\path / deep_scan` for game
/// folders and `external_content_dirs\N\path` for content folders. So `--list-games` and the Steam
/// shortcut sync see exactly what is set here. Each change is saved at once.
/// The built-in entries SDMC / UserNAND / SysNAND stay in the file but are not shown or editable.
/// Below the user's folders come the ones found automatically (qt_common/library_sources: EmuDeck,
/// RetroDECK, every drive), marked with the drive they are on. They are never written into the
/// file; the user can hide one (remembered by path). A found folder equal to one of the user's is
/// not listed twice.
class GameFolders : public QAbstractListModel {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    JINX_QML_SINGLETON(GameFolders)
    Q_PROPERTY(int count READ rowCount NOTIFY countChanged)
    /// "Find games automatically" (on by default)
    Q_PROPERTY(bool findAutomatically READ findAutomatically WRITE setFindAutomatically NOTIFY
                   findAutomaticallyChanged)
    /// Games removed from the Library ("Hidden games"): [{file, title}]
    Q_PROPERTY(QVariantList hiddenGames READ hiddenGames NOTIFY hiddenGamesChanged)

public:
    enum Role {
        PathRole = Qt::UserRole + 1,
        IsGamesRole,
        DeepScanRole,
        ExistsRole,
        KindRole,
        AutomaticRole, ///< found automatically, not in the user's list
        WhereRole,     ///< found folders: "SD card", a drive's name or "internal storage"
        HiddenRole     ///< a found folder the user hid
    };

    explicit GameFolders(QObject* parent);

    int rowCount(const QModelIndex& parent = {}) const override;
    QVariant data(const QModelIndex& index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    /// The three add / change / remove calls return an empty string on success, else a message
    /// that is ready to show to the user.
    Q_INVOKABLE QString addGamesFolder(const QString& path, bool deepScan);
    Q_INVOKABLE QString addContentFolder(const QString& path);
    Q_INVOKABLE QString setDeepScan(int row, bool deepScan);
    /// Removes one of the user's folders; a found folder is hidden instead.
    Q_INVOKABLE QString removeAt(int row);
    /// Hides or shows a found folder (its games leave or join the Library).
    Q_INVOKABLE QString setHidden(int row, bool hidden);
    /// Brings a game removed from the Library back.
    Q_INVOKABLE void restoreGame(const QString& file);

    bool findAutomatically() const;
    void setFindAutomatically(bool on);
    QVariantList hiddenGames() const;
    /// The Library calls this after a scan (the titles of removed games may now be known).
    void NotifyHiddenGames() {
        emit hiddenGamesChanged();
    }

    /// True when a games folder (not the built-in entries) is set.
    Q_INVOKABLE bool hasGamesFolder() const;
    /// Game folder paths for scanners (the Library); built-in entries are not included.
    Q_INVOKABLE QStringList gamesPaths() const;
    /// After Game settings > Move: the user's game and content folders, the recent files and
    /// the last folder take their new values from `rewrites` (old path -> new path, worked out
    /// on the mover's worker thread, so nothing here looks at a drive), and `add` (when not
    /// empty) becomes a games folder, scanned with its subfolders. The found folders are looked
    /// for again (a standard folder may be new). Returns an empty string on success, else a
    /// message ready to show.
    QString PathsMoved(const QHash<QString, QString>& rewrites, const QString& add);
    /// Writes qt-config.ini now. Other backends that own a UISettings value call this after a change.
    static void SaveConfig();

signals:
    void countChanged();
    void findAutomaticallyChanged();
    void hiddenGamesChanged();

private:
    struct Row {
        bool games;
        int index; ///< into the games or the content list, or into auto_folders
        bool exists; ///< checked when the list is built, not on every redraw
        bool automatic = false;
        bool hidden = false;
    };
    /// Finds the automatic folders again, on a worker thread (it reads drives).
    void RefreshAuto();
    void Rebuild();
    /// Re-reads the folder lists from the file, so edits made elsewhere are not reverted.
    void Refresh();
    /// Rebuilds the rows and writes the [Paths] values. Returns an error message or empty.
    QString Commit();
    std::string PathOf(const Row& row) const;
    /// Row of the folder with this path and kind after a Refresh(), or -1.
    int Find(const QString& path, bool games) const;
    QString Add(const QString& path, bool games, bool deep_scan);
    QString CheckNew(const QString& path, QString& clean) const;

    QList<Row> rows;
    std::vector<Jinx::ContentFinder::AutoFolder> auto_folders;
    QFutureWatcher<std::vector<Jinx::ContentFinder::AutoFolder>> auto_watcher;
    bool auto_again = false; ///< a drive changed while a search ran
};

} // namespace JinxUi
