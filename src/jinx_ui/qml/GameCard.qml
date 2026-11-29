// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick

// One game in the grid view: icon and title. A tap selects it (the Library's large card shows it),
// A goes into the large card's buttons, press and hold or Y opens Game Settings.
FocusScope {
    id: card

    property string titleId
    property string title
    property string icon
    property string playTime
    // The game the large card shows: marked also when the focus ring is hidden (touch)
    property bool selected: false
    signal tapped
    signal activated
    signal details

    activeFocusOnTab: true

    Rectangle {
        anchors.fill: parent
        radius: Theme.radius
        color: mouse.pressed ? Theme.surfacePressed : Theme.surface
        border.width: card.selected ? Math.max(2, Math.round(Theme.ringWidth / 2)) : 0
        border.color: Theme.accent
    }

    Item {
        id: art
        anchors.top: parent.top
        anchors.topMargin: Theme.spacing / 2
        anchors.horizontalCenter: parent.horizontalCenter
        width: parent.width - Theme.spacing
        height: width

        Rectangle {
            anchors.fill: parent
            radius: Theme.radius / 2
            color: Theme.surfaceRaised
            visible: image.status !== Image.Ready

            Text {
                anchors.centerIn: parent
                text: card.title.length > 0 ? card.title.charAt(0).toUpperCase() : "?"
                color: Theme.textSecondary
                font.pixelSize: Theme.fontTitle
            }
        }
        Image {
            id: image
            anchors.fill: parent
            source: card.icon
            asynchronous: true
            fillMode: Image.PreserveAspectFit
            sourceSize.width: 256
            sourceSize.height: 256
        }
    }

    Text {
        anchors.top: art.bottom
        anchors.topMargin: Theme.spacing / 2
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.margins: Theme.spacing / 2
        text: card.title
        color: Theme.textPrimary
        font.pixelSize: Theme.fontSmall
        wrapMode: Text.Wrap
        maximumLineCount: 2
        elide: Text.ElideRight
        horizontalAlignment: Text.AlignHCenter
    }

    MouseArea {
        id: mouse
        anchors.fill: parent
        onClicked: {
            card.forceActiveFocus()
            card.tapped()
        }
        onPressAndHold: {
            card.forceActiveFocus()
            card.details()
        }
    }

    Keys.onPressed: event => {
        if (event.key === Qt.Key_Select || event.key === Qt.Key_Return
                || event.key === Qt.Key_Enter || event.key === Qt.Key_Space) {
            card.activated()
            event.accepted = true
        } else if (event.key === Qt.Key_Search) {
            card.details()
            event.accepted = true
        }
    }

    FocusRing {}
}
