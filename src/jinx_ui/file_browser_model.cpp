// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>

#include <QCollator>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>
#include <QStorageInfo>

#include "common/jinx_env.h"
#include "file_browser_model.h"

namespace JinxUi {

namespace {
/// Where drives get mounted. The first two hold one more level (user name) on most systems.
constexpr const char* kMountBases[] = {"/run/media", "/media", "/mnt"};
} // namespace

FileBrowserModel::FileBrowserModel(QObject* parent) : QAbstractListModel(parent) {
    Load();
}

int FileBrowserModel::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : static_cast<int>(entries.size());
}

QVariant FileBrowserModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= entries.size()) {
        return {};
    }
    const Entry& e = entries[index.row()];
    switch (role) {
    case NameRole:
        return e.name;
    case PathRole:
        return e.path;
    case IsDirRole:
        return e.is_dir;
    case DetailRole:
        return e.detail;
    case BrokenRole:
        return e.broken;
    case SelectedRole:
        return selected.contains(e.path);
    default:
        return {};
    }
}

QHash<int, QByteArray> FileBrowserModel::roleNames() const {
    return {{NameRole, "name"}, {PathRole, "path"}, {IsDirRole, "isDir"}, {DetailRole, "detail"},
            {BrokenRole, "broken"}, {SelectedRole, "selected"}};
}

QString FileBrowserModel::title() const {
    if (current.isEmpty()) {
        return tr("Places");
    }
    const QString name = QFileInfo(current).fileName();
    return name.isEmpty() ? current : name;
}

void FileBrowserModel::setFilters(const QStringList& list) {
    QStringList lower;
    for (QString ext : list) {
        if (ext.startsWith(QLatin1Char('.'))) {
            ext.remove(0, 1);
        }
        lower.push_back(ext.toLower());
    }
    if (lower != extensions) {
        extensions = lower;
        Load();
    }
}

void FileBrowserModel::setFoldersOnly(bool value) {
    if (value != folders_only) {
        folders_only = value;
        Load();
    }
}

void FileBrowserModel::setShowHidden(bool value) {
    if (value != show_hidden) {
        show_hidden = value;
        Load();
    }
}

QStringList FileBrowserModel::PlaceRoots() {
    QStringList roots;
    const QString home = QStandardPaths::writableLocation(QStandardPaths::HomeLocation);
    if (!home.isEmpty()) {
        roots.push_back(QDir::cleanPath(home));
    }
    // A mounted drive is a folder that is its own mount point
    const auto add_if_mounted = [&roots](const QString& dir) {
        if (QStorageInfo(dir).rootPath() == dir && !roots.contains(dir)) {
            roots.push_back(dir);
        }
    };
    for (const char* base_name : kMountBases) {
        const QString base = QString::fromLatin1(base_name);
        const bool two_levels = base != QLatin1String("/mnt");
        for (const QFileInfo& child :
             QDir(base).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
            if (QStorageInfo(child.absoluteFilePath()).rootPath() == child.absoluteFilePath()) {
                add_if_mounted(child.absoluteFilePath());
            } else if (two_levels) {
                for (const QFileInfo& drive :
                     QDir(child.absoluteFilePath())
                         .entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
                    add_if_mounted(drive.absoluteFilePath());
                }
            }
        }
    }
    return roots;
}

QString FileBrowserModel::HumanSize(qint64 bytes) {
    constexpr const char* units[] = {"B", "KB", "MB", "GB", "TB"};
    double value = static_cast<double>(bytes);
    int unit = 0;
    while (value >= 1024.0 && unit < 4) {
        value /= 1024.0;
        ++unit;
    }
    return QStringLiteral("%1 %2")
        .arg(value, 0, 'f', unit == 0 ? 0 : 1)
        .arg(QString::fromLatin1(units[unit]));
}

void FileBrowserModel::Load() {
    beginResetModel();
    entries.clear();
    if (current.isEmpty()) {
        const QString home = QDir::cleanPath(QStandardPaths::writableLocation(QStandardPaths::HomeLocation));
        for (const QString& root : PlaceRoots()) {
            QString name;
            if (root == home) {
                name = tr("Home");
            } else {
                const QStorageInfo info(root);
                name = info.name().isEmpty() ? QFileInfo(root).fileName() : info.name();
            }
            entries.push_back({name, root, true, root, false});
        }
    } else {
        // QDir::System also lists broken symlinks (and sockets, devices); those are told apart
        // below. QDir::Readable is left out of the filter: a broken link is not readable.
        QDir::Filters filter = QDir::Dirs | QDir::NoDotAndDotDot | QDir::System;
        if (!folders_only) {
            filter |= QDir::Files;
        }
        if (show_hidden) {
            filter |= QDir::Hidden;
        }
        QCollator collator;
        collator.setNumericMode(true);
        collator.setCaseSensitivity(Qt::CaseInsensitive);
        QList<QFileInfo> infos = QDir(current).entryInfoList(filter);
        // Assumes QFileInfo::exists() is false for a link whose target is missing (it follows
        // the link) and QDir::System lists such links; to be checked on a device.
        const auto is_broken = [](const QFileInfo& info) {
            return info.isSymLink() && !info.exists();
        };
        std::sort(infos.begin(), infos.end(), [&](const QFileInfo& a, const QFileInfo& b) {
            // Folders, then files, then broken links
            const int rank_a = is_broken(a) ? 2 : (a.isDir() ? 0 : 1);
            const int rank_b = is_broken(b) ? 2 : (b.isDir() ? 0 : 1);
            if (rank_a != rank_b) {
                return rank_a < rank_b;
            }
            return collator.compare(a.fileName(), b.fileName()) < 0;
        });
        for (const QFileInfo& info : infos) {
            if (is_broken(info)) {
                // Shown disabled, so a link left behind by a moved or unmounted drive is not
                // mistaken for an empty folder. The extension filter applies in file mode. In
                // folder mode every dead link is shown: it may have been a folder.
                if (folders_only || extensions.isEmpty() ||
                    extensions.contains(info.suffix().toLower())) {
                    entries.push_back({tr("%1 \u2014 link target missing").arg(info.fileName()),
                                       info.absoluteFilePath(), false, QString{}, true});
                }
                continue;
            }
            if (!info.isReadable() || (!info.isDir() && !info.isFile())) {
                continue; // what QDir::Readable and the type filters left out before
            }
            if (!info.isDir() && !extensions.isEmpty() &&
                !extensions.contains(info.suffix().toLower())) {
                continue;
            }
            entries.push_back({info.fileName(), info.absoluteFilePath(), info.isDir(),
                               info.isDir() ? QString{} : HumanSize(info.size()), false});
        }
    }
    endResetModel();
    emit listingChanged();
    emit folderSelectionChanged();
}

bool FileBrowserModel::InsidePlaces(const QString& canonical_path) {
    for (const QString& root : PlaceRoots()) {
        const QString canonical_root = QFileInfo(root).canonicalFilePath();
        if (!canonical_root.isEmpty() &&
            (canonical_path == canonical_root ||
             canonical_path.startsWith(canonical_root + QLatin1Char('/')))) {
            return true;
        }
    }
    return false;
}

bool FileBrowserModel::open(const QString& folder) {
    if (folder.isEmpty()) {
        current.clear();
        emit pathChanged();
        Load();
        return false;
    }
    const QFileInfo info(folder);
    const QString canonical = info.canonicalFilePath();
    if (canonical.isEmpty() || !info.isDir() || !info.isReadable() || !InsidePlaces(canonical)) {
        emit openFailed(folder);
        return false;
    }
    current = canonical;
    emit pathChanged();
    Load();
    return true;
}

QString FileBrowserModel::activate(int row) {
    if (row < 0 || row >= entries.size()) {
        return {};
    }
    const Entry entry = entries[row];
    if (entry.broken) {
        return {};
    }
    if (entry.is_dir) {
        open(entry.path);
        return {};
    }
    return entry.path;
}

bool FileBrowserModel::up() {
    if (current.isEmpty()) {
        return false;
    }
    const QString parent = QFileInfo(current).dir().absolutePath();
    bool at_root = parent == current;
    for (const QString& root : PlaceRoots()) {
        at_root = at_root || QFileInfo(root).canonicalFilePath() == current;
    }
    // At a place's root the next step is the list of places; a parent outside the places too
    if (at_root || !InsidePlaces(parent)) {
        open({});
    } else {
        open(parent);
    }
    return true;
}

void FileBrowserModel::refresh() {
    Load();
}

void FileBrowserModel::setMultiSelect(bool value) {
    if (value != multi_select) {
        multi_select = value;
        selected.clear();
        SelectionChanged();
    }
}

void FileBrowserModel::SelectionChanged() {
    emit selectionChanged();
    emit folderSelectionChanged();
}

void FileBrowserModel::toggleSelected(int row) {
    if (!multi_select || row < 0 || row >= entries.size()) {
        return;
    }
    const Entry& entry = entries[row];
    if (!Selectable(entry)) {
        return;
    }
    if (!selected.removeOne(entry.path)) {
        selected.push_back(entry.path);
    }
    const QModelIndex changed_row = createIndex(row, 0);
    emit dataChanged(changed_row, changed_row, {SelectedRole});
    SelectionChanged();
}

int FileBrowserModel::selectableCount() const {
    if (!multi_select) {
        return 0;
    }
    return static_cast<int>(std::count_if(entries.begin(), entries.end(),
                                          [this](const Entry& e) { return Selectable(e); }));
}

bool FileBrowserModel::allSelected() const {
    if (selectableCount() == 0) {
        return false;
    }
    return std::all_of(entries.begin(), entries.end(), [this](const Entry& e) {
        return !Selectable(e) || selected.contains(e.path);
    });
}

void FileBrowserModel::selectAll() {
    if (!multi_select) {
        return;
    }
    bool any = false;
    for (const Entry& e : entries) {
        if (Selectable(e) && !selected.contains(e.path)) {
            selected.push_back(e.path); // in list order, after the ones ticked before
            any = true;
        }
    }
    if (any) {
        emit dataChanged(createIndex(0, 0), createIndex(static_cast<int>(entries.size()) - 1, 0),
                         {SelectedRole});
        SelectionChanged();
    }
}

void FileBrowserModel::clearSelection() {
    if (!multi_select) {
        return;
    }
    bool any = false;
    for (const Entry& e : entries) {
        if (Selectable(e)) {
            any = selected.removeOne(e.path) || any;
        }
    }
    if (any) {
        emit dataChanged(createIndex(0, 0), createIndex(static_cast<int>(entries.size()) - 1, 0),
                         {SelectedRole});
        SelectionChanged();
    }
}

bool FileBrowserModel::CanOpen(const QString& folder) {
    if (folder.isEmpty()) {
        return false;
    }
    const QFileInfo info(folder);
    const QString canonical = info.canonicalFilePath();
    return !canonical.isEmpty() && info.isDir() && info.isReadable() && InsidePlaces(canonical);
}

QStringList FileBrowserModel::SelfCheck() {
    QStringList problems;
    const auto expect = [&problems](bool ok, const QString& what) {
        if (!ok) {
            problems.push_back(QStringLiteral("file picker: ") + what);
        }
    };
    const QByteArray scratch = QByteArray(Common::GetJinxEnv("JINX_CHECK_SCRATCH_DIR", "EDINX_CHECK_SCRATCH_DIR"));
    if (scratch.isEmpty()) {
        problems.push_back(QStringLiteral("file picker: set JINX_CHECK_SCRATCH_DIR"));
        return problems;
    }
    const QString dir = QDir(QString::fromLocal8Bit(scratch)).filePath(QStringLiteral("file-browser"));
    QDir(dir).removeRecursively();
    if (!QDir().mkpath(dir + QStringLiteral("/sub"))) {
        problems.push_back(QStringLiteral("file picker: cannot make %1").arg(dir));
        return problems;
    }
    for (const char* name : {"a.nsp", "B.NSP", "c.txt", "sub/d.nsp"}) {
        QFile file(QDir(dir).filePath(QString::fromLatin1(name)));
        expect(file.open(QIODevice::WriteOnly), QStringLiteral("cannot write %1").arg(file.fileName()));
    }
    QFile::link(QDir(dir).filePath(QStringLiteral("gone")), QDir(dir).filePath(QStringLiteral("e.nsp")));

    expect(!CanOpen(QDir(dir).filePath(QStringLiteral("missing"))), QStringLiteral("a missing folder opens"));
    if (!CanOpen(dir)) {
        problems.push_back(QStringLiteral("file picker: the scratch folder is outside the places "
                                          "(HOME must hold it): %1").arg(dir));
        QDir(dir).removeRecursively();
        return problems;
    }
    FileBrowserModel model;
    model.setFilters({QStringLiteral("nsp")});
    model.setMultiSelect(true);
    model.open(dir + QStringLiteral("/sub"));
    model.toggleSelected(0); // d.nsp
    model.open(dir);
    // sub/, a.nsp, B.NSP, e.nsp (broken); c.txt is filtered out
    expect(model.rowCount() == 4, QStringLiteral("rows: %1, want 4").arg(model.rowCount()));
    expect(model.selectableCount() == 2,
           QStringLiteral("selectable: %1, want 2").arg(model.selectableCount()));
    expect(!model.allSelected(), QStringLiteral("all selected before Select all"));
    model.selectAll();
    expect(model.selectedCount() == 3 && model.allSelected(),
           QStringLiteral("Select all: %1 ticked, want 3").arg(model.selectedCount()));
    for (const QString& path : model.selectedPaths()) {
        expect(path.endsWith(QStringLiteral(".nsp"), Qt::CaseInsensitive) &&
                   !path.endsWith(QStringLiteral("e.nsp")),
               QStringLiteral("Select all ticked %1").arg(path));
    }
    model.clearSelection();
    expect(model.selectedPaths() == QStringList{QFileInfo(dir + QStringLiteral("/sub/d.nsp")).canonicalFilePath()},
           QStringLiteral("Clear did not keep the other folder's tick"));
    expect(!model.allSelected(), QStringLiteral("all selected after Clear"));
    QDir(dir).removeRecursively();
    return problems;
}

} // namespace JinxUi
