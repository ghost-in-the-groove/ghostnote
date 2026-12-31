// SPDX-License-Identifier: AGPL-3.0-or-later
// The guide to the piano roll (ADR-0487): one thing to try at a time, on the
// song that is open, ticked as soon as it is done.
import QtQuick
import QtQuick.Layouts
import Ghostnote.App

Rectangle {
    id: root

    property ScoreDocument document: null
    property RollState roll: null
    property NotesLaneView lane: null
    property bool looping: false
    /// What the panel has folded and how far it is zoomed, as a text that
    /// changes with either.
    property string folds
    property string zoom
    property string shownLanes

    signal closeRequested

    // What each step waits for: an edit ("edit"), or a change of what `now`
    // tells under its name. Those for fretted instruments say so.
    readonly property var steps: [
        { title: qsTr("Write a note"), wants: "edit",
          text: lane?.clickWrites
                ? qsTr("Point at a gap: the note to come shows where it will be, with its fret. Click to write it.")
                : qsTr("Right-click a gap and choose Add note here. To write with a click, turn on Settings ▸ Editor ▸ Write notes with the mouse.") },
        { title: qsTr("Move it from either side"), wants: "edit",
          text: qsTr("Drag a bar here, or the same note in the score. It is one note, and both follow.") },
        { title: qsTr("What repeats is edited once"), wants: "edit",
          text: qsTr("Measures that sound twice show twice here, and once in the score. Change a note in one pass and it changes in the other.") },
        { title: qsTr("Type the fret"), wants: "edit", fretted: true,
          text: qsTr("Click a note and type a number, here or in the score.") },
        { title: qsTr("Copy and paste"), wants: "edit",
          text: qsTr("Drag over a gap to select several notes, then Ctrl+C and Ctrl+V: they come right after.") },
        { title: qsTr("Give it technique"), wants: "edit", fretted: true,
          text: qsTr("With a note selected, press P.M., H·P, vibrato or bend in the strip above. Its sign comes out in the score.") },
        { title: qsTr("Turn a strum round"), wants: "edit", fretted: true,
          text: qsTr("⊓ is a downstroke and V an upstroke. Click the sign to turn it round, and drag it to open the strum.") },
        { title: qsTr("Write in two voices"), wants: "voice",
          text: qsTr("The notes of the other voice are hollow: click one and its voice is the one you write in. The strip has it too.") },
        { title: qsTr("Draw a crescendo"), wants: "edit",
          text: qsTr("Drag across the Dynamics lane, upwards, and the score writes the hairpin. Click a mark to change it.") },
        { title: qsTr("Open another lane"), wants: "lanes",
          text: qsTr("The lanes button has the pan, the drive and the recording with its wave.") },
        { title: qsTr("Fold what you do not need"), wants: "folds",
          text: qsTr("Every lane has its arrow. Fold the score and a line of tablature stays, each number over its note.") },
        { title: qsTr("Zoom with the wheel"), wants: "zoom",
          text: qsTr("Ctrl and the wheel stretch the time. Ctrl, Shift and the wheel change the height of the rows.") },
        { title: qsTr("Change the instrument"), wants: "track",
          text: qsTr("The pick is there for a guitar, a bass, a banjo or a ukulele. On the drums each row is a piece of the kit.") },
        { title: qsTr("With the pick or without it"), wants: "guitar", fretted: true,
          text: qsTr("Click the pick and the strings, frets, hand and technique go: a plain piano roll is left. The notes stay as they are.") },
        { title: qsTr("Repeat a passage"), wants: "loop",
          text: qsTr("Drag over the numbers of the measures and press play. Click a section to go to it.") }
    ].filter(step => !step.fretted || fretted)

    property bool fretted: false
    property int at: 0
    property bool done: false
    property var before: ({})
    readonly property var step: steps[Math.min(at, steps.length - 1)]
    readonly property var now: ({
            voice: document?.caretVoice ?? 1,
            track: document?.caretTrack ?? 0,
            guitar: roll?.guitar ?? true,
            loop: looping,
            lanes: shownLanes,
            folds: folds,
            zoom: zoom
        })

    function go(to: int) {
        at = (to + steps.length) % steps.length;
        before = Object.assign({}, now);
        done = false;
    }

    onNowChanged: {
        if (step.wants !== "edit" && before[step.wants] !== undefined && before[step.wants] !== now[step.wants])
            done = true;
    }
    Component.onCompleted: {
        fretted = lane?.fretted ?? false;
        go(0);
    }
    Connections {
        target: root.document

        function onHistoryChanged() {
            if (root.step.wants === "edit")
                root.done = true;
        }
    }

    implicitHeight: row.implicitHeight + 10
    color: Theme.accentWash
    Accessible.role: Accessible.Pane
    Accessible.name: qsTr("Guide to the piano roll")

    RowLayout {
        id: row

        x: 12
        width: parent.width - 18
        anchors.verticalCenter: parent.verticalCenter
        spacing: 10

        PlainLabel {
            text: (root.at + 1) + "/" + root.steps.length
            font.pixelSize: Theme.fontCaption
            color: Theme.inkSoft
        }
        PlainLabel {
            objectName: "rollTourTitle"
            text: root.step.title
            font.pixelSize: Theme.fontSmall
            font.weight: Font.DemiBold
            color: Theme.ink
        }
        PlainLabel {
            Layout.fillWidth: true
            text: root.step.text
            wrapMode: Text.WordWrap
            maximumLineCount: 3
            font.pixelSize: Theme.fontSmall
            color: Theme.ink
        }
        Icon {
            objectName: "rollTourDone"
            visible: root.done
            implicitWidth: Theme.scaled(16)
            implicitHeight: implicitWidth
            path: Icons.check
            color: Theme.accentInk
            Accessible.role: Accessible.StaticText
            Accessible.name: qsTr("Done")
        }
        IconButton {
            objectName: "rollTourBack"
            iconPath: Icons.chevronLeft
            tip: qsTr("Previous step")
            onClicked: root.go(root.at - 1)
        }
        IconButton {
            objectName: "rollTourNext"
            iconPath: Icons.chevronRight
            tip: qsTr("Next step")
            checked: root.done
            onClicked: root.go(root.at + 1)
        }
        IconButton {
            objectName: "rollTourClose"
            iconPath: Icons.close
            tip: qsTr("Close the guide")
            onClicked: root.closeRequested()
        }
    }
}
