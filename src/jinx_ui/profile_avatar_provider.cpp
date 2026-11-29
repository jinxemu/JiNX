// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "profile_avatar_provider.h"
#include "profiles.h"

namespace JinxUi {

ProfileAvatarProvider::ProfileAvatarProvider()
    : QQuickImageProvider(QQuickImageProvider::Image,
                          QQuickImageProvider::ForceAsynchronousImageLoading) {}

QImage ProfileAvatarProvider::requestImage(const QString& id, QSize* size,
                                           const QSize& requested_size) {
    const QString kind = id.section(u'/', 0, 0);
    const QString key = id.section(u'/', 1, 1);
    QImage image;
    if (kind == QStringLiteral("user")) {
        image = Profiles::UserPicture(key);
    } else if (kind == QStringLiteral("firmware")) {
        bool ok = false;
        const int index = key.toInt(&ok);
        image = ok ? Profiles::FirmwareAvatar(index) : QImage{};
    }
    if (image.isNull()) {
        return {}; // QML draws the name's first letter instead
    }
    if (size) {
        *size = image.size();
    }
    if (requested_size.width() > 0 && requested_size.height() > 0) {
        image = image.scaled(image.size().scaled(requested_size, Qt::KeepAspectRatio),
                             Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    }
    return image;
}

} // namespace JinxUi
