// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick

// Drop into any focusable item: `FocusRing {}`. Shown for controller / keyboard use only.
Rectangle {
    property Item target: parent

    anchors.fill: parent
    anchors.margins: -Theme.ringGap
    radius: Theme.radius + Theme.ringGap
    color: "transparent"
    border.width: Theme.ringWidth
    border.color: Theme.focus
    visible: Shell.focusVisible && target.activeFocus
    z: 100
}
