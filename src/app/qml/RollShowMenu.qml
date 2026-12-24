// SPDX-License-Identifier: AGPL-3.0-or-later
// What the piano roll shows, and how tall its rows are (ADR-0487).
import QtQuick
import Ghostnote.App

AppMenu {
    id: menu

    property RollState roll: null
    property NotesLaneView lane: null
    readonly property bool guitar: (lane?.fretted ?? false) && (roll?.guitar ?? false)

    /// The guide is open, and the score folded where it can be.
    property bool tour: false
    property bool canFoldScore: false
    property bool scoreFolded: false

    signal tourToggled
    signal scoreFoldToggled

    previewIcon: Icons.eye
    previewTitle: qsTr("Piano roll")

    component Shown: AppMenuItem {
        property string key
        property bool on: false

        chosen: on
        previewTitle: on ? qsTr("Hide %1").arg(text) : qsTr("Show %1").arg(text)
        previewIcon: on ? Icons.eyeOff : Icons.eye
        onTriggered: menu.roll?.show(key, !on)
    }

    Shown {
        objectName: "rollShowAids"
        key: "guitar"
        text: qsTr("Strings, frets, hand and technique")
        on: menu.roll?.guitar ?? true
        shown: menu.lane?.fretted ?? false
    }
    AppMenuItem {
        objectName: "rollRowsStrings"
        text: qsTr("Rows by strings")
        shown: menu.guitar
        chosen: menu.roll?.strings ?? false
        previewTitle: text
        onTriggered: menu.roll?.put("view", chosen ? "keys" : "strings", "keys")
    }
    Shown {
        objectName: "rollShowLines"
        key: "lines"
        text: qsTr("Lines of the strings")
        on: menu.roll?.lines ?? true
        shown: menu.guitar
    }
    Shown {
        objectName: "rollShowHand"
        key: "hand"
        text: qsTr("Position of the hand")
        on: menu.roll?.hand ?? true
        shown: menu.guitar
    }
    Shown {
        objectName: "rollShowTechnique"
        key: "technique"
        text: qsTr("Technique and strums")
        on: menu.roll?.technique ?? true
        shown: menu.guitar
    }
    Shown {
        objectName: "rollShowNames"
        key: "names"
        text: qsTr("Names of the notes")
        on: menu.roll?.names ?? true
    }
    Shown {
        objectName: "rollShowOthers"
        key: "others"
        text: qsTr("Other tracks")
        on: menu.roll?.others ?? true
    }
    Shown {
        objectName: "rollShowSections"
        key: "sections"
        text: qsTr("Sections of the song")
        on: menu.roll?.sections ?? true
    }
    Shown {
        objectName: "rollShowChords"
        key: "chords"
        text: qsTr("Chords")
        on: menu.roll?.chords ?? true
    }
    AppMenuSeparator {
        visible: menu.guitar
        height: visible ? implicitHeight : 0
    }
    AppMenuItem {
        objectName: "rollColourTrack"
        text: qsTr("Colour of the track")
        shown: menu.guitar
        chosen: !(menu.roll?.byString ?? false)
        previewTitle: text
        onTriggered: menu.roll?.put("colour", "track", "track")
    }
    AppMenuItem {
        objectName: "rollColourString"
        text: qsTr("Colour of the string")
        shown: menu.guitar
        chosen: menu.roll?.byString ?? false
        previewTitle: text
        onTriggered: menu.roll?.put("colour", "string", "track")
    }
    AppMenuSeparator {}
    AppMenuItem {
        objectName: "rollRowsTaller"
        text: qsTr("Taller rows")
        iconPath: Icons.plus
        onTriggered: menu.lane?.zoomRows(1.25, (menu.lane?.height ?? 0) / 2)
    }
    AppMenuItem {
        objectName: "rollRowsShorter"
        text: qsTr("Shorter rows")
        iconPath: Icons.minus
        onTriggered: menu.lane?.zoomRows(0.8, (menu.lane?.height ?? 0) / 2)
    }
    AppMenuItem {
        objectName: "rollRowsFit"
        text: qsTr("Rows that fit the notes")
        chosen: menu.lane?.fitted ?? true
        onTriggered: menu.lane?.fitRows()
    }
    AppMenuSeparator {}
    AppMenuItem {
        objectName: "rollFoldScoreItem"
        text: qsTr("Fold the score")
        shown: menu.canFoldScore
        chosen: menu.scoreFolded
        onTriggered: menu.scoreFoldToggled()
    }
    AppMenuItem {
        objectName: "rollTourItem"
        text: qsTr("Guide to the piano roll")
        chosen: menu.tour
        onTriggered: menu.tourToggled()
    }
}
