// SPDX-License-Identifier: AGPL-3.0-or-later
// Only the closed field follows its value. The list still has room for the
// other options, including the check mark and the scroll bar.
import QtQuick
import Ghostnote.App

Picker {
    id: root

    property real popupWidthLimit: Theme.scaled(260)

    // As wide as its value, however short that is.
    compact: false
    implicitWidth: Math.min(popupWidthLimit, Math.max(Theme.scaled(54),
                            Math.ceil(contentItem.implicitWidth) + leftPadding + rightPadding))
}
