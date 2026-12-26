// SPDX-License-Identifier: AGPL-3.0-or-later
// What the instrument of the lower panel looks like and what it shows
// (ADR-0497). What is of the instrument is kept for each: a guitar in maple
// leaves the bass as it is.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Sheet {
    id: root

    required property InstrumentView view
    required property ScoreDocument document
    required property string title
    required property string kind

    /// The options of the view are to be `options`.
    signal chosen(string options)

    property bool below: false
    property real room: 0

    readonly property bool neck: view.kind === "fretboard"
    readonly property bool keys: view.kind === "keyboard" || view.kind === "bars"

    function choose(option: string, value: string) {
        chosen(view.withOption(option, value));
    }

    objectName: "instrumentShow"
    // Over the button, where the instrument stays in sight, unless it has only
    // room under it.
    x: parent ? parent.width - width : 0
    y: below ? parent.height + 4 : -height - 4
    width: Theme.scaled(330)
    height: Math.min(implicitHeight, room)
    margins: 6
    padding: Theme.scaled(16)
    topPadding: Theme.scaled(8)
    bottomPadding: Theme.scaled(12)
    focus: true
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent
    exit: null
    onAboutToShow: {
        const over = parent.mapToItem(null, 0, 0).y - 10;
        const under = Overlay.overlay.height - over - parent.height - 20;
        below = under > over && over < Math.min(implicitHeight, Theme.scaled(435));
        room = Math.max(Theme.scaled(134), below ? under : over);
    }

    /// A name and the list its value is picked from.
    component Choice: Item {
        id: choice

        required property string option
        required property string text
        required property var values
        required property var names

        visible: names.length > 1
        width: parent?.width ?? 0
        height: Theme.scaled(28)

        PlainLabel {
            anchors.verticalCenter: parent.verticalCenter
            width: parent.width - picker.width - Theme.scaled(8)
            text: choice.text
            color: Theme.ink
            font.pixelSize: Theme.fontBody
            elide: Text.ElideRight
        }
        Picker {
            id: picker

            objectName: "instrumentShow-" + choice.option
            anchors.right: parent.right
            width: Math.round(parent.width * 0.55)
            implicitHeight: Theme.scaled(28)
            font.pixelSize: Theme.fontSmall
            filled: true
            model: choice.names
            currentIndex: Math.max(0, choice.values.indexOf(String(root.view.options[choice.option])))
            Accessible.name: choice.text
            onActivated: index => root.choose(choice.option, choice.values[index])
        }
    }
    component Turned: SwitchRow {
        required property string option

        objectName: "instrumentShow-" + option
        width: parent?.width ?? 0
        on: root.view.options[option] === true
        onTurned: on => root.choose(option, on ? "1" : "0")
    }

    contentItem: Item {
        implicitHeight: top.height + Theme.scaled(7) + all.height

        Item {
            id: top

            width: parent.width
            height: Theme.scaled(34)

            TabIcon {
                id: drawing

                anchors.verticalCenter: parent.verticalCenter
                kind: root.kind
                color: Theme.accentInk
            }
            PlainLabel {
                anchors.verticalCenter: parent.verticalCenter
                anchors.left: drawing.right
                anchors.leftMargin: Theme.scaled(7)
                anchors.right: restore.left
                text: root.title
                color: Theme.ink
                font.pixelSize: Theme.fontBody
                font.weight: Font.DemiBold
                elide: Text.ElideRight
            }
            IconButton {
                id: restore

                objectName: "instrumentShowRestore"
                anchors.right: shut.left
                anchors.verticalCenter: parent.verticalCenter
                iconPath: Icons.restore
                tip: qsTr("Restore the view")
                onClicked: root.chosen(root.view.withoutOptions())
            }
            IconButton {
                id: shut

                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                iconPath: Icons.close
                tip: qsTr("Close")
                onClicked: root.close()
            }
        }
        Rectangle {
            y: top.height
            width: parent.width
            height: 1
            color: Theme.line
        }
        Flickable {
            id: rows

            anchors.fill: parent
            anchors.topMargin: top.height + Theme.scaled(7)
            contentWidth: width
            contentHeight: all.height
            boundsBehavior: Flickable.StopAtBounds
            clip: contentHeight > height
            ScrollBar.vertical: Scroll {}

            Column {
                id: all

                width: rows.width
                spacing: Theme.scaled(6)

                Choice {
                    option: "view"
                    text: qsTr("View")
                    values: ["own", "keyboard"]
                    names: ["piano", "other"].includes(root.view.body) ? []
                           : [["guitar", "bass", "folk", "fretless"].includes(root.view.body) ? qsTr("Fretboard")
                              : ["marimba", "xylophone", "vibraphone"].includes(root.view.body) ? qsTr("Bars")
                              : root.view.body === "voice" ? qsTr("Range")
                              : root.view.body === "trumpet" ? qsTr("Valves") : qsTr("Fingering"), qsTr("Keyboard")]
                }
                Item {
                    id: sound

                    readonly property var programs: root.view.sounds

                    visible: programs.length > 1
                    width: parent.width
                    height: Theme.scaled(28)

                    PlainLabel {
                        anchors.verticalCenter: parent.verticalCenter
                        text: qsTr("Sound")
                        color: Theme.ink
                        font.pixelSize: Theme.fontBody
                    }
                    Picker {
                        objectName: "instrumentShow-sound-of-track"
                        anchors.right: parent.right
                        width: Math.round(parent.width * 0.55)
                        implicitHeight: Theme.scaled(28)
                        font.pixelSize: Theme.fontSmall
                        filled: true
                        model: sound.programs.map(each => each.name)
                        currentIndex: sound.programs.findIndex(each => each.program === root.view.program)
                        Accessible.name: qsTr("Sound")
                        onActivated: index => root.document.setTrackProgram(root.document.caretTrack, sound.programs[index].program)
                    }
                }
                Choice {
                    option: "style"
                    text: qsTr("Style")
                    values: ["0", "1", "2", "3"]
                    names: root.neck ? [qsTr("Modern"), qsTr("Realistic"), qsTr("Classic"), qsTr("Studio")]
                           : root.view.kind === "keyboard" ? [qsTr("Classic"), qsTr("Modern"), qsTr("Realistic"), qsTr("Studio")]
                           : root.view.kind === "bars" ? [qsTr("Wood"), qsTr("Metal"), qsTr("Studio"), qsTr("Rainbow")] : []
                }
                Choice {
                    option: "material"
                    text: qsTr("Material")
                    values: ["0", "1", "2", "3", "4"]
                    names: !root.neck ? []
                           : [qsTr("Rosewood"), qsTr("Maple"), qsTr("Ebony"), qsTr("Walnut")]
                             .concat(root.view.options.material === "4" ? [qsTr("Plain colour")] : [])
                }
                Choice {
                    option: "frets"
                    text: root.view.body === "fretless" ? qsTr("Positions") : qsTr("Frets")
                    values: ["0", "12", "15", "19", "21", "22", "24"]
                    names: root.neck ? [qsTr("Auto"), "12", "15", "19", "21", "22", "24"] : []
                }
                Turned {
                    option: "left"
                    visible: root.neck
                    text: qsTr("Left-handed neck")
                }
                Choice {
                    option: "keys"
                    text: root.view.kind === "bars" ? qsTr("Bars") : qsTr("Keys")
                    values: ["0", "25", "49", "61", "76", "88"]
                    names: root.keys ? [qsTr("Auto"), "25", "49", "61", "76", "88"] : []
                }
                Choice {
                    option: "named"
                    text: qsTr("Labels")
                    values: ["all", "c", "played"]
                    names: root.keys ? [qsTr("All"), qsTr("C only"), qsTr("Those that sound")] : []
                }
                Turned {
                    option: "pedals"
                    visible: root.view.kind === "keyboard"
                    text: qsTr("Pedals")
                }

                Item {
                    width: 1
                    height: 1
                }
                Rectangle {
                    width: parent.width
                    height: 1
                    color: Theme.line
                }
                PlainLabel {
                    topPadding: Theme.scaled(3)
                    text: qsTr("Marks").toUpperCase()
                    color: Theme.inkSoft
                    font.pixelSize: Theme.fontCaption
                    font.letterSpacing: 1
                }
                Choice {
                    option: "labels"
                    text: qsTr("Notes")
                    values: ["solfege", "letters", "degrees", "none", "midi"]
                    names: [qsTr("Do, Re, Mi"), "C, D, E", qsTr("Degrees"), qsTr("Hidden"), "MIDI"]
                }
                Choice {
                    option: "overlay"
                    text: qsTr("Highlight")
                    values: ["none", "chord", "scale"]
                    names: root.neck || root.keys ? [qsTr("Nothing"), qsTr("Chord"), qsTr("Scale")] : []
                }
                Turned {
                    option: "others"
                    visible: root.neck || root.keys
                    text: qsTr("Other tracks")
                }
                Turned {
                    option: "hand"
                    visible: root.neck && root.view.body !== "fretless"
                    text: qsTr("Position of the hand")
                }
                Turned {
                    option: "next"
                    text: qsTr("Next step")
                }
                Turned {
                    option: "sound"
                    text: qsTr("Sound when pressed")
                }
            }
        }
    }
}
