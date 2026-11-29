// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick

// Only reachable with `--demo`. Exercises the navigation stack, dialogs, progress and text field.
Item {
    property var args

    Connections {
        target: Dialogs
        function onAnswered(id, accepted) {
            result.text = qsTr("Dialog %1 answered: %2").arg(id).arg(accepted ? "yes" : "no")
        }
        function onProgressCancelled() {
            Dialogs.endProgress()
            result.text = qsTr("Progress cancelled")
        }
    }

    Column {
        anchors.centerIn: parent
        spacing: Theme.spacing

        Text {
            text: qsTr("Shell test")
            color: Theme.textPrimary
            font.pixelSize: Theme.fontHeading
        }
        Text {
            id: result
            text: qsTr("Pick an action")
            color: Theme.textSecondary
            font.pixelSize: Theme.fontBody
        }
        Row {
            spacing: Theme.spacing
            JinxButton {
                text: qsTr("Message")
                onClicked: Dialogs.showMessage(qsTr("Message"), qsTr("This is a message dialog."))
            }
            JinxButton {
                text: qsTr("Confirm")
                onClicked: Dialogs.askConfirm(qsTr("Confirm"), qsTr("Do you want to continue?"))
            }
            JinxButton {
                text: qsTr("Progress")
                onClicked: {
                    Dialogs.beginProgress(qsTr("Working"), qsTr("Doing nothing, slowly."), true)
                    ticker.value = 0
                    ticker.start()
                }
            }
        }
        JinxTextField {
            placeholder: qsTr("Tap to type")
            onAccepted: result.text = qsTr("Text accepted")
        }
        JinxButton {
            text: qsTr("Back")
            onClicked: Navigation.pop()
        }
    }

    // Demo only: stands in for a backend task that reports progress
    Timer {
        id: ticker
        property real value
        interval: 100
        repeat: true
        onTriggered: {
            value += 0.04
            if (!Dialogs.progressActive) {
                stop()
            } else if (value >= 1) {
                stop()
                Dialogs.endProgress()
            } else {
                Dialogs.updateProgress(value)
            }
        }
    }
}
