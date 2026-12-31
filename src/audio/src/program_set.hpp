// SPDX-License-Identifier: AGPL-3.0-or-later
// The sound of a track whose program changes during the song (ADR-0208).
#pragma once

#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/audio/sound_bank.hpp>
#include <ghostnote/core/song.hpp>

#include <cstddef>
#include <memory>
#include <span>
#include <vector>

namespace ghostnote::audio::detail {

/// The General MIDI programs a track of `instrument` plays when its program
/// changes at `points` (Sequence::mixPoints(track, MixParameter::Program)):
/// the instrument's first, then each other one in the order it first comes.
[[nodiscard]] std::vector<int> programsOf(const core::Instrument& instrument,
                                          std::span<const MixPoint> points);

/// The sound of a track of `instrument` that plays `programs` (programsOf()),
/// from `bank` at `sampleRate`: the bank's own for one program; for more, a
/// sound that holds one of the bank's for each, starting on the first.
/// Not `driven`, for a track with a rig, each without the bank's drive
/// (ADR-0410). Not real-time safe, as SoundBank::make().
[[nodiscard]] std::unique_ptr<TrackSound> soundFor(const SoundBank& bank,
                                                   const core::Instrument& instrument,
                                                   std::span<const int> programs, double sampleRate,
                                                   bool driven = true);

/// What makes the sound of each of `programs` for `instrument`, in order
/// (SoundChoice::sources): a player keeps a track's sound while they stay the
/// same.
[[nodiscard]] std::vector<const void*>
sourcesOf(const SoundBank& bank, const core::Instrument& instrument, std::span<const int> programs);

/// Whether a sound of `programs` for `instrument` may still read samples
/// (SoundChoice::asPlayed).
[[nodiscard]] bool readAsPlayed(const SoundBank& bank, const core::Instrument& instrument,
                                std::span<const int> programs);

} // namespace ghostnote::audio::detail
