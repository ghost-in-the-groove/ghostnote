// SPDX-License-Identifier: AGPL-3.0-or-later
// What each mix parameter is, said once (ADR-0456, section 7): its range, whether
// it moves gradually, what it is (a level of the fader, a send, the sound) and
// where its value stands before the first change. A new MixParameter fails to
// compile until it has its row here; the song, the validator, the readers and
// writers of the formats and the window's lanes read the row for what is the
// model's and keep a switch only for what is a format's own (a MIDI controller's
// number and scale). One test walks every parameter against them.
#pragma once

#include <ghostnote/core/midi.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/names.hpp>
#include <ghostnote/core/song.hpp>

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace ghostnote::core {

/// What a mix parameter is to the mix.
enum class MixRole : std::uint8_t {
    Fader, ///< a level of the track's fader (volume, pan): what a lane of the mix draws
    Send,  ///< how much of the track goes to a bus (the reverb's, the delay's)
    Sound, ///< which sound the track plays (the program), drawn in the score
};

/// The facts about one mix parameter, whatever its values.
struct MixParameterFacts {
    MixParameter parameter = MixParameter::Volume; ///< the row's own parameter: checked in place
    MixRole role = MixRole::Fader;
    double low = 0.0;                   ///< the least a change (and TrackMix, TrackSends) may hold
    double high = 1.0;                  ///< the most
    bool wholeNumbers = false;          ///< a whole number only (a program)
    bool mayBeGradual = true;           ///< it may move in a line to the next change
    double TrackMix::* inMix = nullptr; ///< where it stands before its first change: TrackMix's
    double TrackSends::* inSends = nullptr; ///< or TrackSends'; neither: the instrument's program

    /// Whether `value` is one a change of this parameter may hold (a NaN or an
    /// infinity is not).
    [[nodiscard]] bool accepts(double value) const noexcept {
        return value >= low && value <= high && (!wholeNumbers || value == std::floor(value));
    }
};

namespace detail {

inline constexpr std::array<MixParameterFacts, kEnumCount<MixParameter>> kMixParameterFacts{{
    {.parameter = MixParameter::Volume,
     .role = MixRole::Fader,
     .low = 0.0,
     .high = 1.0,
     .wholeNumbers = false,
     .mayBeGradual = true,
     .inMix = &TrackMix::volume,
     .inSends = nullptr},
    {.parameter = MixParameter::Pan,
     .role = MixRole::Fader,
     .low = -1.0,
     .high = 1.0,
     .wholeNumbers = false,
     .mayBeGradual = true,
     .inMix = &TrackMix::pan,
     .inSends = nullptr},
    // The track's General MIDI program: a whole number, at once, from the
    // instrument before the first change (ADR-0208).
    {.parameter = MixParameter::Program,
     .role = MixRole::Sound,
     .low = 0.0,
     .high = static_cast<double>(kMidiMax),
     .wholeNumbers = true,
     .mayBeGradual = false,
     .inMix = nullptr,
     .inSends = nullptr},
    {.parameter = MixParameter::ReverbSend,
     .role = MixRole::Send,
     .low = 0.0,
     .high = 1.0,
     .wholeNumbers = false,
     .mayBeGradual = true,
     .inMix = nullptr,
     .inSends = &TrackSends::reverb},
    {.parameter = MixParameter::DelaySend,
     .role = MixRole::Send,
     .low = 0.0,
     .high = 1.0,
     .wholeNumbers = false,
     .mayBeGradual = true,
     .inMix = nullptr,
     .inSends = &TrackSends::delay},
}};

constexpr bool rowsAgree() noexcept {
    for (std::size_t p = 0; p < kMixParameterFacts.size(); ++p) {
        const MixParameterFacts& row = kMixParameterFacts[p];
        const bool home = row.role == MixRole::Fader  ? row.inMix != nullptr && !row.inSends
                          : row.role == MixRole::Send ? row.inSends != nullptr && !row.inMix
                                                      : !row.inMix && !row.inSends;
        if (static_cast<std::size_t>(row.parameter) != p || !home || !(row.low < row.high)) {
            return false;
        }
    }
    return true;
}
static_assert(rowsAgree(),
              "every mix parameter has its row in kMixParameterFacts, in the parameters' order, "
              "with the home its role says");

} // namespace detail

/// The facts about `parameter`.
[[nodiscard]] constexpr const MixParameterFacts&
mixParameterFacts(MixParameter parameter) noexcept {
    return detail::kMixParameterFacts[static_cast<std::size_t>(parameter)];
}

/// Whether `mix`'s volume and pan are numbers in their ranges.
[[nodiscard]] inline bool mixAccepted(const TrackMix& mix) noexcept {
    return mixParameterFacts(MixParameter::Volume).accepts(mix.volume) &&
           mixParameterFacts(MixParameter::Pan).accepts(mix.pan);
}

/// Throws std::invalid_argument unless `mix`'s volume and pan are numbers in
/// their ranges ("Track: volume must be from 0 to 1").
void checkMix(const TrackMix& mix);

} // namespace ghostnote::core
