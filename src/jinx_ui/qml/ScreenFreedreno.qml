// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick

// Turnip driver variables: every variable in the file (any name), presets, add, remove all, and
// per game "Use global". The FreedrenoModel reads and writes the files and asks the questions;
// this file only draws the rows. X on a variable removes it.
Item {
    id: root

    property var args
    readonly property string titleId: args && args.titleId ? args.titleId : ""
    readonly property string gameTitle: args && args.gameTitle ? args.gameTitle : ""

    onVisibleChanged: if (visible) variables.refresh()

    FreedrenoModel {
        id: variables
        titleId: root.titleId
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
            title: qsTr("Turnip driver variables")
            subtitle: root.titleId.length > 0 ? root.gameTitle : qsTr("For every game")
            onBackClicked: Navigation.pop()
        }

        Flickable {
            id: scroller
            width: parent.width
            height: parent.height - y
            clip: true
            contentHeight: rows.height
            boundsBehavior: Flickable.StopAtBounds

            function reveal(item) {
                const top = item.mapToItem(rows, 0, 0).y
                const bottom = top + item.height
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

                Text {
                    width: rows.width
                    wrapMode: Text.Wrap
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontSmall
                    text: qsTr("JiNX sets these when a game starts; a change applies from the next start. They replace the same variables set in Steam's launch options. Wrong values can stop games from starting.")
                }

                Text {
                    width: rows.width
                    visible: root.titleId.length > 0
                    wrapMode: Text.Wrap
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontSmall
                    text: qsTr("A Steam shortcut made before this version of JiNX starts the game with the global variables. Make the shortcut again to use these.")
                }

                SettingRow {
                    width: rows.width
                    kind: "header"
                    label: qsTr("Variables")
                    hint: variables.sourceText
                }

                Repeater {
                    model: variables
                    delegate: Item {
                        id: entry
                        required property int index
                        required property string name
                        required property string value
                        required property string note

                        width: rows.width
                        height: line.implicitHeight

                        SettingRow {
                            id: line
                            anchors.left: parent.left
                            anchors.right: removeButton.left
                            anchors.rightMargin: Theme.spacing / 2
                            kind: "link"
                            label: entry.name
                            hint: entry.note
                            valueText: entry.value.length > 0 ? entry.value : qsTr("(empty)")
                            onActiveFocusChanged: if (activeFocus) scroller.reveal(entry)
                            onActivated: variables.edit(entry.index)
                            onSecondaryActivated: variables.remove(entry.index)
                        }
                        JinxButton {
                            id: removeButton
                            anchors.right: parent.right
                            anchors.verticalCenter: parent.verticalCenter
                            text: qsTr("Remove")
                            onActiveFocusChanged: if (activeFocus) scroller.reveal(entry)
                            onClicked: variables.remove(entry.index)
                        }
                    }
                }

                Text {
                    width: rows.width
                    visible: variables.count === 0
                    wrapMode: Text.Wrap
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontBody
                    text: qsTr("No variables: the driver's own defaults apply.")
                }

                Row {
                    id: actions
                    spacing: Theme.spacing

                    JinxButton {
                        text: qsTr("Add variable")
                        onActiveFocusChanged: if (activeFocus) scroller.reveal(actions)
                        onClicked: variables.add()
                    }
                    JinxButton {
                        visible: variables.count > 0
                        text: qsTr("Remove all")
                        onActiveFocusChanged: if (activeFocus) scroller.reveal(actions)
                        onClicked: variables.clearAll()
                    }
                    JinxButton {
                        visible: variables.perGame && variables.own
                        text: qsTr("Use global")
                        onActiveFocusChanged: if (activeFocus) scroller.reveal(actions)
                        onClicked: variables.useGlobal()
                    }
                }

                SettingRow {
                    width: rows.width
                    kind: "header"
                    label: qsTr("Presets")
                    hint: qsTr("A preset replaces the variables above.")
                }

                Repeater {
                    model: variables.presets
                    delegate: SettingRow {
                        id: presetRow
                        required property int index
                        required property var modelData
                        width: rows.width
                        kind: "link"
                        label: modelData.name
                        hint: modelData.description
                        onActiveFocusChanged: if (activeFocus) scroller.reveal(presetRow)
                        onActivated: variables.applyPreset(index)
                    }
                }
            }
        }
    }
}
