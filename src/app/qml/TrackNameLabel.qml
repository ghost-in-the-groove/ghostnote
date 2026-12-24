// SPDX-License-Identifier: AGPL-3.0-or-later
// The name of a track in its row: whole where it fits and, where it does not,
// its short one (ADR-0460), with the whole one in its tip. A double click, or
// F2 on the row, changes the one that shows.
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Item {
    id: root

    required property ScoreDocument document
    required property int track
    required property var info
    required property color hue
    /// What the names of its parts begin with.
    property string prefix: "track"
    property int size: Theme.fontBody
    property bool strong: false
    property bool centred: false
    /// Off where there is no room to type in.
    property bool editable: true
    property color ink: Theme.ink
    property bool renaming: false

    readonly property string abbreviation: info.shortName || MixerStyle.abbreviate(info.name)
    readonly property bool cut: Math.ceil(whole.advanceWidth) > width
    /// Whether the short one is what is typed now.
    property bool editingShort: false

    function rename() {
        if (!editable || renaming)
            return;
        editingShort = cut;
        renaming = true;
    }
    function finish(text: string) {
        if (!renaming)
            return;
        renaming = false;
        if (text !== (editingShort ? abbreviation : info.name))
            document.setTrackName(track, text, editingShort);
    }

    implicitHeight: label.implicitHeight

    // As wide as the chosen track writes it, so that choosing one shortens none.
    TextMetrics {
        id: whole

        font.family: label.font.family
        font.pixelSize: root.size
        font.weight: Font.DemiBold
        text: root.info.name ?? ""
    }
    PlainLabel {
        id: label

        objectName: root.prefix + "NameLabel"
        tells: false
        visible: !root.renaming
        width: parent.width
        anchors.verticalCenter: parent.verticalCenter
        horizontalAlignment: root.centred ? Text.AlignHCenter : Text.AlignLeft
        text: root.cut ? root.abbreviation : root.info.name
        font.pixelSize: root.size
        font.weight: root.strong ? Font.DemiBold : Font.Medium
        color: root.ink
        elide: Text.ElideRight
        Accessible.ignored: true

        ToolTip.visible: hover.hovered && (root.cut || root.editable)
        ToolTip.delay: Theme.tipDelay
        ToolTip.text: root.editable ? qsTr("%1 · Double-click or press F2 to rename").arg(root.info.name) : root.info.name
        HoverHandler {
            id: hover
        }
        TapHandler {
            enabled: root.editable
            onDoubleTapped: root.rename()
        }
    }
    Loader {
        active: root.renaming
        width: parent.width
        height: Math.min(Theme.control, Math.max(Theme.scaled(20), parent.height))
        anchors.verticalCenter: parent.verticalCenter

        sourceComponent: Field {
            objectName: root.prefix + "RowNameField"
            focusTint: root.hue
            leftPadding: 5
            rightPadding: 5
            font.pixelSize: root.size
            Accessible.name: root.editingShort ? qsTr("Short name") : qsTr("Track name")
            Component.onCompleted: {
                text = root.editingShort ? root.abbreviation : root.info.name;
                selectWhole();
            }
            onEditingFinished: root.finish(text)
            Keys.onEscapePressed: root.renaming = false
        }
    }
}
