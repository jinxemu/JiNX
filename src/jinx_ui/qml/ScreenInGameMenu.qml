// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick

// The in-game menu (spec 2.10), shown over the paused game. What each button does is the
// InGameMenu backend's; B, Back and Resume all go back to the game.
Item {
    id: root

    property var args
    property int exitId: 0

    Connections {
        target: Dialogs
        function onAnswered(id, accepted) {
            if (id === root.exitId) {
                root.exitId = 0
                if (accepted) {
                    InGameMenu.exitGame()
                }
            }
        }
    }

    Rectangle {
        anchors.fill: parent
        color: Theme.background
    }

    Column {
        anchors.fill: parent
        anchors.margins: Theme.padding
        spacing: Theme.spacing
        visible: !InGameMenu.exiting

        ScreenHeader {
            width: parent.width
            title: qsTr("Paused")
            subtitle: InGameMenu.gameTitle
            backText: qsTr("Resume")
            onBackClicked: InGameMenu.resume()
        }

        Flickable {
            id: body
            width: parent.width
            height: parent.height - y
            clip: true
            contentHeight: items.implicitHeight
            boundsBehavior: Flickable.StopAtBounds

            // D-pad focus moves by position; keep the focused item on screen
            function ensureVisible(item) {
                const top = item.mapToItem(items, 0, 0).y
                if (top < contentY) {
                    contentY = top
                } else if (top + item.height > contentY + height) {
                    contentY = Math.min(top + item.height - height, Math.max(0, contentHeight - height))
                }
            }

            Column {
                id: items
                width: body.width
                spacing: Theme.spacing

                JinxButton {
                    id: resumeButton
                    width: parent.width
                    primary: true
                    text: qsTr("Resume")
                    onClicked: InGameMenu.resume()
                    onActiveFocusChanged: if (activeFocus) body.ensureVisible(this)
                }

                SettingRow {
                    width: parent.width
                    kind: "header"
                    label: qsTr("Speed")
                    hint: qsTr("Turbo and Slow hold the game at their own limits; Standard is the usual limit.")
                }

                Row {
                    width: parent.width
                    spacing: Theme.spacing

                    Repeater {
                        model: [
                            {mode: "standard", index: 0},
                            {mode: "turbo", index: 1},
                            {mode: "slow", index: 2}
                        ]
                        delegate: JinxButton {
                            required property var modelData
                            width: (items.width - 2 * Theme.spacing) / 3
                            primary: InGameMenu.speedMode === modelData.mode
                            text: InGameMenu.speedTexts[modelData.index]
                            onClicked: InGameMenu.setSpeed(modelData.mode)
                            onActiveFocusChanged: if (activeFocus) body.ensureVisible(this)
                        }
                    }
                }

                SettingRow {
                    width: parent.width
                    kind: "header"
                    label: qsTr("Settings")
                }

                SettingRow {
                    width: parent.width
                    kind: "link"
                    label: qsTr("Quick settings")
                    hint: qsTr("Speed limits, docked mode, accuracy, filters. They change the game at once.")
                    onActivated: InGameMenu.openQuickSettings()
                    onActiveFocusChanged: if (activeFocus) body.ensureVisible(this)
                }

                SettingRow {
                    width: parent.width
                    kind: "link"
                    visible: InGameMenu.titleId.length > 0
                    label: qsTr("Settings for this game")
                    hint: InGameMenu.ownSettings
                          ? qsTr("Some changes reach the game at once, the rest the next time it starts.")
                          : qsTr("The game was started with the global settings: changes apply the next time it starts with its own.")
                    onActivated: InGameMenu.openGameSettings()
                    onActiveFocusChanged: if (activeFocus) body.ensureVisible(this)
                }

                SettingRow {
                    width: parent.width
                    kind: "header"
                    label: qsTr("Game")
                }

                JinxButton {
                    width: parent.width
                    text: InGameMenu.standalone ? qsTr("Exit game (back to Steam)") : qsTr("Exit game")
                    onActiveFocusChanged: if (activeFocus) body.ensureVisible(this)
                    onClicked: root.exitId = Dialogs.askConfirm(
                        qsTr("Exit the game?"),
                        qsTr("The game closes the way it does on Steam's Exit game. Progress the game has not saved is lost."),
                        qsTr("Exit"), qsTr("Keep playing"))
                }
            }
        }
    }

    // Exit chosen: the game saves and closes; the screen stays until it is gone
    Column {
        anchors.centerIn: parent
        width: parent.width * 0.8
        spacing: Theme.spacing
        visible: InGameMenu.exiting

        Text {
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            text: qsTr("Closing the game...")
            color: Theme.textPrimary
            font.pixelSize: Theme.fontHeading
        }
        Text {
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            text: InGameMenu.gameTitle
            color: Theme.textSecondary
            font.pixelSize: Theme.fontBody
        }
    }
}
