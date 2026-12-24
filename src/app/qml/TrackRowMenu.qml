// SPDX-License-Identifier: AGPL-3.0-or-later
// What a track's row can do and does not show, in either panel of tracks
// (ADR-0492): a control the row has is not here again.
pragma ComponentBehavior: Bound
import QtQuick
import Ghostnote.App

AppMenu {
    id: root

    required property ScoreDocument document
    /// The panel of the tracks in view, where reading them is chosen.
    property bool sight: false
    /// What the rows show now.
    property bool names: true
    property bool readings: false
    property bool switches: true

    property int track: -1
    readonly property var row: visible && document ? document.tracks[track] ?? ({}) : ({})
    readonly property int reading: readingOf(track, document?.view, document?.mixedViews)

    signal renameRequested(int track)
    /// The changes of its volume or its pan, in the piano roll.
    signal laneRequested(int track, string parameter)

    /// Opens for `track` at the pointer, or by `under` for the keyboard.
    function openFor(track: int, under: Item) {
        root.track = track;
        if (under)
            popup(under, Theme.scaled(24), under.height / 2);
        else
            popup();
    }
    // The document's view changes with any track's.
    function readingOf(track: int, shared: var, mixed: var): int {
        return document && track >= 0 ? document.trackView(track) : ScoreDocument.Both;
    }

    component Reading: AppMenuItem {
        required property int view

        shown: root.sight && !root.readings && root.row.fretted === true
        chosen: root.reading === view
        onTriggered: {
            root.document.setTrackView(root.track, view);
            root.document.setTrackVisible(root.track, true);
        }
    }

    AppMenuItem {
        objectName: "trackRowRename"
        text: qsTr("Rename")
        keys: "F2"
        enabled: root.names
        disabledReason: qsTr("Widen the panel to change the name.")
        onTriggered: root.renameRequested(root.track)
    }
    AppMenuItem {
        objectName: "trackRowShown"
        text: qsTr("In view in the score")
        shown: !root.sight
        chosen: root.row.visible === true
        onTriggered: root.document.toggleTrackVisible(root.track)
    }
    AppMenuItem {
        objectName: "trackRowOnly"
        text: qsTr("Only this one in the score")
        keys: root.sight ? qsTr("Alt+click") : ""
        onTriggered: root.document.showOnlyTrack(root.track)
    }
    AppMenuHeading {
        title: qsTr("Read as")
        shown: root.sight && !root.readings && root.row.fretted === true
    }
    Reading {
        text: qsTr("Notation and tablature")
        view: ScoreDocument.Both
    }
    Reading {
        text: qsTr("Notation")
        view: ScoreDocument.Standard
    }
    Reading {
        text: qsTr("Tablature")
        view: ScoreDocument.Tablature
    }
    AppMenuItem {
        objectName: "trackRowTabRhythm"
        text: qsTr("Rhythm on the tablature")
        shown: root.sight && root.row.fretted === true && root.reading === ScoreDocument.Tablature
        chosen: shows(root.track, root.document?.tabRhythm, root.document?.mixedTabRhythms)
        // As readingOf().
        function shows(track: int, shared: var, mixed: var): bool {
            return root.document && track >= 0
                    && root.document.trackTabRhythm(track) !== ScoreDocument.TabRhythmHide;
        }
        onTriggered: root.document.setTrackTabRhythm(root.track, chosen ? ScoreDocument.TabRhythmHide
                                                                        : ScoreDocument.TabRhythmAuto)
    }
    AppMenuSeparator {
        visible: !root.switches
        height: visible ? implicitHeight : 0
    }
    AppMenuItem {
        text: qsTr("Mute")
        shown: !root.switches
        chosen: root.row.mute === true
        onTriggered: hand.toggle("mute")
    }
    AppMenuItem {
        text: qsTr("Solo")
        shown: !root.switches
        chosen: root.row.solo === true
        onTriggered: hand.toggle("solo")
    }
    AppMenuItem {
        objectName: "trackRowVolumeLane"
        text: qsTr("Volume changes in the piano roll")
        shown: root.row.mixLane?.volume !== undefined
        onTriggered: root.laneRequested(root.track, "volume")
    }
    AppMenuItem {
        objectName: "trackRowPanLane"
        text: qsTr("Pan changes in the piano roll")
        shown: root.row.mixLane?.pan !== undefined
        onTriggered: root.laneRequested(root.track, "pan")
    }
    AppMenuSeparator {
        visible: !root.sight
        height: visible ? implicitHeight : 0
    }
    AppMenuItem {
        objectName: "trackRowRemove"
        text: qsTr("Remove track")
        shown: !root.sight
        enabled: (root.document?.trackNames.length ?? 0) > 1
        disabledReason: qsTr("A song has one track at least.")
        onTriggered: root.document.removeTrack(root.track)
    }

    ChannelMix {
        id: hand

        document: root.document
        channel: root.track
    }
}
