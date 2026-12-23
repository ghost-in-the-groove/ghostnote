// SPDX-License-Identifier: AGPL-3.0-or-later
// Every channel of the song in a menu, to go to one: a right click on a track
// changes its icon.
import QtQuick
import QtQml
import Ghostnote.App

AppMenu {
    id: root
    required property var desk
    /// What it was opened from.
    property Item from: null

    Instantiator {
        model: root.visible ? root.desk.count + root.desk.buses.length : 0
        delegate: AppMenuItem {
            required property int index
            readonly property int channel: index < root.desk.count ? index : root.desk.buses[index - root.desk.count]
            id: option
            text: root.desk.nameOf(channel)
            iconPath: root.desk.channelIcon(channel)
            iconSolid: channel >= 0
            function changeIcon() {
                if (channel >= 0) {
                    const index = channel;
                    const from = root.from;
                    root.close();
                    root.desk.editIcon(index, from);
                }
            }
            Keys.onMenuPressed: changeIcon()
            TapHandler {
                enabled: option.iconSolid
                acceptedButtons: Qt.RightButton
                onTapped: option.changeIcon()
            }
            chosen: root.desk.channel === channel
            onTriggered: root.desk.chooseTrack(channel)
        }
        onObjectAdded: (index, object) => root.insertItem(index, object)
        onObjectRemoved: (index, object) => root.removeItem(object)
    }
}
