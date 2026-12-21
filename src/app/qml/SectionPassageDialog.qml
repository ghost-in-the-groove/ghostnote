// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Ghostnote.App

AppDialog {
    id: root
    required property ScoreDocument document
    property var passage: ({})
    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(440, parent ? parent.width : 440)
    title: qsTr("Name section")
    focus: true
    standardButtons: Dialog.Ok | Dialog.Cancel
    readonly property bool ready: nameField.text.trim().length > 0
                                  && nameField.text.trim() !== passage.existing
                                  && (!passage.existing || replaceName.checked)
    function request() {
        passage = document.sectionPassage();
        if (!passage.first)
            return;
        replaceName.checked = false;
        nameField.text = passage.existing;
        open();
    }

    onOpened: {
        standardButton(Dialog.Ok).enabled = Qt.binding(() => root.ready);
        nameField.forceActiveFocus();
        nameField.selectAll();
    }
    onAccepted: {
        if (ready)
            document.namePassage(nameField.text, replaceName.checked);
    }

    contentItem: ColumnLayout {
        spacing: 12
        Label {
            color: Theme.ink
            text: qsTr("Section span: measures %1–%2").arg(root.passage.first ?? 0)
                                                       .arg(root.passage.last ?? 0)
        }
        Field {
            id: nameField
            Layout.fillWidth: true
            Accessible.name: root.title
            placeholderText: qsTr("Intro, Verse, Chorus…")
            onAccepted: {
                if (root.ready)
                    root.accept();
            }
        }
        Label {
            visible: Boolean(root.passage.inside)
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            maximumLineCount: 6
            elide: Text.ElideRight
            textFormat: Text.PlainText
            color: Theme.ink
            text: qsTr("These sections in the selection keep their boundaries: %1")
                  .arg(root.passage.inside ?? "")
        }
        TextButton {
            id: replaceName
            checkable: true
            Accessible.role: Accessible.CheckBox
            Accessible.checked: checked
            kind: checked ? "main" : "plain"
            iconPath: checked ? Icons.check : ""
            visible: Boolean(root.passage.existing)
            Layout.fillWidth: true
            text: qsTr("Replace “%1”").arg(root.passage.existing ?? "")
        }
    }
}
