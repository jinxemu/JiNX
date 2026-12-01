// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick

// GPU: which Vulkan device renders, globally or (with a titleId) for one game, and the way to the
// Turnip driver variables. The list, what is in use and every save are GpuDevices'; this file draws.
Item {
    id: root

    property var args
    readonly property string titleId: args && args.titleId ? args.titleId : ""
    readonly property string gameTitle: args && args.gameTitle ? args.gameTitle : ""
    // Read again when the screen comes back (the Turnip screen may have changed its file)
    property int revision: 0
    readonly property var gpu: {
        Theme.depend(revision, GpuDevices.revision)
        return GpuDevices.state(titleId)
    }

    onVisibleChanged: if (visible) {
        revision++
        variables.refresh()
    }
    Component.onCompleted: GpuDevices.load()

    FreedrenoModel {
        id: variables
        titleId: root.titleId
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
            title: qsTr("GPU")
            subtitle: root.titleId.length > 0 ? root.gameTitle
                                              : qsTr("Applies to every game, from the next time a game starts.")
            onBackClicked: Navigation.pop()
        }

        Flickable {
            id: scroller
            width: parent.width
            height: parent.height - y
            clip: true
            contentHeight: rows.height
            boundsBehavior: Flickable.StopAtBounds

            function reveal(item) {
                const top = item.mapToItem(rows, 0, 0).y
                const bottom = top + item.height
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
                    kind: "header"
                    label: qsTr("Vulkan device")
                    hint: root.gpu.perGame === true ? root.gpu.source : ""
                }

                Text {
                    width: rows.width
                    visible: GpuDevices.loading || GpuDevices.error.length > 0 || root.gpu.missing === true
                    wrapMode: Text.Wrap
                    color: GpuDevices.loading ? Theme.textSecondary : Theme.danger
                    font.pixelSize: Theme.fontSmall
                    text: GpuDevices.loading ? qsTr("Looking for GPUs...")
                          : GpuDevices.error.length > 0 ? GpuDevices.error
                          : qsTr("The chosen device (%1) is not on this system. Games will not start until you choose one below.").arg(root.gpu.name)
                }

                SettingRow {
                    id: globalRow
                    width: rows.width
                    visible: root.gpu.perGame === true
                    kind: "link"
                    label: qsTr("Use global")
                    hint: root.gpu.globalName ? root.gpu.globalName : ""
                    valueText: root.gpu.own === true ? "" : qsTr("In use")
                    onActiveFocusChanged: if (activeFocus) scroller.reveal(globalRow)
                    onActivated: GpuDevices.useGlobal(root.titleId)
                }

                Repeater {
                    model: GpuDevices.devices
                    delegate: SettingRow {
                        id: deviceRow
                        required property var modelData
                        width: rows.width
                        kind: "link"
                        label: modelData.name
                        hint: modelData.driver + " - " + modelData.version
                        valueText: modelData.index !== root.gpu.selected ? ""
                                   : root.gpu.perGame === true && root.gpu.own !== true ? qsTr("In use (global)")
                                   : qsTr("In use")
                        onActiveFocusChanged: if (activeFocus) scroller.reveal(deviceRow)
                        onActivated: GpuDevices.select(root.titleId, modelData.index)
                    }
                }

                Text {
                    width: rows.width
                    wrapMode: Text.Wrap
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontSmall
                    text: qsTr("A different GPU or driver builds its shader cache again the first time a game starts, with some stutter at first.")
                }

                SettingRow {
                    width: rows.width
                    visible: turnipRow.visible
                    kind: "header"
                    label: qsTr("Driver")
                }

                SettingRow {
                    id: turnipRow
                    width: rows.width
                    // Adreno only; also while variables are set, so they can still be removed
                    visible: root.gpu.turnip === true || variables.count > 0 || variables.own
                    kind: "link"
                    label: qsTr("Turnip driver variables")
                    hint: qsTr("Mesa Freedreno and Turnip debug and tuning variables (TU_DEBUG and others).")
                    valueText: variables.perGame && !variables.own ? qsTr("Global")
                               : variables.count > 0 ? qsTr("%n set", "", variables.count) : qsTr("None")
                    onActiveFocusChanged: if (activeFocus) scroller.reveal(turnipRow)
                    onActivated: Navigation.push("ScreenFreedreno", {titleId: root.titleId, gameTitle: root.gameTitle})
                }
            }
        }
    }
}
