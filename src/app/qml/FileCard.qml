// SPDX-License-Identifier: AGPL-3.0-or-later
// One file of a capture's or a cabinet's block (ADR-0441, section 7): its
// name, who made it and under which licence, which the player can say; what
// it is as the worker read it; and, when its bytes are not here, "Missing:
// name" with the way to find it again. No capture states a licence, so it reads
// "Licence not stated" until the player states one.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Rectangle {
    id: card

    required property RigFiles files
    /// The file as RigFiles.files describes it.
    required property var file
    required property int slot
    property color tint: Theme.accent
    /// Whether it can be taken away (a cabinet's responses).
    property bool removable: false

    signal chooseRequested(int slot)
    signal findRequested(int slot)

    readonly property bool missing: file.missing === true
    readonly property bool capture: file.state === "ready" && file.gear !== undefined
    readonly property string facts: {
        if (missing) {
            return qsTr("Its bytes are not on this computer. The sound goes past this block. Find the file again, or choose another.");
        }
        if (file.state === "reading") {
            return qsTr("Reading the file...");
        }
        if (file.state === "problem") {
            return file.problem;
        }
        if (file.gear !== undefined) {
            const parts = [];
            if (file.gear.length > 0) {
                parts.push(file.gearType.length > 0 ? qsTr("%1 (%2)").arg(file.gear).arg(file.gearType)
                                                    : file.gear);
            } else if (file.gearType.length > 0) {
                parts.push(file.gearType);
            }
            if (file.toneType.length > 0) {
                parts.push(qsTr("%1 tone").arg(file.toneType));
            }
            if (file.architecture.length > 0) {
                parts.push(file.architecture);
            }
            parts.push(file.twoSizes ? qsTr("Plays Light and Full") : qsTr("Plays Light only"));
            return parts.join(" · ");
        }
        if (file.seconds !== undefined) {
            const channels = file.channels === 1 ? qsTr("mono")
                           : file.channels === 2 ? qsTr("stereo")
                           : qsTr("%1 channels").arg(file.channels);
            return qsTr("%1 s · %2 kHz · %3 · %4-bit")
                .arg(file.seconds.toFixed(file.seconds < 1 ? 3 : 2))
                .arg((file.rate / 1000).toFixed(file.rate % 1000 === 0 ? 0 : 1))
                .arg(channels).arg(file.bits);
        }
        return "";
    }

    implicitHeight: body.implicitHeight + 20
    radius: Theme.radiusCard
    color: "transparent"
    border.width: 1
    border.color: missing ? Theme.warning : Theme.line
    Accessible.role: Accessible.Grouping
    Accessible.name: missing ? qsTr("Missing: %1").arg(file.name) : file.name

    Column {
        id: body

        x: 10
        y: 10
        width: parent.width - 20
        spacing: 6

        Item {
            width: parent.width
            height: Theme.control

            PlainLabel {
                objectName: "fileCardTitle"
                anchors.verticalCenter: parent.verticalCenter
                width: Math.max(0, parent.width - actions.width - 8)
                elide: Text.ElideRight
                text: card.missing ? qsTr("Missing: %1").arg(card.file.name) : card.file.name
                font.pixelSize: Theme.fontTitle
                font.weight: Font.DemiBold
                color: card.missing ? Theme.warning : Theme.ink
                Accessible.ignored: true
            }
            Row {
                id: actions

                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                spacing: 6

                TextButton {
                    objectName: "fileCardFind"
                    visible: card.missing
                    kind: "main"
                    text: qsTr("Find...")
                    onClicked: card.findRequested(card.slot)
                }
                TextButton {
                    objectName: "fileCardChoose"
                    text: qsTr("Choose another...")
                    onClicked: card.chooseRequested(card.slot)
                }
                TextButton {
                    objectName: "fileCardRemove"
                    visible: card.removable
                    kind: "danger"
                    text: qsTr("Remove")
                    onClicked: card.files.remove(card.slot)
                }
            }
        }

        PlainLabel {
            objectName: "fileCardFacts"
            width: parent.width
            visible: text.length > 0
            wrapMode: Text.WordWrap
            text: card.facts
            font.pixelSize: Theme.fontSmall
            color: card.file.state === "problem" ? Theme.dangerInk : Theme.inkSoft
        }

        PlainLabel {
            width: parent.width
            visible: text.length > 0
            wrapMode: Text.WordWrap
            text: card.file.designed === true ? qsTr("Designed, not measured: %1").arg(card.file.description) : card.file.description ?? ""
            font.pixelSize: Theme.fontSmall
            color: Theme.inkSoft
        }

        Column {
            spacing: 6
            width: parent.width

            Repeater {
                model: [
                    { "field": "name", "title": qsTr("Name"), "empty": "" },
                    { "field": "author", "title": qsTr("Author"),
                      "empty": qsTr("Not stated") },
                    { "field": "licence", "title": qsTr("Licence"),
                      "empty": qsTr("Licence not stated") }
                ]

                delegate: Item {
                    id: line

                    required property var modelData
                    /// What the song has.
                    readonly property string stored: card.file[modelData.field] ?? ""

                    onStoredChanged: entry.text = stored
                    width: parent.width
                    height: Theme.control

                    PlainLabel {
                        width: 64
                        anchors.verticalCenter: parent.verticalCenter
                        text: line.modelData.title
                        font.pixelSize: Theme.fontSmall
                        color: Theme.inkSoft
                        Accessible.ignored: true
                    }
                    Field {
                        id: entry

                        objectName: "fileCard_" + line.modelData.field
                        x: 74
                        width: parent.width - 74
                        anchors.verticalCenter: parent.verticalCenter
                        text: line.stored
                        placeholderText: line.modelData.empty
                        maximumLength: 1000
                        Accessible.name: line.modelData.title
                        Accessible.description: line.modelData.field === "licence" && text.length === 0
                                                ? line.modelData.empty : ""
                        function keep() {
                            if (text.trim() !== line.stored)
                                card.files.describe(card.slot, line.modelData.field, text);
                        }
                        writesOnLeaving: true
                        onEditingFinished: keep()
                        // What was typed is given up; with nothing typed the
                        // key is not the field's.
                        Keys.onEscapePressed: event => {
                            event.accepted = text !== line.stored;
                            text = line.stored;
                        }
                        // Another block or song: what was typed is of this one.
                        Connections {
                            target: card.files
                            function onLeaving() {
                                entry.keep();
                                entry.text = line.stored;
                            }
                        }
                    }
                }
            }
        }

        ResponseCurve {
            objectName: "fileCardCurve"
            width: parent.width
            height: 110
            visible: (card.file.curve ?? []).length > 0
            values: card.file.curve ?? []
            tint: card.tint
            label: qsTr("Frequency response of %1").arg(card.file.name)
        }
    }
}
