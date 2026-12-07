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
            return qsTr("Ghostnote %1 is out, from %2. You have %3.").arg(updates.newVersion)
                .arg(updates.date).arg(updates.version);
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

        PlainLabel {
            objectName: "updatesText"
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
            text: qsTr("Builds of main are on GitHub, which asks you to sign in to download them. From the sources, pull and build again.")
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
                objectName: "updatesDownload"
                kind: "main"
                text: qsTr("Download")
                onClicked: root.openUpdateUrl(updates.download)
            }
        }
    }
}
