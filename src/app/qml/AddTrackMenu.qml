// SPDX-License-Identifier: AGPL-3.0-or-later
// The presets menu for adding a new track, grouped by the nine catalogue
// families (IT-01). Submenus and items are created on first open.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

AppMenu {
    id: root

    required property ScoreDocument document
    property bool wanted: false

    signal added(int track)

    function add(preset: string) {
        const index = document.tracks.length;
        document.addTrack(preset);
        if (document.tracks.length > index && document.tracks[index].fretted)
            added(index);
    }

    onAboutToShow: {
        if (!wanted) {
            wanted = true;
            fitWidth();
        }
    }

    Instantiator {
        model: root.wanted && root.document ? root.document.instrumentFamilies : []
        delegate: AppMenu {
            id: familyMenu

            required property var modelData

            title: modelData.name

            Instantiator {
                model: familyMenu.modelData.presets
                delegate: AppMenuItem {
                    required property var modelData

                    text: modelData.name
                    iconPath: Icons.instrument(modelData.icon ?? "")
                    iconSolid: true
                    onTriggered: root.add(modelData.id)
                }
                onObjectAdded: (index, object) => familyMenu.insertItem(index, object)
                onObjectRemoved: (index, object) => familyMenu.removeItem(object)
            }
        }
        onObjectAdded: (index, object) => root.insertMenu(index, object)
        onObjectRemoved: (index, object) => root.removeMenu(object)
    }
}
