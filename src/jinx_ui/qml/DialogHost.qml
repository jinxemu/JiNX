// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick

// Draws the state of the Dialogs backend: message / confirm, and progress on top.
Item {
    id: host

    // Message or confirm
    FocusScope {
        property bool focusTrap: true
        anchors.fill: parent
        visible: Dialogs.requestActive
        z: 1

        // Shell calls this when up / down finds nothing more to focus that way: the body text
        // scrolls instead. Returns whether it moved.
        function scrollStep(direction) {
            return body.step(direction)
        }

        Rectangle {
            anchors.fill: parent
            color: Theme.scrim
            MouseArea {
                anchors.fill: parent
            }
        }

        Rectangle {
            anchors.centerIn: parent
            width: Theme.dialogWidth
            height: requestColumn.implicitHeight + 2 * Theme.padding
            radius: Theme.radius
            color: Theme.surface

            Column {
                id: requestColumn
                anchors.fill: parent
                anchors.margins: Theme.padding
                spacing: Theme.spacing

                Text {
                    id: titleText
                    width: parent.width
                    text: Dialogs.title
                    color: Theme.textPrimary
                    font.pixelSize: Theme.fontHeading
                    wrapMode: Text.Wrap
                }

                // The body text. A text taller than the room left gets a scroll bar and starts
                // at its end (a long result ends with what matters, and OK stays on screen).
                Item {
                    width: parent.width
                    height: body.height
                    visible: Dialogs.text.length > 0

                    Flickable {
                        id: body
                        readonly property bool overflows: contentHeight > height + 1
                        // The whole dialog stays inside the host with a margin of one padding
                        readonly property real room: host.height - 4 * Theme.padding - titleText.height
                                                     - below.height - 2 * requestColumn.spacing

                        width: parent.width
                        height: Math.min(bodyText.implicitHeight, Math.max(Theme.targetSize, room))
                        contentWidth: width
                        contentHeight: bodyText.implicitHeight
                        clip: true
                        interactive: overflows
                        boundsBehavior: Flickable.StopAtBounds

                        function toEnd() {
                            contentY = Math.max(0, contentHeight - height)
                        }
                        Connections {
                            target: Dialogs
                            // A new dialog with the same text as the one before starts at the end too
                            function onOptionsChanged() {
                                Qt.callLater(body.toEnd)
                            }
                        }
                        // About one line per press; false at that end
                        function step(direction) {
                            if (!overflows) {
                                return false
                            }
                            const target = Math.max(0, Math.min(contentHeight - height,
                                                                 contentY + direction * Theme.targetSize))
                            if (target === contentY) {
                                return false
                            }
                            contentY = target
                            return true
                        }

                        Text {
                            id: bodyText
                            width: body.width
                            text: Dialogs.text
                            color: Theme.textSecondary
                            font.pixelSize: Theme.fontBody
                            wrapMode: Text.Wrap
                            // After the new text and the dialog are laid out
                            onTextChanged: Qt.callLater(body.toEnd)
                        }
                    }

                    // Drawn in the dialog's right padding, so the text keeps its width
                    Item {
                        id: scrollBar
                        visible: body.overflows
                        x: parent.width + (Theme.padding - width) / 2
                        width: Math.round(8 * Theme.scale)
                        height: body.height

                        Rectangle {
                            anchors.fill: parent
                            radius: width / 2
                            color: Theme.surfaceRaised
                        }
                        Rectangle {
                            id: handle
                            width: parent.width
                            radius: width / 2
                            height: Math.max(Theme.targetSize / 2, body.height * body.visibleArea.heightRatio)
                            y: body.contentHeight > body.height
                               ? (body.height - height) * body.contentY / (body.contentHeight - body.height) : 0
                            color: drag.pressed ? Theme.accent : Theme.textSecondary
                        }
                        // As wide as the padding, for a finger: a press moves the handle there,
                        // dragging moves the text
                        MouseArea {
                            id: drag
                            property real grab: 0
                            x: -(Theme.padding - parent.width) / 2
                            width: Theme.padding
                            height: parent.height
                            preventStealing: true
                            function moveTo(mouseY) {
                                const travel = scrollBar.height - handle.height
                                if (travel <= 0) {
                                    return
                                }
                                const top = Math.max(0, Math.min(travel, mouseY - grab))
                                body.contentY = top / travel * (body.contentHeight - body.height)
                            }
                            onPressed: mouse => {
                                // On the handle it keeps its offset; elsewhere the handle centers there
                                grab = mouse.y >= handle.y && mouse.y <= handle.y + handle.height
                                       ? mouse.y - handle.y : handle.height / 2
                                moveTo(mouse.y)
                            }
                            onPositionChanged: mouse => moveTo(mouse.y)
                        }
                    }
                }

                // Everything below the text; the text gets the room this leaves
                Column {
                    id: below
                    width: parent.width
                    spacing: Theme.spacing

                    // A choice from a list: tapping an entry answers at once. The delegates are all
                    // built (big cache), so the controller can reach every entry and the value in use
                    // can be focused however far down it is.
                    ListView {
                        id: choices
                        width: parent.width
                        height: Math.min(contentHeight, host.height * 0.5)
                        visible: Dialogs.editor === 1
                        clip: true
                        spacing: Theme.spacing / 2
                        model: Dialogs.editOptions
                        cacheBuffer: Theme.targetSize * 400
                        boundsBehavior: Flickable.StopAtBounds

                        // Starts on the value in use, or the first entry when none is
                        function start() {
                            if (Dialogs.editor !== 1 || count === 0) {
                                return
                            }
                            currentIndex = Dialogs.editChoice >= 0 && Dialogs.editChoice < count ? Dialogs.editChoice : 0
                            positionViewAtIndex(currentIndex, ListView.Center)
                            const item = itemAtIndex(currentIndex)
                            if (item) {
                                item.forceActiveFocus()
                            }
                        }

                        Connections {
                            target: Dialogs
                            function onOptionsChanged() {
                                // After the list and the dialog are on screen
                                Qt.callLater(choices.start)
                            }
                        }

                        delegate: JinxButton {
                            id: choiceButton
                            required property int index
                            required property string modelData

                            width: choices.width
                            text: modelData
                            primary: index === Dialogs.editChoice
                            onClicked: Dialogs.pickChoice(index)
                            onActiveFocusChanged: if (activeFocus) {
                                choices.currentIndex = index
                                choices.positionViewAtIndex(index, ListView.Contain)
                            }
                        }
                    }

                    // A number: steps, a bar to tap, a typed value
                    Column {
                        width: parent.width
                        spacing: Theme.spacing
                        visible: Dialogs.editor === 2

                        Connections {
                            target: Dialogs
                            function onOptionsChanged() {
                                typed.text = "" // nothing typed for an earlier question carries over
                            }
                        }

                        Row {
                            spacing: Theme.spacing
                            anchors.horizontalCenter: parent.horizontalCenter

                            JinxButton {
                                visible: Dialogs.editBounded
                                width: Theme.targetSize * 1.5
                                text: "- -"
                                onClicked: Dialogs.stepNumber(-10)
                            }
                            JinxButton {
                                width: Theme.targetSize * 1.5
                                text: "-"
                                onClicked: Dialogs.stepNumber(-1)
                            }
                            Text {
                                width: Theme.targetSize * 3
                                height: Theme.targetSize
                                horizontalAlignment: Text.AlignHCenter
                                verticalAlignment: Text.AlignVCenter
                                text: Dialogs.editNumberText
                                color: Theme.textPrimary
                                font.pixelSize: Theme.fontHeading
                            }
                            JinxButton {
                                width: Theme.targetSize * 1.5
                                text: "+"
                                onClicked: Dialogs.stepNumber(1)
                            }
                            JinxButton {
                                visible: Dialogs.editBounded
                                width: Theme.targetSize * 1.5
                                text: "+ +"
                                onClicked: Dialogs.stepNumber(10)
                            }
                        }

                        Rectangle {
                            visible: Dialogs.editBounded
                            width: parent.width
                            height: Math.round(24 * Theme.scale)
                            radius: height / 2
                            color: Theme.surfaceRaised

                            Rectangle {
                                height: parent.height
                                radius: parent.radius
                                width: Math.max(height, parent.width * Dialogs.editNumberFraction)
                                color: Theme.accent
                            }
                            MouseArea {
                                anchors.fill: parent
                                onPressed: mouse => Dialogs.setNumberFraction(mouse.x / width)
                                onPositionChanged: mouse => Dialogs.setNumberFraction(mouse.x / width)
                            }
                        }

                        Text {
                            visible: Dialogs.editBounded
                            width: parent.width
                            horizontalAlignment: Text.AlignHCenter
                            text: Dialogs.editRangeText
                            color: Theme.textSecondary
                            font.pixelSize: Theme.fontSmall
                        }

                        Row {
                            spacing: Theme.spacing
                            width: parent.width

                            JinxTextField {
                                id: typed
                                width: parent.width - defaultButton.width - Theme.spacing
                                placeholder: qsTr("Type a number")
                                onAccepted: {
                                    Dialogs.setNumberText(text)
                                    text = ""
                                    Keyboard.close()
                                }
                            }
                            JinxButton {
                                id: defaultButton
                                text: qsTr("Default")
                                onClicked: Dialogs.setNumberDefault()
                            }
                        }
                    }

                    // A line of text, with a Default button when the setting has a default
                    Row {
                        width: parent.width
                        spacing: Theme.spacing
                        visible: Dialogs.editor === 3

                        JinxTextField {
                            width: parent.width - (textDefault.visible ? textDefault.width + Theme.spacing : 0)
                            text: Dialogs.editText
                            onTextChanged: Dialogs.setEditText(text)
                            onAccepted: {
                                Keyboard.close()
                                Dialogs.answer(true)
                            }
                        }
                        JinxButton {
                            id: textDefault
                            visible: Dialogs.editHasDefault
                            text: qsTr("Default")
                            onClicked: Dialogs.setTextDefault()
                        }
                    }

                    // One of a few options (radio buttons): a tap or A selects, OK answers. The
                    // dialog starts on OK, so A right away takes the option already selected.
                    // Kind 5 is the same list with check boxes: a tap or A checks or unchecks, the
                    // accept button works once one is checked, and the dialog starts on the first
                    // option (nothing is checked yet). A long list scrolls and follows the focus.
                    Flickable {
                        id: optionsView
                        width: parent.width
                        height: Math.min(contentHeight, host.height * 0.5)
                        visible: Dialogs.editor === 4 || Dialogs.editor === 5
                        contentWidth: width
                        contentHeight: optionsColumn.implicitHeight
                        clip: true
                        interactive: contentHeight > height + 1
                        boundsBehavior: Flickable.StopAtBounds

                        function reveal(item) {
                            const p = item.mapToItem(optionsColumn, 0, 0)
                            if (p.y < contentY) {
                                contentY = p.y
                            } else if (p.y + item.height > contentY + height) {
                                contentY = p.y + item.height - height
                            }
                        }

                        Column {
                            id: optionsColumn
                            width: parent.width
                            spacing: Theme.spacing / 2

                            Timer {
                                id: focusAccept
                                // After Shell has placed the focus for the new dialog
                                interval: 30
                                onTriggered: if (Dialogs.editor === 4) {
                                    acceptButton.forceActiveFocus(Qt.TabFocusReason)
                                } else if (Dialogs.editor === 5 && optionRepeater.count > 0) {
                                    optionRepeater.itemAt(0).forceActiveFocus(Qt.TabFocusReason)
                                }
                            }
                            Connections {
                                target: Dialogs
                                function onOptionsChanged() {
                                    if (Dialogs.editor === 4 || Dialogs.editor === 5) {
                                        optionsView.contentY = 0
                                        focusAccept.restart()
                                    }
                                }
                            }

                            Repeater {
                                id: optionRepeater
                                model: Dialogs.editor === 4 || Dialogs.editor === 5 ? Dialogs.editOptions : []

                                delegate: FocusScope {
                                    id: option
                                    required property int index
                                    required property string modelData
                                    readonly property bool checks: Dialogs.editor === 5
                                    readonly property bool selected: checks ? Dialogs.editChecked.indexOf(index) >= 0
                                                                            : index === Dialogs.editChoice

                                    width: parent.width
                                    height: Math.max(Theme.targetSize, optionText.implicitHeight + Theme.spacing)
                                    activeFocusOnTab: true
                                    onActiveFocusChanged: if (activeFocus) {
                                        optionsView.reveal(option)
                                    }

                                    Rectangle {
                                        anchors.fill: parent
                                        radius: Theme.radius
                                        color: optionTap.pressed ? Theme.surfacePressed : Theme.surfaceRaised
                                    }
                                    Rectangle {
                                        id: dot
                                        anchors.left: parent.left
                                        anchors.leftMargin: Theme.padding
                                        anchors.verticalCenter: parent.verticalCenter
                                        width: Math.round(26 * Theme.scale)
                                        height: width
                                        // A check box is square, a radio button round
                                        radius: option.checks ? Math.round(4 * Theme.scale) : width / 2
                                        color: "transparent"
                                        border.width: Math.max(2, Math.round(3 * Theme.scale))
                                        border.color: option.selected ? Theme.accent : Theme.textSecondary

                                        Rectangle {
                                            anchors.centerIn: parent
                                            visible: option.selected
                                            width: Math.round(parent.width / 2)
                                            height: width
                                            radius: option.checks ? Math.round(2 * Theme.scale) : width / 2
                                            color: Theme.accent
                                        }
                                    }
                                    Text {
                                        id: optionText
                                        anchors.left: dot.right
                                        anchors.leftMargin: Theme.spacing
                                        anchors.right: parent.right
                                        anchors.rightMargin: Theme.padding
                                        anchors.verticalCenter: parent.verticalCenter
                                        text: option.modelData
                                        color: Theme.textPrimary
                                        font.pixelSize: Theme.fontBody
                                        wrapMode: Text.Wrap
                                    }
                                    MouseArea {
                                        id: optionTap
                                        anchors.fill: parent
                                        onClicked: {
                                            option.forceActiveFocus()
                                            if (option.checks) {
                                                Dialogs.toggleOption(option.index)
                                            } else {
                                                Dialogs.selectOption(option.index)
                                            }
                                        }
                                    }
                                    Keys.onPressed: event => {
                                        if (event.key === Qt.Key_Select || event.key === Qt.Key_Return
                                                || event.key === Qt.Key_Enter || event.key === Qt.Key_Space) {
                                            if (option.checks) {
                                                Dialogs.toggleOption(option.index)
                                            } else {
                                                Dialogs.selectOption(option.index)
                                            }
                                            event.accepted = true
                                        }
                                    }

                                    FocusRing {}
                                }
                            }
                        }
                    }

                    Row {
                        spacing: Theme.spacing
                        layoutDirection: Qt.RightToLeft
                        width: parent.width

                        JinxButton {
                            id: acceptButton
                            primary: true
                            visible: Dialogs.editor !== 1
                            // Check boxes: only once something is checked
                            enabled: Dialogs.editor !== 5 || Dialogs.editChecked.length > 0
                            text: Dialogs.acceptText
                            onClicked: {
                                // A number typed but not confirmed with Enter still counts
                                if (Dialogs.editor === 2 && typed.text.length > 0) {
                                    Dialogs.setNumberText(typed.text)
                                }
                                Dialogs.answer(true)
                            }
                        }
                        JinxButton {
                            visible: Dialogs.confirm
                            text: Dialogs.rejectText
                            onClicked: Dialogs.answer(false)
                        }
                    }
                }
            }
        }
    }

    // Progress
    FocusScope {
        property bool focusTrap: true
        anchors.fill: parent
        visible: Dialogs.progressActive
        z: 2

        Rectangle {
            anchors.fill: parent
            color: Theme.scrim
            MouseArea {
                anchors.fill: parent
            }
        }

        Rectangle {
            anchors.centerIn: parent
            width: Theme.dialogWidth
            height: progressColumn.implicitHeight + 2 * Theme.padding
            radius: Theme.radius
            color: Theme.surface

            Column {
                id: progressColumn
                anchors.fill: parent
                anchors.margins: Theme.padding
                spacing: Theme.spacing

                Text {
                    width: parent.width
                    text: Dialogs.progressTitle
                    color: Theme.textPrimary
                    font.pixelSize: Theme.fontHeading
                    wrapMode: Text.Wrap
                }
                Text {
                    width: parent.width
                    text: Dialogs.progressText
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontBody
                    wrapMode: Text.Wrap
                }
                Rectangle {
                    id: bar
                    width: parent.width
                    height: Math.round(12 * Theme.scale)
                    radius: height / 2
                    color: Theme.surfaceRaised
                    clip: true

                    Rectangle {
                        id: fill
                        // Where the sliding fill is while the length is unknown
                        property real slide: 0
                        height: parent.height
                        radius: parent.radius
                        color: Theme.accent
                        width: Dialogs.progressValue >= 0 ? bar.width * Math.min(1, Dialogs.progressValue)
                                                          : bar.width * 0.3
                        // A known length always fills from the left edge, wherever the slide stopped
                        x: Dialogs.progressValue >= 0 ? 0 : slide
                        // Unknown length: slide back and forth
                        SequentialAnimation on slide {
                            running: Dialogs.progressActive && Dialogs.progressValue < 0
                            loops: Animation.Infinite
                            NumberAnimation { to: bar.width * 0.7; duration: 800; easing.type: Easing.InOutQuad }
                            NumberAnimation { to: 0; duration: 800; easing.type: Easing.InOutQuad }
                        }
                    }
                }
                JinxButton {
                    visible: Dialogs.progressCancellable
                    text: qsTr("Cancel")
                    onClicked: Dialogs.cancelProgress()
                }
            }
        }
    }
}
