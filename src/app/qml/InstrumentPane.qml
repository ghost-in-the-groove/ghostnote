// SPDX-License-Identifier: AGPL-3.0-or-later
// The instrument of the caret's track in the lower panel (ADR-0497): the
// instrument itself, what is under the pointer over it, and under it what
// sounds, what it is tuned to, the pedals of a piano and what the colours say.
import QtQuick
import Ghostnote.App

Item {
    id: root

    required property ScoreDocument document
    required property CaretEditor editor
    required property TimeAxis axis
    required property LowerLanes lanes
    /// The tab's name and icon.
    required property string title
    required property string kind
    property bool playing: false
    /// A press writes its note, or takes it away.
    property bool editing: false
    readonly property bool menuOpen: menu.item?.opened ?? false
    readonly property alias view: view
    /// Sustain, sostenuto and una corda, held down.
    property list<bool> pedals: [false, false, false]
    readonly property bool pedalled: foot.shown && view.kind === "keyboard" && view.options.pedals === true
    readonly property int track: document ? document.caretTrack : -1

    /// A note pressed is to sound, on and on when it `rings`.
    signal audition(int midi, int string, int fret, bool rings, bool soft)

    function toggleMenu(button: Item) {
        if (menuOpen) {
            closeMenu();
            return;
        }
        menu.active = true;
        const show = menu.item as InstrumentShow;
        show.parent = button;
        show.open();
    }
    function closeMenu() {
        (menu.item as InstrumentShow)?.close();
    }

    onTrackChanged: {
        editing = false;
        pedals = [false, false, false];
    }

    InstrumentView {
        id: view

        objectName: "instrumentView"
        width: parent.width
        height: parent.height - foot.height
        document: root.document
        editor: root.editor
        axis: root.axis
        playing: root.playing
        editing: root.editing && !root.playing
        optionsState: root.lanes?.instrumentOptions ?? ""
        stringHues: Theme.stringHues
        surface: Theme.surface
        bar: Theme.bar
        lineColour: Theme.line
        ink: Theme.ink
        inkSoft: Theme.inkSoft
        font.pixelSize: Theme.fontCaption
        activeFocusOnTab: true
        Accessible.role: Accessible.Pane
        Accessible.name: root.title
        Accessible.description: chordName.length > 0 ? chordName + ": " + notes : notes
        onNoteAuditionRequested: (midi, string, fret) => {
            const pedalled = root.pedalled;
            root.audition(midi, string, fret, pedalled && (root.pedals[0] || root.pedals[1]), pedalled && root.pedals[2]);
        }
    }

    Rectangle {
        visible: view.pointed.length > 0
        anchors.horizontalCenter: parent.horizontalCenter
        y: 3
        width: Math.min(parent.width - 12, pointed.implicitWidth + Theme.scaled(22))
        height: pointed.implicitHeight + Theme.scaled(10)
        radius: Theme.scaled(7)
        color: "#f0101116"
        border.color: "#1affffff"

        PlainLabel {
            id: pointed

            objectName: "instrumentPointed"
            anchors.centerIn: parent
            width: Math.min(implicitWidth, parent.width - Theme.scaled(12))
            tells: false
            text: view.pointed
            color: "#efeff7"
            font.pixelSize: Theme.fontSmall
            elide: Text.ElideRight
        }
    }

    Item {
        id: foot

        readonly property bool shown: root.height - Theme.scaled(30) >= 0.8 * view.leastHeight

        anchors.bottom: parent.bottom
        width: parent.width
        height: shown ? Theme.scaled(30) : 0
        visible: shown

        Rectangle {
            anchors.fill: parent
            color: Theme.bar
        }
        Row {
            id: told

            x: Theme.scaled(16)
            anchors.verticalCenter: parent.verticalCenter
            width: Math.max(0, (root.pedalled ? pedalRow.x : legend.x) - x - Theme.scaled(12))
            height: parent.height
            spacing: Theme.scaled(10)
            clip: true

            component Said: PlainLabel {
                height: told.height
                verticalAlignment: Text.AlignVCenter
                tells: false
                color: Theme.inkSoft
                font.pixelSize: Theme.fontSmall
            }

            Said {
                id: chord

                objectName: "instrumentChord"
                visible: text.length > 0
                text: view.editing ? qsTr("Editing") : view.chordName
                font.weight: Font.DemiBold
                color: Theme.accentInk
            }
            Said {
                objectName: "instrumentNotes"
                text: view.notes
                elide: Text.ElideRight
                width: Math.min(implicitWidth, Math.max(0, told.width - (chord.visible ? chord.width + told.spacing : 0)))
            }
            Rectangle {
                visible: root.width >= Theme.scaled(520)
                anchors.verticalCenter: parent.verticalCenter
                width: 1
                height: Theme.scaled(14)
                color: Theme.line
            }
            Said {
                objectName: "instrumentAbout"
                visible: root.width >= Theme.scaled(520)
                text: view.about
            }
        }
        Row {
            id: pedalRow

            visible: root.pedalled
            anchors.right: legend.left
            anchors.rightMargin: Theme.scaled(16)
            anchors.verticalCenter: parent.verticalCenter
            spacing: Theme.scaled(5)

            Repeater {
                model: root.width >= Theme.scaled(520) ? [qsTr("Sustain"), qsTr("Sostenuto"), qsTr("Una corda")]
                                                       : [qsTr("Sustain")]

                Chip {
                    required property string modelData
                    required property int index

                    implicitHeight: Theme.scaled(23)
                    fontSize: Theme.fontCaption
                    sidePadding: 8
                    text: modelData
                    on: root.pedals[index]
                    onClicked: {
                        const next = Array.from(root.pedals);
                        next[index] = !next[index];
                        root.pedals = next;
                    }
                }
            }
        }
        PlayLegend {
            id: legend

            anchors.right: parent.right
            anchors.rightMargin: Theme.scaled(16)
            anchors.verticalCenter: parent.verticalCenter
            lit: view.lit
            next: view.nextLit
            showsNext: view.options.next === true
        }
    }

    // Made the first time it is asked for.
    Loader {
        id: menu

        active: false
        sourceComponent: InstrumentShow {
            view: root.view
            document: root.document
            title: root.title
            kind: root.kind
            onChosen: options => root.lanes.instrumentOptions = options
        }
    }
}
