// SPDX-License-Identifier: AGPL-3.0-or-later
// The sound of a track (ADR-0206): the General MIDI programs by family, a
// submenu each, with the track's own marked. Choosing one is one undo step,
// "Change sound"; a drum track has none to choose. With `atCaret`, the sound
// the caret's track plays from the caret's beat on (ADR-0208): choosing one
// changes the sound there.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

AppMenu {
    id: root

    /// The song's document.
    property ScoreDocument document
    /// The track whose sound it changes.
    property int track: -1
    /// The sound from the caret's beat on instead of the track's own.
    property bool atCaret: false
    /// The track's row in the document's list, empty for none.
    readonly property var row: {
        const tracks = document && !atCaret ? document.tracks : [];
        return track >= 0 && track < tracks.length ? tracks[track] : ({});
    }
    /// The mix at the caret, with the sound there, when `atCaret`.
    readonly property var caretMix: atCaret && document ? document.caretMix : ({})
    /// The program, from 0; -1 for a drum track, no track or no room.
    readonly property int program: atCaret ? (caretMix.room ? caretMix.program?.value ?? -1 : -1)
                                           : row.program ?? -1
    /// The sound as the menus name it, empty for a drum track.
    readonly property string sound: atCaret ? caretMix.program?.name ?? "" : row.sound ?? ""
    /// Its 16 submenus and 128 items are made the first time it opens, not
    /// with the window.
    property bool wanted: false

    /// The item of `program`, null until the menu has opened.
    function itemOf(program) {
        const family = menuAt(Math.floor(program / 8));
        return family ? family.itemAt(program % 8) : null;
    }

    title: atCaret ? (sound.length > 0 ? qsTr("Sound from here: %1").arg(sound)
                                       : qsTr("Sound from here"))
                   : sound.length > 0 ? qsTr("Track sound: %1").arg(sound) : qsTr("Track sound")
    previewTitle: sound
    previewDetail: atCaret ? qsTr("%1 · measure %2").arg(caretMix.trackName ?? "").arg(caretMix.measure ?? 1)
                           : row.name ?? ""
    previewIcon: Icons.sound
    enabled: program >= 0
    onAboutToShow: {
        if (!wanted) {
            wanted = true;
            fitWidth();
        }
    }

    Instantiator {
        model: root.wanted && root.document ? root.document.generalMidiSounds : []
        delegate: AppMenu {
            id: family

            required property var modelData

            title: modelData.name
            previewTitle: root.sound
            previewDetail: root.previewDetail
            previewIcon: Icons.sound

            Instantiator {
                model: family.modelData.programs
                delegate: AppMenuItem {
                    required property var modelData

                    text: modelData.name
                    previewTitle: modelData.name
                    previewDetail: root.sound === text ? root.previewDetail
                                                        : qsTr("Current: %1").arg(root.sound)
                    chosen: modelData.program === root.program
                    onTriggered: root.atCaret
                                 ? root.document.setCaretSound(modelData.program)
                                 : root.document.setTrackProgram(root.track, modelData.program)
                }
                onObjectAdded: (index, object) => family.insertItem(index, object)
                onObjectRemoved: (index, object) => family.removeItem(object)
            }
        }
        onObjectAdded: (index, object) => root.insertMenu(index, object)
        onObjectRemoved: (index, object) => root.removeMenu(object)
    }
}
