// SPDX-License-Identifier: AGPL-3.0-or-later
// What can be done with an effect of the chosen channel: the same as
// Sound ▸ Effects does with the current one, and copying it.
import QtQuick
import Ghostnote.App

AppMenu {
    id: root
    required property var desk
    readonly property EffectChainEditor editor: desk.editor
    /// The effect it was opened for.
    property int at: -1
    readonly property bool off: at >= 0 && at === editor.current && editor.currentBypassed

    objectName: "effectCardMenu"
    previewTitle: editor.currentName
    previewDetail: qsTr("Position %1 of %2").arg(at + 1).arg(editor.count)
    previewIcon: Icons.tuning

    AppMenuItem {
        text: qsTr("All its settings")
        onTriggered: root.desk.openSheet()
    }
    AppMenuItem {
        command: "effects.bypass"
        text: root.off ? qsTr("Turn on") : qsTr("Turn off")
        onTriggered: root.editor.setBypassed(root.at, !root.off)
    }
    AppMenuItem {
        text: qsTr("Duplicate")
        enabled: !root.editor.full
        onTriggered: root.desk.dropInsert({origin: root.desk.channel, identity: root.editor.currentId, copying: true},
                                          root.desk.channel, root.at + 1)
    }
    AppMenuItem {
        text: qsTr("Copy")
        onTriggered: root.desk.backend.copyEffect(root.desk.channel, root.editor.currentId)
    }
    AppMenuItem {
        command: "effects.moveEarlier"
        text: qsTr("Move earlier")
        enabled: root.at > 0
        onTriggered: root.editor.move(root.at, root.at - 1)
    }
    AppMenuItem {
        command: "effects.moveLater"
        text: qsTr("Move later")
        enabled: root.at >= 0 && root.at < root.editor.count - 1
        onTriggered: root.editor.move(root.at, root.at + 1)
    }
    AppMenuSeparator {}
    AppMenuItem {
        text: qsTr("Reset")
        enabled: root.editor.open === root.at && !root.editor.openAtDefaults
        onTriggered: root.editor.resetOpen()
    }
    AppMenuItem {
        command: "effects.remove"
        text: qsTr("Remove")
        previewIcon: Icons.trash
        onTriggered: root.editor.remove(root.at)
    }
}
