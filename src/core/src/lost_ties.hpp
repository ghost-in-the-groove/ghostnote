// SPDX-License-Identifier: AGPL-3.0-or-later
// Ties an edit cuts: what goes in or out between two beats can leave the notes
// after it tied to nothing (ADR-0394), as whole measures and written chords do.
#pragma once

#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/song.hpp>

#include <cstddef>
#include <limits>
#include <memory>
#include <optional>
#include <vector>

namespace ghostnote::core::detail {

/// A beat that has another one before it after an edit. One in a measure repeat
/// stands for the beat after the signs, which is held from the music they repeat.
struct Seam {
    static constexpr std::size_t kEvery = std::numeric_limits<std::size_t>::max();

    struct Place {
        std::size_t measure = 0;
        std::size_t beat = 0;
    };

    Place after{}; ///< the beat, in the song as the edit leaves it
    /// The same beat, or the one it is a copy of, in the song as it was; none
    /// for music that comes from elsewhere.
    std::optional<Place> before{};
    std::size_t track = kEvery; ///< the one track it is of, or every one
    std::size_t staff = kEvery;
    std::size_t voice = kEvery;
};

/// `edit`, an edit of `song`, and with it as one step the notes at `seams` it
/// leaves tied to nothing struck: each takes up the sound of the note its
/// chain was struck with in `song`. One tied to nothing before stays as it was.
/// `edit` as it is when it leaves none, null for null.
[[nodiscard]] std::unique_ptr<Command>
strikeLostTies(const Song& song, std::unique_ptr<Command> edit, std::vector<Seam> seams);

} // namespace ghostnote::core::detail
