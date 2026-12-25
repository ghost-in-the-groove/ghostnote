// SPDX-License-Identifier: AGPL-3.0-or-later
// A field of something the song keeps, written as it is left (by Enter, Tab or
// a press outside, in `onEditingFinished`). Escape gives up what was typed and
// goes on to whom the field is in, which may close with it.
import QtQuick
import Ghostnote.App

Field {
    id: root

    /// What the song has, which the field shows until something is typed.
    required property string stored

    text: stored
    writesOnLeaving: true
    Keys.onEscapePressed: event => {
        text = Qt.binding(() => root.stored);
        event.accepted = false;
    }
}
