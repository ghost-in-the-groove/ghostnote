// SPDX-License-Identifier: AGPL-3.0-or-later
// Family and string count follow the staff. Local changes keep its string count.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Ghostnote.App

PopupComboBox {
    id: root

    required property var presets
    required property string family
    required property string preset
    required property string notes
    property bool fixedStrings: false
    property bool expanded: false
    signal selected(string tuning)

    onFamilyChanged: expanded = false
    onNotesChanged: expanded = false
    readonly property var choices: {
        const strings = notes.split(" ").length;
        const matching = [];
        const others = [];
        for (const choice of presets) {
            const sameSize = choice.notes.split(" ").length === strings;
            if (fixedStrings && !sameSize)
                continue;
            if (choice.id === preset || (sameSize && (!family || choice.id.split("-")[0] === family)))
                matching.push(choice);
            else
                others.push(choice);
        }
        if (!preset)
            matching.unshift({ id: "", name: qsTr("Custom"), notes: notes });
        if (preset)
            matching.push({ id: "", name: qsTr("Custom"), notes: "" });
        if (expanded)
            matching.push(...others);
        if (others.length > 0)
            matching.push({ id: "*", name: expanded ? qsTr("Show matching tunings") : qsTr("Other tunings…"), notes: "" });
        return matching;
    }
    takesFocus: false
    model: choices
    textRole: "name"
    currentIndex: choices.findIndex(choice => choice.id === root.preset)
    onActivated: index => {
        const id = choices[index].id;
        if (id === "*") {
            expanded = !expanded;
            Qt.callLater(() => popup.open());
        } else if (!id) {
            strings.text = notes;
            custom.open();
        } else if (id !== preset) {
            selected(id);
        }
        currentIndex = Qt.binding(() => choices.findIndex(choice => choice.id === root.preset));
    }
    Accessible.name: qsTr("Tuning")

    AppDialog {
        id: custom
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(340, parent ? parent.width : 340)
        title: qsTr("Custom")
        standardButtons: Dialog.Ok | Dialog.Cancel
        contentItem: ColumnLayout {
            spacing: 8
            StringPreview {
                Layout.fillWidth: true
                before: root.notes
                notes: strings.text
            }
            Field {
                id: strings
                Layout.fillWidth: true
                Layout.maximumWidth: Math.min(custom.availableWidth, Theme.scaled(204))
                Layout.alignment: Qt.AlignHCenter
                Accessible.name: qsTr("Tuning")
                onAccepted: custom.accept()
            }
        }
        onOpened: strings.forceActiveFocus()
        onAccepted: {
            if (strings.text.trim())
                root.selected(strings.text.trim());
        }
    }

    // Each tuning with the notes of its strings under its name.
    delegate: ItemDelegate {
        id: choice
        HoverHandler { cursorShape: parent.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor }

        required property var modelData
        required property int index

        width: ListView.view ? ListView.view.width : implicitWidth
        implicitHeight: 42
        leftPadding: 30
        rightPadding: 12
        topPadding: 0
        bottomPadding: 0
        highlighted: root.highlightedIndex === index

        contentItem: Column {
            topPadding: 5
            spacing: 0

            PlainLabel {
                width: parent.width
                text: choice.modelData.name
                font.pixelSize: Theme.fontBody
                color: Theme.ink
                elide: Text.ElideRight
            }
            PlainLabel {
                width: parent.width
                text: choice.modelData.notes
                font.pixelSize: Theme.fontCaption
                color: Theme.inkSoft
                elide: Text.ElideRight
            }
        }

        background: Rectangle {
            radius: Theme.radiusSmall - 1
            color: choice.highlighted ? Theme.hover : "transparent"

            Icon {
                x: 8
                anchors.verticalCenter: parent.verticalCenter
                width: 16
                height: 16
                visible: choice.index === root.currentIndex
                path: Icons.check
                lineWidth: 2.2
                color: Theme.accentInk
            }
        }
    }
}
