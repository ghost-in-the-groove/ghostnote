// SPDX-License-Identifier: AGPL-3.0-or-later
// The lower panel's Rig tab (ADR-0441). A track without a rig can start with
// a built-in rig or the browser. The strip, patch board and free workspace
// share the track's editor. Only the chosen view is instantiated.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Item {
    id: root

    required property RigEditor editor
    /// The caret's track's name, for the sentence of a track with no rig.
    property string trackName
    /// The window's meters; none, no meter shows.
    property MeterHub meters: null

    /// Has the keyboard when what had it in the panel goes (WindowKeyboard).
    readonly property Item keyboardRest: rest

    /// The player asks for the track's chain of effects.
    signal effectsRequested()

    Accessible.role: Accessible.Pane
    Accessible.name: qsTr("Rig")

    Item { id: rest }

    // Whoever shows the tab takes the browser away with it: the rig heard in
    // place of the song's goes with the browser (RigBrowser).
    Component.onDestruction: {
        if (root.editor) {
            root.editor.direct = false;
            root.editor.browsing = false;
            root.editor.costs.wanted = false;
        }
    }

    // The rig's costs, clips and level are read only while the tab shows a rig
    // (ADR-0441, section 9): a hidden tab asks for nothing.
    Binding {
        target: root.editor.costs
        property: "wanted"
        value: root.visible && root.editor.hasRig && !root.editor.freeView
        restoreMode: Binding.RestoreNone
    }

    // A rig file dropped on the tab is chosen; a capture or a cabinet's
    // response is offered a new block where it belongs (ADR-0441, section 7).
    DropArea {
        objectName: "rigDrop"
        anchors.fill: parent
        keys: ["text/uri-list"]
        onEntered: drag => {
            let wanted = false;
            let file = false;
            for (const url of drag.urls) {
                const name = url.toString().toLowerCase();
                if (name.endsWith(".ghostrig"))
                    wanted = true;
                else if (name.endsWith(".nam") || name.endsWith(".wav"))
                    file = true;
            }
            drag.accepted = (wanted || (file && root.editor.hasRig)) && root.editor.ready;
        }
        onDropped: drop => {
            for (const url of drop.urls) {
                const name = url.toString().toLowerCase();
                if (name.endsWith(".ghostrig")) {
                    root.editor.chooseRigFile(url.toString());
                    return;
                }
            }
            root.editor.files.drop(drop.urls, 0);
        }
    }

    // The three views share a rig, its snapshots and its listening state.
    property var portraits: ({})
    // The faces chosen for its blocks stay with the editor, as the free view's
    // layout does.
    function recallPortraits() {
        root.portraits = root.editor.keptLook(root.editor.lookKey(), "portraits");
    }
    Component.onCompleted: recallPortraits()
    RigLibrary {
        id: library
        editor: root.editor
        onPortrait: (block, skin) => {
            const updated = Object.assign({}, root.portraits)
            updated[block] = skin
            root.portraits = updated
            root.editor.keepLook(root.editor.lookKey(), "portraits", updated)
        }
    }
    Connections {
        target: root.editor
        function onPlaceChanged() {
            root.recallPortraits()
            library.close()
        }
    }

    Loader {
        id: snapshotsLoader
        objectName: "rigSnapshotsLoader"
        width: parent.width
        height: item ? item.implicitHeight : 0
        active: root.editor.hasRig
        visible: active
        sourceComponent: RigToolbar {
            onCatalogRequested: library.open()
            editor: root.editor
        }
    }
    Loader {
        id: freeLoader
        objectName: "rigWorkspaceLoader"
        y: snapshotsLoader.height
        width: parent.width
        height: Math.max(0, parent.height - y)
        active: root.editor.hasRig && root.editor.freeView
        visible: active
        sourceComponent: RigWorkspace {
            portraits: root.portraits
            editor: root.editor
            meters: root.meters
            onEffectsRequested: root.effectsRequested()
        }
    }
    Loader {
        id: macrosLoader

        objectName: "rigMacrosLoader"
        anchors.right: parent.right
        y: strip.y
        width: active && item ? item.implicitWidth : 0
        height: strip.height
        active: root.editor.hasRig && !root.editor.freeView && root.editor.macros.length > 0
        visible: active
        sourceComponent: RigMacros {
            objectName: "rigMacros"
            editor: root.editor
            tint: root.editor.track >= 0 ? Theme.trackHue(root.editor.track) : Theme.accent
        }
    }
    Loader {
        id: strip

        objectName: "rigStripLoader"
        y: snapshotsLoader.y + snapshotsLoader.height + 4
        width: parent.width - macrosLoader.width
        height: Math.max(0, parent.height - y)
        active: root.editor.hasRig && !root.editor.board && !root.editor.freeView
        visible: active
        sourceComponent: RigStrip {
            objectName: "rigStrip"
            editor: root.editor
            meters: root.meters
            onEffectsRequested: root.effectsRequested()
            onBoardRequested: root.editor.board = true
        }
    }
    Loader {
        id: boardLoader

        objectName: "rigBoardLoader"
        y: strip.y
        width: strip.width
        height: strip.height
        active: root.editor.hasRig && root.editor.board
        visible: active
        sourceComponent: RigBoard {
            objectName: "rigBoard"
            editor: root.editor
        }
    }

    // A track with no rig: choosing one is the first gesture.
    Column {
        objectName: "rigEmpty"
        visible: !root.editor.hasRig
        x: 16
        y: 14
        width: Math.min(parent.width - 32, 980)
        spacing: 12

        PlainLabel {
            objectName: "rigEmptyLine"
            width: parent.width
            wrapMode: Text.Wrap
            text: root.editor.ready
                  ? qsTr("%1 plays its instrument alone. Choose a rig to give it an amp and pedals; its sound then goes through them.")
                        .arg(root.trackName)
                  : qsTr("Put the caret on a track to see its guitar rig.")
            font.pixelSize: Theme.fontBody
            color: Theme.inkSoft
        }
        TextButton {
            objectName: "rigChooseButton"
            visible: root.editor.ready
            kind: "main"
            text: qsTr("Choose a rig…")
            Accessible.name: qsTr("Choose a rig for %1").arg(root.trackName)
            onClicked: root.editor.browse()
        }

        // A starting sound for the free view. The browser above also offers
        // bass, acoustic and the player's saved rigs.
        Row {
            spacing: 10
            visible: root.editor.ready && root.height >= y + height + 18 && parent.width > 460
            Repeater {
                model: !root.editor.hasRig && root.editor.ready ? root.editor.builtins.slice(0, 4) : []
                delegate: AbstractButton {
                    id: starter
                    required property var modelData
                    readonly property string skin: ({clean: "chime", crunch: "roar", lead: "bloom", metal: "forge"})[modelData.name] ?? "edge"
                    width: Math.min(203, (root.width - 68) / 4)
                    height: width * 0.39 + 36
                    hoverEnabled: true
                    Accessible.name: qsTr("Open %1 in free view").arg(modelData.title)
                    ToolTip.visible: hovered
                    ToolTip.delay: Theme.tipDelay
                    ToolTip.text: Accessible.name
                    background: Rectangle {
                        color: RigIcons.panel
                        radius: 8
                        border.color: starter.hovered || starter.visualFocus ? RigIcons.mint : RigIcons.edge
                    }
                    contentItem: Item {
                        Image {
                            x: 8
                            y: 7
                            width: parent.width - 16
                            height: width * 0.39
                            fillMode: Image.PreserveAspectFit
                            source: "../rig/" + starter.skin + "-mini.png"
                            mipmap: true
                        }
                        PlainLabel {
                            anchors.horizontalCenter: parent.horizontalCenter
                            anchors.bottom: parent.bottom
                            anchors.bottomMargin: 8
                            text: starter.modelData.title
                            color: RigIcons.silver
                            font.bold: true
                            font.pixelSize: Theme.fontBody
                        }
                    }
                    onClicked: {
                        if (root.editor.loadBuiltin(modelData.name))
                            root.editor.freeView = true
                    }
                }
            }
        }
    }

    // What the last change of rig did that the player should know.
    Rectangle {
        id: noticeBar

        objectName: "rigNotice"
        visible: root.editor.notice.length > 0 && !root.editor.browsing
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 6
        x: 10
        width: Math.min(parent.width - 20, noticeRow.implicitWidth + 16)
        height: Theme.toolSmall
        radius: Theme.radiusSmall
        // Opaque: the free view's stage under it is dark in every theme.
        color: Qt.tint(Theme.surface, Theme.accentWash)
        Accessible.role: Accessible.StaticText
        Accessible.name: root.editor.notice

        Row {
            id: noticeRow

            x: 8
            anchors.verticalCenter: parent.verticalCenter
            spacing: 8

            PlainLabel {
                anchors.verticalCenter: parent.verticalCenter
                text: root.editor.notice
                font.pixelSize: Theme.fontSmall
                color: Theme.accentInk
                Accessible.ignored: true
            }
            IconButton {
                anchors.verticalCenter: parent.verticalCenter
                iconPath: Icons.close
                implicitWidth: 22
                implicitHeight: 22
                tip: qsTr("Dismiss")
                Accessible.name: qsTr("Dismiss the notice")
                onClicked: root.editor.clearNotice()
            }
        }
    }

    // What the files say that no block's view is open to say: a file refused, a
    // file dropped that waits for its block.
    FilesNotice {
        id: filesNotice

        objectName: "rigFilesNotice"
        files: root.editor.files
        enabledHere: !root.editor.files.active && !root.editor.browsing
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 6 + Theme.toolSmall + 6
        x: 10
        width: parent.width - 20
    }

    // The browser of rigs, over everything the tab shows; made only while open.
    Loader {
        id: browserLoader

        objectName: "rigBrowserLoader"
        anchors.fill: parent
        active: root.editor.browsing
        visible: active
        sourceComponent: RigBrowserView {
            objectName: "rigBrowser"
            editor: root.editor
            trackName: root.trackName
        }
    }
}
