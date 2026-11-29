// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QtQml/qqmlregistration.h>

#include "singleton.h"

namespace JinxUi {

/// Opens the touch file picker (ScreenFilePicker) and reports what the user chose. Any screen
/// can use it:
///   id = FilePicker.pickFolder(qsTr("Choose a folder"))      // then listen for picked / cancelled
///   id = FilePicker.pickFile(qsTr("Choose prod.keys"), ["keys"])
/// A request ends with exactly one of `picked(id, path)` or `cancelled(id)`. Both arrive after
/// the picker screen has left the stack (queued), so a listener may open dialogs or screens.
class FilePicker : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    JINX_QML_SINGLETON(FilePicker)

public:
    explicit FilePicker(QObject* parent) : QObject(parent) {}

    /// `startPath` may be empty (the list of places). Returns the request id.
    Q_INVOKABLE int pickFolder(const QString& title, const QString& startPath = {});
    /// `extensions` without dots, e.g. ["keys"]; empty lists every file.
    Q_INVOKABLE int pickFile(const QString& title, const QStringList& extensions = {},
                             const QString& startPath = {});
    /// Several files at once (the user ticks them). Ends with `pickedFiles(id, paths)` or
    /// `cancelled(id)`; never with an empty list.
    Q_INVOKABLE int pickFiles(const QString& title, const QStringList& extensions = {},
                              const QString& startPath = {});

    /// Called by the picker screen.
    Q_INVOKABLE void finish(int id, const QString& path);
    Q_INVOKABLE void cancel(int id);
    Q_INVOKABLE void finishFiles(int id, const QStringList& paths);

signals:
    void picked(int id, const QString& path);
    void cancelled(int id);
    void pickedFiles(int id, const QStringList& paths);

private:
    int Start(const QString& title, bool folder, const QStringList& extensions,
              const QString& start_path, bool multi = false);
    int next_id = 1;
    QSet<int> pending; ///< requests that have not ended yet
};

} // namespace JinxUi
