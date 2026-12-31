// SPDX-License-Identifier: AGPL-3.0-or-later
// The line of help under the piano roll (ADR-0487): what is under the pointer,
// and what the mouse and the keys do with it.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Rectangle {
    id: root

    property NotesLaneView lane: null
    property RollGuideView guide: null
    property PitchHeaderView keys: null
    property ScoreDocument document: null
    /// Said in place of what is under the pointer: {title, does: [[how, what]]}.
    property var said: null
    /// The guide is open.
    property bool tour: false

    signal tourToggled

    readonly property bool fretted: lane?.fretted ?? false
    readonly property bool drums: lane?.percussion ?? false
    readonly property int chosen: document?.rollSelectionCount ?? 0

    // The lane's own keys, which the key map does not hold.
    readonly property bool mac: Qt.platform.os === "osx"
    readonly property string alt: mac ? "⌥ " : "Alt + "
    readonly property string control: mac ? "⌘ " : "Ctrl + "

    // Ways of the mouse are drawn; anything else is a key.
    readonly property string rowKeys: control + qsTr("Shift + wheel")
    readonly property string timeKeys: control + qsTr("wheel")
    readonly property var marks: ({
            click: Icons.mouseClick,
            drag: Icons.mouseDrag,
            right: Icons.mouseRight,
            wheel: Icons.mouseWheel
        })

    readonly property var now: said ?? ofGuide() ?? ofKeys() ?? ofLane()

    function ofGuide(): var {
        const name = guide?.pointedName ?? "";
        switch (guide?.pointing ?? "") {
        case "measures":
        case "loop":
            return { title: qsTr("Measures"),
                     does: [["click", qsTr("play from there")], ["drag", qsTr("repeat that passage")]] };
        case "section":
            return { title: name, does: [["click", qsTr("go to this section")]] };
        case "hand":
            return { title: qsTr("The hand: %1").arg(name), does: [["click", qsTr("select those notes")]] };
        case "technique":
            return { title: name, does: [["click", qsTr("select its notes")]] };
        case "stroke":
            return { title: name, does: [["click", qsTr("turn it round")]] };
        case "strum":
            return { title: name, does: [["click", qsTr("turn it round")],
                                         ["drag", qsTr("to the right: more open")]] };
        case "strumming":
            return { title: name, does: [["drag", qsTr("to the right: more open")]] };
        }
        return null;
    }
    function ofKeys(): var {
        const string = keys?.pointedString ?? 0;
        if (string === 0)
            return null;
        return { title: qsTr("String %1").arg(string),
                 does: [["click", lane?.soloString === string ? qsTr("see them all")
                                                              : qsTr("see only this one")],
                        [rowKeys, qsTr("height of the rows")]] };
    }
    function ofLane(): var {
        const name = lane?.pointedName ?? "";
        const frets = fretted ? [["0–9", qsTr("change the fret")]] : [];
        switch (lane?.pointing ?? "") {
        case "note":
            return { title: name,
                     does: [["drag", lane.stringRows ? qsTr("to another row: the same note on another string")
                                                     : qsTr("move it")],
                            ["drag", qsTr("from its edge: longer")], ...frets,
                            ["right", qsTr("technique and more")],
                            [qsTr("Del"), qsTr("delete")]] };
        case "edge":
            return { title: name, does: [["drag", qsTr("longer or shorter")]] };
        case "bend":
            return { title: name, does: [["drag", qsTr("up or down: how far it goes")],
                                         ["drag", qsTr("sideways: when")]] };
        case "join":
            return { title: name, does: [["click", qsTr("select its notes")]] };
        case "other":
            return { title: name, does: [["click", qsTr("go to that track")]] };
        case "clear":
            return { title: "", does: [["click", qsTr("let the selection go")],
                                       ["drag", qsTr("select others")], ...ofChosen().does] };
        case "free":
            return { title: name, does: [["click", qsTr("write this note")], ["drag", qsTr("select several")],
                                         ["wheel", qsTr("move about")], [timeKeys, qsTr("zoom in")],
                                         [rowKeys, qsTr("height of the rows")]] };
        case "gap":
            return ofGap();
        case "taken":
            return { title: "", does: [["click", fretted ? qsTr("no string is free here")
                                                         : qsTr("there is a note here")],
                                       ["drag", qsTr("select several")], ["wheel", qsTr("move about")],
                                       [timeKeys, qsTr("zoom in")]] };
        }
        return chosen > 0 ? ofChosen()
             : !(lane?.clickWrites ?? false) ? ofGap()
             : { title: "", does: [["click", qsTr("on a gap: write a note")],
                                   ["drag", qsTr("on a gap: select several")],
                                   ["right", qsTr("more options")],
                                   [timeKeys, qsTr("zoom in")],
                                   [rowKeys, qsTr("height of the rows")]] };
    }
    // A gap while clicks do not write.
    function ofGap(): var {
        return { title: "", does: [["right", qsTr("add a note here")], ["drag", qsTr("select several")],
                                   ["wheel", qsTr("move about")], [timeKeys, qsTr("zoom in")],
                                   [rowKeys, qsTr("height of the rows")]] };
    }
    function ofChosen(): var {
        const does = [];
        if (fretted && chosen === 1)
            does.push(["0–9", qsTr("change the fret")]);
        does.push([alt + "↑ ↓", drums ? qsTr("another drum") : qsTr("semitone")]);
        if (fretted)
            does.push([control + "↑ ↓", qsTr("string")]);
        does.push([control + "← →", qsTr("move")]);
        does.push(["+ −", qsTr("longer or shorter")]);
        does.push([control + "C", qsTr("copy")]);
        does.push([qsTr("Del"), qsTr("delete")]);
        return { title: qsTr("%n note(s) selected", "", chosen), does: does };
    }

    implicitHeight: Theme.scaled(26)
    color: Theme.desk
    clip: true
    Accessible.role: Accessible.StatusBar
    Accessible.name: [now.title, ...now.does.map(each => each[1])].filter(text => text.length > 0).join(" · ")

    Rectangle {
        width: parent.width
        height: 1
        color: Theme.line
    }
    Row {
        id: row

        x: 12
        height: parent.height
        spacing: 14

        PlainLabel {
            anchors.verticalCenter: parent.verticalCenter
            visible: text.length > 0
            text: root.now.title
            font.pixelSize: Theme.fontSmall
            font.weight: Font.DemiBold
            color: Theme.ink
        }
        Repeater {
            model: root.now.does

            delegate: Row {
                id: way

                required property var modelData
                readonly property string mark: root.marks[modelData[0]] ?? ""

                anchors.verticalCenter: parent?.verticalCenter
                spacing: 5
                // What does not fit whole is left out.
                opacity: x + width <= help.x - 24 ? 1 : 0

                Icon {
                    anchors.verticalCenter: parent.verticalCenter
                    visible: way.mark.length > 0
                    width: Theme.scaled(16)
                    height: width
                    path: way.mark
                    color: Theme.accentInk
                }
                KeyCap {
                    anchors.verticalCenter: parent.verticalCenter
                    visible: way.mark.length === 0
                    keys: way.mark.length === 0 ? way.modelData[0] : ""
                }
                PlainLabel {
                    anchors.verticalCenter: parent.verticalCenter
                    text: way.modelData[1]
                    font.pixelSize: Theme.fontSmall
                    color: Theme.inkSoft
                }
            }
        }
    }
    IconButton {
        id: help

        objectName: "rollTourOpen"
        anchors.right: parent.right
        anchors.rightMargin: 6
        anchors.verticalCenter: parent.verticalCenter
        height: parent.height - 2
        padding: 3
        iconPath: Icons.help
        tip: qsTr("Guide to the piano roll, step by step")
        checked: root.tour
        onClicked: root.tourToggled()
    }
}
