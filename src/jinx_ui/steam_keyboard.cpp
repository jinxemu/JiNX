// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <QProcess>
#include <QQuickItem>
#include <QQuickWindow>
#include <QString>

#include "steam_keyboard.h"

namespace JinxUi {

namespace {
// `-ifrunning` hands the URL to the Steam client that is already running and starts nothing new
bool SendToSteam(const QString& url) {
    return QProcess::startDetached(QStringLiteral("steam"), {QStringLiteral("-ifrunning"), url});
}
} // namespace

bool SteamKeyboard::open(QQuickItem* field) {
    QRect rect(0, 0, 0, 0);
    if (field && field->window()) {
        const QQuickWindow* window = field->window();
        const qreal ratio = window->devicePixelRatio();
        const QRectF scene = field->mapRectToScene(QRectF(0, 0, field->width(), field->height()));
        rect = QRect(qRound(scene.x() * ratio), qRound(scene.y() * ratio),
                     qRound(scene.width() * ratio), qRound(scene.height() * ratio));
    }
    // Same parameters SDL uses for the Steam Deck keyboard
    const QString url = QStringLiteral("steam://open/keyboard?Mode=1&XPosition=%1&YPosition=%2&Width=%3&Height=%4")
                            .arg(rect.x())
                            .arg(rect.y())
                            .arg(rect.width())
                            .arg(rect.height());
    is_open = SendToSteam(url);
    return is_open;
}

void SteamKeyboard::close() {
    if (is_open) {
        is_open = false;
        SendToSteam(QStringLiteral("steam://close/keyboard"));
    }
}

} // namespace JinxUi
