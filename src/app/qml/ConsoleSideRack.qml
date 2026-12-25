// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import Ghostnote.App

// The settings of the effect unfolded in the chain beside a column (ADR-0484):
// its drawing and the first page of its controls, as many in a row as fit.
// Only the unfolded insert of a visible strip owns a parameter editor. Its
// identity is independent of the inspector and of the other open tracks.
Column {
    id: root
    required property var strip
    required property int effectId
    required property int row
    readonly property int columns: Math.max(1, Math.floor(width / Theme.scaled(66)))
    objectName: "consoleSideControls" + strip.channel
    spacing: 2
    function bindEffect() {
        local.pinnedTrack = strip.channel;
        local.openId = effectId;
    }
    Component.onCompleted: bindEffect()
    EffectChainEditor {
        id: local
        document: root.strip.desk.editor.document
        // Another song closes a view; a rack that stays goes on showing its effect.
        onDocumentChanged: root.bindEffect()
    }
    // Said before another song shows, which may take this rack with a turn not kept yet.
    Connections {
        target: root.strip.desk.editor
        function onHistoryStepping() { local.historyStepping(); }
    }
    EffectFace {
        id: face
        width: parent.width
        height: Theme.scaled(84)
        // The equaliser's curve is drawn over them already.
        visible: local.openKind !== "eq"
        editor: local
        meters: visible ? root.strip.desk.meters : null
        chainPoint: root.strip.point
        tint: root.strip.hue
        lit: grid.pointed
    }
    Flow {
        id: grid
        property int pointed: -1
        width: parent.width
        Repeater {
            model: local.openPages.length > 0 ? local.pageRows(0).reduce((all, one) => all.concat(one), []) : []
            EffectCell {
                required property var modelData
                objectName: "consoleParameter" + root.strip.channel + "_" + place
                width: grid.width / root.columns * (share > 1 ? Math.min(2, root.columns) : 1)
                height: Theme.scaled(56)
                small: true
                editor: local
                parameter: modelData
                tint: root.strip.hue
                lit: face.touched >= 0 && face.touched === place
                onPointedChanged: {
                    if (pointed)
                        grid.pointed = place;
                    else if (grid.pointed === place)
                        grid.pointed = -1;
                }
            }
        }
    }
    ConsoleButton {
        width: parent.width
        small: true
        text: qsTr("All its settings")
        path: Icons.expandWidth
        onClicked: root.strip.desk.openInTrack(root.strip.channel, root.row)
    }
}
