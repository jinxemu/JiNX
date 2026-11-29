// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <atomic>

#include <QAbstractListModel>
#include <QFutureWatcher>
#include <QHash>
#include <QList>
#include <QSettings>
#include <QString>
#include <QStringList>
#include <QThreadPool>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

#include "content_install.h"
#include "qt_common/game_scanner.h"
#include "singleton.h"

namespace JinxUi {

/// The front end's own preferences (QSettings "JiNX" / "JiNX": ~/.config/JiNX/JiNX.ini): library view, sort, the
/// last install folder. Not the emulator's settings.
QSettings& TouchPrefs();

struct LibraryEntry {
    ScannedGame game;
    qint64 added = 0;     ///< seconds since the epoch: when the file appeared
    quint64 play_time = 0; ///< seconds
    QString display_title; ///< NACP title, else the title ID: what the UI shows, searches and sorts
    QString lower_title;
};

/// Where the Library screen puts the game grid and the large card of the selected game.
struct LibraryLayout {
    int columns = 1;     ///< grid columns
    int cell = 0;        ///< width of one grid cell, the same as without the card
    bool beside = true;  ///< the card is on the right; false: a strip above the grid (narrow)
    int card_width = 0;  ///< beside: the width left of the content for the card
};

/// Keys and firmware the last scan used from elsewhere on the device (read in place).
struct LibrarySourcesInUse {
    QString keys_dir;         ///< empty: JiNX's own keys (or none)
    QString firmware_dir;     ///< empty: the NAND's firmware (or none)
    QString firmware_version;
    // What Setup shows, worked out on the scan thread: it reads drives and the key manager
    bool scanned = false;                 ///< false until the first scan finished
    ContentInstall::DataState data;       ///< keys and firmware as the core sees them
    QString found_firmware_dir;           ///< the first firmware folder found elsewhere
    QString found_firmware_zip;           ///< the first firmware ZIP found (not used)
};

struct LibraryScan {
    bool keys_present = true;
    QList<LibraryEntry> entries;
    QList<ScannedGame> removed; ///< found, but removed from the Library by the user
    LibrarySourcesInUse sources;
};

/// The games of the Library screen. The list comes from the same GameScanner as
/// `JiNX --list-games`, run on a worker thread over the folders GameFolders edits; play times come
/// from the emulator's own play time file (read only). Searching, sorting and the view choice are
/// decided here; QML only draws the rows.
class GameLibrary : public QAbstractListModel {
    Q_OBJECT
    QML_NAMED_ELEMENT(Library)
    QML_SINGLETON
    JINX_QML_SINGLETON(GameLibrary)
    Q_PROPERTY(int count READ rowCount NOTIFY countChanged)
    Q_PROPERTY(int total READ total NOTIFY countChanged)
    Q_PROPERTY(bool scanning READ scanning NOTIFY scanningChanged)
    Q_PROPERTY(bool loaded READ loaded NOTIFY scanningChanged)
    Q_PROPERTY(bool keysMissing READ keysMissing NOTIFY scanningChanged)
    Q_PROPERTY(QString searchText READ searchText WRITE setSearchText NOTIFY searchTextChanged)
    /// 0 alphabetical, 1 most played, 2 recently added
    Q_PROPERTY(int sortMode READ sortMode WRITE setSortMode NOTIFY sortModeChanged)
    Q_PROPERTY(QString sortName READ sortName NOTIFY sortModeChanged)
    /// Grid (false) or list (true); remembered between runs
    Q_PROPERTY(bool listView READ listView WRITE setListView NOTIFY listViewChanged)

public:
    enum Role {
        TitleIdRole = Qt::UserRole + 1,
        TitleRole,
        VersionRole,
        IconRole,
        PlayTimeRole,
        FirmwareMissingRole
    };

    explicit GameLibrary(QObject* parent);
    ~GameLibrary() override;

    int rowCount(const QModelIndex& parent = {}) const override;
    QVariant data(const QModelIndex& index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    int total() const {
        return static_cast<int>(entries.size());
    }
    bool scanning() const {
        return is_scanning;
    }
    bool loaded() const {
        return is_loaded;
    }
    bool keysMissing() const {
        return !keys_present;
    }
    QString searchText() const {
        return search;
    }
    void setSearchText(const QString& text);
    int sortMode() const {
        return sort_mode;
    }
    void setSortMode(int mode);
    QString sortName() const;
    bool listView() const {
        return list_view;
    }
    void setListView(bool list);

    /// Scans the game folders again (the Rescan button).
    Q_INVOKABLE void refresh();
    /// Scans only when never done, or when the game folders changed since the last scan.
    Q_INVOKABLE void refreshIfNeeded();
    /// Re-reads the play times (after a game ended).
    Q_INVOKABLE void reloadPlayTimes();
    /// Stops a running scan early (quit, or a game is about to start). Its result is dropped.
    Q_INVOKABLE void cancelScan();
    /// The title ID that should get the focus back after the list was rebuilt or a game ended.
    Q_INVOKABLE void rememberFocus(const QString& titleId);
    /// Returns the remembered title ID and forgets it.
    Q_INVOKABLE QString takeFocusId();
    /// Title ID of a row of the shown list, empty when there is no such row.
    Q_INVOKABLE QString titleIdAt(int row) const;
    /// Row of a game in the shown list, -1 when it is not shown.
    Q_INVOKABLE int indexOf(const QString& titleId) const;
    /// Changes to the next sort order.
    Q_INVOKABLE void nextSort();
    /// Empty when the game can be started, else a message for the user. A game whose file has
    /// disappeared starts a rescan.
    Q_INVOKABLE QString problem(const QString& titleId);
    /// True when the game needs firmware and none is installed (ask before starting).
    Q_INVOKABLE bool needsFirmware(const QString& titleId) const;
    /// Starts the game; false if that is not possible right now. `globalConfig` leaves the game's
    /// own settings out.
    Q_INVOKABLE bool launch(const QString& titleId, bool globalConfig = false);
    /// Everything the Info part of the game screen shows.
    Q_INVOKABLE QVariantMap detail(const QString& titleId) const;
    /// Every scanned game's file by its title id (upper case hex), also the ones a search hides.
    QHash<QString, QString> gameFiles() const;
    /// Every scanned game, also the ones a search hides (for the Steam library sync).
    QList<ScannedGame> scannedGames() const;
    /// Found games the user removed from the Library (the Steam sync takes their shortcuts out).
    QList<ScannedGame> removedGames() const {
        return removed_games;
    }
    /// The keys and firmware the last scan used from elsewhere on the device.
    const LibrarySourcesInUse& sourcesInUse() const {
        return sources_in_use;
    }
    /// "Remove from library": hides the game by its file path (the file stays). It stays hidden
    /// across rescans and drive changes; GameFolders lists it under "Hidden games".
    Q_INVOKABLE void removeGame(const QString& titleId);
    /// Brings a removed game back (by its file path).
    Q_INVOKABLE void restoreGame(const QString& file);
    /// What the large card of the Library shows: the game `titleId`, or, when it is not in the
    /// shown list, the remembered game (rememberFocus), else the first one; empty when the list
    /// is. {titleId, title, icon, version (the one the game starts with), dlcCount (installed
    /// DLC, switched on or not)}. From the scan, nothing is read from disk.
    Q_INVOKABLE QVariantMap card(const QString& titleId) const;
    /// The grid and card layout for a content width and touch target size (see LibraryLayout).
    Q_INVOKABLE QVariantMap layout(qreal width, qreal target) const;
    static LibraryLayout Layout(int width, qreal target);
    /// Self-check of the layout rule, the card data and the Library screen texts.
    static QStringList CheckRules();

signals:
    void countChanged();
    void scanningChanged();
    void searchTextChanged();
    void sortModeChanged();
    void listViewChanged();
    /// A scan ran to its end (not cancelled): at start and after every rescan.
    void scanFinished();

private:
    void OnScanDone();
    /// Portable saves: the lines the game runner added to save-notes.json since last time (a
    /// save replaced by a newer copy, or a copy that failed), shown once in a message.
    void ShowSaveNotes();
    void ReloadPlayTimes(bool rebuild);
    void Rebuild();
    QString FoldersSignature() const;
    const LibraryEntry* Find(const QString& title_id) const;

    QList<LibraryEntry> entries;
    QList<ScannedGame> removed_games;
    LibrarySourcesInUse sources_in_use;
    bool refresh_after_game = false; ///< a drive changed while a game ran
    QList<int> shown; ///< indices into entries, in display order
    QHash<QString, int> by_id;
    QString search;
    QString scanned_folders;
    QString revision = QStringLiteral("0");
    int sort_mode = 0;
    bool list_view = false;
    bool is_scanning = false;
    bool is_loaded = false;
    bool keys_present = true;
    bool rescan_pending = false;
    bool quitting = false;
    std::atomic_bool cancel_flag{false};
    QString pending_launch; ///< a game to start once the cancelled scan has stopped
    bool pending_global = false; ///< ... with the global settings only
    QString focus_id;

    QThreadPool pool; ///< one thread: the game scanner's core must only be used from one
    QFutureWatcher<LibraryScan> watcher;
};

} // namespace JinxUi
