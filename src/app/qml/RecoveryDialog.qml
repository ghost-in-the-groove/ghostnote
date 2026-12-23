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
    property string confirmingFile
    readonly property int count: copies.length

    /// A copy to open as the song it was.
    signal recoverRequested(string file)
    /// A copy to remove for good.
    signal discardRequested(string file)

    /// Shows `left` when there is any.
    function offer(left) {
        confirmingFile = "";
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
        confirmingFile = "";
        discardRequested(copies[index].file);
    }

    /// A recovery or a removal of `file` ended; `unreadable` when it was the
    /// copy that could not be read, not the folder that could not be used.
    function settled(file, succeeded, unreadable) {
        if (pendingFile === file)
            pendingFile = "";
        if (!succeeded) {
            problem = unreadable
                    ? qsTr("This copy could not be opened: it may be damaged, and then it can only be discarded.")
                    : qsTr("The copy is still listed. Check access to the recovery folder and try again.");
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
    onClosed: confirmingFile = ""

    height: Math.min(implicitHeight, parent.height - 48)

    contentItem: ColumnLayout {
        spacing: 12

        Label {
            Layout.fillWidth: true
            Layout.minimumHeight: implicitHeight
            text: qsTr("Recover opens a new tab. Close keeps the copies for next time.")
            wrapMode: Text.Wrap
            color: Theme.inkSoft
        }

        Label {
            visible: root.problem.length > 0
            Layout.fillWidth: true
            Layout.minimumHeight: implicitHeight
            wrapMode: Text.Wrap
            color: Theme.dangerInk
            text: root.problem
            Accessible.role: Accessible.AlertMessage
        }

        // As many copies as there is room for; the others scroll.
        Flickable {
            id: rows

            objectName: "recoveryRows"
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.preferredHeight: list.implicitHeight
            contentWidth: width
            contentHeight: list.implicitHeight
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: Scroll {
                id: bar
            }

            ColumnLayout {
                id: list

                width: rows.width - (rows.contentHeight > rows.height ? 12 : 0)
                spacing: 12

                Repeater {
                    model: root.copies

                    delegate: RowLayout {
                        id: row

                        required property var modelData
                        required property int index
                        readonly property bool confirming: root.confirmingFile === modelData.file

                        // The question makes it taller: whole in view, once laid out.
                        onHeightChanged: {
                            if (confirming)
                                Qt.callLater(() => bar.show(row));
                        }

                        Layout.fillWidth: true
                        spacing: 8

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 1

                            PlainLabel {
                                Layout.fillWidth: true
                                text: row.modelData.title
                                font.weight: Font.DemiBold
                                color: row.confirming ? Theme.dangerInk : Theme.ink
                                elide: Text.ElideRight
                            }
                            // A long file name gives way to when the copy was written.
                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 0

                                PlainLabel {
                                    Layout.fillWidth: true
                                    Layout.maximumWidth: implicitWidth
                                    text: {
                                        const source = row.modelData.source.toString();
                                        return source.length > 0
                                                ? decodeURIComponent(source.substring(source.lastIndexOf("/") + 1))
                                                : qsTr("Never saved");
                                    }
                                    elide: Text.ElideMiddle
                                    color: Theme.inkSoft
                                    font.pixelSize: Theme.fontSmall
                                }
                                PlainLabel {
                                    Layout.minimumWidth: implicitWidth
                                    text: " · " + row.modelData.written.toLocaleString(Qt.locale(), Locale.ShortFormat)
                                    color: Theme.inkSoft
                                    font.pixelSize: Theme.fontSmall
                                }
                                Item {
                                    Layout.fillWidth: true
                                }
                            }
                            Label {
                                visible: row.confirming
                                text: qsTr("Permanently delete this copy?")
                                color: Theme.dangerInk
                                font.pixelSize: Theme.fontSmall
                            }
                        }
                        TextButton {
                            kind: row.confirming ? "plain" : "danger"
                            text: row.confirming ? qsTr("Cancel") : qsTr("Discard copy")
                            enabled: root.pendingFile.length === 0
                            onClicked: root.confirmingFile = row.confirming ? "" : row.modelData.file
                        }
                        TextButton {
                            kind: row.confirming ? "danger" : "main"
                            text: row.confirming ? qsTr("Delete") : qsTr("Recover")
                            enabled: root.pendingFile.length === 0
                            onClicked: row.confirming ? root.discard(row.index) : root.recover(row.index)
                        }
                    }
                }
            }
        }
    }
}
