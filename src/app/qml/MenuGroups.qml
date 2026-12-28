// SPDX-License-Identifier: AGPL-3.0-or-later
// The items of a menu that have a `group` and no row of their own, shown in two
// columns under the name of each group (ADR-0502). Made as the menu opens.
import QtQml
import Ghostnote.App

Instantiator {
    id: root

    required property AppMenu menu
    /// The item they go before; at the end without one.
    property var before: null

    function gather() {
        const groups = [];
        for (let at = 0; at < menu.count; ++at) {
            const item = menu.itemAt(at);
            if (!item?.group || item.listed)
                continue;
            const last = groups.find(group => group.title === item.group);
            if (last)
                last.rows.push(item);
            else
                groups.push({ title: item.group, scene: item.scene, rows: [item] });
        }
        model = groups;
        menu.fitWidth();
    }
    function placeOf(item: var): int {
        for (let at = 0; at < menu.count; ++at) {
            if (menu.itemAt(at) === item)
                return at;
        }
        return menu.count;
    }

    model: []
    delegate: MenuTiles {
        required property var modelData

        cells: true
        title: modelData.rows[0].group // which may change while the menu is open
        rows: modelData.rows
    }
    onObjectAdded: (index, object) => menu.insertItem(placeOf(before), object)
    onObjectRemoved: (index, object) => menu.removeItem(object)

    readonly property Connections opening: Connections {
        target: root.menu

        function onAboutToShow() {
            root.gather();
        }
    }
}
