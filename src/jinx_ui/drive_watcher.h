// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <vector>

#include <QFileSystemWatcher>
#include <QObject>
#include <QSocketNotifier>
#include <QTimer>

#include "content_finder/content_finder.h"
#include "singleton.h"

namespace JinxUi {

/// Tells when a drive was mounted or unmounted (an SD card, a USB drive): the kernel's mount
/// table (/proc/self/mountinfo, which signals a change through poll) and the mount folders
/// (/run/media/<user>, /media, /mnt, ...). No polling. changed() comes once, about two seconds
/// after the last change, so a drive that mounts several partitions causes one rescan, and only
/// when the set of drives (ContentFinder::FindDrives) is not the same as before.
class DriveWatcher : public QObject {
    Q_OBJECT
    JINX_QML_SINGLETON(DriveWatcher)

public:
    explicit DriveWatcher(QObject* parent);
    ~DriveWatcher() override;

signals:
    void changed();

private:
    void OnMountTable();
    void WatchBases();

    int mountinfo_fd = -1;
    QSocketNotifier* notifier = nullptr;
    QFileSystemWatcher watcher;
    QTimer debounce;
    std::vector<Jinx::ContentFinder::Drive> drives; ///< as of the last changed()
};

} // namespace JinxUi
