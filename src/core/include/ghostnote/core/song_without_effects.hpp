// SPDX-License-Identifier: AGPL-3.0-or-later
// A song as it would sound with no effect on its tracks, or with one of them
// the other way, to compare with it (ADR-0484).
#pragma once

#include <ghostnote/core/effect_address.hpp>
#include <ghostnote/core/song.hpp>

namespace ghostnote::core {

/// `song` with every effect of its tracks bypassed and nothing sent to the
/// returns, by hand or by a send change. The rigs, the mix and the master's
/// chain stay: the tracks sound as they are played, as loud as before. A pure
/// function: the song it is given is not touched, and the result shares with it
/// what any copy of a song does.
[[nodiscard]] Song songWithoutEffects(const Song& song);

/// `song` with the effect at `address` on if it is bypassed and bypassed if it is
/// on; `song` itself when it has none there. A pure function too.
[[nodiscard]] Song songWithEffectFlipped(const Song& song, const ChainEffectAddress& address);

/// Whether a track of `song` moves a send as it plays, which a player takes
/// only by preparing the song again.
[[nodiscard]] bool movesSends(const Song& song) noexcept;

} // namespace ghostnote::core
