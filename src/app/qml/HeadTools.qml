// SPDX-License-Identifier: AGPL-3.0-or-later
// The tools of one tab in the lower panel's header (ADR-0488). Each says how
// wide it is without its word (`bare`), what the word adds (`wordRoom`) and
// whether it is there (`shown`); this adds them up for each way of squeezing
// them, and folds onto more lines only where not even the tightest fits.
import QtQuick

Flow {
    id: root

    /// 0 every word, 1 none in the buttons with options beside them, 2 none,
    /// 3 none and without what the wheel or a menu does too.
    property int tight: 0
    /// The room there is for it.
    property real most: 10000
    spacing: 6

    /// Its width squeezed this much, without the tool `but` if one is given.
    function wide(tight: int, but: var): real {
        let sum = 0;
        for (const tool of children) {
            if (tool === but || tool.bare === undefined || !tool.shown || (tight >= 3 && tool.spare === true))
                continue;
            sum += tool.bare + spacing;
            if (tight === 0 || (tight === 1 && tool.splits !== true))
                sum += tool.wordRoom;
        }
        return Math.ceil(Math.max(0, sum - spacing));
    }

    width: Math.min(most, wide(tight))
}
