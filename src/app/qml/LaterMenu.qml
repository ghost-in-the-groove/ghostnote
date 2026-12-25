// SPDX-License-Identifier: AGPL-3.0-or-later
// A menu or a popup made the first time it opens (ADR-0496): a panel has a
// dozen, most are never opened, and together they took as long to make as what
// the panel shows. It closes when what it is of hides.
import QtQuick

Loader {
    id: root

    readonly property bool opened: item?.visible ?? false

    /// What it makes, made now if it has not been yet.
    function made(): var {
        active = true;
        return item;
    }
    function popup(...at) {
        made().popup(...at);
    }
    /// Opens it as a child of `by`, which it is placed beside.
    function openBy(by: Item) {
        made().parent = by;
        item.open();
    }
    function close() {
        item?.close();
    }

    active: false
    onVisibleChanged: {
        if (!visible)
            close();
    }
}
