// SPDX-License-Identifier: AGPL-3.0-or-later
pragma ComponentBehavior: Bound
import QtQuick

/// Makes what has not been opened yet, one thing after another and each in
/// steps between frames, while the person is still, so that opening it is at
/// once (ADR-0494). It waits for any key, click, movement, `busy` or playback
/// to be over, and goes on where it was; what it is making then goes on in its
/// steps. What is asked for meanwhile is finished by who asks for it (made()
/// in Main.qml).
Item {
    id: root

    /// In their order: each gives a Loader, or null for one there is none of now.
    /// One that makes something else says true when it did.
    required property var steps
    property bool on: false
    property alias busy: watch.busy
    property alias wait: watch.wait
    /// The song shown and the size of the window: another lets go of some of it,
    /// or wants more, to be made again.
    property var song
    property size room
    /// There may be something left to make.
    property bool pending: true

    visible: false
    onSongChanged: pending = true
    onRoomChanged: pending = true
    onOnChanged: pending = true

    function makeNext() {
        // The newest of what is being made goes first: begun meanwhile, all this
        // would come before what is open and still empty.
        if (watch.making())
            return;
        for (const step of steps) {
            const loader = step();
            if (loader === true)
                return;
            if (!loader || loader.active)
                continue;
            loader.asynchronous = true;
            loader.active = true;
            return;
        }
        pending = false;
    }

    // The more is made, the more each move of an edge would cost without it.
    QuietTexts {}

    StillWatch {
        id: watch

        watching: root.on && root.pending
    }
    Timer {
        interval: 50
        repeat: true
        running: watch.still
        onTriggered: root.makeNext()
    }
}
