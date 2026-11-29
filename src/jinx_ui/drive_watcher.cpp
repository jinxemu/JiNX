// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <QDir>
#include <QFileInfo>
#include <QStringList>

#if defined(__linux__)
#include <fcntl.h>
#include <unistd.h>
#endif

#include "content_finder/content_finder.h"
#include "drive_watcher.h"

namespace JinxUi {

namespace {

constexpr int kDebounceMs = 2000;

} // namespace

DriveWatcher::DriveWatcher(QObject* parent)
    : QObject(parent), drives(Jinx::ContentFinder::FindDrives(Jinx::ContentFinder::ProcessEnv())) {
    debounce.setSingleShot(true);
    debounce.setInterval(kDebounceMs);
    connect(&debounce, &QTimer::timeout, this, [this] {
        WatchBases(); // /run/media/<user> may only exist after the first drive
        // Most mount table changes are not drives (AppImage and FUSE mounts under /tmp,
        // portals, loop devices): only a changed set of drives starts a rescan. Reads only the
        // mount table, never a drive.
        auto now = Jinx::ContentFinder::FindDrives(Jinx::ContentFinder::ProcessEnv());
        if (Jinx::ContentFinder::SameDrives(now, drives)) {
            return;
        }
        drives = std::move(now);
        emit changed();
    });
#if defined(__linux__)
    // The kernel marks the mount table with POLLPRI | POLLERR on every mount and unmount
    mountinfo_fd = ::open("/proc/self/mountinfo", O_RDONLY | O_CLOEXEC);
    if (mountinfo_fd >= 0) {
        notifier = new QSocketNotifier(mountinfo_fd, QSocketNotifier::Exception, this);
        connect(notifier, &QSocketNotifier::activated, this, &DriveWatcher::OnMountTable);
    }
#endif
    connect(&watcher, &QFileSystemWatcher::directoryChanged, this, [this] { debounce.start(); });
    WatchBases();
}

DriveWatcher::~DriveWatcher() {
#if defined(__linux__)
    if (mountinfo_fd >= 0) {
        ::close(mountinfo_fd);
    }
#endif
}

void DriveWatcher::OnMountTable() {
#if defined(__linux__)
    // Reading the table to its end clears the mark; otherwise poll reports it again at once
    char buffer[4096];
    ::lseek(mountinfo_fd, 0, SEEK_SET);
    while (::read(mountinfo_fd, buffer, sizeof(buffer)) > 0) {
    }
#endif
    debounce.start();
}

void DriveWatcher::WatchBases() {
    const auto env = Jinx::ContentFinder::ProcessEnv();
    QStringList dirs;
    for (const auto& base : env.mount_bases) {
        const QString path = QString::fromStdString(base.string());
        if (QFileInfo(path).isDir() && !watcher.directories().contains(path)) {
            dirs << path;
        }
    }
    if (!dirs.isEmpty()) {
        watcher.addPaths(dirs);
    }
}

} // namespace JinxUi
