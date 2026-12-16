// SPDX-License-Identifier: AGPL-3.0-or-later
// What the bar of blocks under the rig's board keeps from one run to the next
// (ADR-0441, section 6): whether it is folded away, the tab it was on and the
// blocks the player starred. Checks use transient settings; only a normal
// window opens the player's store.
pragma Singleton
import QtQuick
import QtCore

QtObject {
    id: root

    /// Folded away, leaving its header.
    property bool folded: false
    /// 0 for the favourites, 1 to 10 for the categories in the order of the board.
    property int tab: 1
    /// The kinds starred, by their names in the native format.
    property list<string> favourites: []

    property bool remember: false
    readonly property Loader store: Loader {
        active: root.remember
        sourceComponent: Settings {
            category: "BlockBar"
            property bool folded: false
            property int tab: 1
            property string favourites: ""
        }
        onLoaded: {
            root.folded = item.folded;
            root.tab = Math.max(0, Math.min(10, item.tab));
            root.favourites = item.favourites.length > 0 ? item.favourites.split(",") : [];
        }
    }

    onFoldedChanged: { if (store.item) store.item.folded = folded; }
    onTabChanged: { if (store.item) store.item.tab = tab; }
    onFavouritesChanged: { if (store.item) store.item.favourites = favourites.join(","); }

    function isFavourite(kind: string): bool {
        return favourites.indexOf(kind) >= 0;
    }

    function toggleFavourite(kind: string) {
        const at = favourites.indexOf(kind);
        const kept = Array.from(favourites);
        if (at >= 0)
            kept.splice(at, 1);
        else
            kept.push(kind);
        favourites = kept;
    }

    function reset() {
        folded = false;
        tab = 1;
        favourites = [];
    }
}
