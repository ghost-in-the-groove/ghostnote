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
    width: Math.min(Theme.scaled(346), parent ? parent.width : 346)
    title: qsTr("Insert measures")
    focus: true
    standardButtons: Dialog.Ok | Dialog.Cancel
    readonly property int proposed: action.popup.visible && action.highlightedIndex >= 0
                                    ? action.highlightedIndex : action.currentIndex
    // Re-evaluate the dry run for each request, even if the same count
    // and operation were used the last time the dialog opened.
    readonly property int total: visible ? document.measureBatchTotal(proposed, amount.value) : -1

    function request(mode: int) {
        amount.value = 1;
        action.currentIndex = mode;
        open();
    }

    onOpened: standardButton(Dialog.Ok).enabled = Qt.binding(
                  () => root.visible && root.document.measureBatchTotal(action.currentIndex, amount.value) > 0)
    onAccepted: {
        if (document.applyMeasureBatch(action.currentIndex, amount.value))
            batchApplied();
    }
    signal batchApplied()

    contentItem: ColumnLayout {
        spacing: 12
        PopupComboBox {
            id: action
            popupWidthLimit: Theme.scaled(348)
            Layout.maximumWidth: root.availableWidth
            Layout.alignment: Qt.AlignRight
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
                Layout.preferredWidth: Theme.scaled(112)
                Accessible.name: countLabel.text
                from: 1
                to: 512
                editable: true
                live: true
            }
        }
        MeasureStrip {
            objectName: "measureBatchPreview"
            Layout.fillWidth: true
            visible: root.total > 0
            mark: root.proposed === 3 ? root.document.selectionLast + 2
                  : root.proposed === 2 ? root.document.measureCount + 1
                  : root.document.caretMeasure + root.proposed + 1
            marked: root.total - root.document.measureCount
            first: Math.max(1, mark - 1)
            count: root.total - first + 1
            caption: qsTr("%1 → %2 measures").arg(root.document.measureCount).arg(root.total)
        }
        Label {
            visible: action.currentIndex >= 2
            color: Theme.ink
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            text: qsTr("Creates editable copies on every track without repeat signs.")
        }
        Label {
            visible: root.total <= 0
            color: Theme.warning
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            text: qsTr("Too many measures. Reduce the count.")
        }
    }
}
