// SPDX-License-Identifier: AGPL-3.0-or-later
// Export as audio in depth (ADR-0252): the format, the range, the sample rate,
// a file a track, the master's chain and normalising; then where to write it.
// File > Export as audio (WAV) writes the whole song in the last format chosen
// without asking any of it.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Ghostnote.App

AppDialog {
    id: root

    required property ScoreDocument document
    required property AudioController playback

    /// The choices as edited, keyed as AudioController.exportAudioAs() takes
    /// them.
    property var draft: ({})

    /// The formats offered, by the names the CLI gives them.
    readonly property var formats: [
        { name: "wav16", label: qsTr("WAV, 16 bits"), suffix: "wav" },
        { name: "wav24", label: qsTr("WAV, 24 bits"), suffix: "wav" },
        { name: "wav32f", label: qsTr("WAV, 32-bit floats"), suffix: "wav" },
        { name: "flac16", label: qsTr("FLAC, 16 bits"), suffix: "flac" },
        { name: "flac24", label: qsTr("FLAC, 24 bits"), suffix: "flac" },
        { name: "mp3", label: qsTr("MP3"), suffix: "mp3" },
        { name: "ogg", label: qsTr("Ogg Vorbis"), suffix: "ogg" }
    ]
    readonly property int format: Math.max(0, formats.findIndex(f => f.name === draft.format))
    /// The extension the format writes.
    readonly property string suffix: formats[format].suffix
    readonly property bool lossy: draft.format === "mp3" || draft.format === "ogg"
    /// The rates offered; MP3 holds 48 kHz at most.
    readonly property var rates: draft.format === "mp3" ? [44100, 48000] : [44100, 48000, 88200, 96000]
    /// The ranges the song offers now: the song, the selection, the A-B loop
    /// and each saved loop, by name.
    readonly property var ranges: {
        const list = [{ kind: "song", label: qsTr("The whole song") }];
        if (document.hasSelection)
            list.push({ kind: "selection", label: qsTr("Measures %1 to %2, selected")
                                                      .arg(document.selectionFirst + 1).arg(document.selectionLast + 1) });
        if (playback.looping)
            list.push({ kind: "loop", label: qsTr("The A-B loop") });
        for (const loop of document.loops)
            list.push({ kind: "named", name: loop.name, first: loop.first, last: loop.last,
                        label: qsTr("The loop “%1”").arg(loop.name) });
        return list;
    }
    readonly property int range: Math.max(0, ranges.findIndex(
                                              r => r.kind === draft.range && (r.kind !== "named" || r.name === draft.loop)))

    /// The quality a lossy format is written at when none is chosen.
    function defaultQuality(name: string): real {
        return name === "ogg" ? 0.6 : 0.8;
    }

    /// Gives choice `name` the value `value` in the draft.
    function set(name: string, value: var) {
        const next = Object.assign({}, draft);
        next[name] = value;
        if (name === "format") {
            next.quality = defaultQuality(value);
            if (value === "mp3" && next.sampleRate > 48000)
                next.sampleRate = 48000;
        }
        draft = next;
    }

    /// Puts the draft on range `index` of `ranges`.
    function chooseRange(index: int) {
        if (index < 0 || index >= ranges.length)
            return;
        const next = Object.assign({}, draft);
        next.range = ranges[index].kind;
        next.loop = ranges[index].name ?? "";
        draft = next;
    }

    objectName: "audioExportDialog"
    title: qsTr("Export as audio")
    standardButtons: Dialog.Ok | Dialog.Cancel
    onOpened: viewport.contentY = 0
    onAboutToShow: draft = {
        format: playback.audioFormat,
        quality: defaultQuality(playback.audioFormat),
        range: "song",
        loop: "",
        sampleRate: 48000,
        stems: false,
        master: true,
        normalise: "off",
        peak: -1.0,
        loudness: -14.0
    }

    component ChoiceLabel: PlainLabel {
        Layout.fillWidth: true
        font.pixelSize: Theme.fontSmall
        color: Theme.inkSoft
        elide: Text.ElideRight
    }

    // A choice as a number to step or type, shown `factor` times its value
    // with `decimals` decimals, from `least` to `most` in steps of `step`.
    component ChoiceStepper: Stepper {
        id: stepper

        required property string choice
        property int decimals: 0
        property real factor: 1
        property real least: 0
        property real most: 100
        property real step: 1
        /// Steps of the value per unit shown.
        readonly property real unit: Math.pow(10, decimals)

        Layout.alignment: Qt.AlignRight
        onActiveFocusChanged: if (activeFocus) viewport.reveal(y, height)
        from: Math.round(least * unit)
        to: Math.round(most * unit)
        stepSize: Math.max(1, Math.round(step * unit))
        value: Math.round((root.draft[choice] ?? 0) * factor * unit)
        textFromValue: (value, locale) => Number(value / unit).toLocaleString(locale, "f", decimals)
        valueFromText: (text, locale) => {
            try {
                return Math.round(Number.fromLocaleString(locale, text) * unit);
            } catch (error) {
                return value;
            }
        }
        validator: DoubleValidator {
            locale: stepper.locale.name
            bottom: stepper.least
            top: stepper.most
            decimals: stepper.decimals
            notation: DoubleValidator.StandardNotation
        }
        onValueModified: root.set(choice, value / unit / factor)
        ToolTip.visible: hovered
        ToolTip.delay: Theme.tipDelay
    }

    implicitWidth: Math.min(Theme.scaled(330) + 40, (parent?.width ?? 720) - 24)

    contentItem: Flickable {
        id: viewport

        implicitHeight: Math.min(form.implicitHeight, Math.max(130, (root.parent?.height ?? 720) - 154))
        contentWidth: width
        contentHeight: form.implicitHeight
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: Scroll {}

        function reveal(top: real, itemHeight: real) {
            if (top < contentY)
                contentY = top;
            else if (top + itemHeight > contentY + height)
                contentY = top + itemHeight - height;
        }

        GridLayout {
            id: form

            width: Math.max(0, viewport.width - (viewport.contentHeight > viewport.height ? 12 : 0))
            columns: 2
            columnSpacing: 16
            rowSpacing: 8

            Rectangle {
                id: audioPreview

                objectName: "audioExportPreview"
                Layout.columnSpan: 2
                Layout.fillWidth: true
                Layout.preferredWidth: Theme.scaled(330)
                Layout.bottomMargin: 4
                implicitHeight: Theme.scaled(74)
                color: Theme.accentWash
                radius: Theme.radiusCard
                readonly property int formatIndex: formatPicker.popup.visible && formatPicker.highlightedIndex >= 0
                    ? formatPicker.highlightedIndex : root.format
                readonly property int rangeIndex: rangePicker.popup.visible && rangePicker.highlightedIndex >= 0
                    ? rangePicker.highlightedIndex : root.range
                readonly property int audible: root.visible && root.draft.stems
                    ? root.document.tracks.filter(track => track.audible).length : 0
                readonly property string title: {
                    if (!root.visible)
                        return "";
                    const extension = root.formats[formatIndex].suffix;
                    const file = root.document.exportFile(extension).toString().split("/").pop();
                    const name = root.draft.stems ? file.slice(0, -extension.length - 1) + "-…." + extension : file;
                    try {
                        return decodeURIComponent(name);
                    } catch (error) {
                        return name;
                    }
                }
                // The sequence uses practice seconds. The export plays as written.
                readonly property real duration: root.visible ? root.document.duration : 0
                readonly property var span: {
                    if (duration <= 0)
                        return [];
                    const range = root.ranges[rangeIndex] ?? root.ranges[root.range];
                    if (range.kind === "selection")
                        return root.document.loopSpan(root.document.selectionFirst, root.document.selectionLast);
                    if (range.kind === "named")
                        return root.document.loopSpan(range.first, range.last);
                    if (range.kind === "loop")
                        return [root.playback.loopFrom, root.playback.loopTo];
                    return [0, duration];
                }
                readonly property real start: span.length ? Math.max(0, span[0]) : 0
                readonly property real end: span.length ? Math.min(duration, span[1]) : 0
                readonly property int seconds: Math.round(Math.max(0, end - start) * root.playback.positionSpeed)

                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: Theme.scaled(10)
                    spacing: 4
                    RowLayout {
                        Layout.fillWidth: true
                        PlainLabel {
                            Layout.fillWidth: true
                            text: audioPreview.title
                            font.pixelSize: Theme.fontBody
                            font.weight: Font.DemiBold
                            elide: Text.ElideMiddle
                            color: Theme.ink
                        }
                        Label {
                            visible: audioPreview.seconds > 0
                            text: "≈ " + Math.floor(audioPreview.seconds / 60) + ":"
                                  + String(audioPreview.seconds % 60).padStart(2, "0")
                            font: Theme.figuresSmall
                            color: Theme.accentInk
                        }
                    }
                    Rectangle {
                        Layout.fillWidth: true
                        implicitHeight: 6
                        radius: 3
                        color: Theme.line
                        Rectangle {
                            visible: audioPreview.end > audioPreview.start
                            x: parent.width * audioPreview.start / Math.max(0.001, audioPreview.duration)
                            width: Math.max(1, parent.width * audioPreview.end / Math.max(0.001, audioPreview.duration) - x)
                            height: parent.height
                            radius: 3
                            color: Theme.accent
                        }
                    }
                    PlainLabel {
                        Layout.fillWidth: true
                        text: {
                            const format = root.formats[audioPreview.formatIndex].name;
                            const rate = sampleRate.popup.visible && sampleRate.highlightedIndex >= 0
                                ? root.rates[sampleRate.highlightedIndex] : root.draft.sampleRate ?? 48000;
                            const hz = format === "mp3" ? Math.min(48000, rate) : rate;
                            const files = root.draft.stems ? qsTr("Files: %1").arg(audioPreview.audible) : qsTr("Stereo mix");
                            return files + " · " + qsTr("%1 kHz").arg(Number(hz / 1000)
                                .toLocaleString(locale, "f", hz % 1000 === 0 ? 0 : 1))
                                + (root.draft.master ? " · " + qsTr("Limiter") : "");
                        }
                        color: Theme.inkSoft
                        font.pixelSize: Theme.fontSmall
                        elide: Text.ElideRight
                    }
                }
            }

            ChoiceLabel {
                text: qsTr("Format")
            }
            PopupComboBox {
                id: formatPicker
                onActiveFocusChanged: if (activeFocus) viewport.reveal(y, height)
                objectName: "audioFormatPicker"
                Layout.alignment: Qt.AlignRight
                popupWidthLimit: Theme.scaled(202)
                takesFocus: false
                model: root.formats.map(f => f.label)
                currentIndex: root.format
                onActivated: index => root.set("format", root.formats[index].name)
                Accessible.name: qsTr("Format")
            }

            ChoiceLabel {
                visible: root.lossy
                text: qsTr("Quality (%)")
            }
            ChoiceStepper {
                visible: root.lossy
                choice: "quality"
                factor: 100
                step: 10
                Accessible.name: qsTr("Quality")
                ToolTip.text: qsTr("Higher sounds closer to the song and makes a larger file")
            }

            ChoiceLabel {
                text: qsTr("Range")
            }
            PopupComboBox {
                id: rangePicker
                onActiveFocusChanged: if (activeFocus) viewport.reveal(y, height)
                objectName: "audioRangePicker"
                Layout.alignment: Qt.AlignRight
                popupWidthLimit: Theme.scaled(202)
                takesFocus: false
                model: root.ranges.map(r => r.label)
                currentIndex: root.range
                onActivated: index => root.chooseRange(index)
                Accessible.name: qsTr("Range")
            }

            ChoiceLabel {
                text: qsTr("Sample rate")
            }
            PopupComboBox {
                id: sampleRate
                onActiveFocusChanged: if (activeFocus) viewport.reveal(y, height)

                objectName: "audioRatePicker"
                Layout.alignment: Qt.AlignRight
                popupWidthLimit: Theme.scaled(202)
                takesFocus: false
                model: root.rates.map(rate => qsTr("%1 kHz").arg(Number(rate / 1000).toLocaleString(locale, "f", rate % 1000 === 0 ? 0 : 1)))
                currentIndex: Math.max(0, root.rates.indexOf(root.draft.sampleRate ?? 48000))
                onActivated: index => root.set("sampleRate", root.rates[index])
                Accessible.name: qsTr("Sample rate")
            }

            ChoiceLabel {
                text: qsTr("Tracks")
            }
            Chip {
                onActiveFocusChanged: if (activeFocus) viewport.reveal(y, height)
                Layout.alignment: Qt.AlignRight
                objectName: "audioStemsChip"
                text: qsTr("A file each")
                on: root.draft.stems === true
                tip: qsTr("A file for each track heard, named after the song's")
                onClicked: root.set("stems", !on)
            }

            ChoiceLabel {
                text: qsTr("Master")
            }
            Chip {
                onActiveFocusChanged: if (activeFocus) viewport.reveal(y, height)
                Layout.alignment: Qt.AlignRight
                objectName: "audioMasterChip"
                text: qsTr("Through the limiter")
                on: root.draft.master !== false
                tip: qsTr("The soft limiter every mix goes through as it plays; off, the tracks only summed")
                onClicked: root.set("master", !on)
            }

            ChoiceLabel {
                text: qsTr("Normalise")
            }
            PopupComboBox {
                onActiveFocusChanged: if (activeFocus) viewport.reveal(y, height)
                readonly property var kinds: ["off", "peak", "loudness"]

                objectName: "audioNormalisePicker"
                Layout.alignment: Qt.AlignRight
                popupWidthLimit: Theme.scaled(202)
                takesFocus: false
                model: [qsTr("No"), qsTr("To a peak"), qsTr("To a loudness")]
                currentIndex: Math.max(0, kinds.indexOf(root.draft.normalise ?? "off"))
                onActivated: index => root.set("normalise", kinds[index])
                Accessible.name: qsTr("Normalise")
            }

            ChoiceLabel {
                visible: root.draft.normalise === "peak"
                text: qsTr("Peak (dBFS)")
            }
            ChoiceStepper {
                visible: root.draft.normalise === "peak"
                choice: "peak"
                decimals: 1
                least: -20
                most: 0
                step: 0.5
                Accessible.name: qsTr("Peak")
                ToolTip.text: qsTr("The loudest sample, under full scale")
            }

            ChoiceLabel {
                visible: root.draft.normalise === "loudness"
                text: qsTr("Loudness (LUFS)")
            }
            ChoiceStepper {
                visible: root.draft.normalise === "loudness"
                choice: "loudness"
                least: -40
                most: -5
                Accessible.name: qsTr("Loudness")
                ToolTip.text: qsTr("-14 for most streaming services, -23 for broadcast; the peak stays at -1 dBFS at most")
            }
        }
    }
}
