// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <QImageReader>
#include <QRegularExpression>

#include "game_icon_provider.h"
#include "qt_common/game_scanner.h"

namespace JinxUi {

GameIconProvider::GameIconProvider()
    : QQuickImageProvider(QQuickImageProvider::Image, QQuickImageProvider::ForceAsynchronousImageLoading) {}

QImage GameIconProvider::requestImage(const QString& id, QSize* size, const QSize& requested_size) {
    // The id may carry a "?revision" suffix that only exists to refresh QML's cache
    const QString title_id = id.section(u'?', 0, 0);
    static const QRegularExpression valid(QStringLiteral("^[0-9A-Fa-f]{16}$"));
    if (!valid.match(title_id).hasMatch()) {
        return {};
    }
    QImageReader reader(GameScanner::IconPath(title_id.toUpper()));
    if (!reader.canRead()) {
        return {};
    }
    if (size) {
        *size = reader.size();
    }
    if (requested_size.isValid() && reader.size().isValid()) {
        reader.setScaledSize(reader.size().scaled(requested_size, Qt::KeepAspectRatio));
    }
    return reader.read();
}

} // namespace JinxUi
