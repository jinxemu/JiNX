// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick

FocusScope {
    id: control

    property string text
    property bool primary: false
    // A controller button badge before the text (ButtonBadge labels: "A", "cross", ...); none if empty
    property string badge
    signal clicked

    activeFocusOnTab: true
    implicitWidth: Math.max(content.implicitWidth + 2 * Theme.padding, Theme.targetSize * 3)
    implicitHeight: Theme.targetSize
    opacity: enabled ? 1.0 : 0.4

    Rectangle {
        anchors.fill: parent
        radius: Theme.radius
        color: mouse.pressed ? (control.primary ? Theme.accentPressed : Theme.surfacePressed)
                             : (control.primary ? Theme.accent : Theme.surfaceRaised)
    }

    Row {
        id: content
        anchors.centerIn: parent
        spacing: Theme.spacing / 2

        ButtonBadge {
            anchors.verticalCenter: parent.verticalCenter
            visible: control.badge.length > 0
            label: control.badge
            color: caption.color
        }
        Text {
            id: caption
            anchors.verticalCenter: parent.verticalCenter
            text: control.text
            color: control.primary ? Theme.textOnAccent : Theme.textPrimary
            font.pixelSize: Theme.fontBody
        }
    }

    MouseArea {
        id: mouse
        anchors.fill: parent
        onClicked: {
            control.forceActiveFocus()
            control.clicked()
        }
    }

    Keys.onPressed: event => {
        if (event.key === Qt.Key_Select || event.key === Qt.Key_Return
                || event.key === Qt.Key_Enter || event.key === Qt.Key_Space) {
            control.clicked()
            event.accepted = true
        }
    }

    FocusRing {}
}
