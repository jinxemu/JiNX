// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick

// Top bar of a screen: a Back button, the title, and room on the right for actions.
// Usage: ScreenHeader { title: qsTr("Game folders"); onBackClicked: Navigation.pop() }
Item {
    id: header

    property string title
    property string subtitle
    property string backText: qsTr("Back")
    signal backClicked
    default property alias actions: actionRow.data

    implicitHeight: Theme.targetSize

    JinxButton {
        id: back
        text: header.backText
        onClicked: header.backClicked()
    }

    Column {
        anchors.left: back.right
        anchors.leftMargin: Theme.padding
        anchors.right: actionRow.left
        anchors.rightMargin: Theme.padding
        anchors.verticalCenter: parent.verticalCenter

        Text {
            width: parent.width
            text: header.title
            color: Theme.textPrimary
            font.pixelSize: Theme.fontHeading
            elide: Text.ElideRight
        }
        Text {
            width: parent.width
            visible: header.subtitle.length > 0
            text: header.subtitle
            color: Theme.textSecondary
            font.pixelSize: Theme.fontSmall
            elide: Text.ElideMiddle
        }
    }

    Row {
        id: actionRow
        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        spacing: Theme.spacing
    }
}
