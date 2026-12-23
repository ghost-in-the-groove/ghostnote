// SPDX-License-Identifier: AGPL-3.0-or-later
// A song as it would sound with no effect on its tracks, to compare with it
// (ADR-0484).
#pragma once

#include <ghostnote/core/song.hpp>

namespace ghostnote::core {

/// `song` with every effect of its tracks bypassed and nothing sent to the
/// returns, by hand or by a send change. The rigs, the mix and the master's
/// chain stay: the tracks sound as they are played, as loud as before. A pure
/// function: the song it is given is not touched, and the result shares with it
/// what any copy of a song does.
[[nodiscard]] Song songWithoutEffects(const Song& song);

/// Whether a track of `song` moves a send as it plays, which a player takes
/// only by preparing the song again.
[[nodiscard]] bool movesSends(const Song& song) noexcept;

} // namespace ghostnote::core
