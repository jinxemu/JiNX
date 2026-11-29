// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick

// The controller button that does an action, as printed on the pad in use: a ring with a letter
// (A, B, X, Y) or a PlayStation shape (cross, circle, square, triangle). The label comes from
// Shell.buttonLabels; drawn in the theme, no image files.
// Usage: ButtonBadge { label: Shell.buttonLabels.accept }
Item {
    id: badge

    property string label
    property color color: Theme.textPrimary
    readonly property bool letter: label.length === 1
    readonly property real stroke: Math.max(2, Math.round(Theme.ringWidth / 2))

    implicitWidth: Math.round(Theme.fontBody * 1.35)
    implicitHeight: implicitWidth

    Rectangle {
        anchors.fill: parent
        radius: width / 2
        color: "transparent"
        border.width: badge.stroke
        border.color: badge.color
    }

    Text {
        anchors.centerIn: parent
        visible: badge.letter
        text: badge.label
        color: badge.color
        font.pixelSize: Theme.fontSmall
        font.bold: true
    }

    // PlayStation shapes
    Repeater {
        model: badge.label === "cross" ? [45, -45] : []
        delegate: Rectangle {
            required property int modelData
            anchors.centerIn: parent
            width: badge.width * 0.5
            height: badge.stroke
            rotation: modelData
            color: badge.color
        }
    }
    Rectangle {
        anchors.centerIn: parent
        visible: badge.label === "circle" || badge.label === "square"
        width: badge.width * (badge.label === "circle" ? 0.48 : 0.42)
        height: width
        radius: badge.label === "circle" ? width / 2 : 0
        color: "transparent"
        border.width: badge.stroke
        border.color: badge.color
    }
    Canvas {
        id: triangle
        anchors.fill: parent
        visible: badge.label === "triangle"
        onPaint: {
            const ctx = getContext("2d")
            ctx.reset()
            const s = width * 0.25
            const cx = width / 2
            const cy = height / 2 + s * 0.15
            ctx.strokeStyle = badge.color
            ctx.lineWidth = badge.stroke
            ctx.lineJoin = "round"
            ctx.beginPath()
            ctx.moveTo(cx, cy - s)
            ctx.lineTo(cx + s * 1.1, cy + s * 0.75)
            ctx.lineTo(cx - s * 1.1, cy + s * 0.75)
            ctx.closePath()
            ctx.stroke()
        }
        Connections {
            target: badge
            function onColorChanged() { triangle.requestPaint() }
            function onLabelChanged() { triangle.requestPaint() }
        }
    }
}
