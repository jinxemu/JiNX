// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick

// Text goes in through Steam's on-screen keyboard (tap the field, or press A on it).
FocusScope {
    id: control

    property alias text: input.text
    property string placeholder
    signal accepted

    activeFocusOnTab: true
    implicitWidth: Theme.dialogWidth
    implicitHeight: Theme.targetSize
    opacity: enabled ? 1.0 : 0.4

    onActiveFocusChanged: {
        if (!activeFocus) {
            Keyboard.close()
        }
    }

    Rectangle {
        anchors.fill: parent
        radius: Theme.radius
        color: Theme.surface
        border.width: 1
        border.color: Theme.surfacePressed
    }

    TextInput {
        id: input
        anchors.fill: parent
        anchors.leftMargin: Theme.padding
        anchors.rightMargin: Theme.padding
        verticalAlignment: TextInput.AlignVCenter
        color: Theme.textPrimary
        font.pixelSize: Theme.fontBody
        selectionColor: Theme.accent
        clip: true
        focus: true
        inputMethodHints: Qt.ImhNoPredictiveText

        Keys.onPressed: event => {
            if (event.key === Qt.Key_Select) {
                Keyboard.open(control)
                event.accepted = true
            } else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
                control.accepted()
                event.accepted = true
            }
        }
    }

    Text {
        anchors.fill: input
        verticalAlignment: Text.AlignVCenter
        visible: input.text.length === 0
        text: control.placeholder
        color: Theme.textSecondary
        font.pixelSize: Theme.fontBody
    }

    MouseArea {
        anchors.fill: parent
        onClicked: {
            control.forceActiveFocus()
            Keyboard.open(control)
        }
    }

    FocusRing {}
}
