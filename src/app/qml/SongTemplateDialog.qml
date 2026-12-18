// SPDX-License-Identifier: AGPL-3.0-or-later
// Song template chooser and personal template manager (Milestone 9D, IT-11 & IT-12).
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Ghostnote.App

AppDialog {
    id: root

    property SongTemplateChooser chooser: defaultChooser
    property bool renaming: false
    property bool confirmingDelete: false

    signal templateChosen(string templateId)

    readonly property var summary: root.chooser.selectedSummary
    readonly property bool isPersonal: Boolean(root.summary && root.summary.builtIn === false)

    function selectTemplate(templateId) {
        root.renaming = false;
        root.confirmingDelete = false;
        root.chooser.selectedTemplateId = templateId;
    }

    function selectIndex(targetIndex) {
        const items = root.chooser.templates;
        if (!items || items.length === 0)
            return;
        const clamped = Math.max(0, Math.min(items.length - 1, targetIndex));
        const target = items[clamped];
        if (!target)
            return;
        root.selectTemplate(target.id);
        templateList.currentIndex = clamped;
        templateList.positionViewAtIndex(clamped, ListView.Contain);
        if (templateList.currentItem)
            templateList.currentItem.forceActiveFocus();
    }

    objectName: "songTemplateDialog"
    title: qsTr("Song templates")
    standardButtons: Dialog.Ok | Dialog.Cancel
    width: Math.min(780, parent ? parent.width - 48 : 780)
    height: Math.min(560, parent ? parent.height - 48 : 560)

    SongTemplateChooser {
        id: defaultChooser
        remember: true
    }

    onAboutToShow: {
        root.renaming = false;
        root.confirmingDelete = false;
        root.chooser.clearFeedback();
    }

    onAccepted: root.templateChosen(root.chooser.selectedTemplateId)

    ColumnLayout {
        anchors.fill: parent
        spacing: 12

        // File-level issues (unsupported format versions or damaged files).
        Rectangle {
            Layout.fillWidth: true
            visible: root.chooser.templateIssues.length > 0
            implicitHeight: issuesColumn.implicitHeight + 16
            radius: Theme.radiusSmall
            color: Theme.dangerSurface
            border.color: Theme.danger

            ColumnLayout {
                id: issuesColumn

                anchors.fill: parent
                anchors.margins: 8
                spacing: 4

                PlainLabel {
                    Layout.fillWidth: true
                    text: qsTr("Some personal template files could not be loaded:")
                    font.pixelSize: Theme.fontSmall
                    font.weight: Font.DemiBold
                    color: Theme.dangerInk
                }

                Repeater {
                    model: root.chooser.templateIssues

                    delegate: PlainLabel {
                        required property var modelData

                        Layout.fillWidth: true
                        text: qsTr("%1 (%2): %3")
                                  .arg(modelData.fileName)
                                  .arg(modelData.kind)
                                  .arg(modelData.message)
                        font.pixelSize: Theme.fontCaption
                        color: Theme.ink
                        wrapMode: Text.Wrap
                    }
                }
            }
        }

        // Feedback line for errors or status messages.
        PlainLabel {
            Layout.fillWidth: true
            visible: root.chooser.lastError.length > 0 || root.chooser.lastMessage.length > 0
            text: root.chooser.lastError.length > 0 ? root.chooser.lastError : root.chooser.lastMessage
            font.pixelSize: Theme.fontSmall
            color: root.chooser.lastError.length > 0 ? Theme.dangerInk : Theme.successInk
            wrapMode: Text.Wrap
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 16

            // Left column: built-in and personal templates list.
            ListView {
                id: templateList

                Layout.preferredWidth: 270
                Layout.fillHeight: true
                clip: true
                spacing: 4
                model: root.chooser.templates

                ScrollBar.vertical: Scroll {}

                delegate: Item {
                    id: row

                    required property var modelData
                    required property int index

                    readonly property bool selected: modelData.id === root.chooser.selectedTemplateId

                    width: Math.max(0, templateList.width - 10)
                    height: 54
                    activeFocusOnTab: true
                    Accessible.role: Accessible.ListItem
                    Accessible.name: modelData.name
                    Accessible.selected: row.selected

                    HoverHandler {
                        id: rowHover
                        cursorShape: Qt.PointingHandCursor
                    }

                    TapHandler {
                        onTapped: {
                            root.selectTemplate(row.modelData.id);
                            templateList.currentIndex = row.index;
                        }
                    }

                    Keys.onUpPressed: event => {
                        root.selectIndex(row.index - 1);
                        event.accepted = true;
                    }
                    Keys.onDownPressed: event => {
                        root.selectIndex(row.index + 1);
                        event.accepted = true;
                    }
                    Keys.onSpacePressed: event => {
                        root.selectTemplate(row.modelData.id);
                        templateList.currentIndex = row.index;
                        event.accepted = true;
                    }
                    Keys.onReturnPressed: event => {
                        root.selectTemplate(row.modelData.id);
                        templateList.currentIndex = row.index;
                        event.accepted = true;
                    }
                    Keys.onEnterPressed: event => {
                        root.selectTemplate(row.modelData.id);
                        templateList.currentIndex = row.index;
                        event.accepted = true;
                    }
                    Keys.onPressed: event => {
                        if (event.key === Qt.Key_Home) {
                            root.selectIndex(0);
                            event.accepted = true;
                        } else if (event.key === Qt.Key_End) {
                            root.selectIndex(root.chooser.templates.length - 1);
                            event.accepted = true;
                        }
                    }

                    Rectangle {
                        anchors.fill: parent
                        radius: Theme.radiusSmall
                        color: row.selected ? Theme.accentWash
                                            : rowHover.hovered ? Theme.hover : "transparent"
                        border.width: row.activeFocus ? 2 : row.selected ? 1 : 0
                        border.color: Theme.accentInk
                    }

                    ColumnLayout {
                        anchors.fill: parent
                        anchors.margins: 8
                        spacing: 2

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 6

                            PlainLabel {
                                Layout.fillWidth: true
                                text: row.modelData.name
                                elide: Text.ElideRight
                                font.pixelSize: Theme.fontBody
                                font.weight: row.selected ? Font.DemiBold : Font.Normal
                                color: Theme.ink
                            }

                            PlainLabel {
                                text: row.modelData.builtIn === false ? qsTr("Personal") : qsTr("Built-in")
                                font.pixelSize: Theme.fontCaption
                                color: row.modelData.builtIn === false ? Theme.accentInk : Theme.inkSoft
                            }
                        }

                        PlainLabel {
                            Layout.fillWidth: true
                            text: qsTr("%1 tracks · %2 measures · %3")
                                      .arg(row.modelData.trackCount)
                                      .arg(row.modelData.measureCount)
                                      .arg(row.modelData.timeSignature)
                            elide: Text.ElideRight
                            font.pixelSize: Theme.fontCaption
                            color: Theme.inkSoft
                        }
                    }
                }
            }

            Rectangle {
                Layout.fillHeight: true
                Layout.preferredWidth: 1
                color: Theme.line
            }

            // Right column: preview and personal template management actions.
            Flickable {
                Layout.fillWidth: true
                Layout.fillHeight: true
                contentWidth: width
                contentHeight: detailsColumn.implicitHeight
                clip: true

                ScrollBar.vertical: Scroll {}

                ColumnLayout {
                    id: detailsColumn

                    width: Math.max(0, parent.width - 10)
                    spacing: 10

                    PlainLabel {
                        Layout.fillWidth: true
                        text: root.summary.name ?? ""
                        font.pixelSize: Theme.fontTitle
                        font.weight: Font.DemiBold
                        color: Theme.ink
                        wrapMode: Text.Wrap
                    }

                    PlainLabel {
                        Layout.fillWidth: true
                        visible: (root.summary.description ?? "").length > 0
                        text: root.summary.description ?? ""
                        font.pixelSize: Theme.fontSmall
                        color: Theme.inkSoft
                        wrapMode: Text.Wrap
                    }

                    PlainLabel {
                        Layout.fillWidth: true
                        text: qsTr("Key: %1 · Time: %2 · Tempo: %3 BPM · %4 measures")
                                  .arg(root.summary.keySignature ?? "C")
                                  .arg(root.summary.timeSignature ?? "4/4")
                                  .arg(root.summary.tempoBpm ?? 120)
                                  .arg(root.summary.measureCount ?? 1)
                        font.pixelSize: Theme.fontSmall
                        color: Theme.ink
                        wrapMode: Text.Wrap
                    }

                    PlainLabel {
                        Layout.fillWidth: true
                        text: qsTr("Ensemble: %1")
                                  .arg((root.summary.trackNames && root.summary.trackNames.length > 0)
                                           ? root.summary.trackNames.join(", ")
                                           : qsTr("No tracks"))
                        font.pixelSize: Theme.fontSmall
                        color: Theme.inkSoft
                        wrapMode: Text.Wrap
                    }

                    PlainLabel {
                        Layout.fillWidth: true
                        visible: Boolean(root.summary.sections && root.summary.sections.length > 0)
                        text: {
                            if (!root.summary.sections)
                                return "";
                            return qsTr("Sections: %1")
                                .arg(root.summary.sections.map(s => s.name + " (" + s.measureCount + ")").join(", "));
                        }
                        font.pixelSize: Theme.fontSmall
                        color: Theme.inkSoft
                        wrapMode: Text.Wrap
                    }

                    // Missing optional sound warnings.
                    Rectangle {
                        Layout.fillWidth: true
                        visible: root.summary.hasWarnings === true
                        implicitHeight: warningsColumn.implicitHeight + 14
                        radius: Theme.radiusSmall
                        color: Theme.bar
                        border.color: Theme.warning

                        ColumnLayout {
                            id: warningsColumn

                            anchors.fill: parent
                            anchors.margins: 7
                            spacing: 3

                            PlainLabel {
                                Layout.fillWidth: true
                                text: qsTr("Optional sound notices")
                                font.pixelSize: Theme.fontCaption
                                font.weight: Font.DemiBold
                                color: Theme.warning
                            }

                            Repeater {
                                model: root.summary.warnings ?? []

                                delegate: PlainLabel {
                                    required property string modelData

                                    Layout.fillWidth: true
                                    text: modelData
                                    font.pixelSize: Theme.fontCaption
                                    color: Theme.ink
                                    wrapMode: Text.Wrap
                                }
                            }
                        }
                    }

                    // Management actions.
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8

                        TextButton {
                            text: qsTr("Duplicate")
                            onClicked: {
                                root.renaming = false;
                                root.confirmingDelete = false;
                                root.chooser.duplicateTemplate(root.chooser.selectedTemplateId);
                            }
                        }

                        TextButton {
                            visible: root.isPersonal
                            text: qsTr("Rename")
                            onClicked: {
                                root.confirmingDelete = false;
                                renameField.text = root.summary.name ?? "";
                                root.renaming = !root.renaming;
                                if (root.renaming) {
                                    renameField.forceActiveFocus();
                                    renameField.selectAll();
                                }
                            }
                        }

                        TextButton {
                            visible: root.isPersonal
                            kind: "danger"
                            text: qsTr("Remove")
                            onClicked: {
                                root.renaming = false;
                                root.confirmingDelete = true;
                            }
                        }
                    }

                    // Inline rename prompt.
                    RowLayout {
                        Layout.fillWidth: true
                        visible: root.isPersonal && root.renaming
                        spacing: 8

                        Field {
                            id: renameField
                            Layout.fillWidth: true
                            Accessible.name: qsTr("New template name")
                            placeholderText: qsTr("New template name")
                            onAccepted: {
                                if (root.chooser.renameTemplate(root.chooser.selectedTemplateId, text)) {
                                    root.renaming = false;
                                }
                            }
                        }

                        TextButton {
                            kind: "main"
                            text: qsTr("Save name")
                            onClicked: {
                                if (root.chooser.renameTemplate(root.chooser.selectedTemplateId,
                                                                renameField.text)) {
                                    root.renaming = false;
                                }
                            }
                        }

                        TextButton {
                            text: qsTr("Cancel")
                            onClicked: root.renaming = false
                        }
                    }

                    // Destructive delete confirmation.
                    Rectangle {
                        Layout.fillWidth: true
                        visible: root.isPersonal && root.confirmingDelete
                        implicitHeight: deleteConfirmColumn.implicitHeight + 16
                        radius: Theme.radiusSmall
                        color: Theme.dangerSurface
                        border.color: Theme.danger

                        ColumnLayout {
                            id: deleteConfirmColumn

                            anchors.fill: parent
                            anchors.margins: 8
                            spacing: 8

                            PlainLabel {
                                Layout.fillWidth: true
                                text: qsTr("Remove personal template \"%1\"? Existing songs created from it will not change.")
                                          .arg(root.summary.name ?? "")
                                font.pixelSize: Theme.fontSmall
                                color: Theme.ink
                                wrapMode: Text.Wrap
                            }

                            RowLayout {
                                spacing: 8

                                TextButton {
                                    kind: "danger"
                                    text: qsTr("Confirm remove")
                                    onClicked: {
                                        if (root.chooser.removeTemplate(root.chooser.selectedTemplateId,
                                                                        true)) {
                                            root.confirmingDelete = false;
                                        }
                                    }
                                }

                                TextButton {
                                    text: qsTr("Cancel")
                                    onClicked: root.confirmingDelete = false
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}
