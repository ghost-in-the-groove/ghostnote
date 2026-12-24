// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQml
import QtQuick.Controls

/// The rows of a menu that come from a model. In a panel made in slices
/// (ADR-0494) the last is made first, and a menu appends what is put past its
/// end: each goes after those before it that are there. Not a Repeater: it
/// stacks a new row after one the menu has already moved into its list.
Instantiator {
    required property Menu menu
    /// The rows of the menu's own before these.
    property int first: 0

    onObjectAdded: (index, object) => {
        let at = first;
        for (let before = 0; before < index; ++before) {
            if (objectAt(before))
                ++at;
        }
        menu.insertItem(at, object);
    }
    onObjectRemoved: (index, object) => menu.removeItem(object)
}
