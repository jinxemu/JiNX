// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <filesystem>
#include <system_error>

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStorageInfo>
#include <quazip.h>
#include <quazipfile.h>
#include <quazipfileinfo.h>
#include <quazipnewinfo.h>

#ifndef _WIN32
#include <fcntl.h>
#include <unistd.h>
#endif

#include "common/fs/fs_util.h"
#include "zip_helper.h"

namespace JinxUi::Zip {

namespace fs = std::filesystem;

namespace {

constexpr qint64 ChunkSize = 256 * 1024;

QString Tr(const char* text) {
    return QCoreApplication::translate("JinxUi::Zip", text);
}

/// Copies `in` to `out` in chunks and reports progress. False on a read / write error or a stop.
bool Copy(QIODevice& in, QIODevice& out, u64& done, u64 total, const Progress& progress,
          bool& stopped) {
    QByteArray buffer(ChunkSize, Qt::Uninitialized);
    while (true) {
        const qint64 read = in.read(buffer.data(), buffer.size());
        if (read < 0) {
            return false;
        }
        if (read == 0) {
            return true;
        }
        if (out.write(buffer.constData(), read) != read) {
            return false;
        }
        done += static_cast<u64>(read);
        if (progress && progress(done, total)) {
            stopped = true;
            return false;
        }
    }
}

/// True for a name that stays inside the folder it is unpacked into.
bool SafeName(const QString& name) {
    if (name.isEmpty() || name.startsWith(QLatin1Char('/')) || name.contains(QLatin1Char('\\')) ||
        (name.size() > 1 && name.at(1) == QLatin1Char(':'))) {
        return false;
    }
    for (const QString& part : name.split(QLatin1Char('/'))) {
        if (part == QStringLiteral("..")) {
            return false;
        }
    }
    return true;
}

} // namespace

bool SyncPath(const QString& path) {
#ifdef _WIN32
    return true;
#else
    const int fd = ::open(QFile::encodeName(path).constData(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        return false;
    }
    const bool ok = ::fsync(fd) == 0;
    ::close(fd);
    return ok;
#endif
}

QString Pack(const QString& zip_path, const std::vector<Source>& sources, const Progress& progress) {
    struct Item {
        fs::path real;
        QString name;
        bool dir;
    };
    std::vector<Item> items;
    u64 total = 0;
    for (const Source& source : sources) {
        const fs::path root = Common::FS::ToU8String(source.dir.toStdString());
        std::error_code ec;
        if (!fs::is_directory(root, ec)) {
            return Tr("The folder %1 is missing.").arg(source.dir);
        }
        const QString prefix = source.prefix.isEmpty() ? QString{} : source.prefix + QLatin1Char('/');
        if (!prefix.isEmpty()) {
            items.push_back({root, prefix, true});
        }
        // Not following symlinks: a link to a big folder elsewhere never ends up in the ZIP
        for (auto it = fs::recursive_directory_iterator(root, ec);
             !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
            std::error_code status_ec;
            const auto status = it->symlink_status(status_ec);
            if (status_ec || fs::is_symlink(status)) {
                continue;
            }
            const QString relative = QString::fromStdString(
                Common::FS::ToUTF8String(it->path().lexically_relative(root).generic_u8string()));
            if (fs::is_directory(status)) {
                items.push_back({it->path(), prefix + relative + QLatin1Char('/'), true});
            } else if (fs::is_regular_file(status)) {
                items.push_back({it->path(), prefix + relative, false});
                std::error_code size_ec;
                const auto size = fs::file_size(it->path(), size_ec);
                total += size_ec ? 0 : size;
            }
        }
        if (ec) {
            return Tr("The folder %1 could not be read: %2")
                .arg(source.dir, QString::fromStdString(ec.message()));
        }
    }

    QDir().mkpath(QFileInfo(zip_path).absolutePath());
    const QString part = zip_path + QStringLiteral(".part");
    QFile::remove(part);
    QuaZip zip(part);
    zip.setZip64Enabled(true);
    if (!zip.open(QuaZip::mdCreate)) {
        return Tr("%1 could not be created. Check that the folder is writable.").arg(zip_path);
    }

    u64 done = 0;
    bool stopped = false;
    QString error;
    if (progress && progress(0, total)) {
        stopped = true;
    }
    for (const Item& item : items) {
        if (stopped) {
            break;
        }
        const QString real = QString::fromStdString(Common::FS::ToUTF8String(item.real.u8string()));
        QuaZipFile out(&zip);
        if (!out.open(QIODevice::WriteOnly, QuaZipNewInfo(item.name, real))) {
            error = Tr("%1 could not be added to the ZIP.").arg(item.name);
            break;
        }
        if (!item.dir) {
            QFile in(real);
            if (!in.open(QIODevice::ReadOnly)) {
                error = Tr("%1 could not be read.").arg(real);
                break;
            }
            if (!Copy(in, out, done, total, progress, stopped)) {
                if (!stopped) {
                    error = Tr("%1 could not be packed. Check that the disk is not full.").arg(real);
                }
                break;
            }
        }
        out.close();
        if (out.getZipError() != UNZ_OK) {
            error = Tr("%1 could not be packed. Check that the disk is not full.").arg(item.name);
            break;
        }
    }
    zip.close();
    if (error.isEmpty() && !stopped && zip.getZipError() != UNZ_OK) {
        error = Tr("The ZIP could not be finished. Check that the disk is not full.");
    }
    if (error.isEmpty() && !stopped && !SyncPath(part)) {
        error = Tr("The ZIP could not be written to the disk.");
    }
    if (stopped && error.isEmpty()) {
        error = Tr("Stopped.");
    }
    if (!error.isEmpty()) {
        QFile::remove(part);
        return error;
    }
    std::error_code ec;
    fs::rename(Common::FS::ToU8String(part.toStdString()),
               Common::FS::ToU8String(zip_path.toStdString()), ec);
    if (ec) {
        QFile::remove(part);
        return Tr("The ZIP could not be renamed to %1: %2")
            .arg(zip_path, QString::fromStdString(ec.message()));
    }
    SyncPath(QFileInfo(zip_path).absolutePath());
    return {};
}

QString List(const QString& zip_path, QList<Entry>& entries) {
    entries.clear();
    QuaZip zip(zip_path);
    if (!zip.open(QuaZip::mdUnzip)) {
        return Tr("%1 is not a ZIP file, or it cannot be read.").arg(zip_path);
    }
    for (bool more = zip.goToFirstFile(); more; more = zip.goToNextFile()) {
        QuaZipFileInfo64 info;
        if (!zip.getCurrentFileInfo(&info)) {
            return Tr("%1 is damaged.").arg(zip_path);
        }
        entries.push_back({info.name, static_cast<u64>(info.uncompressedSize),
                           info.isSymbolicLink(), info.dateTime});
    }
    if (zip.getZipError() != UNZ_OK) {
        return Tr("%1 is damaged.").arg(zip_path);
    }
    return {};
}

QString Unpack(const QString& zip_path, const QString& dest, const QString& prefix,
               const Progress& progress) {
    QList<Entry> entries;
    if (QString error = List(zip_path, entries); !error.isEmpty()) {
        return error;
    }
    u64 total = 0;
    for (const Entry& entry : entries) {
        if (!entry.name.startsWith(prefix)) {
            continue;
        }
        if (!SafeName(entry.name)) {
            return Tr("The ZIP holds a path that points outside its folder (%1), so it is not used.")
                .arg(entry.name);
        }
        total += entry.size;
    }
    if (!QDir().mkpath(dest)) {
        return Tr("%1 could not be created.").arg(dest);
    }
    const QStorageInfo storage(dest);
    if (storage.isValid() && storage.bytesAvailable() >= 0 &&
        static_cast<u64>(storage.bytesAvailable()) < total + 16 * 1024 * 1024) {
        return Tr("Not enough free space: the ZIP needs %1 MB.").arg(total / (1024 * 1024) + 1);
    }

    const QString root = QDir::cleanPath(QDir(dest).absolutePath()) + QLatin1Char('/');
    QuaZip zip(zip_path);
    if (!zip.open(QuaZip::mdUnzip)) {
        return Tr("%1 cannot be read.").arg(zip_path);
    }
    u64 done = 0;
    bool stopped = false;
    for (bool more = zip.goToFirstFile(); more; more = zip.goToNextFile()) {
        QuaZipFileInfo64 info;
        if (!zip.getCurrentFileInfo(&info)) {
            return Tr("%1 is damaged.").arg(zip_path);
        }
        if (!info.name.startsWith(prefix) || info.isSymbolicLink()) {
            continue;
        }
        const QString target = QDir::cleanPath(root + info.name);
        if (!target.startsWith(root) && target + QLatin1Char('/') != root) {
            return Tr("The ZIP holds a path that points outside its folder (%1), so it is not used.")
                .arg(info.name);
        }
        if (info.name.endsWith(QLatin1Char('/'))) {
            if (!QDir().mkpath(target)) {
                return Tr("%1 could not be created.").arg(target);
            }
            continue;
        }
        if (!QDir().mkpath(QFileInfo(target).absolutePath())) {
            return Tr("%1 could not be created.").arg(QFileInfo(target).absolutePath());
        }
        QuaZipFile in(&zip);
        if (!in.open(QIODevice::ReadOnly)) {
            return Tr("%1 in the ZIP cannot be read.").arg(info.name);
        }
        QFile out(target);
        if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            return Tr("%1 could not be written.").arg(target);
        }
        const bool copied = Copy(in, out, done, total, progress, stopped);
        in.close();
        const bool flushed = out.flush();
#ifndef _WIN32
        const bool synced = ::fsync(out.handle()) == 0;
#else
        const bool synced = true;
#endif
        out.close();
        if (stopped) {
            return Tr("Stopped.");
        }
        if (!copied || !flushed || !synced || in.getZipError() != UNZ_OK) {
            return Tr("%1 could not be unpacked. The ZIP may be damaged, or the disk full.")
                .arg(info.name);
        }
    }
    if (zip.getZipError() != UNZ_OK) {
        return Tr("%1 is damaged.").arg(zip_path);
    }
    return {};
}

} // namespace JinxUi::Zip
