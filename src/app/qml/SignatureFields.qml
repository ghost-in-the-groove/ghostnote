// SPDX-License-Identifier: AGPL-3.0-or-later
// A time signature and a key signature to pick: beats per measure, beat unit,
// key by its tonic, major or minor. Shared by the song panel and the measure
// popup; whoever uses it applies the choice.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Ghostnote.App

ColumnLayout {
    id: root

    property int numerator: 4
    property int denominator: 4
    property int fifths: 0
    property bool minor: false
    property real labelWidth: 92
    /// Which of the two it shows: both, unless a card is for one of them.
    property bool showTime: true
    property bool showKey: true
    /// Show musical notation icons beside the time and key labels.
    property bool showIcons: false
    // Hover and keyboard navigation are drafts. Only activation writes.
    readonly property int proposedNumerator: beats.popup.visible && beats.highlightedIndex >= 0
                                             ? beats.highlightedIndex + 1 : numerator
    readonly property int proposedDenominator: unit.popup.visible && unit.highlightedIndex >= 0
                                               ? denominators[unit.highlightedIndex] ?? denominator : denominator
    readonly property int proposedFifths: tonicPicker.popup.visible && tonicPicker.highlightedIndex >= 0
                                         ? tonicPicker.highlightedIndex - 7 : fifths
    property int proposedMode: -1
    readonly property bool proposedMinor: proposedMode < 0 ? minor : proposedMode === 1
    readonly property string proposedKey: {
        const tonic = (proposedMinor ? minorTonics : majorTonics)[proposedFifths + 7] ?? "";
        return proposedMinor ? qsTr("%1 minor").arg(tonic) : tonic;
    }

    signal timeChosen(int numerator, int denominator)
    signal keyChosen(int fifths, bool minor)

    // Key signatures from seven flats to seven sharps, by their tonic.
    readonly property list<string> majorTonics: ["C♭", "G♭", "D♭", "A♭", "E♭", "B♭", "F", "C",
        "G", "D", "A", "E", "B", "F♯", "C♯"]
    readonly property list<string> minorTonics: ["A♭", "E♭", "B♭", "F", "C", "G", "D", "A",
        "E", "B", "F♯", "C♯", "G♯", "D♯", "A♯"]
    readonly property list<int> denominators: [1, 2, 4, 8, 16, 32]
    /// Major or minor beside the key where there is room, under it otherwise.
    readonly property bool modeBeside: width >= labelWidth + 18 + tonicPicker.wanted + besideSwitch.implicitWidth

    function keyLabel(index: int, minorKey: bool): string {
        const tonic = minorKey ? minorTonics[index] : majorTonics[index];
        const count = index - 7;
        if (count === 0)
            return tonic;
        return tonic + "  ·  " + Math.abs(count) + (count > 0 ? "♯" : "♭");
    }

    spacing: 6

    component FieldLabel: RowLayout {
        id: fieldLabel

        property string text
        property string symbol: ""

        Layout.preferredWidth: root.labelWidth
        Layout.maximumWidth: root.labelWidth
        spacing: 5

        Item {
            visible: root.showIcons && fieldLabel.symbol.length > 0
            implicitWidth: 16
            implicitHeight: 16
            Layout.alignment: Qt.AlignVCenter

            MusicSymbol {
                anchors.centerIn: parent
                symbol: fieldLabel.symbol
                size: 16
                color: Theme.inkSoft
            }
        }

        PlainLabel {
            Layout.fillWidth: true
            text: fieldLabel.text
            font.pixelSize: Theme.fontSmall
            color: Theme.inkSoft
            elide: Text.ElideRight
        }
    }

    component ModeSwitch: SegmentedControl {
        sidePadding: 8
        labels: [qsTr("Major"), qsTr("Minor")]
        currentIndex: root.minor ? 1 : 0
        onPreviewed: index => root.proposedMode = index
        onActivated: index => root.keyChosen(root.fifths, index === 1)
    }

    RowLayout {
        Layout.fillWidth: true
        visible: root.showTime
        spacing: 6

        FieldLabel {
            visible: root.labelWidth > 0
            symbol: "\uE08A"
            text: qsTr("Time signature")
        }

        Item {
            Layout.fillWidth: true
        }

        // Beats per measure, 1 to 32.
        PopupComboBox {
            id: beats
            objectName: "beatsInMeasure"
            Layout.preferredWidth: Theme.scaled(62)
            takesFocus: false
            model: Array.from({ length: 32 }, (_, index) => String(index + 1))
            currentIndex: root.numerator - 1
            onActivated: index => root.timeChosen(index + 1, root.denominator)
            Accessible.name: qsTr("Beats in a measure")
        }

        Label {
            text: "/"
            font.pixelSize: Theme.fontTitle
            color: Theme.inkSoft
        }

        PopupComboBox {
            id: unit
            objectName: "beatUnit"
            Layout.preferredWidth: Theme.scaled(62)
            takesFocus: false
            model: root.denominators
            currentIndex: root.denominators.indexOf(root.denominator)
            onActivated: index => root.timeChosen(root.numerator, root.denominators[index])
            Accessible.name: qsTr("Beat unit")
        }
    }

    RowLayout {
        Layout.fillWidth: true
        visible: root.showKey
        spacing: 6

        FieldLabel {
            visible: root.labelWidth > 0
            symbol: root.fifths < 0 ? "\uE260" : root.fifths > 0 ? "\uE262" : "\uE261"
            text: qsTr("Key signature")
        }

        Item {
            Layout.fillWidth: true
        }
        PopupComboBox {
            id: tonicPicker
            objectName: "keySignature"
            // A key of flats is wider written than one of sharps.
            readonly property real wanted: Math.max(Theme.scaled(96), implicitWidth)
            Layout.preferredWidth: wanted
            takesFocus: false
            model: root.majorTonics.map((tonic, index) => root.keyLabel(index, root.minor))
            currentIndex: root.fifths + 7
            onActivated: index => root.keyChosen(index - 7, root.minor)
            Accessible.name: qsTr("Key signature")
        }

        ModeSwitch {
            id: besideSwitch

            objectName: "modeBesideKey"
            visible: root.modeBeside
        }
    }

    RowLayout {
        Layout.fillWidth: true
        visible: root.showKey && !root.modeBeside
        spacing: 6

        Item {
            visible: root.labelWidth > 0
            Layout.preferredWidth: root.labelWidth
        }
        Item {
            Layout.fillWidth: true
        }
        ModeSwitch {}
    }
}
