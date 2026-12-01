// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick

// Game Settings (the file keeps its old name, ScreenGameProperties): Start, the game's own
// settings, add-ons, controllers, play time, shader cache, and what is known
// about the game (Info). Every file operation and what the rows say come from GameProperties and
// the Library; this file asks first and draws. Add-ons and save data are added here later.
Item {
    id: root

    property var args
    readonly property string titleId: args && args.titleId ? args.titleId : ""
    // Read again when the screen comes back (a settings screen may have changed the file)
    property int revision: 0
    readonly property var info: {
        // a moved game has its new file after the rescan
        Theme.depend(revision, Library.count, Library.scanning)
        return titleId.length > 0 ? Library.detail(titleId) : ({})
    }
    readonly property var props: {
        Theme.depend(revision, GameProperties.revision)
        return titleId.length > 0 ? GameProperties.state(titleId) : ({})
    }
    property int clearId: 0
    property int resetPlayId: 0
    property int resetSettingsId: 0
    property int removeGameId: 0

    onVisibleChanged: if (visible) revision++

    LaunchFlow {
        id: launchFlow
        askConfig: true
    }

    Connections {
        target: Dialogs
        function onAnswered(id, accepted) {
            if (id === root.clearId) {
                root.clearId = 0
                if (accepted) GameProperties.clearShaderCache(root.titleId)
            } else if (id === root.resetPlayId) {
                root.resetPlayId = 0
                if (accepted) GameProperties.resetPlayTime(root.titleId)
            } else if (id === root.resetSettingsId) {
                root.resetSettingsId = 0
                if (accepted) GameProperties.resetSettings(root.titleId)
            } else if (id === root.removeGameId) {
                root.removeGameId = 0
                if (accepted) {
                    Library.removeGame(root.titleId)
                    Navigation.pop()
                }
            }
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

        ScreenHeader {
            width: parent.width
            title: qsTr("Game Settings")
            subtitle: [root.info.title, root.info.playTime].filter(part => !!part).join("  -  ")
            onBackClicked: Navigation.pop()
        }

        Row {
            width: parent.width
            spacing: Theme.padding

            Image {
                width: Theme.targetSize * 3
                height: width
                source: root.info.icon ? root.info.icon : ""
                asynchronous: true
                fillMode: Image.PreserveAspectFit
                sourceSize.width: 256
                sourceSize.height: 256
            }

            Column {
                width: parent.width - Theme.targetSize * 3 - Theme.padding
                spacing: Theme.spacing

                JinxButton {
                    primary: true
                    text: qsTr("Start")
                    focus: true
                    onClicked: launchFlow.start(root.titleId)
                }
                Text {
                    width: parent.width
                    visible: root.info.firmwareMissing === true
                    wrapMode: Text.Wrap
                    color: Theme.danger
                    font.pixelSize: Theme.fontSmall
                    text: qsTr("This game needs the Switch firmware, and none is installed.")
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

            // Keeps the row that has the focus (D-pad) inside the visible part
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
                    visible: root.props.perGame === true
                    kind: "link"
                    label: qsTr("Settings for this game")
                    hint: root.props.builtIn === true
                          ? qsTr("JiNX has built-in settings for this game. They apply unless you change them here.")
                          : qsTr("Settings that apply to this game only.")
                    valueText: root.props.ownSettings > 0
                               ? qsTr("%n set for this game", "", root.props.ownSettings) : qsTr("Global")
                    onActiveFocusChanged: if (activeFocus) scroller.reveal(y, y + height)
                    onActivated: Navigation.push("ScreenSettings",
                                                 {titleId: root.titleId, gameTitle: root.info.title})
                }
                SettingRow {
                    width: rows.width
                    // Homebrew has no updates, DLC or mods
                    visible: root.props.perGame === true && root.info.format !== "NRO"
                    kind: "link"
                    label: qsTr("Add-ons")
                    hint: qsTr("Updates, DLC, mods and cheats.")
                    onActiveFocusChanged: if (activeFocus) scroller.reveal(y, y + height)
                    onActivated: Navigation.push("ScreenAddons",
                                                 {titleId: root.titleId, gameTitle: root.info.title})
                }
                SettingRow {
                    width: rows.width
                    visible: root.props.perGame === true
                    kind: "link"
                    label: qsTr("Controllers for this game")
                    hint: qsTr("An input profile per player, or the global controllers.")
                    onActiveFocusChanged: if (activeFocus) scroller.reveal(y, y + height)
                    onActivated: Navigation.push("ScreenControllers",
                                                 {titleId: root.titleId, gameTitle: root.info.title})
                }
                SettingRow {
                    width: rows.width
                    visible: root.props.perGame === true
                    kind: "link"
                    label: qsTr("Play time")
                    hint: qsTr("Tap to change it.")
                    valueText: root.props.playTime ? root.props.playTime : ""
                    onActiveFocusChanged: if (activeFocus) scroller.reveal(y, y + height)
                    onActivated: GameProperties.editPlayTime(root.titleId)
                }
                SettingRow {
                    width: rows.width
                    visible: root.props.perGame === true
                    kind: "link"
                    label: qsTr("Clear shader cache")
                    hint: qsTr("The game builds its shaders again the next time it starts, with some stutter at first.")
                    valueText: root.props.shaderSize ? root.props.shaderSize : ""
                    onActiveFocusChanged: if (activeFocus) scroller.reveal(y, y + height)
                    onActivated: {
                        if (root.props.hasShaders !== true) {
                            Dialogs.showMessage(qsTr("Clear shader cache"), qsTr("This game has no shader cache yet."))
                            return
                        }
                        root.clearId = Dialogs.askConfirm(
                            qsTr("Clear the shader cache?"),
                            qsTr("The shader cache of this game (%1) is deleted. Other games keep theirs.").arg(root.props.shaderSize),
                            qsTr("Clear"), qsTr("Keep"))
                    }
                }
                SettingRow {
                    width: rows.width
                    visible: root.props.perGame === true
                    kind: "link"
                    label: qsTr("Reset play time")
                    onActiveFocusChanged: if (activeFocus) scroller.reveal(y, y + height)
                    onActivated: root.resetPlayId = Dialogs.askConfirm(
                        qsTr("Reset play time?"),
                        qsTr("The play time of this game goes back to zero."),
                        qsTr("Reset"), qsTr("Keep"))
                }
                SettingRow {
                    width: rows.width
                    visible: root.props.settingsFile === true
                    kind: "link"
                    label: qsTr("Reset settings for this game")
                    hint: qsTr("Deletes this game's settings file. Global and built-in settings apply again.")
                    onActiveFocusChanged: if (activeFocus) scroller.reveal(y, y + height)
                    onActivated: root.resetSettingsId = Dialogs.askConfirm(
                        qsTr("Reset this game's settings?"),
                        qsTr("Every setting made for this game only, controller choices included, is removed. The game then uses the global settings, and JiNX's built-in settings where it has them."),
                        qsTr("Reset"), qsTr("Keep"))
                }
                SettingRow {
                    width: rows.width
                    visible: root.props.perGame === true
                    kind: "link"
                    label: qsTr("GPU device and driver")
                    hint: qsTr("Which Vulkan device this game uses, and its Turnip driver variables.")
                    onActiveFocusChanged: if (activeFocus) scroller.reveal(y, y + height)
                    onActivated: Navigation.push("ScreenGpu", {titleId: root.titleId, gameTitle: root.info.title})
                }

                SettingRow {
                    width: rows.width
                    kind: "switch"
                    label: qsTr("Show in Steam")
                    hint: SteamLibrary.enabled
                          ? qsTr("A shortcut in Steam's library with the game's title and art.")
                          : qsTr("\"Add games to Steam\" is off in Settings - Steam library.")
                    checked: {
                        Theme.depend(SteamLibrary.revision)
                        return SteamLibrary.isShown(root.titleId)
                    }
                    onActiveFocusChanged: if (activeFocus) scroller.reveal(y, y + height)
                    onActivated: SteamLibrary.setShown(root.titleId, !checked)
                }

                SettingRow {
                    width: rows.width
                    kind: "link"
                    label: qsTr("Move")
                    hint: qsTr("To internal storage, the SD card or the standard folder, with its updates and DLC.")
                    onActiveFocusChanged: if (activeFocus) scroller.reveal(y, y + height)
                    onActivated: GameMover.start(root.titleId)
                }

                SettingRow {
                    width: rows.width
                    kind: "link"
                    label: qsTr("Remove from library")
                    hint: qsTr("Hides this game. Its file stays where it is; Game folders - Hidden games brings it back.")
                    onActiveFocusChanged: if (activeFocus) scroller.reveal(y, y + height)
                    onActivated: root.removeGameId = Dialogs.askConfirm(
                        qsTr("Remove from library?"),
                        qsTr("%1 is hidden from the Library and its Steam shortcut is removed. The file is not deleted.").arg(root.info.file),
                        qsTr("Remove"), qsTr("Keep"))
                }

                GameSaveRows {
                    width: rows.width
                    visible: root.props.perGame === true
                    titleId: root.titleId
                    gameTitle: root.info.title ? root.info.title : ""
                    scroller: scroller
                }

                SettingRow {
                    width: rows.width
                    kind: "header"
                    label: qsTr("Info")
                }

                Repeater {
                    model: [
                        {label: qsTr("Title ID"), value: root.info.titleId},
                        {label: qsTr("Version"), value: root.info.version},
                        {label: qsTr("Format"), value: root.info.format},
                        {label: qsTr("Updates"), value: root.info.updates && root.info.updates.length > 0
                                                       ? root.info.updates.join(", ") : qsTr("None")},
                        {label: qsTr("DLC"), value: root.info.dlc && root.info.dlc.length > 0
                                                   ? root.info.dlc.join(", ") : qsTr("None")},
                        {label: qsTr("File"), value: root.info.file}
                    ]
                    delegate: FocusScope {
                        id: infoRow
                        required property var modelData
                        width: rows.width
                        height: infoColumn.height + Theme.spacing
                        activeFocusOnTab: true
                        onActiveFocusChanged: if (activeFocus) scroller.reveal(y, y + height)

                        Rectangle {
                            anchors.fill: parent
                            radius: Theme.radius
                            color: Theme.surface
                        }
                        FocusRing {}

                        Column {
                            id: infoColumn
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.margins: Theme.padding
                            anchors.verticalCenter: parent.verticalCenter

                            Text {
                                width: parent.width
                                text: infoRow.modelData.label
                                color: Theme.textSecondary
                                font.pixelSize: Theme.fontSmall
                            }
                            Text {
                                width: parent.width
                                text: infoRow.modelData.value ? infoRow.modelData.value : "-"
                                color: Theme.textPrimary
                                font.pixelSize: Theme.fontBody
                                wrapMode: Text.WrapAnywhere
                            }
                        }
                    }
                }
            }
        }
    }
}
