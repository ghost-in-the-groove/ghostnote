// SPDX-License-Identifier: AGPL-3.0-or-later
// Every instrument as loud as the next with its fader where it starts
// (ADR-0506): the banks differ by 20 dB and a SoundFont's own presets by 18.
#pragma once

#include <ghostnote/audio/sound_bank.hpp>

#include <memory>

namespace ghostnote::audio {

/// The integrated loudness each instrument plays its phrase at, in LUFS: the
/// programme level of EBU R 128.
inline constexpr double kSoundLoudness = -23.0;

/// How much louder than that the overdriven and distortion guitars play it, in
/// dB. Drive holds chords and loud notes to the level of a single one, so at
/// the same loudness for the phrase their strumming would sit under a clean
/// guitar's.
inline constexpr double kDrivenLift = 3.0;

/// `bank` (`builtinBank()` when it is null) with every sound it makes brought
/// to kSoundLoudness (kDrivenLift over it for those) by one gain, whatever its samples were
/// recorded at. An instrument is measured the first time it is made, through its drive when driven:
/// a short phrase at mf in the register it plays, with a chord for those that play them, or a beat
/// for a drum kit. A short sound, which the loudness reads low, is raised only as far as its peak
/// allows, and a silent one is left as it is. A kit is measured without the levels the track gives
/// its drums and its microphones, which stay as set. choose() answers as `bank` does.
[[nodiscard]] std::shared_ptr<const SoundBank> levelledBank(std::shared_ptr<const SoundBank> bank);

} // namespace ghostnote::audio
