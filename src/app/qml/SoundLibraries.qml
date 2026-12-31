// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts
import Ghostnote.App
import "SearchText.js" as SearchText

ColumnLayout {
    id: root
    required property AudioController playback
    readonly property string query: SearchText.plain(search.text)
    readonly property var matches: query.length === 0 ? discovery.entries
        : discovery.entries.filter(entry => SearchText.plain(entry.path).includes(query))

    LibraryDiscovery {
        id: discovery
        Component.onCompleted: openLibrary(root.playback.rememberSound)
    }

    FolderDialog {
        id: picker
        title: qsTr("Add sound library folder")
        onAccepted: discovery.addFolder(selectedFolder)
    }

    RowLayout {
        Layout.fillWidth: true
        TextField {
            id: search
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            placeholderText: qsTr("Search sounds")
            Accessible.name: placeholderText
        }
        TextButton {
            text: qsTr("Add folder…")
            enabled: discovery.folders.length < 32
            onClicked: picker.open()
        }
        TextButton {
            text: qsTr("Rescan")
            enabled: !discovery.busy
            onClicked: discovery.rescan()
        }
    }

    Repeater {
        model: discovery.folders
        delegate: RowLayout {
            id: folder
            required property string modelData
            Layout.fillWidth: true
            PlainLabel {
                Layout.fillWidth: true
                elide: Text.ElideMiddle
                text: folder.modelData
                color: Theme.inkSoft
            }
            TextButton {
                text: qsTr("Forget")
                Accessible.name: qsTr("Forget folder %1").arg(folder.modelData)
                onClicked: discovery.forgetFolder(folder.modelData)
            }
        }
    }

    PlainLabel {
        Layout.fillWidth: true
        wrapMode: Text.Wrap
        color: Theme.inkSoft
        text: discovery.busy ? qsTr("Finding sound libraries…")
              : discovery.partial ? qsTr("Some folders were unavailable or reached the scan limit.")
              : root.matches.length === 0 ? qsTr("No matching sounds. Try another folder or search.")
              : qsTr("Matching files: %1").arg(root.matches.length)
    }

    PlainLabel {
        Layout.fillWidth: true
        visible: true
        wrapMode: Text.Wrap
        color: Theme.inkSoft
        text: root.playback.autoGp ? qsTr("Use only banks you may play here. Turn off matching to choose instruments manually.") : qsTr("Choose only Guitar Pro banks you may use here. Base replaces the SoundFont for pitched tracks. Guitar and bass choices take priority.")
    }

    RowLayout {
        Layout.fillWidth: true
        TextButton {
            objectName: "autoGpSounds"
            checkable: true
            checked: root.playback.autoGp
            text: qsTr("Match Guitar Pro sounds by track")
            onClicked: root.playback.autoGp = checked
        }
        TextButton {
            visible: root.playback.autoGp
            enabled: !root.playback.loadingSoundFont
            text: qsTr("Match again")
            onClicked: root.playback.refreshGpSounds()
        }
    }

    PlainLabel {
        Layout.fillWidth: true
        visible: root.playback.autoGp
        textFormat: Text.PlainText
        wrapMode: Text.Wrap
        text: root.playback.loadingSoundFont ? qsTr("Matching local instruments…") : root.playback.gpReport
    }

    ListView {
        id: list

        Layout.fillWidth: true
        Layout.preferredHeight: Math.min(contentHeight, 12 * Theme.panelRow)
        visible: count > 0
        enabled: !root.playback.autoGp && !discovery.busy && !root.playback.loadingSoundFont
        clip: true
        reuseItems: true
        model: FoundRows {
            rows: root.matches
            onRowsChanged: list.positionViewAtBeginning()
        }
        ScrollBar.vertical: Scroll {}
        delegate: RowLayout {
            id: row
            required property var modelData
            readonly property bool gpBank: modelData.format === "gp7bank"
            readonly property bool sfz: modelData.format === "sfz"
            height: Theme.panelRow
            width: ListView.view.width - Theme.control
            ColumnLayout {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                spacing: 0
                PlainLabel {
                    Layout.fillWidth: true
                    color: Theme.ink
                    text: row.modelData.version.length > 0
                          ? row.modelData.name + " · " + row.modelData.version
                          : row.modelData.name
                    elide: Text.ElideMiddle
                    font.pixelSize: Theme.fontBody
                }
                PlainLabel {
                    Layout.fillWidth: true
                    color: Theme.inkSoft
                    text: row.modelData.path
                    elide: Text.ElideMiddle
                    font.pixelSize: Theme.fontCaption
                }
            }
            TextButton {
                visible: !row.sfz
                text: row.gpBank ? qsTr("Base") : qsTr("Use SoundFont")
                Accessible.name: row.gpBank ? qsTr("Use %1 as the base instrument").arg(row.modelData.name)
                                            : qsTr("Use SoundFont %1").arg(row.modelData.name)
                onClicked: root.playback.setSoundFont(row.modelData.path)
            }
            TextButton {
                visible: row.sfz || row.gpBank
                text: qsTr("Guitars")
                Accessible.name: qsTr("Use %1 for guitars").arg(row.modelData.name)
                onClicked: root.playback.setSfz("guitars", row.modelData.path)
            }
            TextButton {
                visible: row.sfz || row.gpBank
                text: qsTr("Basses")
                Accessible.name: qsTr("Use %1 for basses").arg(row.modelData.name)
                onClicked: root.playback.setSfz("basses", row.modelData.path)
            }
            TextButton {
                visible: row.sfz
                text: qsTr("Drums")
                Accessible.name: qsTr("Use %1 for drums").arg(row.modelData.name)
                onClicked: root.playback.setSfz("percussion", row.modelData.path)
            }
        }
    }
}
