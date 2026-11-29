// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QQuickImageProvider>

namespace JinxUi {

/// Serves game icons to QML: `Image { source: "image://gameicon/0100000000010000" }`. The id is the
/// title id; the PNG comes from the icon cache that the shared game scan fills, and is scaled down
/// to the requested size on a worker thread, so a long list never blocks the UI.
class GameIconProvider : public QQuickImageProvider {
public:
    GameIconProvider();

    QImage requestImage(const QString& id, QSize* size, const QSize& requested_size) override;
};

} // namespace JinxUi
