// SPDX-License-Identifier: AGPL-3.0-or-later
// The volume of a track's row with its level under it.
import QtQuick
import Ghostnote.App

TrackMeterFader {
    id: root

    required property TrackHand hand
    required property var info

    stored: info.volume ?? 0.8
    point: hand.channel >= 0 ? "track:" + hand.channel : ""
    tip: (info.mixLane?.volume !== undefined ? qsTr("Volume at the start %1 %")
                                             : qsTr("Volume %1 %")).arg(Math.round(value * 100))
    onPreview: v => hand.preview("volume", v)
    onCommit: v => hand.commit("volume", v)

    Connections {
        target: root.hand
        function onLetGo() { root.cancelGesture(); }
    }
}
