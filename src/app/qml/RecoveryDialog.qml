// SPDX-License-Identifier: AGPL-3.0-or-later
// Offers back the songs that were left with unsaved changes when Ghostnote last
// closed without saving them, as after a crash (ADR-0106).
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Ghostnote.App

AppDialog {
    id: root

    /// The copies on offer (ScoreDocument.recoverable()), the newest first.
    property var copies: []
    property string pendingFile
    property string problem
    readonly property int count: copies.length

    /// A copy to open as the song it was.
    signal recoverRequested(string file)
    /// A copy to remove for good.
    signal discardRequested(string file)

    /// Shows `left` when there is any.
    function offer(left) {
        copies = left;
        if (count > 0)
            open();
    }

    /// Opens copy `index` as the song it was, in a tab of its own (ADR-0160);
    /// the others stay on offer.
    function recover(index: int) {
        pendingFile = copies[index].file;
        recoverRequested(pendingFile);
    }

    function discard(index: int) {
        discardRequested(copies[index].file);
    }

    function settled(file, succeeded) {
        if (pendingFile === file)
            pendingFile = "";
        if (!succeeded) {
            problem = qsTr("The copy is still listed. Check access to the recovery folder and try again.");
            return;
        }
        problem = "";
        copies = copies.filter(copy => copy.file !== file);
        if (count === 0)
            close();
    }

    anchors.centerIn: parent
    width: Math.min(520, parent.width - 48)
    title: qsTr("Recover unsaved changes?")
    // Closing keeps the copies for the next start.
    standardButtons: Dialog.Close

    ColumnLayout {
        width: root.availableWidth
        spacing: 12

        Label {
            Layout.fillWidth: true
            text: qsTr("Recover opens an unsaved copy in a new tab. Save it to keep your changes. Close keeps the copies for next time. Discard permanently deletes a copy.")
            wrapMode: Text.Wrap
            color: Theme.inkSoft
        }

        Label {
            visible: root.problem.length > 0
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: Theme.dangerInk
            text: root.problem
            Accessible.role: Accessible.AlertMessage
        }

        Repeater {
            model: root.copies

            delegate: RowLayout {
                id: row

                required property var modelData
                required property int index

                Layout.fillWidth: true
                spacing: 8

                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 1

                    PlainLabel {
                        Layout.fillWidth: true
                        text: row.modelData.title
                        font.weight: Font.DemiBold
                        color: Theme.ink
                        elide: Text.ElideRight
                    }
                    PlainLabel {
                        Layout.fillWidth: true
                        text: {
                            const source = row.modelData.source.toString();
                            const file = source.length > 0
                                    ? decodeURIComponent(source.substring(source.lastIndexOf("/") + 1))
                                    : qsTr("Never saved");
                            return file + " · " + row.modelData.written.toLocaleString(Qt.locale(), Locale.ShortFormat);
                        }
                        elide: Text.ElideRight
                        color: Theme.inkSoft
                        font.pixelSize: Theme.fontSmall
                    }
                }
                TextButton {
                    kind: "danger"
                    text: qsTr("Discard copy")
                    enabled: root.pendingFile.length === 0
                    onClicked: root.discard(row.index)
                }
                TextButton {
                    kind: "main"
                    text: qsTr("Recover")
                    enabled: root.pendingFile.length === 0
                    onClicked: root.recover(row.index)
                }
            }
        }
    }
}
