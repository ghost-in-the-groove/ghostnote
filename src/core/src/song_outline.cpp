// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/song_outline.hpp>

#include <utility>

namespace ghostnote::core {

std::vector<OutlineRow> songOutline(const Song& song) {
    std::vector<OutlineRow> rows;
    const std::size_t count = song.measureCount();
    if (count == 0) {
        return rows;
    }
    Tempo tempo = song.tempoAt(0);
    std::optional<std::size_t> open; // the row of the section that goes on
    for (std::size_t m = 0; m < count; ++m) {
        const MeasureHeader& header = song.measureHeader(m);
        OutlineRow row{.measure = m, .last = m, .section = header.section};
        if (!header.tempoChanges.empty() && header.tempoChanges.back().tempo != tempo) {
            tempo = header.tempoChanges.back().tempo;
            row.tempo = tempo;
        }
        if (m > 0) {
            const MeasureHeader& before = song.measureHeader(m - 1);
            if (header.timeSignature != before.timeSignature) {
                row.time = header.timeSignature;
            }
            if (header.keySignature != before.keySignature) {
                row.key = header.keySignature;
            }
        }
        if (!row.section.empty()) {
            if (open) {
                rows[*open].last = m - 1;
            }
            open = rows.size();
            row.last = count - 1;
        } else if (!row.tempo && !row.time && !row.key) {
            continue;
        }
        rows.push_back(std::move(row));
    }
    return rows;
}

} // namespace ghostnote::core
