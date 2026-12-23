// SPDX-License-Identifier: AGPL-3.0-or-later
// The General MIDI sounds by family, that of the track first (ADR-0485). It
// stays open while one after another is tried.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Sheet {
    id: root

    required property TrackDraft draft
    /// `[{name, programs: [{program, name}]}]`: ScoreDocument.generalMidiSounds.
    required property var families

    /// A sound was given to the track.
    signal tried

    property var lines: []

    function step(from: int, by: int) {
        let to = from + by;
        while (to >= 0 && to < lines.length && lines[to].program < 0)
            to += by;
        if (to < 0 || to >= lines.length)
            return;
        view.positionViewAtIndex(to, ListView.Contain);
        view.itemAtIndex(to)?.focusOption();
    }

    objectName: "addTrackSounds"
    y: parent ? parent.height + 4 : 0
    margins: 8
    padding: 6
    topPadding: 6
    width: Theme.scaled(270)
    height: Math.min(Theme.scaled(380), (parent?.Window.height ?? 400) - 16)
    focus: true

    onAboutToShow: {
        const own = Math.floor(draft.program / 8);
        const order = [families[own]].concat(families.filter((family, at) => at !== own));
        const made = [];
        for (const family of order) {
            made.push({name: family.name, program: -1});
            for (const sound of family.programs)
                made.push({name: sound.name, program: sound.program});
        }
        lines = made;
    }
    onOpened: {
        const at = lines.findIndex(line => line.program === draft.program);
        view.positionViewAtBeginning();
        view.positionViewAtIndex(at, ListView.Contain);
        view.itemAtIndex(at)?.focusOption();
    }

    contentItem: ListView {
        id: view

        objectName: "addTrackSoundList"
        clip: true
        model: root.lines
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: Scroll {}

        delegate: Item {
            id: line

            required property var modelData
            required property int index

            function focusOption() {
                option.forceActiveFocus(Qt.TabFocusReason);
            }

            width: view.width - 10
            height: modelData.program < 0 ? heading.implicitHeight + Theme.scaled(11) : Theme.control

            PlainLabel {
                id: heading

                visible: line.modelData.program < 0
                x: Theme.scaled(8)
                anchors.bottom: parent.bottom
                anchors.bottomMargin: 3
                text: line.modelData.name
                font.pixelSize: Theme.fontCaption
                font.weight: Font.DemiBold
                color: Theme.inkSoft
            }
            AddTrackOption {
                id: option

                visible: line.modelData.program >= 0
                width: parent.width
                text: line.modelData.name
                chosen: line.modelData.program === root.draft.program
                onClicked: {
                    root.draft.program = line.modelData.program;
                    root.tried();
                }
                Keys.onUpPressed: root.step(line.index, -1)
                Keys.onDownPressed: root.step(line.index, 1)
            }
        }
    }
}
