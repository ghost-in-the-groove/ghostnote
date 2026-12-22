// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Ghostnote.App

AppDialog {
    id: root
    required property ScoreDocument document
    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(420, parent ? parent.width : 420)
    title: qsTr("Insert measures")
    focus: true
    standardButtons: Dialog.Ok | Dialog.Cancel
    readonly property int total: document.measureBatchTotal(action.currentIndex, amount.value)

    function request(mode: int) {
        amount.value = 1;
        action.currentIndex = mode;
        open();
    }

    onOpened: standardButton(Dialog.Ok).enabled = Qt.binding(() => root.total > 0)
    onAccepted: {
        if (document.applyMeasureBatch(action.currentIndex, amount.value))
            batchApplied();
    }
    signal batchApplied()

    contentItem: ColumnLayout {
        spacing: 12
        Picker {
            id: action
            Layout.fillWidth: true
            Accessible.name: root.title
            model: {
                const options = [qsTr("Insert before measure %1").arg(root.document.caretMeasure + 1),
                                 qsTr("Insert after measure %1").arg(root.document.caretMeasure + 1),
                                 qsTr("Duplicate last measure")];
                if (root.document.hasSelection)
                    options.push(qsTr("Repeat measures %1–%2").arg(root.document.selectionFirst + 1)
                                .arg(root.document.selectionLast + 1));
                return options;
            }
        }
        RowLayout {
            Label {
                id: countLabel
                color: Theme.ink
                text: action.currentIndex < 2 ? qsTr("Empty measures") : qsTr("Copies")
                Layout.fillWidth: true
            }
            Stepper {
                id: amount
                Accessible.name: countLabel.text
                from: 1
                to: 512
                editable: true
                live: true
            }
        }
        Label {
            visible: action.currentIndex >= 2
            color: Theme.ink
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            text: qsTr("Creates editable copies on every track without repeat signs.")
        }
        Label {
            color: Theme.ink
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            text: root.total > 0 ? qsTr("Measures after insertion: %1").arg(root.total)
                                 : qsTr("Too many measures. Reduce the count.")
        }
    }
}
