// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick

// The steps before a game starts, shared by the Library and the game screen. The checks and the
// start itself are the Library backend; this only asks the user when something needs an answer.
//   LaunchFlow { id: flow }   ...   flow.start(titleId)
// With askConfig (the game screen's Start), a game with settings of its own asks which to use.
Item {
    id: flow

    property bool askConfig: false
    property string pendingId
    property int askId: 0
    property int configId: 0
    property bool configDismissed: false

    function start(titleId) {
        if (GameLauncher.running) {
            return
        }
        const problem = Library.problem(titleId)
        if (problem.length > 0) {
            Dialogs.showMessage(qsTr("Cannot start the game"), problem)
            return
        }
        pendingId = titleId
        if (Library.needsFirmware(titleId)) {
            askId = Dialogs.askConfirm(
                qsTr("Firmware is missing"),
                qsTr("This game needs the Switch firmware and none is installed. It may not start, or it may not work properly."),
                qsTr("Start anyway"), qsTr("Cancel"))
            return
        }
        chooseConfig()
    }

    function chooseConfig() {
        if (askConfig && GameProperties.hasOwnSettings(pendingId)) {
            configDismissed = false
            configId = Dialogs.askConfirm(
                qsTr("Which settings?"),
                qsTr("This game has settings of its own. Start with them, or with the global settings?"),
                qsTr("This game's settings"), qsTr("Global settings"))
            return
        }
        Library.launch(pendingId)
    }

    Connections {
        target: Dialogs
        function onDismissed(id) {
            // B closes the question: start nothing (it is not the same as "Global settings")
            if (id === flow.configId) {
                flow.configDismissed = true
            }
        }
        function onAnswered(id, accepted) {
            if (id === flow.askId) {
                flow.askId = 0
                if (accepted) {
                    flow.chooseConfig()
                }
            } else if (id === flow.configId) {
                flow.configId = 0
                if (!flow.configDismissed) {
                    Library.launch(flow.pendingId, !accepted)
                }
            }
        }
    }
}
