// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Sheet {
    id: root

    property ScoreDocument document: null
    property int track: -1
    property string automatic
    property string current
    property string title
    property int preview: -1
    property color hue: Theme.accentInk
    property var choices: []
    signal chosen(string key)

    function label(key: string, index: int): string {
        if (key === automatic)
            return qsTr("Automatic");
        switch (key) {
        case "guitar_duo": return qsTr("Two guitars");
        case "guitar_twin_neck": return qsTr("Double neck");
        case "bass_full": return qsTr("Full bass");
        case "acoustic_guitar_electro": return qsTr("Electro-acoustic");
        case "acoustic_guitar_parlor": return qsTr("Parlor");
        case "acoustic_guitar_small": return qsTr("Small acoustic");
        case "acoustic_guitar_classical": return qsTr("Classical guitar");
        case "ukulele_body": return qsTr("Ukulele body");
        case "drum_kit_compact": return qsTr("Compact drum kit");
        case "drum_kit_electronic": return qsTr("Electronic drum kit");
        case "cymbal_hihat_closed": return qsTr("Closed hi-hat");
        case "cymbal_hihat_stand": return qsTr("Hi-hat stand");
        case "cymbal_ride": return qsTr("Ride cymbal");
        case "tom_rack": return qsTr("Rack tom");
        case "tom_octagonal_stand": return qsTr("Octagonal tom");
        case "piano_grand_side": return qsTr("Grand piano, side view");
        case "piano_keys": return qsTr("Piano keys");
        case "piano_upright": return qsTr("Upright piano");
        case "synth_modular": return qsTr("Modular synthesizer");
        case "synth_workstation": return qsTr("Workstation");
        case "midi_keyboard": return qsTr("MIDI keyboard");
        case "mic_condenser": return qsTr("Condenser microphone");
        case "mic_vintage": return qsTr("Vintage microphone");
        case "mic_dynamic_pill": return qsTr("Dynamic microphone");
        case "mic_boom": return qsTr("Microphone stand");
        case "singer_female": return qsTr("Female singer");
        case "singer_male": return qsTr("Male singer");
        case "violin_labeled": return qsTr("Violin with label");
        case "violin_upright": return qsTr("Upright violin");
        case "violin_wide_labeled": return qsTr("Wide violin with label");
        case "viola_wide_labeled": return qsTr("Wide viola with label");
        case "brass_section_sax_trombone": return qsTr("Saxophone and trombone");
        case "flute_transverse": return qsTr("Transverse flute");
        case "guitar_headstock_acoustic_3x3": return qsTr("Acoustic headstock · 3+3");
        case "guitar_headstock_7_curved": return qsTr("Curved headstock · 7");
        case "guitar_headstock_8_inline": return qsTr("Inline headstock · 8");
        case "guitar_headstock_reverse_6": return qsTr("Reverse headstock · 6");
        case "guitar_headstock_pointy_6_inline": return qsTr("Pointed headstock · 6");
        case "guitar_headstock_sharp_6_inline": return qsTr("Angular headstock · 6");
        case "guitar_headstock_strat_6_inline": return qsTr("Strat headstock · 6");
        case "guitar_headstock_tele_6_inline": return qsTr("Tele headstock · 6");
        case "bass_headstock_5_reverse": return qsTr("Reverse headstock · 5");
        case "bass_headstock_2x2_angled": return qsTr("Angled headstock · 2+2");
        case "bass_headstock_2x2_modern": return qsTr("Modern headstock · 2+2");
        case "bass_headstock_2x2_wide": return qsTr("Wide headstock · 2+2");
        case "bass_headstock_4_inline": return qsTr("Inline headstock · 4");
        case "bass_body_modern_5": return qsTr("Modern bass · 5");
        }
        const model = key.replace(/^(guitar|bass)_(body_|headstock_|full_)?/, "")
                         .replace(/^silhouette_/, "").replace(/_/g, " ")
                         .replace(/\b\w/g, c => c.toUpperCase())
                         .replace(/^Sg$/, "SG").replace(/^Prs/, "PRS").replace(/^Es335$/, "ES-335");
        if (key.includes("_body_silhouette_"))
            return qsTr("Silhouette · %1").arg(model);
        if (key.includes("_body_"))
            return qsTr("Body · %1").arg(model);
        if (key.includes("_headstock_"))
            return qsTr("Headstock · %1").arg(model);
        if (key.startsWith("guitar_full_"))
            return qsTr("Full guitar · %1").arg(model);
        return qsTr("Icon %1").arg(index);
    }

    function openFor(index: int, from: Item) {
        const row = document?.tracks[index];
        if (!row)
            return;
        track = index;
        hue = Theme.trackHue(index);
        show(row.automaticIcon, row.icon, row.name, from);
    }

    function show(instrument: string, key: string, name: string, from: Item) {
        automatic = instrument;
        current = key || instrument;
        title = name;
        preview = -1;
        choices = [instrument].concat(Array.from(TrackIcons.choices(instrument)));
        parent = from;
        x = 0;
        y = from.height + 4;
        open();
    }

    function choose(key: string) {
        const value = key === automatic ? "" : key;
        const index = track;
        close();
        if (document)
            document.setTrackIcon(index, value);
        else
            chosen(value);
    }

    objectName: "trackIconPicker"
    focus: true
    margins: 8
    width: Math.max(Theme.scaled(226), grid.columns * (tileSize + grid.spacing) - grid.spacing + leftPadding + rightPadding)
    readonly property int tileSize: Theme.scaled(38)
    onOpened: tiles.itemAt(Math.max(0, choices.indexOf(current)))?.forceActiveFocus(Qt.TabFocusReason)
    onClosed: choices = []
    onDocumentChanged: {
        if (visible)
            close();
    }
    Connections {
        target: root.document
        function onSongReplaced() { root.close(); }
        function onSongChanged() {
            if (root.opened)
                root.close();
        }
    }

    contentItem: Column {
        spacing: 8
        PlainLabel {
            width: parent.width
            text: qsTr("Icon for %1").arg(root.title)
            elide: Text.ElideRight
            font.pixelSize: Theme.fontBody
            font.weight: Font.DemiBold
            color: Theme.ink
        }
        Grid {
            id: grid
            columns: Math.max(1, Math.min(7, root.choices.length,
                Math.floor(((root.parent?.Window.width || 800) - 48) / (root.tileSize + spacing))))
            spacing: 4
            Repeater {
                id: tiles
                model: root.choices
                delegate: AbstractButton {
                    id: tile
                    required property int index
                    required property string modelData
                    readonly property bool chosen: root.current === modelData
                    objectName: "trackIconChoice-" + modelData
                    width: root.tileSize
                    height: width
                    hoverEnabled: true
                    focusPolicy: Qt.StrongFocus
                    Accessible.role: Accessible.RadioButton
                    Accessible.checked: chosen
                    Accessible.name: root.label(modelData, index)
                    onHoveredChanged: {
                        if (hovered)
                            root.preview = index;
                        else if (root.preview === index)
                            root.preview = -1;
                    }
                    onActiveFocusChanged: {
                        if (activeFocus)
                            root.preview = index;
                    }
                    onClicked: root.choose(modelData)
                    Keys.onReturnPressed: click()
                    Keys.onEnterPressed: click()
                    function move(offset: int) {
                        tiles.itemAt(index + offset)?.forceActiveFocus(Qt.TabFocusReason);
                    }
                    Keys.onRightPressed: move(1)
                    Keys.onLeftPressed: move(-1)
                    Keys.onDownPressed: move(grid.columns)
                    Keys.onUpPressed: move(-grid.columns)
                    background: Rectangle {
                        radius: Theme.radiusSmall
                        color: tile.chosen ? Qt.alpha(root.hue, 0.18) : tile.hovered ? Theme.hover : Theme.bar
                        border.color: tile.visualFocus ? Theme.accentInk : root.hue
                        border.width: tile.visualFocus ? 2 : tile.chosen ? 1 : 0
                    }
                    contentItem: Item {
                        Icon {
                            anchors.centerIn: parent
                            width: root.tileSize * 0.68
                            height: width
                            path: Icons.instrument(tile.modelData)
                            solid: true
                            color: tile.chosen || tile.hovered ? root.hue : Theme.ink
                        }
                        Icon {
                            anchors.right: parent.right
                            anchors.bottom: parent.bottom
                            width: 11
                            height: 11
                            visible: tile.chosen
                            path: Icons.check
                            color: root.hue
                        }
                    }
                }
            }
        }
        PlainLabel {
            width: parent.width
            text: root.choices.length === 1 ? qsTr("Only one icon available")
                : root.preview >= 0 && root.preview < root.choices.length
                    ? root.label(root.choices[root.preview], root.preview)
                    : qsTr("First icon follows the instrument")
            elide: Text.ElideRight
            font.pixelSize: Theme.fontCaption
            color: Theme.inkSoft
        }
    }
}
