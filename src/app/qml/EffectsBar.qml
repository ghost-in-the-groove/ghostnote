// SPDX-License-Identifier: AGPL-3.0-or-later
// What the Effects tab puts in the panel's header (ADR-0488): which of its two
// views shows, hearing the song without its effects, the chains, the inspector
// and what the console shows.
import QtQuick
import Ghostnote.App

HeadTools {
    id: root

    /// The tab's pane; null while it is being made.
    required property var desk
    readonly property bool desked: desk?.desked ?? false

    HeadChoice {
        shown: root.desk?.canDesk ?? false
        labels: [qsTr("Track"), qsTr("Console")]
        hints: [qsTr("One track's effects, with all their detail (2)"),
                qsTr("Every track at once, with its effects and sends (1)")]
        currentIndex: root.desk?.mode === 1 ? 0 : 1
        onActivated: index => root.desk.changeMode(index === 0 ? 1 : 0)
    }
    HeadTool {
        id: listen
        // A click leaves it on; held down, it is on until it is let go.
        property bool was: false
        property bool acted: false
        objectName: "effectsDry"
        path: Icons.listen
        text: checked ? qsTr("Playing without effects") : qsTr("Hear without effects")
        tip: qsTr("Hear without effects: hold it to compare, or click to leave it so")
        tint: Theme.solo
        checked: root.desk?.dry ?? false
        enabled: !!root.desk?.meters?.transport
        onPressedChanged: {
            const audio = root.desk.meters.transport;
            if (pressed) {
                acted = true;
                was = audio.dry;
                audio.dry = !was;
                hold.restart();
            } else if (!hold.running) {
                audio.dry = was;
            }
        }
        onCanceled: {
            root.desk.meters.transport.dry = was;
            acted = false;
        }
        // Clicked without a press: a screen reader.
        onClicked: {
            const audio = root.desk.meters.transport;
            if (!acted)
                audio.dry = !audio.dry;
            acted = false;
        }
        Timer {
            id: hold
            interval: 380
        }
    }
    HeadTool {
        id: chains
        objectName: "effectsChains"
        path: Icons.open
        text: qsTr("Chains")
        tip: qsTr("Chain presets")
        enabled: root.desk?.editor.ready ?? false
        onClicked: root.desk.showPresets(chains)
    }
    HeadTool {
        objectName: "consoleInspectorToggle"
        shown: root.desked && root.desk.width >= Theme.scaled(900)
        path: Icons.panelRight
        text: qsTr("Inspector")
        tip: qsTr("The chosen effect, beside the console (I)")
        checked: root.desk?.inspectorShown ?? false
        onClicked: root.desk.toggleInspector()
    }
    HeadTool {
        id: view
        objectName: "consoleView"
        shown: root.desked
        path: Icons.layers
        text: qsTr("View")
        tip: qsTr("What the columns show")
        opens: true
        onClicked: root.desk.showViewMenu(view)
    }
}
