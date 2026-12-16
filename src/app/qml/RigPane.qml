// SPDX-License-Identifier: AGPL-3.0-or-later
// What the lower panel's Rig tab shows (ADR-0441): the strip of the rig in
// force at the caret's track, or, for a track with no rig, a line that says it
// plays its instrument alone and the rigs that come with the program to start
// from. The strip, the macros beside it and the row of snapshots over it are made
// only while the track has a rig to show.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Item {
    id: root

    required property RigEditor editor
    /// The caret's track's name, for the sentence of a track with no rig.
    property string trackName
    /// The window's meters; none, no meter shows.
    property MeterHub meters: null

    /// The player asks for the track's chain of effects.
    signal effectsRequested()

    Accessible.role: Accessible.Pane
    Accessible.name: qsTr("Rig")

    // The row of snapshots, then the strip with the macros beside it; made only
    // while the track has a rig to show.
    Loader {
        id: snapshotsLoader

        objectName: "rigSnapshotsLoader"
        x: 10
        y: 6
        width: parent.width - 20
        height: item ? item.implicitHeight : 0
        active: root.editor.hasRig
        visible: active
        sourceComponent: RigSnapshots {
            objectName: "rigSnapshots"
            editor: root.editor
        }
    }
    Loader {
        id: macrosLoader

        objectName: "rigMacrosLoader"
        anchors.right: parent.right
        y: strip.y
        width: active && item ? item.implicitWidth : 0
        height: strip.height
        active: root.editor.hasRig && root.editor.macros.length > 0
        visible: active
        sourceComponent: RigMacros {
            objectName: "rigMacros"
            editor: root.editor
            tint: root.editor.track >= 0 ? Theme.trackHue(root.editor.track) : Theme.accent
        }
    }
    Loader {
        id: strip

        objectName: "rigStripLoader"
        y: snapshotsLoader.y + snapshotsLoader.height + 4
        width: parent.width - macrosLoader.width
        height: Math.max(0, parent.height - y)
        active: root.editor.hasRig
        visible: active
        sourceComponent: RigStrip {
            objectName: "rigStrip"
            editor: root.editor
            meters: root.meters
            onEffectsRequested: root.effectsRequested()
        }
    }

    // A track with no rig: choosing one is the first gesture.
    Column {
        objectName: "rigEmpty"
        visible: !root.editor.hasRig
        x: 16
        y: 14
        width: Math.min(parent.width - 32, 640)
        spacing: 12

        PlainLabel {
            objectName: "rigEmptyLine"
            width: parent.width
            wrapMode: Text.Wrap
            text: root.editor.ready
                  ? qsTr("%1 plays its instrument alone. Choose a rig to give it an amp and pedals; its sound then goes through them.")
                        .arg(root.trackName)
                  : qsTr("Put the caret on a track to see its guitar rig.")
            font.pixelSize: Theme.fontBody
            color: Theme.inkSoft
        }
        Flow {
            visible: root.editor.ready
            width: parent.width
            spacing: 8

            Repeater {
                model: root.editor.builtins

                delegate: TextButton {
                    required property var modelData

                    objectName: "rigBuiltin"
                    text: modelData.title
                    enabled: root.editor.ready
                    Accessible.name: qsTr("Choose the rig %1").arg(modelData.title)
                    onClicked: root.editor.loadBuiltin(modelData.name)
                }
            }
        }
    }
}
