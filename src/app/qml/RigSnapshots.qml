// SPDX-License-Identifier: AGPL-3.0-or-later
// The row of a rig's snapshots (ADR-0441, section 5): "Rig" and one chip for
// each snapshot in use, the one shown lit and the one the song plays at the
// caret marked. The caret chooses which is shown, by the rig change in force
// there; another one picked here is heard in place of it, and the line under
// the row says so with two doors: "Use it from here", which writes the change
// at the caret, and "Back". "+" stores the rig as it stands in the first free
// slot and shows it; a chip's menu renames it, stores the rig over it and
// clears it.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Item {
    id: root

    required property RigEditor editor

    /// A chip's menu or name field is open over the row: no tip covers it.
    readonly property bool popupOpen: (menuLoader.item?.visible ?? false) || (renameLoader.item?.visible ?? false)

    implicitHeight: flow.height + (notice.visible ? notice.height + 4 : 0)

    /// The menu of snapshot `slot`, under `item`.
    function openMenu(slot: int, item: Item) {
        menuLoader.active = true;
        menuLoader.item.slot = slot;
        menuLoader.item.anchor = item;
        menuLoader.item.popup(item, 0, item.height + 2);
    }
    /// The field that names snapshot `slot`, under `item`.
    function openRename(slot: int, item: Item) {
        renameLoader.active = true;
        const popup = renameLoader.item;
        popup.slot = slot;
        popup.parent = item;
        popup.open();
    }

    // Whoever shows the row takes it away with the tab: what was heard in
    // place of the song's goes with it.
    Component.onDestruction: {
        if (root.editor)
            root.editor.back();
    }

    Accessible.role: Accessible.Grouping
    Accessible.name: qsTr("Snapshots")

    // Scrolls the strip as little as shows the whole of `chip`. The strip's, not
    // the chip's: it is asked for later too, when the chip may be gone.
    function showChip(chip: Item) {
        if (chip && chip.parent === slots)
            strip.contentX = Math.max(0, Math.min(chip.x, Math.max(strip.contentX, chip.x + chip.width - strip.width)));
    }

    component Scene: AbstractButton {
        id: scene
        required property bool on
        required property string tip
        hoverEnabled: true
        focusPolicy: Qt.TabFocus
        Accessible.checked: on
        ToolTip.text: tip
        ToolTip.visible: hovered && !root.popupOpen
        ToolTip.delay: Theme.tipDelay
        /// Shows the chip of the snapshot heard, once the row has placed it.
        function follow() {
            if (scene.on)
                Qt.callLater(root.showChip, scene);
        }
        onActiveFocusChanged: {
            if (activeFocus)
                root.showChip(scene);
        }
        onOnChanged: follow()
        onXChanged: follow()
        onWidthChanged: follow()
        Component.onCompleted: follow()
        Connections {
            target: strip
            function onWidthChanged() {
                scene.follow();
            }
        }
        height: 30
        width: Math.min(140, Math.max(60, Math.ceil(contentItem.implicitWidth) + 32))
        contentItem: PlainLabel {
            tells: false
            text: scene.text
            color: scene.on ? "#0e1a18" : RigIcons.silver
            font.pixelSize: Theme.fontBody
            font.bold: true
            elide: Text.ElideRight
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
        }
        background: Rectangle {
            radius: 5
            color: scene.on ? RigIcons.mint : scene.hovered ? Theme.nightHover : "transparent"
            border.color: scene.visualFocus ? Theme.pearl : "transparent"
        }
    }

    Rectangle {
        id: flow
        width: Math.min(root.width, slots.implicitWidth + store.width + 11)
        height: 38
        anchors.horizontalCenter: parent.horizontalCenter
        color: RigIcons.well
        border.color: RigIcons.edge
        radius: 8
        // The strip scrolls sideways: a wheel turned either way moves it.
        WheelHandler {
            acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
            onWheel: event => {
                const turned = event.angleDelta.y !== 0 ? event.angleDelta.y : event.angleDelta.x;
                const last = Math.max(0, strip.contentWidth - strip.width);
                strip.contentX = Math.max(0, Math.min(last, strip.contentX - turned / 2));
            }
        }
        Flickable {
            id: strip
            objectName: "snapshotStrip"
            anchors.left: parent.left
            anchors.top: parent.top
            anchors.bottom: parent.bottom
            anchors.right: store.left
            anchors.margins: 4
            anchors.rightMargin: 3
            clip: true
            contentWidth: slots.implicitWidth
            contentHeight: height
            boundsBehavior: Flickable.StopAtBounds
            // Stays while some are out of sight.
            ScrollBar.horizontal: ScrollBar {
                height: 3
                policy: strip.contentWidth > strip.width ? ScrollBar.AlwaysOn : ScrollBar.AsNeeded
            }

            Row {
                id: slots
                spacing: 3

                Scene {
                    objectName: "snapshotRig"
                    text: qsTr("Rig")
                    on: root.editor.snapshot < 0
                    tip: qsTr("The rig as it stands, without a snapshot")
                    Accessible.name: root.editor.snapshot < 0 ? qsTr("Rig, shown") : qsTr("Rig")
                    onClicked: root.editor.pickSnapshot(-1)
                }
                Repeater {
                    // By their number: the one picked keeps its chip, and the
                    // keyboard.
                    model: root.editor.snapshots.length

                    delegate: Scene {
                        id: chip

                        required property int index
                        readonly property var modelData: root.editor.snapshots[index]
                                                         ?? ({slot: -1, name: "", shown: false, playing: false})

                        objectName: "snapshotChip"
                        text: modelData.name
                        on: modelData.shown
                        tip: modelData.playing ? qsTr("%1: the song plays it here").arg(modelData.name) : modelData.name
                        Accessible.name: modelData.playing ? qsTr("Snapshot %1, the song plays it here").arg(modelData.name) : qsTr("Snapshot %1").arg(modelData.name)
                        onClicked: root.editor.pickSnapshot(modelData.slot)
                        Keys.onMenuPressed: root.openMenu(modelData.slot, chip)

                        TapHandler {
                            acceptedButtons: Qt.RightButton
                            onTapped: root.openMenu(chip.modelData.slot, chip)
                        }
                        // The one the song plays at the caret.
                        Rectangle {
                            visible: chip.modelData.playing
                            x: chip.width - width - 3
                            y: 3
                            width: 6
                            height: 6
                            radius: 3
                            color: chip.on ? RigIcons.well : RigIcons.mint
                            Accessible.ignored: true
                        }
                    }
                }
            }
        }
        // Outside the strip, so that it is always at hand.
        IconButton {
            id: store
            objectName: "snapshotStore"
            nightBar: true
            anchors.right: parent.right
            anchors.rightMargin: 4
            anchors.verticalCenter: parent.verticalCenter
            iconPath: Icons.plus
            implicitWidth: Theme.toolSmall
            implicitHeight: Theme.toolSmall
            enabled: root.editor.canStore
            tip: root.editor.canStore ? qsTr("Store the rig as it stands as a snapshot") : root.editor.storeReason
            Accessible.name: qsTr("Store a snapshot")
            Accessible.description: root.editor.canStore ? "" : root.editor.storeReason
            onClicked: root.editor.storeSnapshot()
        }
    }

    // What is heard in place of the song's, and the two doors out.
    Rectangle {
        id: notice

        objectName: "snapshotNotice"
        visible: root.editor.heardInstead.length > 0
        y: flow.height + 4
        anchors.horizontalCenter: parent.horizontalCenter
        width: Math.min(root.parent.width - 16, noticeRow.implicitWidth + 16)
        height: noticeRow.implicitHeight + 8
        radius: Theme.radiusSmall
        // Opaque: it stands on the stage, which is dark in every theme.
        color: Qt.tint(Theme.surface, Theme.accentWash)
        Accessible.role: Accessible.StaticText
        Accessible.name: root.editor.heardInstead

        Row {
            id: noticeRow

            x: 8
            anchors.verticalCenter: parent.verticalCenter
            spacing: 8

            PlainLabel {
                anchors.verticalCenter: parent.verticalCenter
                text: root.editor.heardInstead
                font.pixelSize: Theme.fontBody
                color: Theme.accentInk
                Accessible.ignored: true
            }
            TextButton {
                objectName: "snapshotUse"
                text: qsTr("Use it from here")
                onClicked: root.editor.useFromHere()
            }
            TextButton {
                objectName: "snapshotBack"
                text: qsTr("Back")
                onClicked: root.editor.back()
            }
        }
    }

    // The menu of a snapshot, made the first time one opens.
    Loader {
        id: menuLoader

        active: false
        sourceComponent: AppMenu {
            id: menu

            /// The snapshot it was opened for, and the chip it opened under.
            property int slot: -1
            property Item anchor: null

            objectName: "snapshotMenu"
            previewTitle: root.snapshotNameOf(slot)
            previewDetail: root.editor.rigName
            previewIcon: Icons.rig

            AppMenuItem {
                objectName: "snapshotRename"
                text: qsTr("Rename…")
                onTriggered: root.openRename(menu.slot, menu.anchor)
            }
            AppMenuItem {
                objectName: "snapshotStoreOver"
                previewTitle: root.editor.rigName + " → " + menu.previewTitle
                previewIcon: Icons.save
                text: qsTr("Store the rig as it stands over it")
                onTriggered: root.editor.storeOver(menu.slot)
            }
            AppMenuSeparator {}
            AppMenuItem {
                objectName: "snapshotClear"
                previewTitle: menu.previewTitle
                previewDetail: text
                previewIcon: Icons.trash
                text: qsTr("Clear")
                onTriggered: root.editor.clearSnapshot(menu.slot)
            }
        }
    }

    // The field that names a snapshot, made the first time it is asked for.
    Loader {
        id: renameLoader

        active: false
        sourceComponent: Popup {
            id: rename

            /// The snapshot it names.
            property int slot: -1

            objectName: "snapshotRenamePopup"
            y: parent ? parent.height + 2 : 0
            padding: 6
            closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
            onOpened: {
                nameField.text = root.snapshotNameOf(slot);
                nameField.forceActiveFocus();
                nameField.selectAll();
            }

            background: Rectangle {
                radius: Theme.radiusSmall
                color: Theme.surface
                border.width: 1
                border.color: Theme.line
            }
            width: Theme.scaled(180) + leftPadding + rightPadding
            contentItem: Column {
                spacing: 6
                PreviewCard {
                    width: parent.width
                    title: nameField.text.trim() || nameField.Accessible.name
                    detail: title === root.snapshotNameOf(rename.slot) ? root.editor.rigName : root.snapshotNameOf(rename.slot)
                    icon: Icons.rig
                }
                Field {
                    id: nameField

                    objectName: "snapshotName"
                    width: parent.width
                    Accessible.name: qsTr("Name of the snapshot")
                    onAccepted: {
                        root.editor.renameSnapshot(rename.slot, text);
                        rename.close();
                    }
                }
            }
        }
    }

    /// The name snapshot `slot` has now.
    function snapshotNameOf(slot: int): string {
        const list = root.editor.snapshots;
        for (let i = 0; i < list.length; ++i) {
            if (list[i].slot === slot)
                return list[i].name;
        }
        return "";
    }
}
