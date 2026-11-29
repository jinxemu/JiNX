// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick

// Profiles (spec 2.9): the Switch users, the one games use, add / edit / delete. What may change
// and every file write live in the Profiles backend, which also says what Steam decides.
Item {
    id: root

    property var args

    Component.onCompleted: Profiles.refresh()
    onVisibleChanged: if (visible) Profiles.refresh()

    Connections {
        target: Profiles
        function onAdded(uuid) {
            Navigation.push("ScreenProfileEdit", {uuid: uuid})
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
            id: header
            width: parent.width
            title: qsTr("Profiles")
            subtitle: qsTr("Each profile has its own saves.")
            onBackClicked: Navigation.pop()

            JinxButton {
                primary: true
                text: qsTr("Add profile")
                enabled: Profiles.canAdd
                onClicked: Profiles.add()
            }
        }

        Text {
            id: note
            width: parent.width
            visible: text.length > 0
            text: Profiles.steamNote.length > 0 ? Profiles.steamNote
                                                : qsTr("Tap a profile to play as it.")
            color: Profiles.steamNote.length > 0 ? Theme.accent : Theme.textSecondary
            font.pixelSize: Theme.fontSmall
            wrapMode: Text.Wrap
        }
        Text {
            id: limit
            width: parent.width
            visible: !Profiles.canAdd && Profiles.addHint.length > 0
            text: Profiles.addHint
            color: Theme.textSecondary
            font.pixelSize: Theme.fontSmall
            wrapMode: Text.Wrap
        }

        ListView {
            id: list
            width: parent.width
            height: parent.height - y
            clip: true
            model: Profiles.users
            spacing: Theme.spacing
            cacheBuffer: Theme.targetSize * 200
            boundsBehavior: Flickable.StopAtBounds

            delegate: Rectangle {
                id: card
                required property int index
                required property var modelData

                width: list.width
                height: Theme.targetSize * 2
                radius: Theme.radius
                color: tap.pressed ? Theme.surfacePressed : Theme.surface
                border.width: card.modelData.current ? Theme.ringWidth / 2 : 0
                border.color: Theme.accent

                function reveal() {
                    list.positionViewAtIndex(index, ListView.Contain)
                }

                MouseArea {
                    id: tap
                    anchors.fill: parent
                    onClicked: Profiles.select(card.modelData.uuid)
                }

                ProfileAvatar {
                    id: picture
                    anchors.left: parent.left
                    anchors.leftMargin: Theme.spacing
                    anchors.verticalCenter: parent.verticalCenter
                    width: card.height - 2 * Theme.spacing
                    height: width
                    source: card.modelData.avatar
                    name: card.modelData.name
                }

                Column {
                    anchors.left: picture.right
                    anchors.leftMargin: Theme.padding
                    anchors.right: buttons.left
                    anchors.rightMargin: Theme.spacing
                    anchors.verticalCenter: parent.verticalCenter

                    Text {
                        width: parent.width
                        text: (card.modelData.current ? "✓ " : "") + card.modelData.name
                        color: Theme.textPrimary
                        font.pixelSize: Theme.fontBody
                        font.bold: card.modelData.current
                        elide: Text.ElideRight
                    }
                    Text {
                        width: parent.width
                        text: {
                            const parts = []
                            if (card.modelData.current) parts.push(qsTr("Games use this profile"))
                            if (card.modelData.steamName.length > 0) parts.push(qsTr("Steam: %1").arg(card.modelData.steamName))
                            parts.push(card.modelData.saves)
                            return parts.join("  ·  ")
                        }
                        color: card.modelData.current ? Theme.accent : Theme.textSecondary
                        font.pixelSize: Theme.fontSmall
                        elide: Text.ElideRight
                    }
                    Text {
                        width: parent.width
                        text: card.modelData.uuid
                        color: Theme.textSecondary
                        font.pixelSize: Theme.fontSmall
                        elide: Text.ElideMiddle
                    }
                }

                Row {
                    id: buttons
                    anchors.right: parent.right
                    anchors.rightMargin: Theme.spacing
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: Theme.spacing

                    JinxButton {
                        visible: !card.modelData.current
                        text: qsTr("Use")
                        onActiveFocusChanged: if (activeFocus) card.reveal()
                        onClicked: Profiles.select(card.modelData.uuid)
                    }
                    JinxButton {
                        text: qsTr("Edit")
                        focus: card.index === 0
                        onActiveFocusChanged: if (activeFocus) card.reveal()
                        onClicked: Navigation.push("ScreenProfileEdit", {uuid: card.modelData.uuid})
                    }
                }
            }

            Text {
                x: (list.width - width) / 2
                y: list.height / 3
                width: list.width * 0.8
                visible: list.count === 0
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                text: qsTr("No profiles yet. JiNX makes one when a game starts the first time.")
                color: Theme.textSecondary
                font.pixelSize: Theme.fontBody
            }
        }
    }
}
