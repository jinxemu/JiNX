// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <QMetaObject>
#include <QVariantMap>

#include "file_picker.h"
#include "navigation.h"

namespace JinxUi {

int FilePicker::Start(const QString& title, bool folder, const QStringList& extensions,
                      const QString& start_path, bool multi) {
    const int id = next_id++;
    pending.insert(id);
    QVariantMap args;
    args.insert(QStringLiteral("requestId"), id);
    args.insert(QStringLiteral("title"), title);
    args.insert(QStringLiteral("folderMode"), folder);
    args.insert(QStringLiteral("filters"), extensions);
    args.insert(QStringLiteral("startPath"), start_path);
    args.insert(QStringLiteral("multiSelect"), multi);
    Navigation::instance()->push(QStringLiteral("ScreenFilePicker"), args);
    return id;
}

int FilePicker::pickFolder(const QString& title, const QString& startPath) {
    return Start(title, true, {}, startPath);
}

int FilePicker::pickFile(const QString& title, const QStringList& extensions,
                         const QString& startPath) {
    return Start(title, false, extensions, startPath);
}

int FilePicker::pickFiles(const QString& title, const QStringList& extensions,
                          const QString& startPath) {
    return Start(title, false, extensions, startPath, true);
}

void FilePicker::finishFiles(int id, const QStringList& paths) {
    if (paths.isEmpty()) {
        cancel(id);
        return;
    }
    if (!pending.remove(id)) {
        return;
    }
    QMetaObject::invokeMethod(
        this, [this, id, paths] { emit pickedFiles(id, paths); }, Qt::QueuedConnection);
}

void FilePicker::finish(int id, const QString& path) {
    if (!pending.remove(id)) {
        return; // already ended
    }
    QMetaObject::invokeMethod(
        this, [this, id, path] { emit picked(id, path); }, Qt::QueuedConnection);
}

void FilePicker::cancel(int id) {
    if (!pending.remove(id)) {
        return;
    }
    QMetaObject::invokeMethod(
        this, [this, id] { emit cancelled(id); }, Qt::QueuedConnection);
}

} // namespace JinxUi
