// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick

// The Library's large card: the selected game's art, title, one line with the version it starts
// with and how many DLC are installed, and two buttons side by side, Play and Settings (it opens
// Game Settings), with the controller buttons that do them. Beside the grid it is tall; on a
// narrow window it is a strip above the grid (`compact`).
// The data is Library.card(); the controller enters the buttons with enter() (A on a game), and B
// leaves them again (`backToGrid` is emitted; the Library puts the focus back on the game).
FocusScope {
    id: card

    property var game: ({})
    property bool compact: false
    // True while the controller is on the card's buttons; D-pad and stick stay inside then
    property bool active: false
    readonly property bool focusTrap: active && enabled
    readonly property bool takesBack: active
    signal play
    signal settings
    signal backToGrid

    function enter() {
        active = true
        playButton.forceActiveFocus()
    }
    // Shell calls this for B while the focus is inside
    function back() {
        active = false
        backToGrid()
    }

    onActiveFocusChanged: if (!activeFocus) active = false
    onGameChanged: if (active && !game.titleId) back()

    Keys.onPressed: event => {
        if (event.key === Qt.Key_Search) {
            card.settings()
            event.accepted = true
        }
    }

    Rectangle {
        anchors.fill: parent
        radius: Theme.radius
        color: Theme.surface
    }

    // Tall: as large as the room above the title, the info line and the buttons allows
    readonly property int artSize: compact
        ? height - 2 * Theme.spacing
        : Math.max(Theme.targetSize,
                   Math.min(width - 2 * Theme.padding,
                            height - 2 * Theme.padding - info.height - buttons.implicitHeight
                            - 2 * Theme.spacing))

    Item {
        id: art
        x: card.compact ? Theme.spacing : (card.width - width) / 2
        // Tall: art, info and buttons as one block, centered when the art is limited by the width
        y: card.compact ? Theme.spacing
                        : Math.max(Theme.padding, (card.height - card.artSize - info.height
                                                   - buttons.implicitHeight - 2 * Theme.spacing) / 2)
        width: card.artSize
        height: width

        Rectangle {
            anchors.fill: parent
            radius: Theme.radius / 2
            color: Theme.surfaceRaised
            visible: image.status !== Image.Ready

            Text {
                anchors.centerIn: parent
                text: card.game.title ? card.game.title.charAt(0).toUpperCase() : ""
                color: Theme.textSecondary
                font.pixelSize: Theme.fontTitle
            }
        }
        Image {
            id: image
            anchors.fill: parent
            source: card.game.icon ? card.game.icon : ""
            asynchronous: true
            fillMode: Image.PreserveAspectFit
            sourceSize.width: 512
            sourceSize.height: 512
        }
    }

    Column {
        id: info
        x: card.compact ? art.x + art.width + Theme.padding : Theme.padding
        y: card.compact ? (card.height - height) / 2 : art.y + art.height + Theme.spacing
        width: card.compact ? buttons.x - x - Theme.padding : card.width - 2 * Theme.padding
        spacing: Theme.spacing / 4

        Text {
            id: title
            width: parent.width
            text: card.game.title ? card.game.title : ""
            color: Theme.textPrimary
            font.pixelSize: Theme.fontBody
            font.bold: true
            wrapMode: Text.Wrap
            maximumLineCount: card.compact ? 1 : 2
            elide: Text.ElideRight
        }
        Text {
            width: parent.width
            text: qsTr("Version: %1 | DLC: %2")
                      .arg(card.game.version ? card.game.version : qsTr("unknown"))
                      .arg(card.game.dlcCount ? card.game.dlcCount : 0)
            color: Theme.textSecondary
            font.pixelSize: Theme.fontSmall
            elide: Text.ElideRight
        }
    }

    Row {
        id: buttons
        readonly property int buttonWidth: card.compact ? 0 : (card.width - 2 * Theme.padding - spacing) / 2
        spacing: Theme.spacing / 2
        x: card.compact ? card.width - width - Theme.spacing : Theme.padding
        y: card.compact ? (card.height - height) / 2 : info.y + info.height + Theme.spacing

        JinxButton {
            id: playButton
            width: card.compact ? implicitWidth : buttons.buttonWidth
            activeFocusOnTab: card.active
            primary: true
            badge: Shell.buttonLabels.accept ? Shell.buttonLabels.accept : ""
            text: qsTr("Play")
            onClicked: card.play()
        }
        JinxButton {
            width: card.compact ? implicitWidth : buttons.buttonWidth
            activeFocusOnTab: card.active
            badge: Shell.buttonLabels.details ? Shell.buttonLabels.details : ""
            // Opens the Game Settings screen
            text: qsTr("Settings")
            onClicked: card.settings()
        }
    }
}
