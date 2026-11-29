// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick

// One game in the list view: small icon, title, version and play time. Same input as GameCard:
// a tap selects, A goes into the large card, press and hold or Y opens Game Settings.
// Used as a ListView delegate: the model roles fill the required properties.
FocusScope {
    id: row

    required property string titleId
    required property string title
    required property string icon
    required property string version
    required property string playTime
    // The game the large card shows: marked also when the focus ring is hidden (touch)
    property bool selected: false
    signal tapped
    signal activated
    signal details

    activeFocusOnTab: true
    implicitHeight: Theme.targetSize + Theme.spacing

    Rectangle {
        anchors.fill: parent
        radius: Theme.radius
        color: mouse.pressed ? Theme.surfacePressed : Theme.surface
        border.width: row.selected ? Math.max(2, Math.round(Theme.ringWidth / 2)) : 0
        border.color: Theme.accent
    }

    Item {
        id: art
        anchors.left: parent.left
        anchors.leftMargin: Theme.spacing / 2
        anchors.verticalCenter: parent.verticalCenter
        width: Theme.targetSize
        height: width

        Rectangle {
            anchors.fill: parent
            radius: Theme.radius / 2
            color: Theme.surfaceRaised
            visible: image.status !== Image.Ready
        }
        Image {
            id: image
            anchors.fill: parent
            source: row.icon
            asynchronous: true
            fillMode: Image.PreserveAspectFit
            sourceSize.width: 128
            sourceSize.height: 128
        }
    }

    Column {
        anchors.left: art.right
        anchors.leftMargin: Theme.padding
        anchors.right: parent.right
        anchors.rightMargin: Theme.padding
        anchors.verticalCenter: parent.verticalCenter

        Text {
            width: parent.width
            text: row.title
            color: Theme.textPrimary
            font.pixelSize: Theme.fontBody
            elide: Text.ElideRight
        }
        Text {
            width: parent.width
            text: row.version.length > 0 ? row.version + "  -  " + row.playTime : row.playTime
            color: Theme.textSecondary
            font.pixelSize: Theme.fontSmall
            elide: Text.ElideRight
        }
    }

    MouseArea {
        id: mouse
        anchors.fill: parent
        onClicked: {
            row.forceActiveFocus()
            row.tapped()
        }
        onPressAndHold: {
            row.forceActiveFocus()
            row.details()
        }
    }

    Keys.onPressed: event => {
        if (event.key === Qt.Key_Select || event.key === Qt.Key_Return
                || event.key === Qt.Key_Enter || event.key === Qt.Key_Space) {
            row.activated()
            event.accepted = true
        } else if (event.key === Qt.Key_Search) {
            row.details()
            event.accepted = true
        }
    }

    FocusRing {}
}
