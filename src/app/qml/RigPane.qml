// SPDX-License-Identifier: AGPL-3.0-or-later
// What the lower panel's Rig tab shows (ADR-0441): the strip of the rig in
// force at the caret's track, or, for a track with no rig, a line that says it
// plays its instrument alone and the rigs that come with the program to start
// from. The strip, or the board when the player edits the rig (ADR-0441, section
// 6), the macros beside it and the row of snapshots over it are made only while
// the track has a rig to show, and only the face that is shown.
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

    // Whoever shows the tab takes the browser away with it: the rig heard in
    // place of the song's goes with the browser (RigBrowser).
    Component.onDestruction: {
        if (root.editor) {
            root.editor.browsing = false;
            root.editor.costs.wanted = false;
        }
    }

    // The rig's costs, clips and level are read only while the tab shows a rig
    // (ADR-0441, section 9): a hidden tab asks for nothing.
    Binding {
        target: root.editor.costs
        property: "wanted"
        value: root.visible && root.editor.hasRig
        restoreMode: Binding.RestoreNone
    }

    // A rig file dropped on the tab is chosen; a capture or a cabinet's
    // response is offered a new block where it belongs (ADR-0441, section 7).
    DropArea {
        objectName: "rigDrop"
        anchors.fill: parent
        keys: ["text/uri-list"]
        onEntered: drag => {
            let wanted = false;
            let file = false;
            for (const url of drag.urls) {
                const name = url.toString().toLowerCase();
                if (name.endsWith(".ghostrig"))
                    wanted = true;
                else if (name.endsWith(".nam") || name.endsWith(".wav"))
                    file = true;
            }
            drag.accepted = (wanted || (file && root.editor.hasRig)) && root.editor.ready;
        }
        onDropped: drop => {
            for (const url of drop.urls) {
                const name = url.toString().toLowerCase();
                if (name.endsWith(".ghostrig")) {
                    root.editor.chooseRigFile(url.toString());
                    return;
                }
            }
            root.editor.files.drop(drop.urls, 0);
        }
    }

    // Clears every clip light (input and blocks) from the keyboard as well as
    // Sound > Rig.
    TextButton {
        id: clearClipsButton

        objectName: "rigClearClips"
        visible: root.editor.hasRig && root.editor.costs.anyClipped
        anchors.right: boardButton.left
        anchors.rightMargin: 6
        y: 4
        implicitHeight: boardButton.implicitHeight
        kind: "danger"
        text: qsTr("Clear clips")
        Accessible.name: qsTr("Clear the clip lights")
        onClicked: root.editor.costs.clearClips()
    }

    // The door between the strip and the board: "Edit rig" and back.
    TextButton {
        id: boardButton

        objectName: "rigBoardButton"
        visible: root.editor.hasRig
        anchors.right: parent.right
        anchors.rightMargin: 10
        y: 4
        iconPath: root.editor.board ? Icons.strip : Icons.board
        text: root.editor.board ? qsTr("Quick view") : qsTr("Edit rig")
        Accessible.name: root.editor.board ? qsTr("Back to the quick view of the rig")
                                           : qsTr("Edit the rig on its board")
        onClicked: root.editor.board = !root.editor.board
    }

    // The row of snapshots, then the strip or the board with the macros beside
    // it; made only while the track has a rig to show.
    Loader {
        id: snapshotsLoader

        objectName: "rigSnapshotsLoader"
        x: 10
        y: 6
        width: parent.width - 20 - (boardButton.visible ? boardButton.width + 8 : 0)
               - (clearClipsButton.visible ? clearClipsButton.width + 6 : 0)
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
        active: root.editor.hasRig && !root.editor.board
        visible: active
        sourceComponent: RigStrip {
            objectName: "rigStrip"
            editor: root.editor
            meters: root.meters
            onEffectsRequested: root.effectsRequested()
            onBoardRequested: root.editor.board = true
        }
    }
    Loader {
        id: boardLoader

        objectName: "rigBoardLoader"
        y: strip.y
        width: strip.width
        height: strip.height
        active: root.editor.hasRig && root.editor.board
        visible: active
        sourceComponent: RigBoard {
            objectName: "rigBoard"
            editor: root.editor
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
        TextButton {
            objectName: "rigChooseButton"
            visible: root.editor.ready
            kind: "main"
            text: qsTr("Choose a rig…")
            Accessible.name: qsTr("Choose a rig for %1").arg(root.trackName)
            onClicked: root.editor.browse()
        }
    }

    // What the last change of rig did that the player should know.
    Rectangle {
        id: noticeBar

        objectName: "rigNotice"
        visible: root.editor.notice.length > 0 && !root.editor.browsing
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 6
        x: 10
        width: Math.min(parent.width - 20, noticeRow.implicitWidth + 16)
        height: Theme.toolSmall
        radius: Theme.radiusSmall
        color: Theme.accentWash
        Accessible.role: Accessible.StaticText
        Accessible.name: root.editor.notice

        Row {
            id: noticeRow

            x: 8
            anchors.verticalCenter: parent.verticalCenter
            spacing: 8

            PlainLabel {
                anchors.verticalCenter: parent.verticalCenter
                text: root.editor.notice
                font.pixelSize: Theme.fontSmall
                color: Theme.accentInk
                Accessible.ignored: true
            }
            IconButton {
                anchors.verticalCenter: parent.verticalCenter
                iconPath: Icons.close
                implicitWidth: 22
                implicitHeight: 22
                tip: qsTr("Dismiss")
                Accessible.name: qsTr("Dismiss the notice")
                onClicked: root.editor.clearNotice()
            }
        }
    }

    // What the files say that no block's view is open to say: a file refused, a
    // file dropped that waits for its block.
    FilesNotice {
        id: filesNotice

        objectName: "rigFilesNotice"
        files: root.editor.files
        enabledHere: !root.editor.files.active && !root.editor.browsing
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 6 + Theme.toolSmall + 6
        x: 10
        width: parent.width - 20
    }

    // The browser of rigs, over everything the tab shows; made only while open.
    Loader {
        id: browserLoader

        objectName: "rigBrowserLoader"
        anchors.fill: parent
        active: root.editor.browsing
        visible: active
        sourceComponent: RigBrowserView {
            objectName: "rigBrowser"
            editor: root.editor
            trackName: root.trackName
        }
    }
}
