// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QAbstractListModel>
#include <QList>
#include <QString>
#include <QStringList>
#include <QtQml/qqmlregistration.h>

namespace JinxUi {

/// Directory listing for the touch file picker. At the top level it lists the places a user can
/// pick from: the home folder and mounted drives under /run/media, /media and /mnt. Nothing
/// outside those places can be reached. QML only shows the rows; every rule is here.
class FileBrowserModel : public QAbstractListModel {
    Q_OBJECT
    QML_ELEMENT
    /// Current folder, empty at the top level (the list of places).
    Q_PROPERTY(QString path READ path NOTIFY pathChanged)
    /// Heading text: the folder name, or "Places" at the top level.
    Q_PROPERTY(QString title READ title NOTIFY pathChanged)
    /// Only these file extensions are listed (without dot, e.g. "keys"). Empty = all files.
    Q_PROPERTY(QStringList filters READ filters WRITE setFilters NOTIFY listingChanged)
    /// List folders only; used when the user picks a folder.
    Q_PROPERTY(bool foldersOnly READ foldersOnly WRITE setFoldersOnly NOTIFY listingChanged)
    Q_PROPERTY(bool showHidden READ showHidden WRITE setShowHidden NOTIFY listingChanged)
    /// False at the top level.
    Q_PROPERTY(bool canSelectFolder READ canSelectFolder NOTIFY pathChanged)
    Q_PROPERTY(int count READ rowCount NOTIFY listingChanged)
    /// Files are ticked instead of picked (several at once); the ticks stay when the folder changes.
    Q_PROPERTY(bool multiSelect READ multiSelect WRITE setMultiSelect NOTIFY selectionChanged)
    Q_PROPERTY(int selectedCount READ selectedCount NOTIFY selectionChanged)
    /// Multi-select: the file rows of this folder that can be ticked (no folders, no broken links).
    Q_PROPERTY(int selectableCount READ selectableCount NOTIFY folderSelectionChanged)
    /// Multi-select: every file row of this folder is ticked (false when it has none).
    Q_PROPERTY(bool allSelected READ allSelected NOTIFY folderSelectionChanged)

public:
    enum Role { NameRole = Qt::UserRole + 1, PathRole, IsDirRole, DetailRole, BrokenRole, SelectedRole };

    explicit FileBrowserModel(QObject* parent = nullptr);

    int rowCount(const QModelIndex& parent = {}) const override;
    QVariant data(const QModelIndex& index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    QString path() const {
        return current;
    }
    QString title() const;
    QStringList filters() const {
        return extensions;
    }
    void setFilters(const QStringList& list);
    bool foldersOnly() const {
        return folders_only;
    }
    void setFoldersOnly(bool value);
    bool showHidden() const {
        return show_hidden;
    }
    void setShowHidden(bool value);
    bool canSelectFolder() const {
        return !current.isEmpty();
    }

    /// Opens a folder, only if it lies inside one of the places (home or a mounted drive; symlinks
    /// are resolved first). An empty path goes to the top level. On any other failure the current
    /// folder stays and `openFailed` fires. Returns whether the folder was opened.
    Q_INVOKABLE bool open(const QString& folder);
    /// Folder: opens it and returns an empty string. File: returns its path. A broken symlink
    /// (shown disabled) does nothing and returns an empty string.
    Q_INVOKABLE QString activate(int row);
    /// Parent folder, or the top level when at a place's root. False when already at the top.
    Q_INVOKABLE bool up();
    Q_INVOKABLE void refresh();

    bool multiSelect() const {
        return multi_select;
    }
    void setMultiSelect(bool value);
    int selectedCount() const {
        return static_cast<int>(selected.size());
    }
    /// Multi-select: ticks or unticks a file row. Folders and broken links do nothing.
    Q_INVOKABLE void toggleSelected(int row);
    /// The ticked files, in the order they were ticked.
    Q_INVOKABLE QStringList selectedPaths() const {
        return selected;
    }
    int selectableCount() const;
    bool allSelected() const;
    /// Multi-select: ticks every file row of this folder (the filter applies, folders and broken
    /// links never). Files ticked in other folders stay ticked.
    Q_INVOKABLE void selectAll();
    /// Multi-select: unticks the file rows of this folder. Files ticked in other folders stay.
    Q_INVOKABLE void clearSelection();

    /// True when open() would open this folder (it exists, is readable and lies inside a place).
    static bool CanOpen(const QString& folder);
    /// Select all / clear in a made-up folder under JINX_CHECK_SCRATCH_DIR. For
    /// `--check-settings --roundtrip`.
    static QStringList SelfCheck();

signals:
    void pathChanged();
    void listingChanged();
    void selectionChanged();
    /// selectableCount or allSelected may have changed (the ticks or the folder changed).
    void folderSelectionChanged();
    /// A folder could not be opened (gone, unreadable, or outside the places).
    void openFailed(const QString& path);

private:
    struct Entry {
        QString name;
        QString path;
        bool is_dir;
        QString detail;
        bool broken = false; ///< a symlink whose target is missing
    };
    static QStringList PlaceRoots();
    static bool InsidePlaces(const QString& canonical_path);
    static QString HumanSize(qint64 bytes);
    void Load();
    bool Selectable(const Entry& entry) const {
        return !entry.is_dir && !entry.broken;
    }
    void SelectionChanged();

    QString current;
    QStringList extensions;
    bool folders_only = false;
    bool show_hidden = false;
    bool multi_select = false;
    QStringList selected;
    QList<Entry> entries;
};

} // namespace JinxUi
