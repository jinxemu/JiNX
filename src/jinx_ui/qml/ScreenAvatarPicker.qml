// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick

// The firmware's profile pictures. Tapping one sets it and goes back.
Item {
    id: root

    property var args
    readonly property string uuid: args && args.uuid ? args.uuid : ""

    Component.onCompleted: Profiles.loadFirmwareAvatars()

    function choose(index) {
        Profiles.setFirmwareAvatar(root.uuid, index)
        Navigation.pop()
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
            title: qsTr("Firmware pictures")
            subtitle: qsTr("From the Switch firmware you installed.")
            onBackClicked: Navigation.pop()
        }

        Text {
            width: parent.width
            visible: text.length > 0
            text: Profiles.avatarsLoading ? qsTr("Reading the firmware...") : Profiles.avatarsError
            color: Profiles.avatarsLoading ? Theme.textSecondary : Theme.danger
            font.pixelSize: Theme.fontBody
            wrapMode: Text.Wrap
        }

        GridView {
            id: grid
            width: parent.width
            height: parent.height - y
            clip: true
            model: Profiles.firmwareAvatarCount
            cellWidth: Math.floor(width / Math.max(1, Math.floor(width / (Theme.targetSize * 2.5))))
            cellHeight: cellWidth
            cacheBuffer: Theme.targetSize * 400
            boundsBehavior: Flickable.StopAtBounds

            delegate: FocusScope {
                id: cell
                required property int index
                width: grid.cellWidth
                height: grid.cellHeight
                activeFocusOnTab: true
                focus: index === 0
                onActiveFocusChanged: if (activeFocus) grid.positionViewAtIndex(index, GridView.Contain)

                Rectangle {
                    anchors.fill: parent
                    anchors.margins: Theme.spacing / 2
                    radius: Theme.radius
                    color: Theme.surface
                    clip: true

                    Image {
                        anchors.fill: parent
                        anchors.margins: Theme.spacing / 2
                        source: "image://profileavatar/firmware/" + cell.index
                        asynchronous: true
                        fillMode: Image.PreserveAspectFit
                        sourceSize.width: 256
                        sourceSize.height: 256
                    }
                }
                FocusRing {}

                MouseArea {
                    anchors.fill: parent
                    onClicked: root.choose(cell.index)
                }
                Keys.onPressed: event => {
                    if (event.key === Qt.Key_Select || event.key === Qt.Key_Return
                            || event.key === Qt.Key_Enter || event.key === Qt.Key_Space) {
                        root.choose(cell.index)
                        event.accepted = true
                    }
                }
            }
        }
    }
}
