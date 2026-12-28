// SPDX-License-Identifier: AGPL-3.0-or-later
// What the song starts with (ADR-0499): its tempo, its time signature and its
// key, each on a tile as music writes it. A tile opens under them the card that
// changes it, up to where the song itself changes it.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Ghostnote.App

Column {
    id: root

    required property ScoreDocument document
    required property SongOutlineModel outline

    /// The card that is open: "tempo", "time", "key" or none.
    property string editing
    /// A pixel at the size the interface has.
    readonly property real unit: Theme.scaled(100) / 100
    /// Too narrow for the key's name beside its signs.
    readonly property bool narrow: width <= Theme.scaled(250)
    readonly property string tempoText: {
        const tenths = Math.round(document.tempo * 10);
        return (tenths / 10).toLocaleString(Qt.locale(), "f", tenths % 10 === 0 ? 0 : 1);
    }

    function toggle(part: string) {
        editing = editing === part ? "" : part;
        // Until the next frame its card would lie over the tiles, where a press on
        // one is taken for a press in the card.
        forceLayout();
        if (editing === "tempo")
            (card.item as TempoCard)?.start();
    }

    spacing: 6
    onDocumentChanged: editing = ""
    // Escape closes the card and gives its tile the keyboard.
    Keys.onEscapePressed: event => {
        event.accepted = editing.length > 0;
        const tile = editing === "tempo" ? tempoTile : editing === "time" ? timeTile : keyTile;
        if (event.accepted) {
            tile.forceActiveFocus(Qt.TabFocusReason);
            editing = "";
        }
    }

    component Tile: AbstractButton {
        id: tile

        required property string part
        required property string name
        required property string value
        default property alias drawing: room.data
        readonly property bool open: root.editing === part

        height: tiles.tall
        hoverEnabled: true
        focusPolicy: Qt.TabFocus
        Accessible.role: Accessible.Button
        Accessible.name: name + ": " + value
        onClicked: root.toggle(part)

        HoverHandler { cursorShape: Qt.PointingHandCursor }

        background: Rectangle {
            radius: Theme.radiusCard
            color: tile.open ? Qt.tint(Theme.bar, Qt.alpha(Theme.accentInk, 0.16))
                             : tile.hovered ? Qt.tint(Theme.surface, Qt.alpha(Theme.ink, 0.05)) : Theme.surface
            border.width: tile.visualFocus ? 2 : 1
            border.color: tile.open || tile.visualFocus ? Theme.accentInk
                                                        : tile.hovered ? Theme.faint : Theme.line
        }
        contentItem: Item {
            PlainLabel {
                y: 7
                width: Math.min(implicitWidth, parent.width - 8)
                anchors.horizontalCenter: parent.horizontalCenter
                text: tile.name
                font.pixelSize: Theme.fontSmall
                color: tile.open ? Theme.ink : Theme.inkSoft
                elide: Text.ElideRight
            }
            Item {
                id: room

                y: Theme.scaled(25)
                width: parent.width
                height: parent.height - y - 6
            }
        }
    }

    // Five lines, 6 pixels apart, and what is written on them.
    component Staff: Item {
        id: staff

        height: 40 * root.unit

        Repeater {
            model: 5

            Rectangle {
                required property int index

                y: Math.round((12 + 6 * index) * root.unit)
                width: staff.width
                height: 1
                color: Theme.faint
            }
        }
    }

    // A sign of the music font, on the line `at` pixels from the staff's top.
    component Sign: Text {
        required property real at

        y: at * root.unit - baselineOffset
        font.family: "Bravura"
        font.pixelSize: 24 * root.unit
        textFormat: Text.PlainText
        color: Theme.ink
    }

    component Digits: Sign {
        required property int number

        anchors.horizontalCenter: parent?.horizontalCenter
        text: String(number).replace(/\d/g, digit => String.fromCharCode(0xE080 + Number(digit)))
    }

    // One of a few values to choose from.
    component Chip: AbstractButton {
        id: chip

        property string tip

        Layout.fillWidth: true
        implicitWidth: 10
        implicitHeight: Theme.control
        hoverEnabled: true
        focusPolicy: Qt.TabFocus
        Accessible.role: Accessible.RadioButton
        Accessible.name: tip ? text + ", " + tip : text
        Accessible.checked: checked
        ToolTip.visible: hovered && tip.length > 0
        ToolTip.delay: Theme.tipDelay
        ToolTip.text: tip

        HoverHandler { cursorShape: Qt.PointingHandCursor }

        background: Rectangle {
            radius: Theme.radiusSmall
            color: chip.checked ? Theme.accentWash : chip.hovered ? Theme.pressed : Theme.hover
            border.width: chip.visualFocus ? 2 : 0
            border.color: Theme.accentInk
        }
        contentItem: Text {
            text: chip.text
            textFormat: Text.PlainText
            font.pixelSize: Theme.fontBody
            color: chip.checked ? Theme.accentInk : Theme.ink
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
        }
    }

    // How far a change here reaches, when it does not reach the end.
    component Until: PlainLabel {
        required property int measure

        Layout.fillWidth: true
        Layout.topMargin: 8
        visible: measure > 0
        text: qsTr("Until measure %1, where it changes.").arg(measure)
        font.pixelSize: Theme.fontCaption
        color: Theme.inkSoft
        wrapMode: Text.Wrap
    }

    component TempoCard: ColumnLayout {
        function start() {
            stepper.contentItem.forceActiveFocus(Qt.OtherFocusReason);
            (stepper.contentItem as TextInput).selectAll();
        }

        spacing: 0

        TempoStepper {
            id: stepper

            objectName: "songTempo"
            Layout.fillWidth: true
            Layout.preferredHeight: Theme.tool
            fill: Theme.bar
            Accessible.name: qsTr("Tempo")
            bpm: root.document.tempo
            onBpmModified: bpm => root.document.setTempo(bpm)
        }
        Until { measure: root.outline.tempoUntil }
    }

    component TimeCard: ColumnLayout {
        spacing: 0

        GridLayout {
            Layout.fillWidth: true
            columns: 6
            columnSpacing: 4
            uniformCellWidths: true

            Repeater {
                model: ["2/4", "3/4", "4/4", "6/8", "7/8", "12/8"]

                Chip {
                    required property string modelData

                    text: modelData
                    checked: modelData === root.document.timeNumerator + "/" + root.document.timeDenominator
                    onClicked: {
                        const [beats, unit] = modelData.split("/");
                        root.document.setTimeSignature(Number(beats), Number(unit));
                    }
                }
            }
        }
        RowLayout {
            Layout.fillWidth: true
            Layout.topMargin: 8
            spacing: 7

            PlainLabel {
                Layout.fillWidth: true
                text: qsTr("Other")
                font.pixelSize: Theme.fontSmall
                color: Theme.inkSoft
            }
            PopupComboBox {
                objectName: "songBeats"
                Layout.preferredWidth: Theme.scaled(62)
                takesFocus: false
                model: Array.from({ length: 32 }, (_, index) => String(index + 1))
                currentIndex: root.document.timeNumerator - 1
                onActivated: index => root.document.setTimeSignature(index + 1, root.document.timeDenominator)
                Accessible.name: qsTr("Beats in a measure")
            }
            PlainLabel {
                text: "/"
                font.pixelSize: Theme.fontSmall
                color: Theme.inkSoft
            }
            PopupComboBox {
                readonly property list<int> units: [1, 2, 4, 8, 16, 32]

                objectName: "songBeatUnit"
                Layout.preferredWidth: Theme.scaled(62)
                takesFocus: false
                model: units
                currentIndex: units.indexOf(root.document.timeDenominator)
                onActivated: index => root.document.setTimeSignature(root.document.timeNumerator, units[index])
                Accessible.name: qsTr("Beat unit")
            }
        }
        Until { measure: root.outline.timeUntil }
    }

    component KeyCard: ColumnLayout {
        spacing: 0

        SegmentedControl {
            objectName: "songMode"
            labels: [qsTr("Major"), qsTr("Minor")]
            currentIndex: root.document.keyMinor ? 1 : 0
            onActivated: index => root.document.setKeySignature(root.document.keyFifths, index === 1)
        }
        // The keys with sharps over those with as many flats.
        GridLayout {
            Layout.fillWidth: true
            Layout.topMargin: 8
            columns: 8
            columnSpacing: 4
            rowSpacing: 4
            uniformCellWidths: true

            Repeater {
                model: 15

                Chip {
                    required property int index
                    readonly property int fifths: index < 8 ? index : 7 - index

                    Layout.row: index < 8 ? 0 : 1
                    Layout.column: index < 8 ? index : index - 7
                    text: root.outline.keyName(fifths, root.document.keyMinor).split(" ")[0]
                    tip: fifths === 0 ? qsTr("No sharps or flats") : Math.abs(fifths) + (fifths > 0 ? "♯" : "♭")
                    checked: fifths === root.document.keyFifths
                    onClicked: root.document.setKeySignature(fifths, root.document.keyMinor)
                }
            }
        }
        Until { measure: root.outline.keyUntil }
    }

    Item {
        id: tiles

        /// As tall as the tallest, which in a narrow panel is the key's.
        readonly property real tall: Theme.scaled(root.narrow ? 92 : 72)
        readonly property real free: width - 2 * root.spacing

        width: parent.width
        height: tall

        Tile {
            id: tempoTile

            part: "tempo"
            objectName: "songTempoTile"
            name: qsTr("Tempo")
            value: root.tempoText
            width: Math.round(tiles.free * (root.narrow ? 1 / 3 : 72 / 258))

            Row {
                anchors.centerIn: parent
                spacing: 5

                MusicSymbol {
                    anchors.verticalCenter: parent.verticalCenter
                    symbol: root.outline.startBeat
                    size: 24 * root.unit
                    color: Theme.ink
                }
                PlainLabel {
                    anchors.verticalCenter: parent.verticalCenter
                    text: "= " + root.tempoText
                    font.pixelSize: Theme.scaled(17)
                    font.weight: Font.DemiBold
                    color: Theme.ink
                }
            }
            // With its card open, the wheel moves it; closed, it scrolls the
            // panel, as over the rest of it.
            WheelHandler {
                property real turned: 0

                enabled: tempoTile.open
                onWheel: event => {
                    turned += event.angleDelta.y / 120;
                    const beats = Math.trunc(turned);
                    turned -= beats;
                    if (beats !== 0)
                        root.document.setTempo(Math.max(10, Math.min(999, Math.round(root.document.tempo) + beats)));
                }
            }
        }

        Tile {
            id: timeTile

            part: "time"
            objectName: "songTimeTile"
            name: qsTr("Time", "time signature")
            value: root.document.timeNumerator + "/" + root.document.timeDenominator
            x: tempoTile.width + root.spacing
            width: Math.round(tiles.free * (root.narrow ? 1 / 3 : 58 / 258))

            Staff {
                anchors.centerIn: parent
                width: Math.min(parent.width - 8, 76 * root.unit)

                Digits { at: 18; number: root.document.timeNumerator }
                Digits { at: 30; number: root.document.timeDenominator }
            }
        }

        Tile {
            id: keyTile

            part: "key"
            objectName: "songKeyTile"
            name: qsTr("Key")
            value: root.outline.keyName(root.document.keyFifths, root.document.keyMinor)
            x: timeTile.x + timeTile.width + root.spacing
            width: tiles.width - x

            Grid {
                anchors.centerIn: parent
                columns: root.narrow ? 1 : 2
                columnSpacing: 6
                rowSpacing: 2
                horizontalItemAlignment: Grid.AlignHCenter
                verticalItemAlignment: Grid.AlignVCenter

                // The signs of the key, where a treble clef has them.
                Staff {
                    id: signature

                    readonly property int count: Math.abs(root.document.keyFifths)
                    readonly property bool sharp: root.document.keyFifths > 0
                    readonly property list<int> lines: sharp ? [12, 21, 9, 18, 27, 15, 24]
                                                             : [24, 15, 27, 18, 30, 21, 33]

                    width: Math.max(34, 12 + count * 6.2) * root.unit

                    Repeater {
                        model: signature.count

                        Sign {
                            required property int index

                            x: (signature.width - signature.count * 6.2 * root.unit) / 2 + index * 6.2 * root.unit
                            at: signature.lines[index]
                            text: signature.sharp ? "\uE262" : "\uE260"
                        }
                    }
                }
                PlainLabel {
                    text: keyTile.value
                    width: Math.min(implicitWidth, keyTile.width - 8
                                    - (root.narrow ? 0 : signature.width + 6))
                    font.pixelSize: Theme.fontBody
                    font.weight: Font.DemiBold
                    color: Theme.ink
                    elide: Text.ElideRight
                }
            }
        }
    }

    Rectangle {
        width: parent.width
        height: card.height + 20
        visible: root.editing.length > 0
        radius: Theme.radiusCard
        color: Theme.surface
        border.color: Theme.line

        Loader {
            id: card

            x: 10
            y: 10
            width: parent.width - 20
            sourceComponent: root.editing === "tempo" ? tempoCard : root.editing === "time" ? timeCard
                                                      : root.editing === "key" ? keyCard : null
        }
    }

    Component { id: tempoCard; TempoCard {} }
    Component { id: timeCard; TimeCard {} }
    Component { id: keyCard; KeyCard {} }
}
