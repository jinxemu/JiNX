// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick

// One profile: picture, name, ID, its saves, delete. Every change is written at once by the
// Profiles and Saves backends (they ask first), so Back has nothing left to save.
Item {
    id: root

    property var args
    readonly property string uuid: args && args.uuid ? args.uuid : ""
    readonly property var profile: {
        Theme.depend(Profiles.revision)
        return uuid.length > 0 ? Profiles.user(uuid) : ({})
    }
    readonly property bool exists: profile.uuid !== undefined
    readonly property bool editable: profile.editable === true

    // The profile was deleted: nothing left to show
    onExistsChanged: if (!exists && uuid.length > 0 && visible) Navigation.pop()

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
            title: root.profile.name ? root.profile.name : ""
            subtitle: root.profile.current === true ? qsTr("Games use this profile") : ""
            onBackClicked: Navigation.pop()
        }

        Row {
            width: parent.width
            spacing: Theme.padding

            ProfileAvatar {
                width: Theme.targetSize * 3
                height: width
                source: root.profile.avatar ? root.profile.avatar : ""
                name: root.profile.name ? root.profile.name : ""
            }

            Column {
                width: parent.width - Theme.targetSize * 3 - Theme.padding
                spacing: Theme.spacing

                Text {
                    width: parent.width
                    wrapMode: Text.Wrap
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontSmall
                    text: root.editable
                          ? qsTr("Picture")
                          : qsTr("Name and picture follow the Steam account %1.").arg(root.profile.steamName)
                }
                Row {
                    visible: root.editable
                    spacing: Theme.spacing

                    JinxButton {
                        text: qsTr("From a file")
                        focus: true
                        onClicked: Profiles.pickPicture(root.uuid)
                    }
                    JinxButton {
                        text: qsTr("Firmware pictures")
                        onClicked: Navigation.push("ScreenAvatarPicker", {uuid: root.uuid})
                    }
                    JinxButton {
                        text: qsTr("Default")
                        onClicked: Profiles.resetPicture(root.uuid)
                    }
                }
            }
        }

        Flickable {
            id: scroller
            width: parent.width
            height: parent.height - y
            clip: true
            contentHeight: rows.height
            boundsBehavior: Flickable.StopAtBounds

            function reveal(top, bottom) {
                if (top < contentY) {
                    contentY = top
                } else if (bottom > contentY + height) {
                    contentY = Math.min(bottom - height, contentHeight - height)
                }
            }

            Column {
                id: rows
                width: scroller.width
                spacing: Theme.spacing / 2

                SettingRow {
                    width: rows.width
                    kind: "link"
                    label: qsTr("Name")
                    hint: root.editable ? qsTr("Tap to change it.") : qsTr("Set by Steam.")
                    valueText: root.profile.name ? root.profile.name : ""
                    focus: !root.editable
                    onActiveFocusChanged: if (activeFocus) scroller.reveal(y, y + height)
                    onActivated: Profiles.rename(root.uuid)
                }
                SettingRow {
                    width: rows.width
                    visible: root.profile.current !== true
                    kind: "link"
                    label: qsTr("Use this profile")
                    hint: qsTr("Games play as this profile.")
                    onActiveFocusChanged: if (activeFocus) scroller.reveal(y, y + height)
                    onActivated: Profiles.select(root.uuid)
                }
                SettingRow {
                    width: rows.width
                    kind: "link"
                    label: qsTr("Profile ID")
                    hint: qsTr("The save folder name. Type it when adding a profile to reach these saves again.")
                    valueText: root.uuid
                    onActiveFocusChanged: if (activeFocus) scroller.reveal(y, y + height)
                    onActivated: Dialogs.showMessage(qsTr("Profile ID"), root.uuid)
                }

                SettingRow {
                    width: rows.width
                    kind: "header"
                    label: qsTr("Saves")
                    hint: root.profile.saves ? root.profile.saves : ""
                }
                SettingRow {
                    width: rows.width
                    kind: "link"
                    label: qsTr("Export all saves")
                    hint: qsTr("One ZIP with a folder per game.")
                    onActiveFocusChanged: if (activeFocus) scroller.reveal(y, y + height)
                    onActivated: Saves.exportProfile(root.uuid)
                }
                SettingRow {
                    width: rows.width
                    kind: "link"
                    label: qsTr("Import saves")
                    hint: qsTr("From a ZIP of saves. Saves that are replaced are backed up first.")
                    onActiveFocusChanged: if (activeFocus) scroller.reveal(y, y + height)
                    onActivated: Saves.importProfile(root.uuid)
                }

                SettingRow {
                    width: rows.width
                    kind: "header"
                    label: qsTr("Profile")
                }
                SettingRow {
                    width: rows.width
                    kind: "link"
                    label: qsTr("Delete profile")
                    hint: qsTr("Asks first. The saves stay on the disk.")
                    onActiveFocusChanged: if (activeFocus) scroller.reveal(y, y + height)
                    onActivated: Profiles.remove(root.uuid)
                }
            }
        }
    }
}
