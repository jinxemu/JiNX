// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick

// Which folders are scanned for games and for external content (updates, DLC). The list is the
// GameFolders backend, which saves to the same config file as the desktop front end. Below the
// user's folders come the ones found automatically (EmuDeck, RetroDECK, every drive), which can be
// hidden, and the games removed from the Library ("Hidden games"), which can be brought back.
Item {
    id: root

    property var args
    // Request ids of the picker and the dialogs this screen started
    property int pickId: 0
    property bool pickGames: true
    property int askDeepId: 0
    property int dismissedId: 0
    property string pendingPath
    property int removeId: 0
    property int removeRow: -1

    function report(error) {
        if (error.length > 0) {
            Dialogs.showMessage(qsTr("Cannot change the list"), error)
        }
    }

    Connections {
        target: FilePicker
        function onPicked(id, path) {
            if (id !== root.pickId) {
                return
            }
            root.pickId = 0
            if (root.pickGames) {
                root.pendingPath = path
                root.askDeepId = Dialogs.askConfirm(
                    qsTr("Scan subfolders?"),
                    qsTr("Also look for games in the folders inside this one. This takes longer on big drives."),
                    qsTr("Scan subfolders"), qsTr("This folder only"))
            } else {
                root.report(GameFolders.addContentFolder(path))
            }
        }
        function onCancelled(id) {
            if (id === root.pickId) {
                root.pickId = 0
            }
        }
    }

    Connections {
        target: Dialogs
        function onDismissed(id) {
            root.dismissedId = id
        }
        function onAnswered(id, accepted) {
            if (id === root.askDeepId) {
                root.askDeepId = 0
                if (root.dismissedId === id) {
                    root.dismissedId = 0
                    return // B closed the question: add nothing
                }
                root.report(GameFolders.addGamesFolder(root.pendingPath, accepted))
            } else if (id === root.removeId) {
                root.removeId = 0
                if (accepted) {
                    root.report(GameFolders.removeAt(root.removeRow))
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
            title: qsTr("Game folders")
            subtitle: qsTr("JiNX looks for games in these folders.")
            onBackClicked: Navigation.pop()
        }

        ListView {
            id: list
            width: parent.width
            height: parent.height - 2 * Theme.targetSize - 2 * Theme.spacing
            clip: true
            model: GameFolders
            spacing: Theme.spacing
            cacheBuffer: Theme.targetSize * 200
            boundsBehavior: Flickable.StopAtBounds

            header: SettingRow {
                width: list.width
                kind: "switch"
                label: qsTr("Find games automatically")
                hint: qsTr("Also use the games in EmuDeck and RetroDECK folders and on every drive (SD card, USB), with their updates and DLC. Nothing is copied.")
                checked: GameFolders.findAutomatically
                onActivated: GameFolders.findAutomatically = !checked
            }

            footer: Column {
                width: list.width
                spacing: Theme.spacing
                topPadding: Theme.spacing
                visible: GameFolders.hiddenGames.length > 0

                SettingRow {
                    width: parent.width
                    kind: "header"
                    label: qsTr("Hidden games")
                }
                Repeater {
                    model: GameFolders.hiddenGames
                    delegate: Rectangle {
                        id: hiddenCard
                        required property var modelData
                        width: list.width
                        height: Theme.targetSize + 2 * Theme.spacing
                        radius: Theme.radius
                        color: Theme.surface

                        Column {
                            anchors.left: parent.left
                            anchors.leftMargin: Theme.padding
                            anchors.right: showButton.left
                            anchors.rightMargin: Theme.spacing
                            anchors.verticalCenter: parent.verticalCenter
                            Text {
                                width: parent.width
                                text: hiddenCard.modelData.title
                                color: Theme.textPrimary
                                font.pixelSize: Theme.fontBody
                                elide: Text.ElideRight
                            }
                            Text {
                                width: parent.width
                                text: hiddenCard.modelData.file
                                color: Theme.textSecondary
                                font.pixelSize: Theme.fontSmall
                                elide: Text.ElideMiddle
                            }
                        }
                        JinxButton {
                            id: showButton
                            anchors.right: parent.right
                            anchors.rightMargin: Theme.spacing
                            anchors.verticalCenter: parent.verticalCenter
                            text: qsTr("Show again")
                            onClicked: GameFolders.restoreGame(hiddenCard.modelData.file)
                        }
                    }
                }
            }

            delegate: Rectangle {
                id: card
                required property int index
                required property string path
                required property string kind
                required property bool isGames
                required property bool deepScan
                required property bool exists
                required property bool automatic
                required property bool hidden

                width: list.width
                height: Theme.targetSize + 2 * Theme.spacing
                radius: Theme.radius
                color: Theme.surface

                function reveal() {
                    list.positionViewAtIndex(index, ListView.Contain)
                }

                Column {
                    anchors.left: parent.left
                    anchors.leftMargin: Theme.padding
                    anchors.right: buttons.left
                    anchors.rightMargin: Theme.spacing
                    anchors.verticalCenter: parent.verticalCenter

                    Text {
                        width: parent.width
                        text: card.path
                        color: card.hidden ? Theme.textSecondary : Theme.textPrimary
                        font.pixelSize: Theme.fontBody
                        elide: Text.ElideMiddle
                    }
                    Text {
                        width: parent.width
                        text: card.hidden ? qsTr("%1 - hidden").arg(card.kind)
                              : card.exists ? card.kind : qsTr("%1 - folder not found").arg(card.kind)
                        color: card.exists ? Theme.textSecondary : Theme.danger
                        font.pixelSize: Theme.fontSmall
                    }
                }

                Row {
                    id: buttons
                    anchors.right: parent.right
                    anchors.rightMargin: Theme.spacing
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: Theme.spacing

                    JinxButton {
                        visible: card.automatic
                        text: card.hidden ? qsTr("Show") : qsTr("Hide")
                        onActiveFocusChanged: if (activeFocus) card.reveal()
                        onClicked: root.report(GameFolders.setHidden(card.index, !card.hidden))
                    }
                    JinxButton {
                        visible: card.isGames && !card.automatic
                        text: card.deepScan ? qsTr("Subfolders: on") : qsTr("Subfolders: off")
                        onActiveFocusChanged: if (activeFocus) card.reveal()
                        onClicked: root.report(GameFolders.setDeepScan(card.index, !card.deepScan))
                    }
                    JinxButton {
                        visible: !card.automatic
                        text: qsTr("Remove")
                        onActiveFocusChanged: if (activeFocus) card.reveal()
                        onClicked: {
                            root.removeRow = card.index
                            root.removeId = Dialogs.askConfirm(
                                qsTr("Remove folder?"),
                                qsTr("%1 will no longer be scanned. The files stay where they are.").arg(card.path),
                                qsTr("Remove"), qsTr("Keep"))
                        }
                    }
                }
            }

            Text {
                // Inside the list's content item, so placed by hand
                x: (list.width - width) / 2
                y: list.height / 3
                width: list.width * 0.8
                visible: list.count === 0
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                text: qsTr("No folders yet. Add the folder that holds your games.")
                color: Theme.textSecondary
                font.pixelSize: Theme.fontBody
            }
        }

        Row {
            spacing: Theme.spacing

            JinxButton {
                primary: true
                text: qsTr("Add games folder")
                onClicked: {
                    root.pickGames = true
                    root.pickId = FilePicker.pickFolder(qsTr("Choose a games folder"))
                }
            }
            JinxButton {
                text: qsTr("Add content folder")
                onClicked: {
                    root.pickGames = false
                    root.pickId = FilePicker.pickFolder(qsTr("Choose a folder with updates and DLC"))
                }
            }
        }
    }
}
