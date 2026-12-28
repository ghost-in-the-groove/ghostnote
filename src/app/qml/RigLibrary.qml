// SPDX-License-Identifier: AGPL-3.0-or-later
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic as Basic
import QtQuick.Dialogs as Dialogs
import Ghostnote.App
import "SearchText.js" as SearchText

Popup {
    id: root
    objectName: "rigLibrary"
    required property RigEditor editor
    property int page: 0
    readonly property var labels: ["Ghostnote Circuits", "Ghostnote Captures", qsTr("Pedals"), qsTr("Cabinets")]
    /// What the page has, apart from what is typed: reading the editor's lists costs.
    readonly property var models: {
        const list = [];
        if (page === 0) {
            for (const [i, name] of ["Chime", "Edge", "Roar", "Bloom", "Forge"].entries())
                list.push({
                    name: name,
                    skin: name.toLowerCase(),
                    index: i,
                    hint: [qsTr("Clean"), qsTr("Light crunch"), qsTr("Classic crunch"), qsTr("Lead"), qsTr("High gain")][i]
                });
        } else if (page === 1) {
            for (const [i, name] of ["American Clean", "British Lead", "Modern High Gain", "Vintage Crunch"].entries())
                list.push({
                    name: name,
                    skin: ["american", "british", "modern", "sunset"][i],
                    hint: qsTr("Choose a NAM file"),
                    index: i
                });
        } else if (page === 2) {
            for (const part of editor.blockCategories) {
                for (const effect of part.kinds) {
                    if (["amp", "capture", "cabinet"].includes(effect.kind))
                        continue;
                    const color = {
                        overdrive: "pedal",
                        distortion: "red",
                        compressor: "comp",
                        chorus: "chorus",
                        reverb: "reverb",
                        delay: "delay",
                        eq: "eq",
                        tremolo: "trem",
                        volume: "boost"
                    };
                    list.push({
                        name: effect.name,
                        skin: color[effect.kind] ?? "filter",
                        kind: effect.kind,
                        hint: part.title
                    });
                }
            }
        } else {
            const boxes = editor.cabinets();
            for (let i = 0; i < boxes.length; ++i)
                list.push({
                    name: boxes[i].title,
                    skin: "cabinet",
                    index: i,
                    hint: boxes[i].description
                });
        }
        return list;
    }
    readonly property var entries: {
        const term = SearchText.plain(search.text);
        return models.filter(item => SearchText.plain(item.name + " " + item.hint).includes(term));
    }
    signal portrait(int block, int skin)
    property int pendingSkin: -1
    property int pendingTrack: -1
    property int pendingRig: -1
    function pick(entry) {
        if (page === 0) {
            let block = editor.surfaceTarget("amp");
            if (!block && editor.add("amp", 2))
                block = editor.currentId;
            if (block) {
                editor.openId = block;
                editor.setCircuit(block, entry.index);
            }
        } else if (page === 1) {
            capture.skin = entry.index;
            capture.open();
            return;
        } else if (page === 2) {
            editor.addAfterCurrent(entry.kind);
        } else {
            editor.chooseCabinet(entry.index);
        }
        close();
    }

    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(912, Math.max(300, (parent?.width ?? 920) - 48))
    height: Math.min(590, Math.max(240, (parent?.height ?? 620) - 54))
    modal: true
    focus: true
    Overlay.modal: Rectangle {
        color: Theme.scrim
    }
    padding: 18
    background: Rectangle {
        color: RigIcons.panel
        radius: 12
        border.color: RigIcons.edge
    }
    onOpened: {
        search.clear();
        search.forceActiveFocus();
    }

    contentItem: Column {
        spacing: 12
        Row {
            width: parent.width
            spacing: 8
            PlainLabel {
                anchors.verticalCenter: parent.verticalCenter
                text: qsTr("Catalog")
                font.pixelSize: Theme.fontTitle
                font.bold: true
                color: Theme.pearl
            }
            Basic.TextField {
                id: search
                height: 34
                leftPadding: 12
                rightPadding: 12
                color: Theme.pearl
                placeholderTextColor: RigIcons.silver
                selectionColor: RigIcons.mint
                selectedTextColor: RigIcons.well
                background: Rectangle {
                    color: RigIcons.well
                    radius: 6
                    border.color: search.activeFocus ? RigIcons.mint : RigIcons.edge
                }
                width: parent.width - parent.children[0].width - 56
                placeholderText: qsTr("Find a model")
                Accessible.name: placeholderText
                onAccepted: {
                    if (root.entries.length > 0)
                        root.pick(root.entries[0]);
                }
            }
            RigTool {
                path: Icons.close
                tip: qsTr("Close")
                onClicked: root.close()
            }
        }
        Flow {
            id: tabs
            width: parent.width
            spacing: 4
            Repeater {
                model: root.labels
                delegate: RigTool {
                    required property int index
                    required property string modelData
                    text: modelData
                    tip: text
                    selected: root.page === index
                    onClicked: {
                        root.page = index;
                        search.clear();
                        gallery.positionViewAtBeginning();
                    }
                }
            }
        }
        PlainLabel {
            id: explanation
            width: parent.width
            visible: root.page === 1
            color: RigIcons.silver
            wrapMode: Text.Wrap
            text: qsTr("Choose a faceplate and load your own NAM file. The file supplies the sound.")
        }
        GridView {
            id: gallery
            width: parent.width
            height: Math.max(90, parent.height - tabs.height - search.height - 30 - (explanation.visible ? explanation.height + 12 : 0))
            cellWidth: Math.floor((width - 10) / Math.max(1, Math.floor(width / (root.page < 2 ? 270 : 185))))
            cellHeight: 159
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: Scroll {}
            model: FoundRows {
                key: "name"
                rows: root.visible ? root.entries : []
                onPlacesChanged: gallery.positionViewAtBeginning()
            }
            reuseItems: true
            delegate: AbstractButton {
                id: tile
                required property var modelData
                width: gallery.cellWidth - 8
                height: gallery.cellHeight - 8
                hoverEnabled: true
                Accessible.name: modelData.name + " " + modelData.hint
                onClicked: root.pick(modelData)
                background: Rectangle {
                    color: tile.hovered ? "#26312f" : RigIcons.well
                    border.color: tile.hovered || tile.visualFocus ? RigIcons.mint : RigIcons.edge
                    radius: 8
                }
                RigMiniature {
                    anchors.horizontalCenter: parent.horizontalCenter
                    width: parent.width - 22
                    y: 8
                    height: 85
                    skin: tile.modelData.skin
                    label: tile.modelData.name
                }
                PlainLabel {
                    anchors.horizontalCenter: parent.horizontalCenter
                    y: 99
                    text: tile.modelData.name
                    font.pixelSize: Theme.fontBody
                    font.bold: true
                    color: Theme.pearl
                }
                PlainLabel {
                    x: 8
                    width: parent.width - 16
                    y: 121
                    tells: root.page !== 3
                    text: tile.modelData.hint
                    font.pixelSize: Theme.fontSmall
                    color: RigIcons.silver
                    horizontalAlignment: Text.AlignHCenter
                    elide: Text.ElideRight
                }
                ToolTip.visible: hovered && root.page === 3
                ToolTip.text: modelData.hint
                ToolTip.delay: Theme.tipDelay
            }
            PlainLabel {
                anchors.centerIn: parent
                visible: gallery.count === 0
                text: qsTr("No matching models")
                color: RigIcons.silver
            }
        }
    }

    Dialogs.FileDialog {
        id: capture
        property int skin: -1
        nameFilters: [qsTr("Neural Amp Modeler (*.nam)")]
        onAccepted: {
            const block = root.editor.surfaceTarget("capture");
            if (block) {
                root.editor.openId = block;
                if (root.editor.files.choose(0, selectedFile))
                    root.portrait(block, skin);
            } else {
                root.pendingRig = root.editor.rigId;
                root.pendingTrack = root.editor.track;
                root.pendingSkin = skin;
                if (!root.editor.files.chooseNew(2, selectedFile))
                    root.pendingSkin = -1;
            }
            root.close();
        }
    }
    Connections {
        target: root.editor
        enabled: root.pendingSkin >= 0
        function onRigSynced() {
            if (root.pendingRig !== root.editor.rigId || root.pendingTrack !== root.editor.track) {
                root.pendingSkin = -1;
                return;
            }
            const block = root.editor.surfaceTarget("capture");
            if (block) {
                root.portrait(block, root.pendingSkin);
                root.pendingSkin = -1;
            }
        }
    }
}
