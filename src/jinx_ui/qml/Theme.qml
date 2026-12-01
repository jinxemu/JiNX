// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

pragma Singleton
import QtQuick

// Every color, size and font of the front end lives here. Screens use these tokens only.
QtObject {
    // Set by Main.qml from the window height (the design height is 800 px)
    property real scale: 1.0

    // Colors
    readonly property color background: "#14171f"
    readonly property color surface: "#232838"
    readonly property color surfaceRaised: "#2e3448"
    readonly property color surfacePressed: "#3a4260"
    readonly property color accent: "#3d7bff"
    readonly property color accentPressed: "#2c5fd0"
    readonly property color textPrimary: "#f2f4fa"
    readonly property color textSecondary: "#a2a9bd"
    readonly property color textOnAccent: "#ffffff"
    readonly property color danger: "#ff5d5d"
    readonly property color focus: "#ffd23f"
    readonly property color scrim: "#b0000000"

    // Sizes (already multiplied by scale)
    readonly property int targetSize: Math.round(64 * scale)   // minimum touch target height
    readonly property int spacing: Math.round(16 * scale)
    readonly property int padding: Math.round(24 * scale)
    readonly property int radius: Math.round(12 * scale)
    readonly property int ringWidth: Math.max(3, Math.round(4 * scale))
    readonly property int ringGap: Math.round(4 * scale)
    readonly property int dialogWidth: Math.round(640 * scale)

    // Fonts
    readonly property int fontTitle: Math.round(40 * scale)
    readonly property int fontHeading: Math.round(30 * scale)
    readonly property int fontBody: Math.round(22 * scale)
    readonly property int fontSmall: Math.round(18 * scale)

    // Animation
    readonly property int animationMs: 120

    // Makes a binding depend on the values it is given. A bare read such as `Addons.revision` on
    // its own line is dropped by the QML compiler (qmlcachegen) as unused, and the binding then
    // never runs again when that value changes; a call with the values as arguments is kept.
    function depend(a, b, c) {
        return true
    }
}
