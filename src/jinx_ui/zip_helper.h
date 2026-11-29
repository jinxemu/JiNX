// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <functional>
#include <utility>
#include <vector>

#include <QDateTime>
#include <QList>
#include <QString>

#include "common/common_types.h"

// ZIP reading and writing for saves and user data (spec section 4, "zip helper"), on the QuaZip
// library the front end already links. Every call runs on the calling thread (a worker).
namespace JinxUi::Zip {

/// Called with bytes done and bytes in total; returns true to stop.
using Progress = std::function<bool(u64 done, u64 total)>;

struct Entry {
    QString name; ///< path inside the ZIP, '/' separated; folders end with '/'
    u64 size = 0;
    bool symlink = false;
    QDateTime modified; ///< the file time stored in the ZIP
};

/// One folder to pack: its files go into the ZIP as `prefix/<path inside the folder>`.
/// An empty prefix puts them at the top.
struct Source {
    QString dir;
    QString prefix;
};

/// Writes a new ZIP at `zip_path` with the files of every source. Symlinks are not followed and
/// not stored. The ZIP is written to `<zip_path>.part`, flushed to disk and renamed, so a
/// half-written ZIP never carries the real name. Returns an error text, empty on success.
QString Pack(const QString& zip_path, const std::vector<Source>& sources, const Progress& progress);

/// Every entry of the ZIP. Returns an error text, empty on success.
QString List(const QString& zip_path, QList<Entry>& entries);

/// Unpacks the entries whose name starts with `prefix` (empty = all) into `dest`, keeping their
/// paths. Names that would land outside `dest` (absolute, "..") stop it; symlinks are skipped.
/// Every file is flushed to disk. Refuses when the disk has less room than the files need.
/// Returns an error text, empty on success; on an error `dest` may hold part of the files.
QString Unpack(const QString& zip_path, const QString& dest, const QString& prefix,
               const Progress& progress);

/// fsync of a file or a folder (so a rename into it survives a power loss). False on an error.
bool SyncPath(const QString& path);

} // namespace JinxUi::Zip
