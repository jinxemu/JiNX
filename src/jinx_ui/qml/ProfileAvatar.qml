// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick

// A profile's picture; the first letter of its name while there is none.
Rectangle {
    id: avatar

    property string source
    property string name

    radius: Theme.radius
    color: Theme.surfaceRaised
    clip: true

    Text {
        anchors.centerIn: parent
        visible: picture.status !== Image.Ready
        text: avatar.name.length > 0 ? avatar.name.charAt(0).toUpperCase() : "?"
        color: Theme.textPrimary
        font.pixelSize: Math.round(avatar.height * 0.45)
        font.bold: true
    }

    Image {
        id: picture
        anchors.fill: parent
        visible: status === Image.Ready
        source: avatar.source
        asynchronous: true
        cache: false
        fillMode: Image.PreserveAspectCrop
        sourceSize.width: 256
        sourceSize.height: 256
    }
}
