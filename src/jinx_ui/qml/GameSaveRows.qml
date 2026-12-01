// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick

// The Save data rows of Game Settings: which profile, export, import, choose, delete. The Saves backend
// asks first, makes the backups and does the file work; this only draws and passes the profile.
Column {
    id: saveRows

    property string titleId
    property string gameTitle
    // The Flickable these rows scroll in (it has reveal(top, bottom))
    property var scroller
    // Empty = the profile games use now
    property string userUuid: ""
    property int chooseId: 0
    readonly property var save: {
        Theme.depend(Saves.revision, Profiles.revision)
        return titleId.length > 0 ? Saves.gameState(titleId, userUuid) : ({})
    }

    spacing: Theme.spacing / 2

    Component.onCompleted: Profiles.refresh()

    function reveal(item) {
        if (item.activeFocus && scroller) {
            const p = item.mapToItem(scroller.contentItem, 0, 0)
            scroller.reveal(p.y, p.y + item.height)
        }
    }

    Connections {
        target: Dialogs
        function onEdited(id, value) {
            if (id !== saveRows.chooseId) {
                return
            }
            saveRows.chooseId = 0
            if (value !== undefined && value !== null && value >= 0 && value < Profiles.users.length) {
                saveRows.userUuid = Profiles.users[value].uuid
            }
        }
    }

    SettingRow {
        width: saveRows.width
        kind: "header"
        label: qsTr("Save data")
        hint: saveRows.save.profiles === true ? "" : qsTr("No profile yet: JiNX makes one when a game starts.")
    }
    SettingRow {
        id: profileRow
        width: saveRows.width
        visible: saveRows.save.profiles === true
        kind: "link"
        label: qsTr("Profile")
        hint: qsTr("Whose save the rows below are about.")
        valueText: saveRows.save.userName ? saveRows.save.userName : ""
        onActiveFocusChanged: saveRows.reveal(profileRow)
        onActivated: {
            Profiles.refresh()
            const names = []
            let current = -1
            for (let i = 0; i < Profiles.users.length; ++i) {
                names.push(Profiles.users[i].name)
                if (Profiles.users[i].uuid === saveRows.save.uuid) current = i
            }
            saveRows.chooseId = Dialogs.askChoice(qsTr("Save data of"), names, current)
        }
    }
    SettingRow {
        id: exportRow
        width: saveRows.width
        visible: saveRows.save.profiles === true
        kind: "link"
        label: qsTr("Export save")
        hint: qsTr("To a ZIP, for a backup or another device.")
        valueText: saveRows.save.size ? saveRows.save.size : ""
        onActiveFocusChanged: saveRows.reveal(exportRow)
        onActivated: Saves.exportGame(saveRows.titleId, saveRows.save.uuid, saveRows.gameTitle)
    }
    SettingRow {
        id: importRow
        width: saveRows.width
        visible: saveRows.save.profiles === true
        kind: "link"
        label: qsTr("Import save")
        hint: qsTr("From a ZIP. The current save is backed up first.")
        onActiveFocusChanged: saveRows.reveal(importRow)
        onActivated: Saves.importGame(saveRows.titleId, saveRows.save.uuid, saveRows.gameTitle)
    }
    SettingRow {
        id: chooseRow
        width: saveRows.width
        visible: saveRows.save.profiles === true
        kind: "link"
        label: qsTr("Choose save…")
        hint: qsTr("Every copy JiNX finds on this device: other places, other profiles, backups.")
        onActiveFocusChanged: saveRows.reveal(chooseRow)
        onActivated: Saves.chooseSave(saveRows.titleId, saveRows.save.uuid, saveRows.gameTitle)
    }
    SettingRow {
        id: deleteRow
        width: saveRows.width
        visible: saveRows.save.profiles === true
        kind: "link"
        label: qsTr("Delete save data")
        hint: qsTr("Check which copies go. Saves are backed up to a ZIP first.")
        onActiveFocusChanged: saveRows.reveal(deleteRow)
        onActivated: Saves.deleteGame(saveRows.titleId, saveRows.save.uuid, saveRows.gameTitle)
    }
}
