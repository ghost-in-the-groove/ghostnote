// SPDX-License-Identifier: AGPL-3.0-or-later
// A cabinet block's own view (ADR-0441, section 7): each response it plays
// with its name, length, rate and channels, author and licence and its
// frequency response; the mix of the two when it has two, against the blend
// knob below; a designed cabinet says it is designed. Responses are chosen
// from a dialog or dropped here; a second one goes beside the first.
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

    readonly property var cabinet: files.cabinet
    readonly property int most: cabinet.most ?? 2
    property int askedSlot: 0

    implicitHeight: Math.min(520, content.implicitHeight + 16)
    Accessible.role: Accessible.Grouping
    Accessible.name: qsTr("Cabinet")

    FileDialog {
        id: dialog

        title: qsTr("Choose an impulse response")
        nameFilters: [qsTr("Impulse responses (*.wav)"), qsTr("All files (*)")]
        // A place whose file is missing finds it again, the rest replace it.
        onAccepted: root.files.choose(root.askedSlot, selectedFile)
    }

    function choose(slot) {
        root.askedSlot = slot;
        dialog.open();
    }

    DropArea {
        id: drop

        objectName: "cabinetDrop"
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
                    removable: root.files.files.length > 0
                    onChooseRequested: slot => root.choose(slot)
                    onFindRequested: slot => root.choose(slot)
                }
            }

            // The mix of two responses, as the cabinet plays it.
            Rectangle {
                width: parent.width
                height: mixColumn.implicitHeight + 16
                visible: (root.cabinet.mix ?? []).length > 0
                radius: Theme.radiusCard
                color: "transparent"
                border.width: 1
                border.color: Theme.line
                Accessible.role: Accessible.Grouping
                Accessible.name: qsTr("The mix of the two responses")

                Column {
                    id: mixColumn

                    x: 10
                    y: 8
                    width: parent.width - 20
                    spacing: 4

                    PlainLabel {
                        width: parent.width
                        wrapMode: Text.WordWrap
                        text: qsTr("The two mixed: %1 % of the second (the Blend knob below)")
                                  .arg(Math.round(root.cabinet.blend ?? 50))
                        font.pixelSize: Theme.fontSmall
                        font.weight: Font.DemiBold
                        color: Theme.ink
                    }
                    ResponseCurve {
                        objectName: "cabinetMixCurve"
                        width: parent.width
                        height: 110
                        values: root.cabinet.mix ?? []
                        first: root.cabinet.first ?? 62.5
                        step: root.cabinet.step ?? 1 / 6
                        tint: root.tint
                        label: qsTr("Frequency response of the two mixed")
                    }
                }
            }

            Row {
                spacing: 8

                TextButton {
                    objectName: "cabinetChoose"
                    visible: root.files.files.length < root.most
                    kind: root.files.files.length === 0 ? "main" : "plain"
                    text: root.files.files.length === 0 ? qsTr("Choose a response...")
                                                        : qsTr("Add a second response...")
                    onClicked: root.choose(root.files.files.length)
                }
                PlainLabel {
                    anchors.verticalCenter: parent.verticalCenter
                    visible: root.files.files.length === 0
                    text: qsTr("No response yet: this block passes the sound through.")
                    font.pixelSize: Theme.fontSmall
                    color: Theme.inkSoft
                }
            }
        }
    }
}
