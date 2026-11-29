// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QQuickImageProvider>

namespace JinxUi {

/// Profile pictures for QML: `image://profileavatar/user/<uuid>/<revision>` (the picture file the
/// games read) and `image://profileavatar/firmware/<index>` (the firmware's avatars, once
/// Profiles.loadFirmwareAvatars() read them). The revision only refreshes QML's cache.
class ProfileAvatarProvider : public QQuickImageProvider {
public:
    ProfileAvatarProvider();

    QImage requestImage(const QString& id, QSize* size, const QSize& requested_size) override;
};

} // namespace JinxUi
