// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick

// First-run setup: keys, firmware, games folder, then "All set". The rules (what is done, what the
// buttons do, the skip warning) are in the Setup backend; this file only draws them.
Item {
    id: root

    property var args

    Component.onCompleted: Setup.openWizard()
    Component.onDestruction: Setup.closeWizard()

    Connections {
        target: Setup
        function onFinished() {
            Navigation.pop()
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
        visible: Setup.page === 0

        ScreenHeader {
            width: parent.width
            title: qsTr("Set up JiNX")
            subtitle: qsTr("Add your own keys, firmware and games. JiNX does not include or download them.")
            onBackClicked: Navigation.pop()
        }

        SetupStep {
            width: parent.width
            title: qsTr("Keys")
            detail: Setup.keysDetail
            stepState: Setup.keysState
            offer: Setup.keysOffer
            JinxButton {
                visible: Setup.hasKeysOffer
                text: qsTr("Use these")
                primary: true
                enabled: !Setup.busy
                onClicked: {
                    // This button goes away once the keys are in: hand the focus on first
                    chooseKeys.forceActiveFocus()
                    Setup.useFoundKeys()
                }
            }
            JinxButton {
                id: chooseKeys
                text: Setup.keysState === 0 ? qsTr("Choose prod.keys") : qsTr("Replace")
                primary: Setup.keysState === 0 && !Setup.hasKeysOffer
                enabled: !Setup.busy
                onClicked: Setup.pickKeys()
            }
        }

        SetupStep {
            width: parent.width
            title: qsTr("Firmware")
            detail: Setup.firmwareDetail
            stepState: Setup.firmwareState
            offer: Setup.firmwareOffer
            JinxButton {
                visible: Setup.hasFirmwareOffer
                text: qsTr("Use these")
                primary: true
                enabled: !Setup.busy
                onClicked: {
                    fromZip.forceActiveFocus()
                    Setup.useFoundFirmware()
                }
            }
            JinxButton {
                id: fromZip
                text: qsTr("From ZIP")
                primary: Setup.firmwareState === 0 && !Setup.hasFirmwareOffer
                enabled: !Setup.busy
                onClicked: Setup.pickFirmwareZip()
            }
            JinxButton {
                text: qsTr("From folder")
                enabled: !Setup.busy
                onClicked: Setup.pickFirmwareFolder()
            }
        }

        SetupStep {
            width: parent.width
            title: qsTr("Games folder")
            detail: Setup.gamesDetail
            stepState: Setup.gamesState
            JinxButton {
                text: Setup.gamesState === 0 ? qsTr("Choose folder") : qsTr("Add another")
                primary: Setup.gamesState === 0
                enabled: !Setup.busy
                onClicked: Setup.pickGamesFolder()
            }
        }

        JinxButton {
            anchors.right: parent.right
            text: qsTr("Next")
            primary: true
            enabled: !Setup.busy
            onClicked: Setup.next()
        }
    }

    Column {
        anchors.centerIn: parent
        spacing: Theme.spacing * 1.5
        visible: Setup.page === 1

        Text {
            anchors.horizontalCenter: parent.horizontalCenter
            text: qsTr("All set")
            color: Theme.textPrimary
            font.pixelSize: Theme.fontTitle
            font.bold: true
        }
        Text {
            anchors.horizontalCenter: parent.horizontalCenter
            width: Math.min(root.width * 0.8, Theme.dialogWidth * 1.5)
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            text: qsTr("You can change keys, firmware and game folders later.")
            color: Theme.textSecondary
            font.pixelSize: Theme.fontBody
        }
        Row {
            anchors.horizontalCenter: parent.horizontalCenter
            spacing: Theme.spacing
            JinxButton {
                text: qsTr("Back")
                onClicked: Setup.back()
            }
            JinxButton {
                text: qsTr("Get started")
                primary: true
                onClicked: Setup.finish()
            }
        }
    }
}
