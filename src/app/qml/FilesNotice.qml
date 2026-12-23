// SPDX-License-Identifier: AGPL-3.0-or-later
// What the files of a rig have to say that is not in a block's view
// (ADR-0441, section 7): why a file was refused, a file dropped that is
// offered a new block, and a file given to find another that is a different
// one, used only if the player says so.
import QtQuick
import Ghostnote.App

Rectangle {
    id: root

    required property RigFiles files

    readonly property bool offered: Object.keys(files.offer).length > 0
    readonly property bool different: Object.keys(files.difference).length > 0
    readonly property bool noticed: files.notice.length > 0
    readonly property bool shown: offered || different || noticed
    /// False where another place shows these (a block's view has its own).
    property bool enabledHere: true

    implicitHeight: shown ? row.implicitHeight + 12 : 0
    height: implicitHeight
    visible: shown && enabledHere
    // Opaque: it may stand on the rig's stage, which is dark in every theme.
    color: Qt.tint(Theme.surface, different || noticed ? Theme.dangerSurface : Theme.accentWash)
    radius: Theme.radiusCard
    border.width: 1
    border.color: Theme.line
    Accessible.role: Accessible.AlertMessage
    Accessible.name: message.text

    Row {
        id: row

        x: 10
        y: 6
        width: parent.width - 20
        spacing: 8

        Text {
            id: message

            objectName: "filesNoticeText"
            anchors.verticalCenter: parent.verticalCenter
            width: Math.max(40, parent.width - buttons.width - parent.spacing)
            wrapMode: Text.WordWrap
            textFormat: Text.PlainText
            font.pixelSize: Theme.fontSmall
            color: Theme.ink
            text: root.different
                  ? qsTr("%1 (%2) is not %3 (%4), the file this song misses. Use it for %3 anyway?")
                        .arg(root.files.difference.name).arg(root.files.difference.hash)
                        .arg(root.files.difference.wantedName).arg(root.files.difference.wantedHash)
                  : root.offered
                    ? qsTr("Add %1 as a new %2 at %3?")
                          .arg(root.files.offer.name)
                          .arg(root.files.offer.kind === "capture" ? qsTr("capture") : qsTr("cabinet"))
                          .arg(root.files.offer.where)
                    : root.files.notice
        }

        Row {
            id: buttons

            anchors.verticalCenter: parent.verticalCenter
            spacing: 6

            TextButton {
                objectName: "filesNoticeAccept"
                visible: root.offered || root.different
                kind: "main"
                text: root.different ? qsTr("Use this file") : qsTr("Add block")
                onClicked: root.different ? root.files.useDifferent() : root.files.acceptOffer()
            }
            TextButton {
                objectName: "filesNoticeDismiss"
                text: root.offered || root.different ? qsTr("Not now") : qsTr("Dismiss")
                onClicked: {
                    root.files.dismissOffer();
                    root.files.dismissNotice();
                }
            }
        }
    }
}
