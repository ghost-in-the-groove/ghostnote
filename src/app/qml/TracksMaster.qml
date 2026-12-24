// SPDX-License-Identifier: AGPL-3.0-or-later
// The master of the Tracks tab (ADR-0492): its volume with its level under it
// and, while a track is muted or soloed, how many, in a button that clears them.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Rectangle {
    id: root

    required property ScoreDocument document
    required property MeterHub meters
    /// The room its parts take, from the left.
    property real most: width

    readonly property var counts: {
        let solos = 0;
        let mutes = 0;
        for (const track of document?.tracks ?? []) {
            solos += track.solo ? 1 : 0;
            mutes += track.mute ? 1 : 0;
        }
        return { solos: solos, mutes: mutes };
    }
    readonly property bool warns: counts.solos + counts.mutes > 0
    /// Too narrow for all of it: the notice stays, and the fader says the rest.
    readonly property bool tight: warns && most < Theme.scaled(290)

    // Without playback (a preview, a test) the volume is kept here.
    property real localVolume: 1.0
    readonly property real volume: meters && meters.transport ? meters.transport.masterVolume : localVolume

    signal menuRequested(Item under)

    function setVolume(volume: real) {
        const clamped = Math.max(0.0, Math.min(1.0, volume));
        if (meters && meters.transport)
            meters.transport.masterVolume = clamped;
        else
            localVolume = clamped;
    }

    color: Qt.tint(Theme.bar, Qt.alpha(Theme.accentInk, 0.07))
    activeFocusOnTab: true
    border.width: activeFocus ? 2 : 0
    border.color: Theme.accentInk
    Accessible.role: Accessible.Button
    Accessible.name: qsTr("Master")
    Accessible.onPressAction: root.menuRequested(root)
    Keys.onMenuPressed: root.menuRequested(root)
    Keys.onSpacePressed: root.menuRequested(root)
    Keys.onReturnPressed: root.menuRequested(root)

    TapHandler {
        acceptedButtons: Qt.RightButton
        onTapped: root.menuRequested(null)
    }
    Icon {
        id: mark

        x: Theme.scaled(9)
        anchors.verticalCenter: parent.verticalCenter
        width: Theme.scaled(17)
        height: width
        path: Icons.sound
        color: Theme.accentInk
    }
    PlainLabel {
        id: word

        visible: !root.tight
        x: mark.x + mark.width + Theme.scaled(8)
        anchors.verticalCenter: parent.verticalCenter
        text: qsTr("Master")
        font.pixelSize: Theme.fontSmall
        font.weight: Font.DemiBold
        color: Theme.ink
        Accessible.ignored: true
    }
    TrackMeterFader {
        id: fader

        objectName: "masterVolume"
        x: (word.visible ? word.x + word.width : mark.x + mark.width) + Theme.scaled(8)
        anchors.verticalCenter: parent.verticalCenter
        width: Math.max(Theme.scaled(34), root.most - Theme.scaled(9) - x
                                          - (notice.visible ? notice.width + Theme.scaled(8) : 0))
        height: Math.min(Theme.scaled(26), root.height)
        point: "master"
        hub: root.meters
        tint: Theme.accentInk
        stored: root.volume
        defaultValue: 1.0
        showValue: !root.tight
        popupObjectName: "masterVolumePopup"
        percentObjectName: "masterVolumePercent"
        percentAccessibleName: qsTr("Master volume (%)")
        tip: qsTr("Master volume %1 %").arg(Math.round(value * 100))
        onPreview: v => root.setVolume(v)
        onCommit: v => root.setVolume(v)
    }
    AbstractButton {
        id: notice

        objectName: "mutesNotice"
        visible: root.warns
        x: root.most - width - Theme.scaled(9)
        anchors.verticalCenter: parent.verticalCenter
        height: Theme.scaled(22)
        leftPadding: Theme.scaled(7)
        rightPadding: Theme.scaled(7)
        focusPolicy: Qt.TabFocus
        hoverEnabled: true
        text: (root.counts.solos > 0 ? qsTr("%n in solo", "", root.counts.solos)
                                     : qsTr("%n muted", "", root.counts.mutes)) + " \u00d7"
        Accessible.name: qsTr("Clear every mute and solo")
        ToolTip.visible: hovered || visualFocus
        ToolTip.delay: Theme.tipDelay
        ToolTip.text: Accessible.name
        onClicked: root.document.clearMutesAndSolos()

        HoverHandler {
            cursorShape: Qt.PointingHandCursor
        }
        background: Rectangle {
            radius: Theme.radiusSmall
            color: Qt.tint(root.counts.solos > 0 ? Theme.solo : Theme.danger,
                           notice.pressed ? Theme.pressed : notice.hovered ? Theme.hover : "transparent")
            border.width: notice.visualFocus ? 2 : 0
            border.color: Theme.accentInk
        }
        contentItem: PlainLabel {
            text: notice.text
            verticalAlignment: Text.AlignVCenter
            font.pixelSize: Theme.fontCaption
            font.weight: Font.DemiBold
            color: Theme.tintText
        }
    }
}
