// SPDX-License-Identifier: AGPL-3.0-or-later
// The song's tracks in a menu, to go to one (ADR-0500): what a HeadTrack opens,
// under it or over it, whichever has the room, and never on it.
// A right click or the menu key on a track changes its icon.
import QtQuick
import QtQuick.Controls
import Ghostnote.App

AppMenu {
    id: root

    required property ScoreDocument document
    /// The track chosen, or a bus of `desk` (below 0).
    property int channel: 0
    /// The console whose buses come after the tracks, if any.
    property var desk: null

    readonly property int songTracks: names.length
    readonly property var names: document?.trackNames ?? []
    // Read once as it opens, not once a row.
    readonly property var tracks: visible ? document?.tracks ?? [] : []

    property bool above: false
    property real room: 0

    signal trackRequested(int channel)
    signal iconRequested(int track)

    title: qsTr("Track")
    // A press on the chip it is of is the chip's to answer.
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent
    y: above ? -height - 4 : (parent?.height ?? 0) + 4
    height: Math.min(implicitHeight, room)
    onAboutToShow: {
        const at = parent.mapToItem(null, 0, 0);
        const over = at.y - 8;
        const under = parent.Window.height - over - parent.height - 16;
        // Its rows are not made yet.
        above = under < over && under < Theme.scaled(44 * songTracks + (desk ? 160 : 60));
        room = above ? over : under;
        x = at.x + width > parent.Window.width - 8 ? parent.width - width : 0;
    }
    onOpened: currentIndex = channel >= 0 ? channel : songTracks - 1 - channel

    MenuRows {
        menu: root
        model: root.visible ? root.songTracks + (root.desk ? 3 : 0) : 0

        delegate: TrackMenuItem {
            id: row

            required property int index
            readonly property int channel: index < root.songTracks ? index : root.songTracks - 1 - index
            readonly property var track: channel >= 0 ? root.tracks[channel] : undefined

            function changeIcon() {
                if (channel < 0)
                    return;
                // Closing takes this row away.
                const menu = root;
                const track = channel;
                menu.close();
                menu.iconRequested(track);
            }

            text: channel >= 0 ? root.names[channel] ?? "" : root.desk?.nameOf(channel) ?? ""
            detail: track?.detail ?? ""
            heard: track?.audible ?? true
            hue: channel >= 0 ? Theme.trackHue(channel) : Theme.accentInk
            iconPath: channel >= 0 ? Icons.instrument(track?.icon ?? "") : root.desk?.channelIcon(channel) ?? ""
            iconSolid: channel >= 0
            chosen: root.channel === channel
            onTriggered: root.trackRequested(channel)
            Keys.onMenuPressed: changeIcon()

            TapHandler {
                acceptedButtons: Qt.RightButton
                onTapped: row.changeIcon()
            }
        }
    }
    AppMenuSeparator {}
    AppMenuItem {
        // The menu is as wide as this one needs, whatever the names.
        implicitWidth: Theme.scaled(258)
        text: qsTr("Change icon…")
        iconPath: Icons.notesByClick
        enabled: root.channel >= 0
        onTriggered: root.iconRequested(root.channel)
    }
}
