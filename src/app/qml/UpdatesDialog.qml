// SPDX-License-Identifier: AGPL-3.0-or-later
// What a check for a newer Ghostnote found (ADR-0192): the newer release or,
// while nothing is released, the changes on main this build lacks; where to
// read about them and where to get them.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Ghostnote.App

AppDialog {
    id: root

    required property Updates updates

    /// What the check found, in a sentence.
    readonly property string finding: {
        switch (updates.status) {
        case "checking":
            return qsTr("Asking GitHub for the latest Ghostnote…");
        case "up-to-date":
            return qsTr("You have the latest Ghostnote (%1).").arg(updates.version);
        case "new-release":
            return qsTr("Released %1").arg(updates.date);
        case "new-on-main":
            return qsTr("No version is released yet. Main has %n change(s) this build lacks, the newest from %1:",
                        "", updates.changes).arg(updates.date);
        case "unknown-build":
            return qsTr("No version is released yet, and this build does not know the commit it was made from, so it cannot compare itself with main.");
        case "failed":
            return updates.error;
        }
        return "";
    }
    readonly property bool news: updates.status === "new-release" || updates.status === "new-on-main"
    readonly property real textWidth: Math.min(400, (parent ? parent.width : 520) - 120)

    function openUpdateUrl(url) {
        const text = url ? url.toString() : "";
        if (text.startsWith("https://github.com/ghost-in-the-groove/ghostnote/"))
            Qt.openUrlExternally(url);
    }

    objectName: "updatesDialog"
    title: qsTr("Updates")
    standardButtons: Dialog.Close

    ColumnLayout {
        spacing: 10

        PreviewCard {
            objectName: "updatePreview"
            Layout.preferredWidth: root.textWidth
            Layout.fillWidth: true
            visible: root.news
            icon: Icons.open
            title: root.updates.status === "new-release"
                ? "Ghostnote " + root.updates.version + " → " + root.updates.newVersion
                : "Ghostnote " + root.updates.version + " → main"
            detail: download.hovered || download.visualFocus ? root.updates.download.toString()
                : root.updates.status === "new-release" ? root.finding : root.updates.page.toString()
        }
        PlainLabel {
            objectName: "updatesText"
            visible: root.updates.status !== "new-release"
            Layout.preferredWidth: root.textWidth
            text: root.finding
            wrapMode: Text.Wrap
            color: updates.status === "failed" ? Theme.dangerInk : Theme.ink
        }
        PlainLabel {
            objectName: "updatesSummary"
            Layout.preferredWidth: root.textWidth
            visible: updates.status === "new-on-main"
            text: "“" + updates.summary + "”"
            wrapMode: Text.Wrap
            color: Theme.ink
            font.italic: true
        }
        Label {
            Layout.preferredWidth: root.textWidth
            visible: updates.status === "new-on-main"
            text: qsTr("Sign in to GitHub to download a build of main.")
            wrapMode: Text.Wrap
            color: Theme.inkSoft
            font.pixelSize: Theme.fontSmall
        }
        RowLayout {
            visible: root.news
            spacing: 8

            TextButton {
                objectName: "updatesPage"
                visible: updates.status === "new-on-main"
                text: qsTr("What's new")
                onClicked: root.openUpdateUrl(updates.page)
            }
            TextButton {
                id: download
                objectName: "updatesDownload"
                kind: "main"
                text: qsTr("Download")
                onClicked: root.openUpdateUrl(updates.download)
            }
        }
    }
}
