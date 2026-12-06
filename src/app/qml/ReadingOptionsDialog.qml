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
    readonly property real textWidth: Math.min(460, (parent ? parent.width : 560) - 120)
    readonly property real labelWidth: 150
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

        Label {
            Layout.preferredWidth: root.textWidth
            text: qsTr("Tell what the text leaves to guess. The song is read again as you choose, and Undo gives back the reading before.")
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
                    Layout.preferredWidth: root.labelWidth
                    text: qsTr("Tuning, %1 strings").arg(tuningRow.strings)
                    color: Theme.ink
                }
                Picker {
                    Layout.preferredWidth: 240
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
                Layout.preferredWidth: root.labelWidth
                text: qsTr("Time signature")
                color: Theme.ink
            }
            Picker {
                objectName: "readingMeterPicker"
                Layout.preferredWidth: 240
                Accessible.name: qsTr("Time signature")
                model: [qsTr("As written")].concat(root.meters)
                currentIndex: Math.max(0, root.meters.indexOf(root.meterOf(root.options)) + 1)
                onActivated: index => root.chooseMeter(index === 0 ? "" : root.meters[index - 1])
            }
        }
        RowLayout {
            spacing: 8

            Label {
                Layout.preferredWidth: root.labelWidth
                text: qsTr("A beat")
                color: Theme.ink
            }
            Picker {
                objectName: "readingBeatPicker"
                Layout.preferredWidth: 240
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
            Layout.topMargin: 6
            text: root.document.importWarnings.length > 0 ? qsTr("Still guessed or left out")
                                                          : qsTr("Nothing left to guess.")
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

                width: ListView.view.width
                text: "• " + modelData
                wrapMode: Text.Wrap
                color: Theme.inkSoft
                font.pixelSize: Theme.fontSmall
            }
        }
    }
}
