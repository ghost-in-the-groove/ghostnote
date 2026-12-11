// SPDX-License-Identifier: AGPL-3.0-or-later
// Where a lower panel is made for an edge or a window of its own (ADR-0421):
// the lower panel's tabs docked there, the one it shows and whether it is
// under the score. Made the first time one of them shows, then kept.
import QtQuick

Loader {
    /// The lower panel's tabs docked here, in their order.
    property var tabs: []
    /// The tab it shows.
    property string panel
    /// Under the score: it spans the window if asked, and takes its height
    /// from its top edge.
    property bool atBottom: false
    /// Docked at an edge, not in a window of its own: it offers a window.
    property bool docked: true

    active: false
}
