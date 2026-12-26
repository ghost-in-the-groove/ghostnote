// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import Ghostnote.App

// The kit's tools in the lower panel's header (ADR-0488).
HeadTools {
    id: tools

    required property PercussionPane pane
    readonly property bool instruments: pane.page < 2

    component Choice: Picker {
        property bool shown: true
        readonly property real bare: implicitWidth
        readonly property real wordRoom: 0

        visible: shown
        implicitHeight: Theme.toolSmall
        takesFocus: false
        font.pixelSize: Theme.fontSmall
    }

    Choice {
        objectName: "percussionView"
        implicitWidth: Theme.scaled(96)
        model: [qsTr("Drum kit"), qsTr("Pads"), qsTr("Map"), qsTr("Mix")]
        currentIndex: tools.pane.page
        Accessible.name: qsTr("Percussion view")
        onActivated: index => tools.pane.chosen = index
    }

    Choice {
        objectName: "percussionKitStyle"
        // Keep both studio views together without changing saved preset numbers.
        readonly property var presets: [0, 2, 1]
        shown: tools.pane.page === 0
        implicitWidth: Theme.scaled(118)
        model: [qsTr("Acoustic"), qsTr("Electronic"), qsTr("Progressive")]
        currentIndex: presets.indexOf(tools.pane.preset)
        Accessible.name: qsTr("Kit style")
        onActivated: index => tools.pane.preset = presets[index]
    }

    HeadChoice {
        shown: tools.instruments
        labels: [qsTr("Illustrations"), qsTr("List"), qsTr("Bottom strip")]
        symbols: [Icons.strokeGrid, Icons.strokeList, Icons.panelBottom]
        currentIndex: tools.pane.design
        onActivated: index => tools.pane.design = index
    }
    HeadTool {
        objectName: "percussionEdit"
        shown: tools.pane.page !== 3
        path: Icons.strokeEdit
        text: qsTr("Edit")
        tip: qsTr("Write or remove hits at the caret")
        enabled: !tools.pane.playing
        checked: tools.pane.editing && enabled
        onClicked: tools.pane.editing = !tools.pane.editing
    }

    HeadTool {
        id: show
        shown: tools.instruments
        path: Icons.layers
        text: qsTr("View")
        tip: qsTr("What the kit shows")
        opens: true
        checked: menu.opened
        onClicked: menu.opened ? menu.close() : menu.popup(show, 0, height + 4)
        AppMenu {
            id: menu
            AppMenuItem {
                text: qsTr("Piece names")
                visible: tools.pane.page === 0
                chosen: tools.pane.labels
                onTriggered: tools.pane.labels = !tools.pane.labels
            }
            AppMenuItem {
                text: qsTr("Left-handed kit")
                visible: tools.pane.page === 0
                chosen: tools.pane.mirrored
                onTriggered: tools.pane.mirrored = !tools.pane.mirrored
            }
            AppMenuItem {
                text: qsTr("Next hits")
                chosen: tools.pane.showNext
                onTriggered: tools.pane.showNext = !tools.pane.showNext
            }
            AppMenuItem {
                text: qsTr("Pattern")
                chosen: tools.pane.showPattern
                onTriggered: tools.pane.showPattern = !tools.pane.showPattern
            }
            AppMenuItem {
                text: qsTr("Shortcut keys")
                chosen: tools.pane.showKeys
                onTriggered: tools.pane.showKeys = !tools.pane.showKeys
            }
            AppMenuItem {
                text: qsTr("Follow caret")
                chosen: tools.pane.follow
                onTriggered: tools.pane.follow = !tools.pane.follow
            }
        }
    }
    Chip {
        readonly property bool shown: tools.pane.page === 3
        readonly property real bare: implicitWidth
        readonly property real wordRoom: 0

        visible: shown
        implicitHeight: Theme.toolSmall
        text: qsTr("Brushes")
        tip: qsTr("Soften the snare on the built-in synthesizer")
        on: tools.pane.editor.brushes
        enabled: !tools.pane.playing
        onClicked: tools.pane.editor.useBrushes(!tools.pane.editor.brushes)
    }
}
