// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick

// One row of a settings list: a section header, or a tappable row with a label, a hint and the
// value (a switch, text, or a chevron for a screen). The rows come from the SettingsModel. Per
// game, `source` says where the value comes from; X (or Menu) fires secondaryActivated.
FocusScope {
    id: row

    property string kind
    property string label
    property string hint
    property string valueText
    property bool checked: false
    // Where the setting lives (search results only)
    property string location
    // Per game: "Set for this game", "JiNX default for this game", or empty for global
    property string source
    signal activated
    signal secondaryActivated

    readonly property bool isHeader: kind === "header"

    activeFocusOnTab: !isHeader
    implicitHeight: isHeader ? Math.round(Theme.targetSize * 0.9) + (hint.length > 0 ? Math.round(Theme.targetSize * 0.7) : 0)
                             : Math.max(Theme.targetSize, texts.implicitHeight + Theme.spacing)

    Column {
        anchors.left: parent.left
        anchors.leftMargin: Theme.spacing
        anchors.right: parent.right
        anchors.rightMargin: Theme.spacing
        anchors.bottom: parent.bottom
        anchors.bottomMargin: Theme.spacing / 2
        visible: row.isHeader

        Text {
            width: parent.width
            text: row.label
            color: Theme.accent
            font.pixelSize: Theme.fontBody
            font.bold: true
        }
        Text {
            width: parent.width
            visible: row.hint.length > 0
            text: row.hint
            color: Theme.textSecondary
            font.pixelSize: Theme.fontSmall
            wrapMode: Text.Wrap
        }
    }

    Rectangle {
        anchors.fill: parent
        visible: !row.isHeader
        radius: Theme.radius
        color: mouse.pressed ? Theme.surfacePressed : Theme.surface
    }

    Column {
        id: texts
        visible: !row.isHeader
        anchors.left: parent.left
        anchors.leftMargin: Theme.padding
        anchors.right: valueArea.left
        anchors.rightMargin: Theme.spacing
        anchors.verticalCenter: parent.verticalCenter

        Text {
            width: parent.width
            visible: row.location.length > 0
            text: row.location
            color: Theme.accent
            font.pixelSize: Theme.fontSmall
            elide: Text.ElideRight
        }
        Text {
            width: parent.width
            text: row.label
            color: Theme.textPrimary
            font.pixelSize: Theme.fontBody
            wrapMode: Text.Wrap
            maximumLineCount: 2
            elide: Text.ElideRight
        }
        Text {
            width: parent.width
            visible: row.hint.length > 0
            text: row.hint
            color: Theme.textSecondary
            font.pixelSize: Theme.fontSmall
            wrapMode: Text.Wrap
            maximumLineCount: 2
            elide: Text.ElideRight
        }
        Text {
            width: parent.width
            visible: row.source.length > 0
            text: row.source
            color: Theme.accent
            font.pixelSize: Theme.fontSmall
            elide: Text.ElideRight
        }
    }

    Item {
        id: valueArea
        visible: !row.isHeader
        anchors.right: parent.right
        anchors.rightMargin: Theme.padding
        anchors.verticalCenter: parent.verticalCenter
        width: row.kind === "switch" ? track.width : Math.min(valueLabel.implicitWidth + chevron.width + Theme.spacing, row.width * 0.4)
        height: Theme.targetSize

        // Switch
        Rectangle {
            id: track
            visible: row.kind === "switch"
            anchors.verticalCenter: parent.verticalCenter
            anchors.right: parent.right
            width: Math.round(64 * Theme.scale)
            height: Math.round(34 * Theme.scale)
            radius: height / 2
            color: row.checked ? Theme.accent : Theme.surfacePressed

            Rectangle {
                width: parent.height - Math.round(8 * Theme.scale)
                height: width
                radius: width / 2
                anchors.verticalCenter: parent.verticalCenter
                x: row.checked ? parent.width - width - Math.round(4 * Theme.scale) : Math.round(4 * Theme.scale)
                color: Theme.textPrimary
                Behavior on x { NumberAnimation { duration: Theme.animationMs } }
            }
        }

        // Value and chevron
        Text {
            id: valueLabel
            visible: row.kind !== "switch"
            anchors.verticalCenter: parent.verticalCenter
            anchors.right: chevron.left
            anchors.rightMargin: Theme.spacing
            width: Math.min(implicitWidth, valueArea.width - chevron.width - Theme.spacing)
            horizontalAlignment: Text.AlignRight
            text: row.valueText
            color: Theme.textSecondary
            font.pixelSize: Theme.fontBody
            elide: Text.ElideMiddle
        }
        Text {
            id: chevron
            visible: row.kind !== "switch"
            anchors.verticalCenter: parent.verticalCenter
            anchors.right: parent.right
            text: ">"
            color: Theme.textSecondary
            font.pixelSize: Theme.fontBody
        }
    }

    MouseArea {
        id: mouse
        anchors.fill: parent
        enabled: !row.isHeader
        onClicked: {
            row.forceActiveFocus()
            row.activated()
        }
    }

    Keys.onPressed: event => {
        if (!row.isHeader && (event.key === Qt.Key_Select || event.key === Qt.Key_Return
                || event.key === Qt.Key_Enter || event.key === Qt.Key_Space)) {
            row.activated()
            event.accepted = true
        } else if (!row.isHeader && event.key === Qt.Key_Menu) {
            row.secondaryActivated()
            event.accepted = true
        }
    }

    FocusRing {
        visible: !row.isHeader && Shell.focusVisible && row.activeFocus
    }
}
