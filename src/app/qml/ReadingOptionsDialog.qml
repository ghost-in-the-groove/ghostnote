// SPDX-License-Identifier: AGPL-3.0-or-later
// Reading options (ADR-0256): what text tablature is read with instead of
// guessing, beside what was guessed. A tuning for each size of staff, the time
// signature of every measure and the columns a beat takes; each change reads
// the text again as one undo step, and the list under them says what that
// reading still guessed.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Ghostnote.App

AppDialog {
    id: root

    required property ScoreDocument document

    readonly property var options: document.readingOptions
    readonly property real textWidth: Math.min(Theme.scaled(374), (parent ? parent.width : 560) - 100)
    readonly property real labelWidth: Theme.scaled(148)
    property string tuningPreview
    /// Meters a tab is commonly in; the one chosen is added when it is not.
    readonly property var meters: {
        const meters = ["4/4", "3/4", "2/4", "6/8", "12/8", "2/2", "5/4", "7/8"];
        const chosen = root.meterOf(root.options);
        if (chosen.length > 0 && meters.indexOf(chosen) < 0)
            meters.push(chosen);
        return meters;
    }
    readonly property var beatColumns: document.beatColumnChoices

    function meterOf(options: var): string {
        return options && options.numerator > 0 ? options.numerator + "/" + options.denominator : "";
    }
    function chosen(): var {
        return Object.assign({}, root.options);
    }
    /// Reads the text again with `tuning` (a preset id, open strings, or
    /// empty for what the text says) for its staves of `strings` strings.
    function chooseTuning(strings: int, tuning: string) {
        const options = root.chosen();
        options.tunings = root.options.tunings.map(entry => entry.strings === strings
                                                   ? { strings: strings, tuning: tuning } : entry);
        root.document.readAgain(options);
    }
    /// Reads the text again in `meter` ("3/4"), or empty for what it says.
    function chooseMeter(meter: string) {
        const options = root.chosen();
        const parts = meter.split("/");
        options.numerator = parts.length === 2 ? Number(parts[0]) : 0;
        options.denominator = parts.length === 2 ? Number(parts[1]) : 0;
        root.document.readAgain(options);
    }
    /// Reads the text again with a beat `columns` wide, 0 guessing.
    function chooseBeatColumns(columns: int) {
        const options = root.chosen();
        options.beatColumns = columns;
        root.document.readAgain(options);
    }

    objectName: "readingOptionsDialog"
    title: qsTr("Reading options")
    standardButtons: Dialog.Close

    ColumnLayout {
        spacing: 10

        Rectangle {
            id: readingPreview

            objectName: "readingPreview"
            Layout.preferredWidth: root.textWidth
            Layout.fillWidth: true
            implicitHeight: Theme.scaled(66)
            color: Theme.accentWash
            radius: Theme.radiusCard
            readonly property int meterIndex: meter.popup.visible ? meter.highlightedIndex : meter.currentIndex
            readonly property int beatIndex: beat.popup.visible ? beat.highlightedIndex : beat.currentIndex
            readonly property int columns: root.beatColumns[beatIndex] ?? 0
            readonly property string signature: meterIndex > 0 && meterIndex <= root.meters.length
                ? root.meters[meterIndex - 1]
                : root.options.numerator > 0 ? qsTr("As written")
                : root.document.timeNumerator + "/" + root.document.timeDenominator
            readonly property int beats: Math.min(16, parseInt(signature) || 0)

            ColumnLayout {
                anchors.fill: parent
                anchors.margins: Theme.scaled(10)
                spacing: 5
                RowLayout {
                    Layout.fillWidth: true
                    Label {
                        text: readingPreview.signature
                        color: Theme.accentInk
                        font.pixelSize: Theme.fontTitle
                        font.weight: Font.DemiBold
                    }
                    PlainLabel {
                        Layout.fillWidth: true
                        text: root.tuningPreview || (readingPreview.beatIndex < 0 ? "" : beat.textAt(readingPreview.beatIndex))
                        horizontalAlignment: Text.AlignRight
                        elide: Text.ElideRight
                        color: Theme.ink
                        font.pixelSize: Theme.fontSmall
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    Layout.preferredHeight: Theme.scaled(16)
                    spacing: 4
                    Repeater {
                        model: root.visible ? readingPreview.beats : 0
                        delegate: Rectangle {
                            id: pulse

                            required property int index

                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            radius: 3
                            color: index === 0 ? Theme.accent : Qt.alpha(Theme.accentInk, 0.30)
                            Repeater {
                                model: Math.max(0, readingPreview.columns - 1)
                                delegate: Rectangle {
                                    required property int index

                                    width: 1
                                    height: pulse.height
                                    x: (index + 1) * pulse.width / Math.max(1, readingPreview.columns)
                                    color: Theme.surface
                                }
                            }
                        }
                    }
                }
            }
        }
        Label {
            Layout.preferredWidth: root.textWidth
            Layout.fillWidth: true
            text: qsTr("Each choice re-reads the song. Undo restores the previous reading.")
            wrapMode: Text.Wrap
            color: Theme.inkSoft
            font.pixelSize: Theme.fontSmall
        }
        Repeater {
            model: root.options.tunings

            delegate: RowLayout {
                id: tuningRow

                required property var modelData

                readonly property int strings: modelData.strings
                // As written first, then the presets with as many strings; a
                // tuning chosen that is none of them stays, by its notes.
                readonly property var ids: {
                    const ids = [""].concat(root.document.tuningPresets
                        .filter(preset => preset.notes.split(" ").length === tuningRow.strings)
                        .map(preset => preset.id));
                    if (modelData.tuning.length > 0 && ids.indexOf(modelData.tuning) < 0)
                        ids.push(modelData.tuning);
                    return ids;
                }

                spacing: 8

                Label {
                    Layout.minimumWidth: root.labelWidth
                    Layout.fillWidth: true
                    text: qsTr("Tuning, %1 strings").arg(tuningRow.strings)
                    color: Theme.ink
                }
                PopupComboBox {
                    popupWidthLimit: Theme.scaled(214)
                    readonly property string suggestion: {
                        if (!popup.visible || highlightedIndex < 0)
                            return "";
                        const id = tuningRow.ids[highlightedIndex];
                        const preset = root.document.tuningPresets.find(one => one.id === id);
                        return preset ? preset.notes : id || qsTr("As written");
                    }
                    onSuggestionChanged: root.tuningPreview = suggestion
                    Accessible.name: qsTr("Tuning, %1 strings").arg(tuningRow.strings)
                    model: tuningRow.ids.map((id, index) => {
                        if (index === 0)
                            return qsTr("As written");
                        const preset = root.document.tuningPresets.find(one => one.id === id);
                        return preset ? preset.name : id;
                    })
                    currentIndex: Math.max(0, tuningRow.ids.indexOf(tuningRow.modelData.tuning))
                    onActivated: index => root.chooseTuning(tuningRow.strings, tuningRow.ids[index])
                }
            }
        }
        RowLayout {
            spacing: 8

            Label {
                Layout.minimumWidth: root.labelWidth
                Layout.fillWidth: true
                text: qsTr("Time signature")
                color: Theme.ink
            }
            PopupComboBox {
                id: meter
                objectName: "readingMeterPicker"
                popupWidthLimit: Theme.scaled(214)
                Accessible.name: qsTr("Time signature")
                model: [qsTr("As written")].concat(root.meters)
                currentIndex: Math.max(0, root.meters.indexOf(root.meterOf(root.options)) + 1)
                onActivated: index => root.chooseMeter(index === 0 ? "" : root.meters[index - 1])
            }
        }
        RowLayout {
            spacing: 8

            Label {
                Layout.minimumWidth: root.labelWidth
                Layout.fillWidth: true
                text: qsTr("A beat")
                color: Theme.ink
            }
            PopupComboBox {
                id: beat
                objectName: "readingBeatPicker"
                popupWidthLimit: Theme.scaled(214)
                Accessible.name: qsTr("A beat")
                model: root.beatColumns.map(columns => columns === 0
                                            ? qsTr("Guessed from the spacing")
                                            : columns === 1 ? qsTr("1 column")
                                                            : qsTr("%1 columns").arg(columns))
                currentIndex: Math.max(0, root.beatColumns.indexOf(root.options.beatColumns))
                onActivated: index => root.chooseBeatColumns(root.beatColumns[index])
            }
        }
        Label {
            visible: root.document.importWarnings.length > 0
            Layout.topMargin: 6
            text: qsTr("Still guessed or left out")
            color: Theme.ink
            font.weight: Font.DemiBold
        }
        ListView {
            Layout.preferredWidth: root.textWidth
            implicitHeight: Math.min(contentHeight, 220)
            visible: count > 0
            clip: true
            spacing: 6
            model: root.document.importWarnings
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {}
            delegate: PlainLabel {
                required property string modelData

                width: ListView.view.width - 12
                text: "• " + modelData
                wrapMode: Text.Wrap
                color: Theme.inkSoft
                font.pixelSize: Theme.fontSmall
            }
        }
    }
}
