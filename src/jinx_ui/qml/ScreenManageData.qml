// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick

// Manage Data: the game folders and a rescan of them, then the keys and firmware rows: install
// keys, install firmware, remove firmware.
// Same backend and same safety questions as the setup wizard. Updates and DLC: the Addons backend.
Item {
    id: root

    property var args
    readonly property bool hasFolder: {
        Theme.depend(GameFolders.count)
        return GameFolders.hasGamesFolder()
    }

    Component.onCompleted: Setup.refresh()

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
            title: qsTr("Manage Data")
            subtitle: qsTr("Keys and firmware come from your own console.")
            onBackClicked: Navigation.pop()
        }

        SetupStep {
            width: parent.width
            title: qsTr("Games")
            detail: !root.hasFolder ? qsTr("Choose the folder that holds your games.")
                                    : Library.loaded ? qsTr("%n game(s) in the library.", "", Library.total)
                                                     : qsTr("Looking for games...")
            stepState: root.hasFolder ? 1 : 0
            JinxButton {
                text: qsTr("Game folders")
                onClicked: Navigation.push("ScreenGameFolders")
            }
            JinxButton {
                visible: root.hasFolder
                enabled: !Library.scanning
                text: Library.scanning ? qsTr("Scanning...") : qsTr("Rescan")
                onClicked: Library.refresh()
            }
        }

        SetupStep {
            width: parent.width
            title: qsTr("Keys")
            detail: Setup.keysDetail
            stepState: Setup.keysState
            JinxButton {
                text: qsTr("Install keys")
                enabled: !Setup.busy
                onClicked: Setup.pickKeys()
            }
        }

        SetupStep {
            width: parent.width
            title: qsTr("Firmware")
            detail: Setup.firmwareDetail
            stepState: Setup.firmwareState
            JinxButton {
                text: qsTr("From ZIP")
                enabled: !Setup.busy
                onClicked: Setup.pickFirmwareZip()
            }
            JinxButton {
                text: qsTr("From folder")
                enabled: !Setup.busy
                onClicked: Setup.pickFirmwareFolder()
            }
            JinxButton {
                text: qsTr("Remove")
                enabled: !Setup.busy && Setup.firmwareState > 0
                onClicked: Setup.removeFirmware()
            }
        }

        SettingRow {
            width: parent.width
            kind: "link"
            label: qsTr("Install updates and DLC")
            hint: qsTr("NSP files of any game, several at once, into JiNX's storage. Each game's Add-ons switch them on and off.")
            onActivated: if (!Setup.busy) Addons.installContentAnyGame()
        }

        SetupStep {
            width: parent.width
            title: qsTr("Profiles and user data")
            detail: qsTr("Profiles and their saves. User data is every JiNX setting; an import backs the current settings up first.")
            stepState: 1
            JinxButton {
                text: qsTr("Profiles")
                onClicked: Navigation.push("ScreenProfiles")
            }
            JinxButton {
                text: qsTr("Export user data")
                enabled: !Saves.busy
                onClicked: Saves.exportUserData()
            }
            JinxButton {
                text: qsTr("Import user data")
                enabled: !Saves.busy
                onClicked: Saves.importUserData()
            }
        }
    }
}
