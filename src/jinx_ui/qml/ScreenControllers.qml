// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick

// Controllers. Global: one player's connection, controller type, Auto-map, input profiles, Reset
// and bindings. With a titleId: the input profile each player uses in that game, or the global
// input. The rows and what a tap does come from Controllers; this file draws them and the
// "Press a button..." dialog. While that dialog is up the controllers are read as the new binding
// (B included), so it is closed by touch or by its countdown.
Item {
    id: root

    property var args
    readonly property string titleId: args && args.titleId ? args.titleId : ""
    readonly property string gameTitle: args && args.gameTitle ? args.gameTitle : ""
    readonly property var rows: {
        Theme.depend(Controllers.revision)
        return Controllers.rows(root.titleId)
    }

    Component.onCompleted: Controllers.refresh()
    // The screen below comes back to the top, or a game ran: the files may have changed
    onVisibleChanged: if (visible) Controllers.refresh()
    Component.onDestruction: Controllers.cancelCapture()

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
            title: root.titleId.length > 0 ? qsTr("Controllers for this game") : qsTr("Controllers")
            subtitle: root.titleId.length > 0 ? root.gameTitle
                                              : qsTr("Changes apply from the next time a game starts.")
            onBackClicked: Navigation.pop()
        }

        Flickable {
            id: scroller
            width: parent.width
            height: parent.height - y
            clip: true
            contentHeight: list.height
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
                id: list
                width: scroller.width
                spacing: Theme.spacing / 2

                // A count, not the list: rows that only change their text keep their delegate
                // (and the focus)
                Repeater {
                    model: root.rows.length
                    delegate: SettingRow {
                        id: line
                        required property int index
                        readonly property var row: root.rows[index] ? root.rows[index] : ({})

                        width: list.width
                        kind: row.kind ? row.kind : "link"
                        label: row.label ? row.label : ""
                        hint: row.hint ? row.hint : ""
                        valueText: row.value ? row.value : ""
                        checked: row.checked === true
                        onActiveFocusChanged: if (activeFocus) scroller.reveal(y, y + height)
                        onActivated: Controllers.activate(root.titleId, row.action)
                    }
                }
            }
        }
    }

    // "Press a button..." and Auto-map looking for controllers
    FocusScope {
        property bool focusTrap: true
        anchors.fill: parent
        visible: Controllers.capturing
        z: 2

        Rectangle {
            anchors.fill: parent
            color: Theme.scrim
            MouseArea {
                anchors.fill: parent
            }
        }

        Rectangle {
            anchors.centerIn: parent
            width: Theme.dialogWidth
            height: captureColumn.implicitHeight + 2 * Theme.padding
            radius: Theme.radius
            color: Theme.surface

            Column {
                id: captureColumn
                anchors.fill: parent
                anchors.margins: Theme.padding
                spacing: Theme.spacing

                Text {
                    width: parent.width
                    text: Controllers.captureTitle
                    color: Theme.textPrimary
                    font.pixelSize: Theme.fontHeading
                    wrapMode: Text.Wrap
                }
                Text {
                    width: parent.width
                    text: Controllers.captureText
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontBody
                    wrapMode: Text.Wrap
                }
                Text {
                    width: parent.width
                    text: Controllers.captureSeconds < 0
                          ? (Controllers.captureCanClear ? qsTr("Getting ready... let go of every button.")
                                                         : qsTr("Looking..."))
                          : qsTr("%n second(s) left", "", Controllers.captureSeconds)
                    color: Theme.accent
                    font.pixelSize: Theme.fontBody
                }
                Row {
                    anchors.right: parent.right
                    spacing: Theme.spacing

                    JinxButton {
                        visible: Controllers.captureCanClear
                        text: qsTr("Clear")
                        onClicked: Controllers.clearCapture()
                    }
                    JinxButton {
                        primary: true
                        text: qsTr("Cancel")
                        onClicked: Controllers.cancelCapture()
                    }
                }
            }
        }
    }
}
