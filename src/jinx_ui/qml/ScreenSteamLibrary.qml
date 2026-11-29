// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick

// Settings - Steam library: the games as shortcuts in Steam's library, with their art. What a
// row does and what the texts say come from SteamLibrary; this file only draws them.
Item {
    id: root

    property var args

    Rectangle {
        anchors.fill: parent
        color: Theme.background
    }

    Column {
        anchors.fill: parent
        anchors.margins: Theme.padding
        spacing: Theme.spacing

        ScreenHeader {
            width: parent.width
            title: qsTr("Steam library")
            subtitle: qsTr("Every game, with its own title and art, in the Steam account that is running.")
            onBackClicked: Navigation.pop()
        }

        Flickable {
            id: scroller
            width: parent.width
            height: parent.height - y
            clip: true
            contentHeight: rows.height
            boundsBehavior: Flickable.StopAtBounds

            // Keeps the row that has the focus (D-pad) inside the visible part
            function reveal(top, bottom) {
                if (top < contentY) {
                    contentY = top
                } else if (bottom > contentY + height) {
                    contentY = Math.min(bottom - height, contentHeight - height)
                }
            }

            Column {
                id: rows
                width: scroller.width
                spacing: Theme.spacing / 2

                SettingRow {
                    width: rows.width
                    focus: true
                    kind: "switch"
                    label: qsTr("Add games to Steam")
                    hint: SteamLibrary.enabled
                          ? qsTr("Each game gets a shortcut, kept up to date when JiNX starts and after a rescan. A game's own switch is in its Game Settings.")
                          : qsTr("Off: JiNX does not change Steam. Shortcuts already there stay.")
                    checked: SteamLibrary.enabled
                    onActiveFocusChanged: if (activeFocus) scroller.reveal(y, y + height)
                    onActivated: SteamLibrary.enabled = !SteamLibrary.enabled
                }
                SettingRow {
                    width: rows.width
                    visible: SteamLibrary.enabled
                    kind: "switch"
                    label: qsTr("Nintendo Switch collection")
                    hint: SteamLibrary.collectionEnabled
                          ? qsTr("The games are put in Steam's \"Nintendo Switch\" collection. Games you add to it yourself stay.")
                          : qsTr("Off: JiNX leaves the \"Nintendo Switch\" collection alone. It is not deleted.")
                    checked: SteamLibrary.collectionEnabled
                    onActiveFocusChanged: if (activeFocus) scroller.reveal(y, y + height)
                    onActivated: SteamLibrary.collectionEnabled = !SteamLibrary.collectionEnabled
                }
                SettingRow {
                    width: rows.width
                    visible: SteamLibrary.enabled
                    kind: "link"
                    label: qsTr("Sync now")
                    hint: qsTr("Add new games, rename changed titles and update the art now.")
                    valueText: SteamLibrary.busy ? qsTr("Working...") : ""
                    onActiveFocusChanged: if (activeFocus) scroller.reveal(y, y + height)
                    onActivated: if (!SteamLibrary.busy) SteamLibrary.syncNow()
                }
                SettingRow {
                    width: rows.width
                    visible: SteamLibrary.enabled && SteamLibrary.takeOverDeclined
                    kind: "link"
                    label: qsTr("Take over now")
                    hint: qsTr("Your own \"JiNX - <game>\" shortcuts: keep play time and links, rename to the game's title.")
                    onActiveFocusChanged: if (activeFocus) scroller.reveal(y, y + height)
                    onActivated: if (!SteamLibrary.busy) SteamLibrary.takeOverNow()
                }

                SettingRow {
                    width: rows.width
                    kind: "header"
                    label: qsTr("Last sync")
                }

                // The result (and what to do when Steam can't be reached); focusable so the
                // D-pad can scroll to it
                FocusScope {
                    id: status
                    width: rows.width
                    height: statusColumn.height + Theme.spacing * 2
                    activeFocusOnTab: true
                    onActiveFocusChanged: if (activeFocus) scroller.reveal(y, y + height)

                    Rectangle {
                        anchors.fill: parent
                        radius: Theme.radius
                        color: Theme.surface
                    }
                    FocusRing {}

                    Column {
                        id: statusColumn
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.margins: Theme.padding
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: Theme.spacing / 2

                        Text {
                            width: parent.width
                            text: SteamLibrary.busy ? qsTr("Syncing...") : SteamLibrary.lastResult
                            color: Theme.textPrimary
                            font.pixelSize: Theme.fontBody
                            wrapMode: Text.Wrap
                        }
                        Text {
                            width: parent.width
                            visible: SteamLibrary.problem.length > 0
                            text: SteamLibrary.problem
                            color: Theme.danger
                            font.pixelSize: Theme.fontSmall
                            wrapMode: Text.Wrap
                        }
                    }
                }

                Text {
                    width: rows.width
                    topPadding: Theme.spacing
                    leftPadding: Theme.spacing
                    rightPadding: Theme.spacing
                    text: qsTr("Art: %1.").arg(SteamLibrary.credit)
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontSmall
                    wrapMode: Text.Wrap
                }
            }
        }
    }
}
