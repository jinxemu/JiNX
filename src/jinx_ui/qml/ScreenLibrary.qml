// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Window

// The game library: search, sort, grid or list of games, and a large card of the selected game with
// Play and Settings (Game Settings). A tap or the controller's highlight selects a game; A goes into the card's
// buttons and B back to the game; press and hold or Y opens Game Settings. X switches between grid
// and list. The list itself, the search, the sort and the layout are the Library backend.
Item {
    id: root

    property var args
    readonly property bool hasFolder: {
        Theme.depend(GameFolders.count)
        return GameFolders.hasGamesFolder()
    }

    // The game the large card shows (Library.card falls back to the remembered or first game)
    property string selectedId
    readonly property var selected: {
        Theme.depend(Library.count)
        return Library.card(selectedId)
    }
    readonly property bool hasCard: Library.count > 0 && selected.titleId !== undefined
    readonly property var layout: Library.layout(content.width, Theme.targetSize)

    function select(titleId) {
        selectedId = titleId
        Library.rememberFocus(titleId)
    }
    function play(titleId) {
        launchFlow.start(titleId)
    }
    function openSettings(titleId) {
        detailCard.active = false
        Navigation.push("ScreenGameProperties", {titleId: titleId})
    }
    // The controller focus back on the selected game in the grid or list
    function focusSelected() {
        const row = Library.indexOf(selected.titleId ? selected.titleId : "")
        if (row >= 0 && grid.item) {
            grid.item.focusIndex(row)
        }
    }

    function refocusSelected() {
        if (visible && enabled) {
            focusSelected()
        }
    }

    // A first start has no folders yet: the folders found on the drives arrive a moment after this
    // screen opens, and the scan starts then (else "Looking for games..." would stay)
    onHasFolderChanged: {
        if (visible && hasFolder) {
            Library.refreshIfNeeded()
        }
    }

    onVisibleChanged: {
        if (visible && hasFolder) {
            Library.refreshIfNeeded()
        }
        // Back from Game Settings or another screen: on the game that was selected then (after
        // Shell has settled the focus of the screen change)
        if (visible) {
            Qt.callLater(root.refocusSelected)
        }
    }
    Component.onCompleted: {
        if (hasFolder) {
            Library.refreshIfNeeded()
        }
        startOnFirst()
    }

    // When the Library opens, the first game (top left) is selected and has the focus, once there
    // are games; not a remembered game and not a top bar button
    property bool startPending: true
    function startOnFirst() {
        if (!startPending || Library.count === 0) {
            return
        }
        startPending = false
        select(Library.titleIdAt(0))
        Qt.callLater(root.refocusSelected)
    }

    LaunchFlow {
        id: launchFlow
    }

    // After the list is rebuilt or a game ended, the focus goes back to the game that had it
    function focusIsLost() {
        let item = Window.window ? Window.window.activeFocusItem : null
        while (item) {
            if (item.activeFocusOnTab) {
                return false
            }
            item = item.parent
        }
        return true
    }

    Timer {
        id: restoreFocus
        interval: 60
        onTriggered: {
            const id = Library.takeFocusId()
            if (id.length === 0 || !root.focusIsLost() || !grid.item) {
                return
            }
            const row = Library.indexOf(id)
            if (row >= 0) {
                grid.item.focusIndex(row)
            }
        }
    }

    Connections {
        target: Library
        function onModelReset() {
            if (root.startPending) {
                root.startOnFirst()
            } else {
                restoreFocus.restart()
            }
        }
    }

    Connections {
        target: GameLauncher
        function onFinished(problem) {
            // Back to the library, whatever screen the game was started from
            Navigation.popToRoot()
            restoreFocus.restart()
            if (problem.length > 0) {
                Dialogs.showMessage(qsTr("Game ended"), problem)
            }
        }
    }

    Keys.onPressed: event => {
        if (event.key === Qt.Key_Menu) {
            Library.listView = !Library.listView
            event.accepted = true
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

        Item {
            width: parent.width
            height: Theme.targetSize

            Text {
                anchors.left: parent.left
                anchors.right: topButtons.left
                anchors.rightMargin: Theme.padding
                anchors.verticalCenter: parent.verticalCenter
                text: root.hasFolder && Library.loaded
                      ? qsTr("Library  (%1)").arg(Library.total) : qsTr("Library")
                color: Theme.textPrimary
                font.pixelSize: Theme.fontHeading
                font.bold: true
                elide: Text.ElideRight
            }

            Row {
                id: topButtons
                anchors.right: parent.right
                spacing: Theme.spacing

                JinxButton {
                    visible: Shell.demo
                    text: qsTr("Shell test")
                    onClicked: Navigation.push("ScreenShellTest")
                }
                JinxButton {
                    text: qsTr("Manage Data")
                    onClicked: Navigation.push("ScreenManageData")
                }
                JinxButton {
                    text: qsTr("Settings")
                    onClicked: Navigation.push("ScreenSettings")
                }
                JinxButton {
                    text: qsTr("Quit")
                    onClicked: Shell.quit()
                }
            }
        }

        Row {
            width: parent.width
            spacing: Theme.spacing
            visible: root.hasFolder

            JinxTextField {
                width: parent.width - 2 * Theme.spacing - sortButton.width - viewButton.width
                placeholder: qsTr("Search games")
                text: Library.searchText
                onTextChanged: Library.searchText = text
                onAccepted: Keyboard.close()
            }
            JinxButton {
                id: sortButton
                width: Theme.targetSize * 4
                text: Library.sortName
                onClicked: Library.nextSort()
            }
            JinxButton {
                id: viewButton
                width: Theme.targetSize * 3
                text: Library.listView ? qsTr("View: List") : qsTr("View: Grid")
                onClicked: Library.listView = !Library.listView
            }
        }

        Item {
            id: content
            width: parent.width
            height: parent.height - 2 * Theme.targetSize - 2 * Theme.spacing

            // Beside: the grid on the left, the card on the right for the full height. Narrow: the
            // card is a strip above the grid.
            GameDetailCard {
                id: detailCard
                visible: root.hasCard
                compact: !root.layout.beside
                game: root.selected
                x: root.layout.beside ? content.width - width : 0
                y: root.layout.beside ? Theme.spacing / 2 : 0
                width: root.layout.beside ? root.layout.cardWidth - Theme.spacing / 2 : content.width
                height: root.layout.beside ? content.height - Theme.spacing
                                           : 2 * Theme.targetSize + 2 * Theme.spacing
                onPlay: root.play(root.selected.titleId)
                onSettings: root.openSettings(root.selected.titleId)
                onBackToGrid: root.focusSelected()
            }

            Loader {
                id: grid
                x: 0
                y: root.layout.beside || !root.hasCard ? 0 : detailCard.height + Theme.spacing / 2
                width: root.layout.beside ? root.layout.columns * root.layout.cell : content.width
                height: content.height - y
                visible: Library.count > 0
                sourceComponent: Library.listView ? listComponent : gridComponent
            }

            Column {
                anchors.centerIn: parent
                width: parent.width * 0.8
                spacing: Theme.spacing
                visible: Library.count === 0

                Text {
                    width: parent.width
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                    color: Theme.textPrimary
                    font.pixelSize: Theme.fontHeading
                    text: {
                        if (!root.hasFolder) return qsTr("Add a games folder")
                        if (!Library.loaded) return qsTr("Looking for games...")
                        if (Library.keysMissing) return qsTr("Decryption keys are missing")
                        if (Library.total === 0) return qsTr("No games found")
                        return qsTr("Nothing matches your search")
                    }
                }
                Text {
                    width: parent.width
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontBody
                    text: {
                        if (!root.hasFolder) return qsTr("Choose the folder that holds your games.")
                        if (!Library.loaded) return qsTr("This can take a moment on a big card.")
                        if (Library.keysMissing) return qsTr("JiNX needs your prod.keys to read your games.")
                        if (Library.total === 0) return qsTr("Check the game folders, or use Manage Data > Rescan after copying games.")
                        return qsTr("Try fewer letters, or clear the search.")
                    }
                }
                JinxButton {
                    anchors.horizontalCenter: parent.horizontalCenter
                    visible: !root.hasFolder || (Library.loaded && Library.total === 0)
                    primary: true
                    text: qsTr("Game folders")
                    onClicked: Navigation.push("ScreenGameFolders")
                }
                JinxButton {
                    anchors.horizontalCenter: parent.horizontalCenter
                    visible: Library.loaded && Library.keysMissing
                    primary: true
                    text: qsTr("Set up JiNX")
                    onClicked: Navigation.push("ScreenSetup")
                }
            }
        }
    }

    Component {
        id: gridComponent

        GridView {
            id: view
            clip: true
            // Same cell size as before the large card; the card took the room of two columns
            cellWidth: root.layout.cell
            property int focusedIndex: -1

            // Shell asks before it moves up from a game. Below the first row, up is the game above
            // (the nearest item upward could be the search field while the rows above are
            // scrolled away). In the first row, the grid first scrolls to its very top and keeps
            // the focus; only the next up leaves the grid.
            function keepUp() {
                if (focusedIndex < 0) {
                    return false
                }
                if (focusedIndex >= root.layout.columns) {
                    focusIndex(focusedIndex - root.layout.columns)
                    return true
                }
                if (contentY <= originY + 0.5) {
                    return false
                }
                positionViewAtBeginning()
                return true
            }
            cellHeight: Math.round(cellWidth * 1.3)
            model: Library
            cacheBuffer: 100000
            boundsBehavior: Flickable.StopAtBounds

            function focusIndex(row) {
                positionViewAtIndex(row, GridView.Contain)
                const item = itemAtIndex(row)
                if (item) {
                    item.takeFocus()
                }
            }

            delegate: Item {
                id: cell
                required property int index
                required property string titleId
                required property string title
                required property string icon
                required property string playTime

                width: view.cellWidth
                height: view.cellHeight

                function takeFocus() {
                    card.forceActiveFocus()
                }

                GameCard {
                    id: card
                    anchors.fill: parent
                    anchors.margins: Theme.spacing / 2
                    titleId: cell.titleId
                    title: cell.title
                    icon: cell.icon
                    playTime: cell.playTime
                    selected: root.hasCard && root.selected.titleId === cell.titleId
                    onActiveFocusChanged: if (activeFocus) {
                        view.focusedIndex = cell.index
                        root.select(cell.titleId)
                        view.positionViewAtIndex(cell.index, GridView.Contain)
                    }
                    onTapped: root.select(cell.titleId)
                    // A on the highlighted game plays it; Y opens its settings
                    onActivated: root.play(cell.titleId)
                    onDetails: root.openSettings(cell.titleId)
                }
            }
        }
    }

    Component {
        id: listComponent

        ListView {
            id: view
            clip: true
            model: Library
            spacing: Theme.spacing / 2
            cacheBuffer: 100000
            boundsBehavior: Flickable.StopAtBounds
            property int focusedIndex: -1

            // As in the grid: up is the game above; from the first game the list scrolls to its
            // very top first
            function keepUp() {
                if (focusedIndex < 0) {
                    return false
                }
                if (focusedIndex > 0) {
                    focusIndex(focusedIndex - 1)
                    return true
                }
                if (contentY <= originY + 0.5) {
                    return false
                }
                positionViewAtBeginning()
                return true
            }

            function focusIndex(row) {
                positionViewAtIndex(row, ListView.Contain)
                const item = itemAtIndex(row)
                if (item) {
                    item.takeFocus()
                }
            }

            delegate: GameRow {
                id: entry
                required property int index

                width: view.width
                selected: root.hasCard && root.selected.titleId === entry.titleId
                function takeFocus() {
                    forceActiveFocus()
                }
                onActiveFocusChanged: if (activeFocus) {
                    view.focusedIndex = entry.index
                    root.select(entry.titleId)
                    view.positionViewAtIndex(entry.index, ListView.Contain)
                }
                onTapped: root.select(entry.titleId)
                // A on the highlighted game plays it; Y opens its settings
                onActivated: root.play(entry.titleId)
                onDetails: root.openSettings(entry.titleId)
            }
        }
    }
}
