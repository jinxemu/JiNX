// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Window

Window {
    id: window

    title: "JiNX"
    // Hidden while a game runs: the game owns the screen and the controllers. The in-game menu
    // shows it again over the paused game (gamescope shows the window mapped last).
    visible: !GameLauncher.running || InGameMenu.open
    width: 1280
    height: 800
    // Gamescope shows one full-screen window
    visibility: Shell.windowed ? Window.Windowed : Window.FullScreen
    color: Theme.background

    Binding {
        target: Theme
        property: "scale"
        value: Math.max(0.6, window.height / 800)
    }

    // A push keeps the screen below visible until the new top screen is loaded and has been
    // painted, so a screen change never shows the bare window color for a frame. The new screen
    // covers the old one (every screen paints its own background). Everything here keys on
    // Navigation.revision, which changes together with the stack, so no binding flips in between.
    property int paintedRevision: -1
    property int frameRevision: -1
    property int frameCount: 0

    onFrameSwapped: {
        const revision = Navigation.revision
        if (paintedRevision === revision && (!Navigation.frameLog || frameCount > 3)) {
            return
        }
        if (frameRevision !== revision) {
            frameRevision = revision
            frameCount = 0
        }
        const top = screens.itemAt(Navigation.depth - 1)
        if (!top || top.status !== Loader.Ready) {
            Navigation.logFrame("frame, top screen not ready")
            return
        }
        frameCount++
        Navigation.logFrame("frame " + frameCount + " with the top screen ready")
        // Two frames: the first one swapped may have been synced before the new screen existed
        if (frameCount >= 2) {
            paintedRevision = revision
        }
    }

    Item {
        anchors.fill: parent
        focus: true

        // One loader per stack entry (a row of the Navigation model). A push or pop adds or removes
        // one loader; the screens below keep their state. Only the top one takes input.
        Repeater {
            id: screens
            model: Navigation
            delegate: Loader {
                id: entry
                required property int index
                required property string screen
                required property var args
                readonly property bool isTop: index === Navigation.depth - 1

                anchors.fill: parent
                visible: isTop || (Navigation.lastPush && index === Navigation.depth - 2
                                   && window.paintedRevision !== Navigation.revision)
                enabled: isTop
                source: screen + ".qml"
                onLoaded: {
                    item.args = entry.args
                }
                onStatusChanged: Navigation.logFrame(screen + " loader status " + status)
                Component.onCompleted: Navigation.logFrame(screen + " loader created")
                Component.onDestruction: Navigation.logFrame(screen + " loader destroyed")
            }
        }

        DialogHost {
            anchors.fill: parent
        }
    }

    onVisibleChanged: if (visible) requestActivate()

    Component.onCompleted: Shell.attachWindow(window)

    // JINX_UI_FRAME_LOG=2: load-check the screen files, push and pop screens over the Library
    // a few times, then quit (frame log only)
    Timer {
        running: Navigation.frameLogCycle
        interval: 700
        repeat: true
        property int step: 0
        readonly property var checked: ["ScreenLibrary", "GameDetailCard", "ButtonBadge", "JinxButton",
                                        "GameCard", "GameRow", "ScreenManageData", "ScreenGameProperties",
                                        "ScreenSettings", "DialogHost", "ScreenFilePicker"]
        readonly property var cycleScreens: ["ScreenGameProperties", "ScreenManageData"]
        onTriggered: {
            step++
            if (step === 1) {
                for (const name of checked) {
                    const component = Qt.createComponent(name + ".qml")
                    Navigation.logFrame("load check " + name + ": "
                                        + (component.status === Component.Ready ? "ok" : component.errorString()))
                }
                Navigation.popToRoot()
            } else if (step > 9) {
                Shell.quit()
            } else if (step % 2 === 0) {
                Navigation.push(cycleScreens[(step / 2) % 2], {titleId: ""})
            } else {
                Navigation.pop()
            }
        }
    }
}
