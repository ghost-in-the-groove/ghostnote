// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Ghostnote.App

Rectangle {
    id: card

    required property ChatController controller
    required property AudioController transport
    required property ScoreDocument score
    readonly property int ticket: controller.requestNumber
    property var passage: ({})
    readonly property bool available: (passage.seconds ?? 0) > 0
    readonly property var notes: (proposed ? passage.proposal : passage.original) ?? []
    property bool proposed: true
    property real position: 0
    property real started: 0
    property int cursor: 0
    property var attacks: []
    implicitHeight: body.implicitHeight + Theme.scaled(16)
    color: Theme.surface
    border.color: Theme.line
    radius: Theme.scaled(14)
    clip: true

    function reload() {
        clock.stop();
        position = 0;
        proposed = true;
        passage = ticket ? controller.previewEdit(ticket) : {};
    }
    onTicketChanged: Qt.callLater(reload)
    onControllerChanged: Qt.callLater(reload)
    onVisibleChanged: if (!visible) clock.stop()
    Connections {
        target: card.score
        function onSongChanged() {
            if (card.ticket)
                card.reload();
        }
    }

    function timeLabel(seconds: real): string {
        const s = Math.floor(seconds);
        return Math.floor(s / 60) + ":" + String(s % 60).padStart(2, "0");
    }
    function seek(seconds: real) {
        position = seconds;
        started = Date.now() - seconds * 1000;
        cursor = 0;
        while (cursor < attacks.length && attacks[cursor].from < seconds)
            ++cursor;
    }
    onNotesChanged: {
        attacks = notes.slice().sort((a, b) => a.from - b.from || a.key - b.key);
        seek(position);
        if (roll)
            roll.requestPaint();
    }
    Timer {
        id: clock
        interval: 20
        repeat: true
        triggeredOnStart: true
        onTriggered: {
            if (!card.visible || card.transport.playingSong) {
                stop();
                return;
            }
            card.position = (Date.now() - card.started) / 1000;
            if (card.position >= card.passage.seconds) {
                card.seek(0);
                if (!loop.checked) {
                    stop();
                    return;
                }
            }
            // The editor's single-note audition plays the top of each chord.
            let key = -1;
            while (card.cursor < card.attacks.length && card.attacks[card.cursor].from <= card.position)
                key = card.attacks[card.cursor++].key;
            if (key >= 0)
                card.transport.auditionMidi(key);
        }
    }

    ColumnLayout {
        id: body
        anchors.fill: parent
        anchors.margins: Theme.scaled(8)
        spacing: Theme.scaled(6)
        Label {
            Layout.fillWidth: true
            elide: Text.ElideRight
            textFormat: Text.PlainText
            color: Theme.ink
            font.bold: true
            text: card.available ? card.passage.track + " · " + Math.round(card.passage.tempo) + " BPM" : ""
        }
        RowLayout {
            Layout.fillWidth: true
            TextButton {
                Layout.fillWidth: true
                text: qsTr("Original")
                kind: !card.proposed ? "main" : "plain"
                onClicked: card.proposed = false
            }
            TextButton {
                Layout.fillWidth: true
                text: qsTr("Proposal")
                kind: card.proposed ? "main" : "plain"
                onClicked: card.proposed = true
            }
        }
        Rectangle {
            Layout.fillWidth: true
            implicitHeight: Theme.scaled(86)
            radius: Theme.radiusCard
            color: Theme.night
            Canvas {
                id: roll
                anchors.fill: parent
                anchors.margins: Theme.scaled(5)
                readonly property color foreground: Theme.pearl
                readonly property color tint: card.proposed ? Theme.lilac : Theme.pearl
                onTintChanged: requestPaint()
                onPaint: {
                    const c = getContext("2d");
                    c.reset();
                    if (!card.available)
                        return;
                    const scaleX = width / card.passage.seconds;
                    const top = Theme.scaled(18);
                    c.font = Theme.fontSmall + "px sans-serif";
                    c.fillStyle = foreground;
                    for (let i = 0; i < card.passage.bars.length; ++i) {
                        const x = card.passage.bars[i] * scaleX;
                        c.fillText(String(card.passage.first + i), x + 3, top - 4);
                        c.globalAlpha = 0.2;
                        c.fillRect(x, top, 1, height - top);
                        c.globalAlpha = 1;
                    }
                    c.globalAlpha = 0.08;
                    for (let j = 0; j < 6; ++j)
                        c.fillRect(0, top + j * (height - top) / 6, width, 1);
                    c.globalAlpha = 1;
                    let low = 127;
                    let high = 0;
                    for (const list of [card.passage.original, card.passage.proposal]) {
                        for (const n of list) {
                            low = Math.min(low, n.key);
                            high = Math.max(high, n.key);
                        }
                    }
                    c.fillStyle = tint;
                    for (const n of card.notes) {
                        const y = top + (high - n.key + 1) * (height - top - 6) / (high - low + 2);
                        c.fillRect(n.from * scaleX, y, Math.max(2, (n.to - n.from) * scaleX - 1), 5);
                    }
                }
                TapHandler {
                    onTapped: point => card.seek(Math.max(0, point.position.x / roll.width * card.passage.seconds))
                }
            }
            Rectangle {
                visible: card.available && card.position > 0
                x: roll.x + roll.width * card.position / (card.passage.seconds || 1)
                width: 1
                height: parent.height
                color: Theme.pearl
            }
        }
        RowLayout {
            Layout.fillWidth: true
            IconButton {
                enabled: !card.transport.playingSong
                iconPath: clock.running ? Icons.pause : Icons.play
                tip: qsTr("Audition the highest notes")
                onClicked: {
                    if (clock.running)
                        clock.stop();
                    else {
                        card.seek(card.position);
                        clock.start();
                    }
                }
            }
            Label {
                Layout.fillWidth: true
                color: Theme.inkSoft
                font.pixelSize: Theme.fontSmall
                text: card.timeLabel(card.position) + " / " + card.timeLabel(card.passage.seconds ?? 0)
            }
            IconButton {
                id: loop
                checkable: true
                iconPath: Icons.loop
                tip: qsTr("Loop")
            }
        }
    }
}
