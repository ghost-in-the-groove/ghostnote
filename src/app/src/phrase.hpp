// SPDX-License-Identifier: AGPL-3.0-or-later
// A few beats played on their own, away from the song (ADR-0478).
#pragma once

#include <ghostnote/core/song.hpp>

#include <memory>

namespace ghostnote::app {

/// What AudioController::playPhrase() plays: a song of its own and the seconds
/// of it that are heard, with the metronome's clicks when `counted`, all of it
/// at `gain`.
struct Phrase {
    std::shared_ptr<const core::Song> song;
    double from = 0.0;
    double to = 0.0;
    bool counted = false;
    double gain = 1.0;
};

} // namespace ghostnote::app
