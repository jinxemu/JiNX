// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick

// Touch / controller file and folder picker. Started through the FilePicker backend, which passes
// requestId, title, folderMode, filters, startPath and multiSelect (tick several files, then
// "Use N files"). Back (B) cancels.
Item {
    id: root

    property var args: ({})
    property bool finished: false
    readonly property bool folderMode: args.folderMode === true
    readonly property bool multiMode: args.multiSelect === true

    function finish(path) {
        if (finished) {
            return // a repeated A press or a double tap
        }
        finished = true
        // The result arrives queued, after this screen has left the stack
        if (root.multiMode) {
            FilePicker.finishFiles(args.requestId, browser.selectedPaths())
        } else {
            FilePicker.finish(args.requestId, path)
        }
        Navigation.pop()
    }

    onArgsChanged: browser.open(args.startPath ? args.startPath : "")

    Component.onDestruction: {
        if (!finished) {
            FilePicker.cancel(args.requestId)
        }
    }

    FileBrowserModel {
        id: browser
        foldersOnly: root.folderMode
        multiSelect: root.multiMode
        filters: args.filters ? args.filters : []
        onOpenFailed: path => Dialogs.showMessage(qsTr("Can't open this folder"),
                                                  qsTr("%1 can't be opened. It may have been removed, or it is not readable.").arg(path))
        // A new folder starts at its first row
        onPathChanged: focusFirst.restart()
    }

    Timer {
        id: focusFirst
        interval: 30
        onTriggered: {
            const first = list.itemAtIndex(0)
            if (first) {
                first.forceActiveFocus(Qt.TabFocusReason)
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
            title: args.title ? args.title : ""
            subtitle: browser.path.length > 0 ? browser.path : qsTr("Choose a place")
            backText: qsTr("Cancel")
            onBackClicked: Navigation.pop()

            JinxButton {
                text: qsTr("Up")
                enabled: browser.path.length > 0
                onClicked: browser.up()
            }
            JinxButton {
                visible: root.folderMode
                enabled: browser.canSelectFolder
                primary: true
                text: qsTr("Use this folder")
                onClicked: root.finish(browser.path)
            }
            // Ticks every file shown in this folder; once all are ticked it unticks them
            JinxButton {
                visible: root.multiMode
                enabled: browser.selectableCount > 0
                text: browser.allSelected ? qsTr("Clear") : qsTr("Select all")
                onClicked: browser.allSelected ? browser.clearSelection() : browser.selectAll()
            }
            JinxButton {
                visible: root.multiMode
                enabled: browser.selectedCount > 0
                primary: true
                text: browser.selectedCount > 0 ? qsTr("Use %n file(s)", "", browser.selectedCount)
                                                : qsTr("Tick files")
                onClicked: root.finish("")
            }
        }

        ListView {
            id: list
            width: parent.width
            height: parent.height - Theme.targetSize - Theme.spacing
            clip: true
            model: browser
            spacing: Theme.spacing / 2
            // Rows near the view stay alive for the D-pad; L1 / R1 (page keys) jump further
            cacheBuffer: Theme.targetSize * 200
            boundsBehavior: Flickable.StopAtBounds

            delegate: FocusScope {
                id: row
                required property int index
                required property string name
                required property bool isDir
                required property string detail
                required property bool broken
                required property bool selected

                width: list.width
                height: Theme.targetSize
                // A broken link stays in the list (so it can be seen) but cannot be opened
                opacity: row.broken ? 0.5 : 1
                activeFocusOnTab: true

                onActiveFocusChanged: {
                    if (activeFocus) {
                        list.positionViewAtIndex(index, ListView.Contain)
                    }
                }

                Rectangle {
                    anchors.fill: parent
                    radius: Theme.radius
                    color: tap.pressed ? Theme.surfacePressed : Theme.surface
                }
                Rectangle {
                    id: icon
                    anchors.left: parent.left
                    anchors.leftMargin: Theme.padding
                    anchors.verticalCenter: parent.verticalCenter
                    width: Math.round(28 * Theme.scale)
                    height: Math.round(22 * Theme.scale)
                    radius: Math.round(4 * Theme.scale)
                    color: row.isDir || row.selected ? Theme.accent : "transparent"
                    border.width: row.isDir || row.selected ? 0 : 2
                    border.color: Theme.textSecondary

                    Text {
                        anchors.centerIn: parent
                        visible: row.selected
                        text: "\u2713"
                        color: Theme.textOnAccent
                        font.pixelSize: Theme.fontSmall
                        font.bold: true
                    }
                }
                Text {
                    anchors.left: icon.right
                    anchors.leftMargin: Theme.spacing
                    anchors.right: info.left
                    anchors.rightMargin: Theme.spacing
                    anchors.verticalCenter: parent.verticalCenter
                    text: row.name
                    color: Theme.textPrimary
                    font.pixelSize: Theme.fontBody
                    elide: Text.ElideMiddle
                }
                Text {
                    id: info
                    anchors.right: parent.right
                    anchors.rightMargin: Theme.padding
                    anchors.verticalCenter: parent.verticalCenter
                    // Places show where they are mounted; files show their size
                    width: Math.min(implicitWidth, row.width * 0.4)
                    text: row.detail
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontSmall
                    elide: Text.ElideMiddle
                }

                function activate() {
                    if (row.broken) {
                        return
                    }
                    // Opening a folder resets the model, which destroys this row before the
                    // call returns; keep the view so the new folder still starts at the top
                    const view = list
                    if (root.multiMode && !row.isDir) {
                        browser.toggleSelected(index)
                        return
                    }
                    const picked = browser.activate(index)
                    if (picked.length > 0) {
                        root.finish(picked)
                    } else {
                        view.positionViewAtBeginning()
                    }
                }

                MouseArea {
                    id: tap
                    anchors.fill: parent
                    enabled: !row.broken
                    onClicked: {
                        row.forceActiveFocus()
                        row.activate()
                    }
                }
                Keys.onPressed: event => {
                    if (event.key === Qt.Key_PageDown || event.key === Qt.Key_PageUp) {
                        const page = event.key === Qt.Key_PageDown ? list.height : -list.height
                        list.contentY = Math.max(0, Math.min(list.contentHeight - list.height,
                                                             list.contentY + page))
                        event.accepted = true
                    } else if (event.key === Qt.Key_Select || event.key === Qt.Key_Return
                            || event.key === Qt.Key_Enter || event.key === Qt.Key_Space) {
                        row.activate()
                        event.accepted = true
                    }
                }

                FocusRing {}
            }

            Text {
                x: (list.width - width) / 2
                y: list.height / 3
                visible: list.count === 0
                text: root.folderMode ? qsTr("No folders here") : qsTr("No matching files here")
                color: Theme.textSecondary
                font.pixelSize: Theme.fontBody
            }
        }
    }
}
