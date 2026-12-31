// SPDX-License-Identifier: AGPL-3.0-or-later
// SFZ instruments as sound banks (ADR-0066): Ghostnote's own sampler plays the
// regions of an .sfz file from samples held in memory.
#pragma once

#include <ghostnote/audio/drive.hpp>
#include <ghostnote/audio/sample_budget.hpp>
#include <ghostnote/audio/sfz.hpp>
#include <ghostnote/audio/sound_bank.hpp>
#include <ghostnote/core/performance.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ghostnote::audio {

struct SfzData;

/// A decoded recording for instruments supplied entirely in memory.
struct MonoRecording {
    std::vector<float> frames;
    double rate = 0.0;
};

/// The tracks an SFZ instrument plays in a stack; the banks below play the rest.
enum class SfzTracks : std::uint8_t {
    Pitched,    ///< every track but the percussion ones
    Guitars,    ///< tracks of a General MIDI guitar (programs 24-31, from 0)
    Basses,     ///< tracks of a General MIDI bass (programs 32-39)
    Percussion, ///< the percussion tracks alone
};

/// "pitched", "guitars", "basses" or "percussion", as `ghostnote-cli` writes them.
[[nodiscard]] std::string_view sfzTracksName(SfzTracks tracks) noexcept;

/// The tracks a name says; empty for another name.
[[nodiscard]] std::optional<SfzTracks> sfzTracksFromName(std::string_view name) noexcept;

/// A control of an SFZ library that plays a guitar technique: a keyswitch, or
/// a controller turned up to 127 (ADR-0068).
struct SfzTechnique {
    int keyswitch = -1;  ///< the key that switches to its regions, or -1
    int cc = -1;         ///< the controller that plays it at 127, or -1
    std::string label{}; ///< the library's name for it

    [[nodiscard]] bool found() const noexcept { return keyswitch >= 0 || cc >= 0; }
};

/// The library's own ways of playing the techniques of a note, which the sampler
/// would otherwise imitate (its touches) or play plain, found by the names the
/// library gives its keyswitches (`sw_label`) and controllers (`label_ccN`):
///  - PalmMute: a keyswitch named "palm" or "mute", or a controller "mut";
///  - Dead: "dead" or "ghost"; Harmonic: "harm";
///  - Tap: "tap"; Slap: "slap"; Pop: "pop";
///  - Plain: `sw_default`, or a keyswitch named "sustain", "normal", "open" or
///    "plain": what brings plain notes back after a technique in a MIDI export
///    (ADR-0445). The sampler needs none, as a technique is for its note alone.
struct SfzTechniques {
    std::array<SfzTechnique, core::kTechniqueCount> techniques{}; ///< by core::Technique
    SfzTechnique legato{}; ///< a keyswitch named "legato", "hammer", "pull" or "slur"

    [[nodiscard]] const SfzTechnique& of(core::Technique technique) const noexcept {
        return techniques[static_cast<std::size_t>(technique)];
    }
    [[nodiscard]] SfzTechnique& of(core::Technique technique) noexcept {
        return techniques[static_cast<std::size_t>(technique)];
    }

    /// Them without their names, as the MIDI export writes them (ADR-0445).
    [[nodiscard]] core::TrackTechniques controls() const noexcept;
};

/// The library's techniques, found in `program`'s regions by the names it gives
/// its keyswitches and controllers (ADR-0068): what an SfzBank made of it holds,
/// without reading any sample.
[[nodiscard]] SfzTechniques sfzTechniques(const SfzProgram& program);

/// Reads the .sfz file at `path` and finds its techniques, without its samples:
/// the regions whose samples are missing count too. Fails as readSfz() does.
[[nodiscard]] std::expected<SfzTechniques, std::string>
readSfzTechniques(const std::filesystem::path& path);

/// Whether an instrument that plays `tracks` plays a track of `instrument`
/// (a percussion track only one given to them).
[[nodiscard]] bool sfzPlays(SfzTracks tracks, const core::Instrument& instrument) noexcept;

/// An SFZ instrument as a sound bank: it plays every track it is asked for. It
/// goes over another bank, for the tracks it is meant for, in a stack
/// (stackSoundBanks()). An overdriven or a distortion guitar's program is heard
/// through a drive (ADR-0203), unless the instrument's name says it is driven
/// already.
///
/// Each note plays every region its key, velocity, controllers, keyswitch
/// and round robin (in turn, or by a random number per note) pick, through the region's envelope,
/// at the pitch of the key, moved by glides of its own: bends, slides and vibrato touch only the
/// notes of their key. A palm mute, a dead note, a harmonic, a tap, a slap or a pop plays on the
/// library's own keyswitch or controller for it, for that note alone, when
/// the library names one (techniques()); otherwise the sampler darkens,
/// shortens or softens the note as the built-in synthesizer does. A note
/// joined by a hammer-on or a pull-off plays the library's legato keyswitch
/// or its `trigger=legato` regions, and glides when it has neither; on a
/// fretted track a picked note is never legato (ADR-0070). Samples are
/// WAV or FLAC files, read into memory when the bank is made, on every core.
/// One of two channels that differ keeps both sides (ADR-0507), unless they do
/// not fit in the bank's memory averaged all of them as it did before.
///
/// Opened with LoadLimits::asPlayed it reads one sample for each stroke, and
/// the others as its sounds first need them, before the audio thread does
/// (TrackSound::goLive(), ADR-0512). They stay while the bank does.
///
/// On a percussion track a stroke plays the key the kit names after it
/// (`label_key91=Rimshot`, core::drumSound()), or else its General MIDI key,
/// and rings on past its note. A choke the kit does not name stops its cymbal.
/// A drum note on a key of the kit's own (core::drumKitKey()) plays that key.
/// SoundChoice::kit lists the keys: after the stroke's name the kit may say which
/// take of it a key is, `label_key99=Half-open hi-hat: tip 2`.
class SfzBank final : public SoundBank {
public:
    /// Sample identifiers are opaque keys, never file paths. No disk fallback.
    [[nodiscard]] static std::expected<std::shared_ptr<const SfzBank>, std::string>
    fromSamples(SfzProgram program, std::map<std::string, MonoRecording> samples, std::string name,
                const LoadLimits& limits = {});

    /// Reads an .sfz file and the samples it names. Samples that cannot be
    /// read are listed in missingSamples() and their regions left out. Fails
    /// with a message when the file cannot be read, no region is left, its
    /// samples do not fit in `limits` or those say to stop. BankLoader opens it
    /// for a program that plays several.
    [[nodiscard]] static std::expected<std::shared_ptr<const SfzBank>, std::string>
    open(const std::filesystem::path& path, const LoadLimits& limits = {});

    /// The same from a program already read, its samples found from `folder`.
    [[nodiscard]] static std::expected<std::shared_ptr<const SfzBank>, std::string>
    load(SfzProgram program, const std::filesystem::path& folder, std::string name,
         const LoadLimits& limits = {});

    /// The instrument's name: the file's, without its extension.
    [[nodiscard]] const std::string& name() const noexcept;

    /// The regions that play, the ones whose sample was read.
    [[nodiscard]] const SfzProgram& program() const noexcept;

    /// The samples that could not be read, as the file names them, sorted.
    [[nodiscard]] const std::vector<std::string>& missingSamples() const noexcept;

    /// How many samples of it have not been read and will not be: those missing
    /// and, of one that reads them as they are played, those that failed since.
    [[nodiscard]] std::size_t unreadSamples() const noexcept;

    /// How many strokes the audio thread has played with another sample for
    /// want of their own (LoadLimits::asPlayed): none, while each song is
    /// prepared before it plays (rehearse()).
    [[nodiscard]] std::size_t missedStrokes() const noexcept;

    /// How many samples it has read, those left for later out, and the bytes they
    /// take in memory, shared with the other instruments that play them.
    [[nodiscard]] std::size_t sampleCount() const noexcept;
    [[nodiscard]] std::size_t sampleBytes() const noexcept;
    /// The samples themselves, which expire once this and every sound made of it
    /// are gone. Their memory is free then, but for those another instrument
    /// plays.
    [[nodiscard]] std::weak_ptr<const void> samples() const noexcept;

    /// The library's keyswitches and controllers for the techniques.
    [[nodiscard]] const SfzTechniques& techniques() const noexcept;

    [[nodiscard]] SoundChoice choose(const core::Instrument& instrument) const override;
    [[nodiscard]] std::unique_ptr<TrackSound> make(const core::Instrument& instrument,
                                                   double sampleRate, bool driven) const override;

    explicit SfzBank(std::shared_ptr<const SfzData> data);

private:
    std::shared_ptr<const SfzData> data_;
};

} // namespace ghostnote::audio
