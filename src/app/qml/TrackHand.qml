// SPDX-License-Identifier: AGPL-3.0-or-later
// The hand on the mix of a track's row, in either panel of tracks (ADR-0492):
// it tells the row's controls when to let go of a drag.
import QtQuick
import Ghostnote.App

ChannelMix {
    id: root

    // A held pointer or a delayed click must never edit the next channel.
    signal letGo()

    onRebound: letGo()

    // An undo or a redo asked for under the hand drops the drag: the end of
    // it would keep the value as a new step, with the redo gone.
    readonly property Connections steps: Connections {
        target: root.document
        function onHistoryStepping() {
            root.letGo();
            root.cancel();
        }
    }
}
