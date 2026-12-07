// SPDX-License-Identifier: AGPL-3.0-or-later
// The presets menu for adding a new track, grouped into guitars, basses and
// the remaining instruments.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

AppMenu {
    id: root

    required property ScoreDocument document

    readonly property var presets: document ? document.instrumentPresets : []

    AppMenu {
        id: guitarMenu

        title: qsTr("Guitars")

        Instantiator {
            model: root.presets.filter(p => p.group === "guitar")
            delegate: AppMenuItem {
                required property var modelData

                text: modelData.name
                iconPath: Icons.instrument(modelData.icon ?? "")
                iconSolid: true
                onTriggered: root.document.addTrack(modelData.id)
            }
            onObjectAdded: (index, object) => guitarMenu.insertItem(index, object)
            onObjectRemoved: (index, object) => guitarMenu.removeItem(object)
        }
    }

    AppMenu {
        id: bassMenu

        title: qsTr("Basses")

        Instantiator {
            model: root.presets.filter(p => p.group === "bass")
            delegate: AppMenuItem {
                required property var modelData

                text: modelData.name
                iconPath: Icons.instrument(modelData.icon ?? "")
                iconSolid: true
                onTriggered: root.document.addTrack(modelData.id)
            }
            onObjectAdded: (index, object) => bassMenu.insertItem(index, object)
            onObjectRemoved: (index, object) => bassMenu.removeItem(object)
        }
    }

    AppMenuSeparator {}

    Instantiator {
        model: root.presets.filter(p => p.group === "other")
        delegate: AppMenuItem {
            required property var modelData

            text: modelData.name
            iconPath: Icons.instrument(modelData.icon ?? "")
            iconSolid: true
            onTriggered: root.document.addTrack(modelData.id)
        }
        // After the two submenus and the separator.
        onObjectAdded: (index, object) => root.insertItem(index + 3, object)
        onObjectRemoved: (index, object) => root.removeItem(object)
    }
}
