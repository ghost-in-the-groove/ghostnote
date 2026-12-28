// SPDX-License-Identifier: AGPL-3.0-or-later
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import Ghostnote.App

// The same block keeps its portrait when moving between rig views.
QtObject {
    id: root
    required property RigEditor editor
    required property int block
    required property string kind
    required property string name
    property var portraits: ({})
    property var face: ({})
    readonly property var controls: face.controls ?? []
    readonly property int circuit: face.circuit ?? 2
    readonly property string file: face.file ?? ""
    readonly property int artwork: {
        const chosen = portraits[block];
        if (chosen !== undefined)
            return chosen;
        const f = file.toLowerCase();
        if (f.includes("vintage") || f.includes("crunch") || f.includes("sunset"))
            return 3;
        if (f.includes("modern") || f.includes("high gain") || f.includes("metal"))
            return 2;
        if (f.includes("british") || f.includes("lead"))
            return 1;
        return 0;
    }
    readonly property string skin: kind === "amp" ? RigIcons.circuits[circuit].toLowerCase()
        : kind === "capture" ? RigIcons.captureSkins[artwork] : RigIcons.skin(kind)

    readonly property color paint: ({
            amp: RigIcons.amber,
            capture: RigIcons.amber,
            compressor: "#42bba9",
            overdrive: "#98b64a",
            cabinet: "#d9ab76",
            delay: "#468dd4",
            reverb: "#9670ce"
        })[kind] ?? RigIcons.mint
    readonly property string thumbnail: ({
            compressor: "comp",
            overdrive: "drive",
            cabinet: "cab",
            delay: "delay",
            reverb: "reverb"
        })[kind] ?? ""
    readonly property bool head: kind === "amp" || kind === "capture"
    readonly property string title: {
        switch (kind) {
        case "amp":
            return RigIcons.circuits[circuit];
        case "capture":
            return RigIcons.captures[artwork];
        case "overdrive":
            return "Drive";
        case "delay":
            return "Delay";
        case "reverb":
            return "Reverb";
        case "cabinet":
            {
                const size = file.match(/\d+x\d+/i);
                return size ? qsTr("Cab %1").arg(size[0].replace(/x/i, "×")) : name;
            }
        default:
            return name;
        }
    }
    function refresh() {
        face = block > 0 ? editor.surfaceFace(block) : {};
    }

    Component.onCompleted: refresh()
    onBlockChanged: if (editor)
        refresh()
    readonly property Connections sync: Connections {
        target: root.editor
        function onRigSynced() {
            root.refresh();
        }
    }
}
