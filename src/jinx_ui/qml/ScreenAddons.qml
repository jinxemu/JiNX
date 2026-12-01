// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick

// Add-ons of one game: updates, DLC, mods and cheats, each with a switch (saved at once) and
// Remove; Install adds NSP files or a mod folder. The rules and file work are in the Addons backend.
Item {
    id: root

    property var args
    readonly property string titleId: args && args.titleId ? args.titleId : ""

    // The stack sets args after the screen is made. Read args itself here: the titleId binding
    // may not have caught up yet when this handler runs.
    onArgsChanged: if (args && args.titleId) Addons.open(args.titleId)
    Component.onDestruction: Addons.close()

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
            title: qsTr("Add-ons")
            subtitle: args && args.gameTitle ? args.gameTitle : ""
            onBackClicked: Navigation.pop()

            JinxButton {
                primary: true
                text: qsTr("Install")
                enabled: !Addons.busy
                onClicked: Addons.install()
            }
        }

        Text {
            width: parent.width
            wrapMode: Text.Wrap
            color: Theme.textSecondary
            font.pixelSize: Theme.fontSmall
            text: qsTr("Changes are saved at once and apply the next time the game starts. The game uses one update at a time. A mod folder holds exefs, romfs or cheats.")
        }

        Flickable {
            id: scroller
            width: parent.width
            height: parent.height - y
            clip: true
            contentHeight: rows.height
            boundsBehavior: Flickable.StopAtBounds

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

                Text {
                    width: rows.width
                    visible: Addons.count === 0
                    topPadding: Theme.padding
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontBody
                    text: Addons.status
                }

                // More than one update on: say so, with the fix one tap away
                Rectangle {
                    width: rows.width
                    visible: Addons.updateProblem.length > 0
                    height: visible ? problemColumn.implicitHeight + 2 * Theme.spacing : 0
                    radius: Theme.radius
                    color: Theme.surface
                    border.width: 2
                    border.color: Theme.danger

                    Column {
                        id: problemColumn
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.margins: Theme.spacing
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: Theme.spacing / 2

                        Text {
                            width: parent.width
                            wrapMode: Text.Wrap
                            color: Theme.danger
                            font.pixelSize: Theme.fontSmall
                            text: Addons.updateProblem
                        }
                        JinxButton {
                            primary: true
                            text: qsTr("Keep only that update on")
                            onClicked: Addons.fixUpdates()
                        }
                    }
                }

                Repeater {
                    // A count, not the list: a switch change then keeps the rows (and the focus)
                    model: Addons.count
                    delegate: Item {
                        id: addon
                        required property int index
                        readonly property var modelData: {
                            Theme.depend(Addons.revision)
                            return Addons.item(index)
                        }
                        width: rows.width
                        height: Math.max(toggle.implicitHeight, Theme.targetSize)

                        SettingRow {
                            id: toggle
                            anchors.left: parent.left
                            anchors.right: removeButton.left
                            anchors.rightMargin: Theme.spacing
                            kind: "switch"
                            checked: addon.modelData.enabled === true
                            label: addon.modelData.name || ""
                            hint: (addon.modelData.detail || "").length > 0
                                  ? (addon.modelData.kindText || "") + " · " + addon.modelData.detail
                                  : (addon.modelData.kindText || "")
                            source: addon.modelData.note || ""
                            onActiveFocusChanged: if (activeFocus) scroller.reveal(addon.y, addon.y + addon.height)
                            onActivated: Addons.setEnabled(addon.index, !addon.modelData.enabled)
                            // X: remove
                            onSecondaryActivated: Addons.remove(addon.index)
                        }
                        JinxButton {
                            id: removeButton
                            anchors.right: parent.right
                            anchors.verticalCenter: parent.verticalCenter
                            text: qsTr("Remove")
                            // Stays enabled while work runs (the backend waits), so the focus stays
                            enabled: addon.modelData.removable === true
                            onActiveFocusChanged: if (activeFocus) scroller.reveal(addon.y, addon.y + addon.height)
                            onClicked: Addons.remove(addon.index)
                        }
                    }
                }
            }
        }
    }
}
