// SPDX-License-Identifier: AGPL-3.0-or-later
// The pan of a track's row.
import QtQuick
import Ghostnote.App

PanDial {
    id: root

    required property TrackHand hand
    required property var info

    stored: info.pan ?? 0
    tint: Theme.accentInk
    tip: (info.mixLane?.pan !== undefined ? qsTr("At the start: %1") : "%1").arg(
             value < -0.005 ? qsTr("Pan %1 % left").arg(Math.round(-value * 100))
                            : value > 0.005 ? qsTr("Pan %1 % right").arg(Math.round(value * 100))
                                            : qsTr("Pan centre"))
    onPreview: v => hand.preview("pan", v)
    onCommit: v => hand.commit("pan", v)

    Connections {
        target: root.hand
        function onLetGo() { root.cancelGesture(); }
    }
}
