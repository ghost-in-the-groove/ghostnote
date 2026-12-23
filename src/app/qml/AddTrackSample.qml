// SPDX-License-Identifier: AGPL-3.0-or-later
// The track being set up as the score will show it (ADR-0485): its name, a
// measure for its instrument and, beside a tablature, its open strings. A click,
// the wheel or the arrows turn a string.
import QtQuick
import Ghostnote.App

Rectangle {
    id: root

    required property TrackDraft draft
    /// Whether it is being heard.
    property bool heard: false
    /// Whether it is named as from the second system on.
    property bool abbreviated: false

    /// A string was turned.
    signal turned

    // The string whose stepper is open, 1 the highest; 0 for none.
    property int held: 0

    function turn(string: int, semitones: int) {
        draft.turn(string, semitones);
        turned();
    }

    radius: Theme.radiusCard
    color: Theme.page
    border.color: Theme.line

    PlainLabel {
        id: name

        // As wide as its longest line, which wrapping leaves short of its room.
        readonly property real written: text.length > 0 ? Math.ceil(contentWidth) : 0

        x: Theme.scaled(12) + written - width
        y: sample.y + (sample.staffTop + sample.staffBottom - height) / 2
        width: Math.min(implicitWidth, Theme.scaled(88))
        text: (root.abbreviated ? root.draft.shortName : root.draft.name).trim()
        horizontalAlignment: Text.AlignRight
        wrapMode: Text.Wrap
        maximumLineCount: 3
        elide: Text.ElideRight
        font.pixelSize: Theme.fontSmall
        font.weight: Font.DemiBold
        color: Theme.pageInk
    }

    TrackSample {
        id: sample

        readonly property int letters: root.draft.fretted && root.draft.view !== ScoreDocument.Standard
                                       ? Theme.scaled(20) : 0

        objectName: "addTrackSample"
        x: Theme.scaled(12) + (name.written > 0 ? name.written + Theme.scaled(9) : 0) + letters
        y: Theme.scaled(6)
        width: root.width - x - Theme.scaled(12)
        height: root.height - 2 * y
        draft: root.draft
        largest: Theme.scaled(root.draft.staves > 1 || root.draft.view === ScoreDocument.Both ? 9 : 10.5)
        heard: root.heard
        paper: Theme.page
        ink: Theme.pageInk
        staff: Theme.pageStaff
        lit: Theme.pageAccentInk
    }

    Repeater {
        model: sample.strings.length

        delegate: Item {
            id: string

            required property int modelData
            readonly property int number: modelData + 1
            readonly property string note: root.draft.openStrings[modelData] ?? ""

            objectName: "addTrackString-" + number
            x: sample.x + sample.staffLeft - width - Theme.scaled(2)
            y: sample.y + sample.strings[modelData] - height / 2
            width: Theme.scaled(20)
            height: sample.stringGap
            activeFocusOnTab: true
            Accessible.role: Accessible.SpinBox
            Accessible.name: qsTr("String %1").arg(number)
            Accessible.description: note
            Accessible.focusable: true
            Accessible.onIncreaseAction: root.turn(number, 1)
            Accessible.onDecreaseAction: root.turn(number, -1)
            Keys.onUpPressed: root.turn(number, 1)
            Keys.onDownPressed: root.turn(number, -1)
            Keys.onSpacePressed: stepper.openFor(string)

            HoverHandler {
                id: pointer
                cursorShape: Qt.SizeVerCursor
            }
            TapHandler {
                onTapped: stepper.openFor(string)
            }
            WheelHandler {
                acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
                property real travelled: 0

                onWheel: event => {
                    travelled += event.angleDelta.y;
                    const steps = Math.trunc(travelled / 120);
                    if (steps !== 0) {
                        travelled -= steps * 120;
                        root.turn(string.number, steps);
                    }
                }
            }

            Rectangle {
                anchors.fill: parent
                radius: 3
                visible: pointer.hovered || string.activeFocus || root.held === string.number
                color: Qt.alpha(Theme.pageAccentInk, 0.18)
                border.width: string.activeFocus ? 1 : 0
                border.color: Theme.pageAccentInk
            }
            PlainLabel {
                anchors.right: parent.right
                anchors.rightMargin: Theme.scaled(4)
                anchors.verticalCenter: parent.verticalCenter
                tells: false
                text: string.note.replace(/-?\d+$/, "").replace("#", "♯").replace(/^(.)b/, "$1♭")
                font.pixelSize: Math.max(1, Math.min(Theme.fontCaption, Math.round(sample.stringGap * 0.86)))
                color: pointer.hovered || root.held === string.number ? Theme.pageAccentInk : Theme.pageStaff
            }
        }
    }

    PlainLabel {
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.margins: Theme.scaled(8)
        objectName: "addTrackTransposition"
        visible: text.length > 0
        text: root.draft.transposition
        font.pixelSize: Theme.fontCaption
        color: Theme.pageStaff
    }

    Sheet {
        id: stepper

        function openFor(from: Item) {
            root.held = from.number;
            parent = from;
            open();
        }

        objectName: "addTrackStringStepper"
        x: 0
        y: parent ? parent.height + 4 : 0
        margins: 8
        padding: 4
        topPadding: 4
        focus: true
        onClosed: root.held = 0

        contentItem: Row {
            focus: true
            Keys.onUpPressed: root.turn(root.held, 1)
            Keys.onDownPressed: root.turn(root.held, -1)

            IconButton {
                objectName: "addTrackStringDown"
                iconPath: Icons.minus
                tip: qsTr("A semitone down")
                onClicked: root.turn(root.held, -1)
            }
            PlainLabel {
                width: Theme.scaled(44)
                height: Theme.tool
                horizontalAlignment: Text.AlignHCenter
                verticalAlignment: Text.AlignVCenter
                text: root.held > 0 ? root.draft.openStrings[root.held - 1] ?? "" : ""
                font.pixelSize: Theme.fontBody
                font.weight: Font.DemiBold
                color: Theme.ink
            }
            IconButton {
                objectName: "addTrackStringUp"
                iconPath: Icons.plus
                tip: qsTr("A semitone up")
                onClicked: root.turn(root.held, 1)
            }
        }
    }
}
