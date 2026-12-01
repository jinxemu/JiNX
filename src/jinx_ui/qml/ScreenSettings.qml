// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick

// Settings. With no screenId it is the list of settings screens plus a search box; with one
// ("system", "graphics", ...) it is that screen's rows. The rows, their values and what a tap does
// are the SettingsModel's; this file only draws them. With a titleId these are that game's own
// settings: each row says where its value comes from, and a row the game sets has "Use global"
// (also X on a controller).
Item {
    id: root

    property var args
    readonly property string screenId: args && args.screenId ? args.screenId : ""
    readonly property string titleId: args && args.titleId ? args.titleId : ""
    readonly property string gameTitle: args && args.gameTitle ? args.gameTitle : ""
    // Opened from the in-game menu: changes also reach the running game
    readonly property bool live: args && args.live === true
    readonly property bool listing: screenId.length > 0 || settings.search.length > 0
    property int resetId: 0

    SettingsModel {
        id: settings
        titleId: root.titleId
        section: root.screenId
        live: root.live
    }

    // The screen below comes back to the top: another screen may have changed the file
    onVisibleChanged: if (visible) settings.refresh()

    Connections {
        target: Dialogs
        function onAnswered(id, accepted) {
            if (id === root.resetId) {
                root.resetId = 0
                if (accepted) {
                    settings.resetAll()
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

        ScreenHeader {
            width: parent.width
            title: root.screenId.length > 0 ? settings.title
                                            : settings.perGame ? qsTr("Settings for this game") : qsTr("Settings")
            subtitle: root.live ? (settings.perGame ? qsTr("Saved for this game: %1").arg(root.gameTitle)
                                                    : qsTr("Saved for every game"))
                      : settings.perGame ? root.gameTitle
                                         : root.screenId.length > 0 ? "" : qsTr("These apply to every game, from the next time a game starts.")
            onBackClicked: Navigation.pop()
        }

        JinxTextField {
            id: searchField
            width: parent.width
            visible: root.screenId.length === 0
            placeholder: qsTr("Search settings")
            onTextChanged: settings.search = text
            onAccepted: Keyboard.close()
        }

        Item {
            id: body
            width: parent.width
            height: parent.height - y

            // The settings screens
            ListView {
                id: screens
                anchors.fill: parent
                visible: !root.listing
                clip: true
                spacing: Theme.spacing / 2
                cacheBuffer: Theme.targetSize * 200
                boundsBehavior: Flickable.StopAtBounds
                model: {
                    Theme.depend(settings.perGame)
                    // Screens of their own are not part of the in-game menu's settings
                    return settings.sections().filter(section => !(root.live && section.id.startsWith("screen:")))
                }

                delegate: SettingRow {
                    id: screenRow
                    required property int index
                    required property var modelData

                    width: screens.width
                    kind: "link"
                    label: modelData.title
                    hint: modelData.summary
                    onActiveFocusChanged: if (activeFocus) screens.positionViewAtIndex(index, ListView.Contain)
                    onActivated: modelData.id.startsWith("screen:")
                                 ? Navigation.push(modelData.id.substring(7))
                                 : Navigation.push("ScreenSettings", {screenId: modelData.id, titleId: root.titleId,
                                                                      gameTitle: root.gameTitle, live: root.live})
                }

                footer: Item {
                    width: screens.width
                    height: Theme.targetSize + Theme.spacing

                    JinxButton {
                        anchors.bottom: parent.bottom
                        text: settings.perGame ? qsTr("Reset settings for this game") : qsTr("Reset to defaults")
                        onActiveFocusChanged: if (activeFocus) screens.positionViewAtEnd()
                        onClicked: root.resetId = settings.perGame
                            ? Dialogs.askConfirm(
                                qsTr("Reset this game's settings?"),
                                qsTr("Every setting made for this game only, controller choices included, is removed. The game then uses the global settings, and JiNX's built-in settings where it has them."),
                                qsTr("Reset"), qsTr("Keep"))
                            : Dialogs.askConfirm(
                                qsTr("Reset all settings?"),
                                qsTr("Every setting on these screens goes back to its default. Folders and the games list stay as they are."),
                                qsTr("Reset"), qsTr("Keep"))
                    }
                }
            }

            // One screen's rows, or the search results
            ListView {
                id: rows
                anchors.fill: parent
                visible: root.listing
                clip: true
                spacing: Theme.spacing / 2
                cacheBuffer: Theme.targetSize * 200
                boundsBehavior: Flickable.StopAtBounds
                model: settings

                delegate: Item {
                    id: entry
                    required property int index
                    required property string kind
                    required property string label
                    required property string hint
                    required property string valueText
                    required property bool checked
                    required property string location
                    required property string source
                    required property string revertText

                    width: rows.width
                    height: line.implicitHeight

                    SettingRow {
                        id: line
                        anchors.left: parent.left
                        anchors.right: revert.visible ? revert.left : parent.right
                        anchors.rightMargin: revert.visible ? Theme.spacing / 2 : 0
                        kind: entry.kind
                        label: entry.label
                        hint: entry.hint
                        valueText: entry.valueText
                        checked: entry.checked
                        location: entry.location
                        source: entry.source
                        onActiveFocusChanged: if (activeFocus) rows.positionViewAtIndex(entry.index, ListView.Contain)
                        onActivated: settings.activate(entry.index)
                        onSecondaryActivated: if (entry.revertText.length > 0) settings.useGlobal(entry.index)
                    }
                    // The game sets this row: drop its value (D-pad right, or X on the row)
                    JinxButton {
                        id: revert
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        visible: entry.revertText.length > 0
                        text: entry.revertText
                        onActiveFocusChanged: if (activeFocus) rows.positionViewAtIndex(entry.index, ListView.Contain)
                        onClicked: {
                            // The button goes away with the game's value: keep the focus on the row
                            line.forceActiveFocus()
                            settings.useGlobal(entry.index)
                        }
                    }
                }

                Text {
                    // Inside the list's content item, so placed by hand
                    x: (rows.width - width) / 2
                    y: rows.height / 3
                    width: rows.width * 0.8
                    visible: rows.count === 0
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                    text: qsTr("No setting matches your search.")
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontBody
                }
            }
        }
    }
}
