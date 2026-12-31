// SPDX-License-Identifier: AGPL-3.0-or-later
// What can be chosen about the track being set up (ADR-0485): only what its
// instrument has. Strings, capo and tuning for one with frets; one staff or two
// where both are usual.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Ghostnote.App

GridLayout {
    id: root

    required property TrackDraft draft
    required property ScoreDocument document
    property AudioController playback: null
    /// Hears each instrument as it is chosen.
    property bool hears: false
    /// Whether there is little room across.
    property bool tight: false
    /// What the line under the sound takes, 0 without one.
    readonly property real noticeHeight: notice.visible
                                         ? notice.implicitHeight + notice.Layout.topMargin + rowSpacing : 0
    /// The abbreviation is being written.
    readonly property bool abbreviating: shortName.activeFocus

    readonly property bool percussion: draft.kind === "percussion"
    readonly property var soundStatus: playback
        ? soundStatusWith([playback.soundFont, playback.guitarSfz, playback.bassSfz, playback.drumSfz,
                           playback.loadingSoundFont, playback.errorMessage]) : ({})

    /// The song's last word: Enter in a field.
    signal accepted
    /// Something that is heard has changed.
    signal retuned
    /// A sound was tried in the list: it is to be heard.
    signal soundTried
    signal playToggled
    signal hearsToggled
    signal soundFontRequested

    // Asked again when any of the `banks` or their state changes.
    function soundStatusWith(banks) {
        return playback.instrumentSoundStatus(draft.kind, draft.program);
    }

    function closeSheets() {
        for (const sheet of [look, sounds, tunings])
            sheet.close();
    }

    component Caption: PlainLabel {
        Layout.alignment: Qt.AlignRight | Qt.AlignVCenter
        font.pixelSize: Theme.fontSmall
        color: Theme.inkSoft
    }

    columns: 2
    columnSpacing: Theme.scaled(12)
    rowSpacing: Theme.scaled(8)

    Caption {
        Layout.minimumWidth: root.tight ? 0 : Theme.scaled(72)
        horizontalAlignment: Text.AlignRight
        text: qsTr("Track")
    }
    RowLayout {
        spacing: 6

        TrackTile {
            id: tile

            objectName: "addTrackLookButton"
            Layout.preferredWidth: Theme.control
            Layout.preferredHeight: Theme.control
            size: Theme.control
            hue: Themes.shownTrackColour(root.draft.colour)
            iconPath: Icons.instrument(root.draft.icon)
            trackName: root.draft.name
            property bool wasOpen: false
            onPressed: wasOpen = look.visible
            onClicked: {
                if (!wasOpen)
                    look.open();
                wasOpen = false;
            }

            AddTrackLook {
                id: look

                parent: tile
                draft: root.draft
                used: root.document.trackColours
            }
        }
        Field {
            id: name

            objectName: "addTrackName"
            Layout.fillWidth: true
            Accessible.name: qsTr("Track name")
            text: root.draft.name
            maximumLength: 200
            onTextEdited: root.draft.name = text
            onAccepted: root.accepted()
        }
        Field {
            id: shortName

            objectName: "addTrackShortName"
            Layout.preferredWidth: Theme.scaled(root.tight ? 74 : 86)
            Accessible.name: qsTr("Abbreviation")
            Accessible.description: ToolTip.text
            text: root.draft.shortName
            maximumLength: 40
            onTextEdited: root.draft.shortName = text
            onAccepted: root.accepted()
            ToolTip.visible: hovered && !activeFocus
            ToolTip.delay: Theme.tipDelay
            ToolTip.text: qsTr("Abbreviation, for where the name does not fit")
        }
    }

    Caption {
        text: qsTr("Sound")
    }
    RowLayout {
        spacing: 6

        PlainLabel {
            visible: root.percussion
            Layout.fillWidth: true
            Layout.preferredHeight: Theme.control
            verticalAlignment: Text.AlignVCenter
            objectName: "addTrackDrumSound"
            text: root.soundStatus.takes === true ? root.soundStatus.sourceName : root.draft.sound
            font.pixelSize: Theme.fontBody
            color: Theme.ink
            elide: Text.ElideRight
        }
        AddTrackPick {
            id: soundPick

            visible: !root.percussion
            objectName: "addTrackSoundPick"
            Layout.fillWidth: true
            label: qsTr("Sound")
            text: root.draft.sound
            warns: root.soundStatus.missing === true && root.soundStatus.usingBuiltin === false
            sheet: AddTrackSounds {
                id: sounds

                parent: soundPick
                draft: root.draft
                families: root.document.generalMidiSounds
                onTried: root.soundTried()
            }
        }
        IconButton {
            objectName: "addTrackPlay"
            implicitWidth: Theme.control
            implicitHeight: Theme.control
            enabled: root.playback !== null && root.draft.ready
            iconPath: root.playback?.instrumentAuditioning ? Icons.stop : Icons.play
            tip: root.playback?.instrumentAuditioning ? qsTr("Stop") : qsTr("Listen")
            onClicked: root.playToggled()
        }
        IconButton {
            objectName: "addTrackHears"
            implicitWidth: Theme.control
            implicitHeight: Theme.control
            enabled: root.playback !== null
            checked: root.hears
            Accessible.checkable: true
            Accessible.checked: checked
            iconPath: Icons.sound
            tip: qsTr("Listen to each instrument as it is chosen")
            onClicked: root.hearsToggled()
        }
    }

    RowLayout {
        id: notice

        readonly property string words: [root.soundStatus.message ?? "", root.soundStatus.deviceError ?? ""]
                                        .filter(text => text.length > 0).join("\n")

        visible: words.length > 0
        Layout.column: 1
        Layout.row: 2
        Layout.topMargin: -Theme.scaled(4)
        spacing: 4

        PlainLabel {
            Layout.fillWidth: true
            objectName: "addTrackSoundNotice"
            text: notice.words
            wrapMode: Text.Wrap
            font.pixelSize: Theme.fontCaption
            color: Theme.inkSoft
            Accessible.role: Accessible.StaticText
            Accessible.name: text
        }
        AbstractButton {
            id: load

            visible: root.soundStatus.usingBuiltin === true
            objectName: "addTrackLoadSoundFont"
            text: qsTr("Load…")
            implicitWidth: loadWords.implicitWidth + 12
            implicitHeight: loadWords.implicitHeight + 4
            hoverEnabled: true
            focusPolicy: Qt.TabFocus
            Accessible.name: qsTr("Load a SoundFont")
            onClicked: root.soundFontRequested()

            HoverHandler {
                cursorShape: Qt.PointingHandCursor
            }
            background: Rectangle {
                radius: 4
                color: load.hovered ? Theme.hover : "transparent"
                border.width: load.visualFocus ? 2 : 0
                border.color: Theme.accentInk
            }
            contentItem: Item {
                PlainLabel {
                    id: loadWords

                    anchors.centerIn: parent
                    text: load.text
                    font.pixelSize: Theme.fontCaption
                    color: Theme.accentInk
                }
            }
        }
    }

    Caption {
        visible: root.draft.fretted
        Layout.row: 3
        text: qsTr("Notation")
    }
    SegmentedControl {
        // As the choices are written, from the left.
        readonly property list<int> views: [ScoreDocument.Both, ScoreDocument.Tablature,
                                            ScoreDocument.Standard]

        visible: root.draft.fretted
        Layout.row: 3
        Layout.column: 1
        objectName: "addTrackView"
        labels: [qsTr("Both"), qsTr("Tablature"), qsTr("Score")]
        symbols: root.tight ? [] : [Icons.both, Icons.tablature, Icons.notation]
        sidePadding: Theme.scaled(root.tight ? 8 : 10)
        currentIndex: views.indexOf(root.draft.view)
        onActivated: index => root.draft.view = views[index]
    }

    Caption {
        visible: root.draft.stringChoices.length > 0 || root.draft.takesCapo
        Layout.row: 4
        text: root.draft.stringChoices.length > 0 ? qsTr("Strings") : qsTr("Capo")
    }
    RowLayout {
        visible: root.draft.stringChoices.length > 0 || root.draft.takesCapo
        Layout.row: 4
        Layout.column: 1
        spacing: 8

        SegmentedControl {
            visible: root.draft.stringChoices.length > 0
            objectName: "addTrackStrings"
            labels: root.draft.stringChoices.map(count => String(count))
            sidePadding: Theme.scaled(11)
            currentIndex: root.draft.stringChoices.indexOf(root.draft.strings)
            onActivated: index => {
                root.draft.strings = root.draft.stringChoices[index];
                root.retuned();
            }
        }
        Item {
            visible: root.draft.stringChoices.length > 0
            Layout.fillWidth: true
        }
        PlainLabel {
            visible: root.draft.stringChoices.length > 0 && root.draft.takesCapo
            text: qsTr("Capo")
            font.pixelSize: Theme.fontSmall
            color: Theme.inkSoft
        }
        Stepper {
            visible: root.draft.takesCapo
            objectName: "addTrackCapo"
            Accessible.name: qsTr("Capo")
            from: 0
            to: 12
            value: root.draft.capo
            textFromValue: (value, locale) => value === 0 ? qsTr("none", "capo")
                                                          : Number(value).toLocaleString(locale, "f", 0)
            onValueModified: {
                root.draft.capo = value;
                root.retuned();
            }
        }
    }

    Caption {
        visible: root.draft.fretted
        Layout.row: 5
        text: qsTr("Tuning")
    }
    AddTrackPick {
        id: tuningPick

        visible: root.draft.fretted
        Layout.row: 5
        Layout.column: 1
        Layout.fillWidth: true
        objectName: "addTrackTuningPick"
        label: qsTr("Tuning")
        text: root.draft.tuningName
        detail: root.draft.tuning
        sheet: AddTrackTunings {
            id: tunings

            parent: tuningPick
            draft: root.draft
            onTuned: root.retuned()
        }
    }

    Caption {
        visible: root.draft.choosesStaves
        Layout.row: 6
        text: qsTr("Staves")
    }
    SegmentedControl {
        visible: root.draft.choosesStaves
        Layout.row: 6
        Layout.column: 1
        objectName: "addTrackStaves"
        labels: [qsTr("One", "staff"), qsTr("Two", "staves")]
        currentIndex: root.draft.staves - 1
        onActivated: index => {
            root.draft.staves = index + 1;
            root.retuned();
        }
    }
}
