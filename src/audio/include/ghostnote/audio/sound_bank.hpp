// SPDX-License-Identifier: AGPL-3.0-or-later
// Sound banks: where the tracks of a song get their sound (ADR-0043).
#pragma once

#include <ghostnote/audio/drive.hpp>
#include <ghostnote/audio/track_sound.hpp>
#include <ghostnote/core/performance.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ghostnote::core {
struct Instrument;
class Track;
} // namespace ghostnote::core

namespace ghostnote::audio {

/// What a track's sound is played by.
enum class SoundOrigin : std::uint8_t {
    Builtin,   ///< the built-in synthesizer
    SoundFont, ///< a preset of a SoundFont
    Library,   ///< a sampled instrument
};

/// Why a track plays the sound it does.
enum class SoundReason : std::uint8_t {
    Own,         ///< it is the one for its instrument
    Nearest,     ///< the SoundFont has none of its program: the nearest it has
    Unavailable, ///< the one for it did not open: what the track would play without it
};

/// "own", "nearest" or "unavailable", as `ghostnote-cli` writes them.
[[nodiscard]] std::string_view soundReasonName(SoundReason reason) noexcept;

/// A key of a sampled kit, as the kit presents it (ADR-0507).
struct KitKey {
    int key = 0;
    int stroke = 0;     ///< the stroke it is a take of (core::drumSound()); 0 for none known
    std::string name{}; ///< what the kit says of it besides the stroke: "tip 2"
    bool pedal = false; ///< a place of the hi-hat, whose pedal opens it (ADR-0508)
    friend bool operator==(const KitKey&, const KitKey&) = default;
};

/// A group of microphones a sampled kit was recorded with, as the kit presents it (ADR-0515).
struct KitMicrophone {
    int controller = 0; ///< the one that turns it up
    int level = 0;      ///< where the kit has it, 0 to 127
    double full = 1.0;  ///< its gain with that controller at 127
    std::string name{}; ///< "Overheads"
    friend bool operator==(const KitMicrophone&, const KitMicrophone&) = default;
};

/// Which sound plays an instrument, and why: all that a bank says of it.
struct SoundChoice {
    /// The sound's name: the timbre's for the built-in synthesizer ("guitar"),
    /// the preset's for a SoundFont, the instrument's for a library.
    std::string name{};
    SoundOrigin origin = SoundOrigin::Library;
    SoundReason reason = SoundReason::Own;
    std::string detail{}; ///< what is wrong with the one Unavailable, in English
    /// The SoundFont's or the library's own name; empty for the synthesizer.
    std::string library{};
    /// The drive the bank plays it through, but for a track with a rig, whose
    /// place the rig takes (ADR-0203, ADR-0410).
    std::optional<DriveKind> drive{};
    /// What it answers to for each technique (ADR-0445).
    core::TrackTechniques techniques{};
    /// The keys a sampled kit has, for a percussion track; empty for any other
    /// sound. Of the bank that gives them: valid while it is.
    std::span<const KitKey> kit{};
    /// Its groups of microphones, by controller, under the same terms.
    std::span<const KitMicrophone> microphones{};
    /// Its library's samples that could not be read.
    std::size_t missingSamples = 0;
    /// Whether a sample may still have to be read as a song plays it
    /// (LoadLimits::asPlayed): see TrackSound::goLive().
    bool asPlayed = false;
    /// Whether its sound has two sides (TrackSound::stereo()).
    bool stereo = false;
    /// What makes the sound: two choices with the same sources sound the same,
    /// so that a player keeps a track's sound when its bank changes only for
    /// other tracks (ADR-0120). Compared only while the bank that gave them is
    /// alive.
    std::vector<const void*> sources{};

    /// The name as played: with the drive's for a `driven` one ("Clean Guitar +
    /// distortion").
    [[nodiscard]] std::string title(bool driven = true) const;
};

/// Where tracks get their sound: the built-in synthesizer (builtinBank()), a
/// SoundFont (ghostnote_audio_fluid), a sampled instrument (SfzBank) or several
/// of them stacked (stackSoundBanks()). Shared between renderers and players and
/// used from several threads at once, so it never changes after it is made.
class SoundBank {
public:
    SoundBank() = default;
    virtual ~SoundBank() = default;
    SoundBank(const SoundBank&) = delete;
    SoundBank& operator=(const SoundBank&) = delete;
    SoundBank(SoundBank&&) = delete;
    SoundBank& operator=(SoundBank&&) = delete;

    /// Which sound plays a track of `instrument`. Reads no file.
    [[nodiscard]] virtual SoundChoice choose(const core::Instrument& instrument) const = 0;

    /// A new sound of choose() for a track of `instrument` at `sampleRate`,
    /// through its drive when `driven`: a track with a rig plays it without
    /// (ADR-0410). Not real-time safe: it may allocate and read files.
    [[nodiscard]] virtual std::unique_ptr<TrackSound>
    make(const core::Instrument& instrument, double sampleRate, bool driven) const = 0;

    /// make() for a track without a rig.
    [[nodiscard]] std::unique_ptr<TrackSound> sound(const core::Instrument& instrument,
                                                    double sampleRate) const {
        return make(instrument, sampleRate, true);
    }
};

/// The built-in synthesizer as a sound bank: a Synth in the instrument's
/// timbre (timbreFor()). The bank every renderer and player starts with.
[[nodiscard]] std::shared_ptr<const SoundBank> builtinBank();

/// Whether `track` has two sides to hear with the sounds of `bank`: its own, a
/// sound it changes to during the song (ADR-0208) or what one of its rigs gives.
/// Reads no file.
[[nodiscard]] bool soundsInStereo(const SoundBank& bank, const core::Track& track);

} // namespace ghostnote::audio
