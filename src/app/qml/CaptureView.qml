// SPDX-License-Identifier: AGPL-3.0-or-later
// A capture block's own view (ADR-0441, section 7): the file it plays with its
// name, author and licence (which the player states, as no capture does), the
// gear it was made of, its tone type and what it can play, and the size it
// plays now and why. The Quality control is among the knobs below. A file is
// chosen from a dialog or dropped here.
import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import Ghostnote.App

Item {
    id: root

    required property EffectEditor editor
    /// The files of the rig the editor shows.
    required property RigFiles files
    property MeterHub meters: null
    property string chainPoint
    property color tint: Theme.accent

    readonly property var capture: files.capture
    readonly property int most: 1

    implicitHeight: Math.min(420, content.implicitHeight + 16)
    Accessible.role: Accessible.Grouping
    Accessible.name: qsTr("Capture")

    property int askedSlot: 0

    FileDialog {
        id: dialog

        title: qsTr("Choose a capture")
        nameFilters: [qsTr("Captures (*.nam)"), qsTr("All files (*)")]
        // A place whose file is missing finds it again, the rest replace it.
        onAccepted: root.files.choose(root.askedSlot, selectedFile)
    }

    function choose(slot) {
        root.askedSlot = slot;
        dialog.open();
    }

    DropArea {
        id: drop

        objectName: "captureDrop"
        anchors.fill: parent
        keys: ["text/uri-list"]
        // Only a capture or a response: a rig file goes on to the tab.
        onEntered: drag => {
            let wanted = false;
            for (const url of drag.urls) {
                const name = url.toString().toLowerCase();
                if (name.endsWith(".nam") || name.endsWith(".wav"))
                    wanted = true;
            }
            drag.accepted = wanted;
        }
        onDropped: event => {
            if (event.hasUrls) {
                root.files.drop(event.urls, root.editor.openId);
            }
        }
    }

    Rectangle {
        anchors.fill: parent
        anchors.margins: 2
        visible: drop.containsDrag
        color: Theme.accentWash
        border.width: 2
        border.color: Theme.accentInk
        radius: Theme.radiusCard
        Accessible.ignored: true
    }

    Flickable {
        id: scroller

        anchors.fill: parent
        contentWidth: width
        contentHeight: content.implicitHeight + 16
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        interactive: contentHeight > height

        ScrollBar.vertical: Scroll {}

        Column {
            id: content

            x: 10
            y: 8
            width: scroller.width - 20
            spacing: 8

            FilesNotice {
                width: parent.width
                files: root.files
            }

            Repeater {
                // By their number: what is said of a file keeps its card, and
                // the keyboard in it.
                model: root.files.files.length

                delegate: FileCard {
                    required property int index

                    width: content.width
                    files: root.files
                    file: root.files.files[index] ?? ({name: "", author: "", licence: "", state: ""})
                    slot: index
                    tint: root.tint
                    onChooseRequested: slot => root.choose(slot)
                    onFindRequested: slot => root.choose(slot)
                }
            }

            // No file yet: the place to choose one.
            Rectangle {
                width: parent.width
                height: 88
                visible: root.files.files.length === 0
                radius: Theme.radiusCard
                color: "transparent"
                border.width: 1
                border.color: Theme.line
                Accessible.role: Accessible.Grouping
                Accessible.name: qsTr("No capture chosen")

                Column {
                    anchors.centerIn: parent
                    spacing: 8

                    PlainLabel {
                        anchors.horizontalCenter: parent.horizontalCenter
                        text: qsTr("No capture yet: this block passes the sound through.")
                        font.pixelSize: Theme.fontSmall
                        color: Theme.inkSoft
                    }
                    TextButton {
                        objectName: "captureChoose"
                        anchors.horizontalCenter: parent.horizontalCenter
                        kind: "main"
                        text: qsTr("Choose a capture...")
                        onClicked: root.choose(0)
                    }
                }
            }

            // The size it plays, and why.
            Rectangle {
                width: parent.width
                height: size.implicitHeight + 16
                visible: root.files.files.length > 0
                radius: Theme.radiusCard
                color: "transparent"
                border.width: 1
                border.color: Theme.line
                Accessible.role: Accessible.Grouping
                Accessible.name: qsTr("Size playing now")

                Column {
                    id: size

                    x: 10
                    y: 8
                    width: parent.width - 20
                    spacing: 2

                    PlainLabel {
                        objectName: "captureSize"
                        width: parent.width
                        wrapMode: Text.WordWrap
                        text: qsTr("Quality: %1. Playing now: %2.")
                                  .arg(root.capture.quality === "automatic" ? qsTr("Automatic")
                                       : root.capture.quality === "light" ? qsTr("Light")
                                       : qsTr("Full"))
                                  .arg(root.capture.size ?? "")
                        font.pixelSize: Theme.fontBody
                        font.weight: Font.DemiBold
                        color: Theme.ink
                    }
                    PlainLabel {
                        objectName: "captureWhy"
                        width: parent.width
                        wrapMode: Text.WordWrap
                        text: (root.capture.why ?? "") + (root.capture.known === true
                              && root.capture.twoSizes !== true && root.capture.quality === "full"
                              ? " " + qsTr("This file holds one size, so Full changes nothing.") : "")
                        font.pixelSize: Theme.fontSmall
                        color: Theme.inkSoft
                    }
                }
            }
        }
    }
}
