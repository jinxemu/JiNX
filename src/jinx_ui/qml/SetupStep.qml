// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick

// One card of the setup wizard / Manage Data: a title, a done-or-missing mark, a line of detail
// and the action buttons. Usage: SetupStep { title: ...; stepState: Setup.keysState; JinxButton {...} }
Rectangle {
    id: step

    property string title
    property string detail
    // A source found on the device ("Found keys in ..."); the card's buttons offer to use it
    property string offer
    // 0 = missing, 1 = done, 2 = done and shared with Eden (same values as the Setup backend)
    property int stepState: 0
    default property alias actions: actionRow.data

    implicitHeight: Math.max(Theme.targetSize + 2 * Theme.spacing,
                             texts.implicitHeight + 2 * Theme.spacing)
    radius: Theme.radius
    color: Theme.surface

    Rectangle {
        id: mark
        anchors.left: parent.left
        anchors.leftMargin: Theme.padding
        anchors.verticalCenter: parent.verticalCenter
        width: Math.round(36 * Theme.scale)
        height: width
        radius: width / 2
        color: step.stepState > 0 ? Theme.accent : "transparent"
        border.width: step.stepState > 0 ? 0 : Theme.ringWidth / 2
        border.color: Theme.textSecondary

        Text {
            anchors.centerIn: parent
            visible: step.stepState > 0
            text: "✓"
            color: Theme.textOnAccent
            font.pixelSize: Theme.fontBody
            font.bold: true
        }
    }

    Column {
        id: texts
        anchors.left: mark.right
        anchors.leftMargin: Theme.padding
        anchors.right: actionRow.left
        anchors.rightMargin: Theme.spacing
        anchors.verticalCenter: parent.verticalCenter

        Text {
            width: parent.width
            text: step.title
            color: Theme.textPrimary
            font.pixelSize: Theme.fontBody
            elide: Text.ElideRight
        }
        Text {
            width: parent.width
            visible: step.detail.length > 0
            text: step.detail
            color: step.stepState > 0 ? Theme.textSecondary : Theme.danger
            font.pixelSize: Theme.fontSmall
            wrapMode: Text.Wrap
        }
        Text {
            width: parent.width
            visible: step.offer.length > 0
            text: step.offer
            color: Theme.accent
            font.pixelSize: Theme.fontSmall
            wrapMode: Text.Wrap
        }
    }

    Row {
        id: actionRow
        anchors.right: parent.right
        anchors.rightMargin: Theme.spacing
        anchors.verticalCenter: parent.verticalCenter
        spacing: Theme.spacing
    }
}
