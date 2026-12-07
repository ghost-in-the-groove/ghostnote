// SPDX-License-Identifier: AGPL-3.0-or-later
// A track's volume and pan changing during the song (ADR-0191) as the app shows
// and edits them (ADR-0193): the change a beat holds, the lists of changes an
// edit at a beat makes, and the song panel's lanes. What the changes are at a
// place is core's (core/mix_changes.hpp).
#pragma once

#include <ghostnote/core/entry.hpp>
#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/measure.hpp>
#include <ghostnote/core/song.hpp>

#include <QVariantMap>

#include <cstddef>
#include <optional>
#include <vector>

namespace ghostnote::app {

/// The time a beat holds changes in: from `from` to `to` whole notes into
/// `measure`. `room` is false for a beat that starts at or past the end of its
/// measure, which can hold none.
struct BeatTime {
    std::size_t measure = 0;
    core::Fraction from{};
    core::Fraction to{};
    bool room = false;
};

/// The time of the caret's beat: from its start to the start of the next beat
/// of its voice, or to the end of the measure from the free slot (or in an
/// empty measure). Nothing where the song has no such place.
[[nodiscard]] std::optional<BeatTime> caretBeatTime(const core::Song& song,
                                                    const core::Caret& caret);

/// The beat of `voice` whose time holds `offset`, as caretBeatTime() gives a
/// beat's time: the free slot (the number of beats) from the end of the last.
[[nodiscard]] std::size_t beatHolding(const core::Voice& voice, const core::Fraction& offset);

/// The index in track `track`'s mixChanges() of its first change of
/// `parameter` in `time`; nothing without one.
[[nodiscard]] std::optional<std::size_t> mixChangeIn(const core::Song& song, std::size_t track,
                                                     core::MixParameter parameter,
                                                     const BeatTime& time);

/// `value` in `parameter`'s range (volume 0 to 1, pan -1 to 1), rounded to
/// hundredths, as a fader sets it.
[[nodiscard]] double mixValue(core::MixParameter parameter, double value);

/// Track `track`'s changes with `parameter` at the beat of `time` set to
/// `value` (mixValue()): the beat's change keeps its place and whether it is
/// gradual, a beat without one gets a sudden one at its start. In order.
[[nodiscard]] std::vector<core::MixChange> withMixAt(const core::Song& song, std::size_t track,
                                                     core::MixParameter parameter,
                                                     const BeatTime& time, double value);

/// Track `track`'s changes with the beat's change of `parameter` made gradual
/// or sudden, or taken away; as they are when the beat has none.
[[nodiscard]] std::vector<core::MixChange> withGradualAt(const core::Song& song, std::size_t track,
                                                         core::MixParameter parameter,
                                                         const BeatTime& time, bool gradual);
[[nodiscard]] std::vector<core::MixChange> withoutMixAt(const core::Song& song, std::size_t track,
                                                        core::MixParameter parameter,
                                                        const BeatTime& time);

/// Track `track`'s changes with `parameter` moved atomically from
/// (`fromMeasure`, `fromOffset`) to (`toMeasure`, `toOffset`) with `value`
/// (rounded via mixValue()) and `gradual`: removes (`fromMeasure`,
/// `fromOffset`) and inserts/replaces (`toMeasure`, `toOffset`), in order.
[[nodiscard]] std::vector<core::MixChange>
withMovedMix(const core::Song& song, std::size_t track, core::MixParameter parameter,
             std::size_t fromMeasure, const core::Fraction& fromOffset, std::size_t toMeasure,
             const core::Fraction& toOffset, double value, bool gradual);

/// Track `track`'s changes with its sound from the beat of `time` on set to
/// General MIDI program `program` (ADR-0208): the beat's sound change keeps
/// its place, a beat without one gets one at its start. When the program is
/// the one in force before the beat, the beat holds none, as it would change
/// nothing. As they are where the beat has no room. In order.
[[nodiscard]] std::vector<core::MixChange> withSoundAt(const core::Song& song, std::size_t track,
                                                       const BeatTime& time, int program);

/// The song panel's lanes of track `track`: for "volume" and for "pan", when
/// the track changes it, its "line" (points from the left of the song to its
/// right, x a share of the written song and y a share of the lane from its
/// top: volume up from the bottom, pan up for left), stepping at a sudden
/// change and sloping after a gradual one, and its "dots", one map per change
/// ("index" in mixChanges(), "x", "y", "measure" from 1, "value" and
/// "gradual"). Empty for a track without changes.
[[nodiscard]] QVariantMap mixLanes(const core::Song& song, std::size_t track);

/// The parameter a lane of the song panel edits, by its name ("volume" or
/// "pan"); nothing for another name. The app does not edit program changes
/// (ADR-0208) as lanes.
[[nodiscard]] std::optional<core::MixParameter> laneParameter(const QString& name);

} // namespace ghostnote::app
