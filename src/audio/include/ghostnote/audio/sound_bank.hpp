// SPDX-License-Identifier: AGPL-3.0-or-later
// Sound banks: where the tracks of a song get their sound (ADR-0043).
#pragma once

#include <ghostnote/audio/synth.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>

namespace ghostnote::core {
struct Instrument;
}

namespace ghostnote::audio {

/// The sound of one track as it plays: what the renderer and the player strike
/// the track's notes on, with the calls of Synth.
///
/// Real-time safe: every call but the destructor never allocates, locks, logs,
/// throws or does I/O. The output depends only on the calls and the frames
/// between them, not on how render() splits them.
class TrackSound {
public:
    TrackSound() = default;
    virtual ~TrackSound() = default;
    TrackSound(const TrackSound&) = delete;
    TrackSound& operator=(const TrackSound&) = delete;
    TrackSound(TrackSound&&) = delete;
    TrackSound& operator=(TrackSound&&) = delete;

    /// Strikes a MIDI key (0-127) with a velocity (1-127) and a touch.
    virtual void noteOn(int key, int velocity, Touch touch) noexcept = 0;

    /// String 1 is the first string of the tablature. Zero leaves the
    /// choice to the instrument. Banks without string layers ignore it.
    virtual void noteOnString(int key, int velocity, Touch touch,
                              [[maybe_unused]] int string) noexcept {
        noteOn(key, velocity, touch);
    }

    virtual void noteOnAttack(int key, int velocity, Touch touch, int string,
                              [[maybe_unused]] Stroke attack) noexcept {
        noteOnString(key, velocity, touch, string);
    }

    /// Releases every note playing `key`.
    virtual void noteOff(int key) noexcept = 0;

    /// Moves the pitch of every note still holding `key` to `cents` from the
    /// key, in a straight line over `seconds` (at once for 0), as Synth::glide.
    virtual void glide(int key, double cents, double seconds) noexcept = 0;

    /// Sounds the note `cents` above `key` on the string of the notes still
    /// holding `key`, without picking it: a hammer-on, a pull-off or the end
    /// of a legato slide, at `velocity` (ADR-0070). The note keeps answering
    /// to `key`: later glides are from the key, and noteOff(key) releases it.
    /// A sound with no samples of its own for it moves the notes there at
    /// once, as glide(key, cents, 0) does.
    virtual void legato(int key, double cents, [[maybe_unused]] int velocity) noexcept {
        glide(key, cents, 0.0);
    }

    /// Plays the notes struck from now on with General MIDI program
    /// `program` (ADR-0208), when it holds a sound for it; the notes still
    /// sounding keep theirs. A sound of one program has nothing to change.
    virtual void changeProgram([[maybe_unused]] int program) noexcept {}

    /// Audio thread: its next frames are the song's from `frame` on, for a
    /// sound that follows the song itself (the whammy pedal's layer, ADR-0410,
    /// section 7); called before every block a player plays. A frame other
    /// than the one its last frames led to is a jump. Most sounds ignore it.
    virtual void position([[maybe_unused]] std::int64_t frame) noexcept {}

    /// Releases every note.
    virtual void releaseAll() noexcept = 0;

    /// Silences every note at once.
    virtual void reset() noexcept = 0;

    /// Adds the next `out.size()` mono frames to `out`.
    virtual void render(std::span<float> out) noexcept = 0;

    /// Whether it has two channels of its own (ADR-0207): a SoundFont places
    /// the notes of a preset left or right, a drum kit each of its drums, and
    /// some samples are recorded in stereo. Players render such a sound with
    /// renderStereo() and the track's pan balances its two sides; a mono
    /// sound is placed by the pan alone.
    [[nodiscard]] virtual bool stereo() const noexcept { return false; }

    /// Adds the next `left.size()` frames of each channel to `left` and
    /// `right`, which are as long as each other. The two add up to the frames
    /// render() would give: what sounds in the middle is half in each. A
    /// mono sound adds its frames to `left` alone, as render() does.
    virtual void renderStereo(std::span<float> left,
                              [[maybe_unused]] std::span<float> right) noexcept {
        render(left);
    }

    /// Voices still sounding, released ones included, and anything else
    /// render() would still add: a paused player stops running a sound once
    /// it has none.
    [[nodiscard]] virtual std::size_t activeVoices() const noexcept = 0;
};

/// Where tracks get their sound: the built-in synthesizer (builtinBank()) or
/// a SoundFont (ghostnote_audio_fluid). Shared between renderers and players and
/// used from several threads at once, so it never changes after it is made.
class SoundBank {
public:
    SoundBank() = default;
    virtual ~SoundBank() = default;
    SoundBank(const SoundBank&) = delete;
    SoundBank& operator=(const SoundBank&) = delete;
    SoundBank(SoundBank&&) = delete;
    SoundBank& operator=(SoundBank&&) = delete;

    /// A new sound for a track of `instrument` at `sampleRate`. Not real-time
    /// safe: it may allocate and read files.
    [[nodiscard]] virtual std::unique_ptr<TrackSound> sound(const core::Instrument& instrument,
                                                            double sampleRate) const = 0;

    /// What the sound for `instrument` is called, as `ghostnote-cli` prints it:
    /// the timbre's name for the built-in synthesizer ("guitar"), the
    /// preset's for a SoundFont.
    [[nodiscard]] virtual std::string soundName(const core::Instrument& instrument) const = 0;

    /// A new sound for a track of `instrument` that plays through a rig
    /// (ADR-0410): as sound(), without a drive the bank adds of its own
    /// (ADR-0203), which the rig takes the place of.
    [[nodiscard]] virtual std::unique_ptr<TrackSound>
    undrivenSound(const core::Instrument& instrument, double sampleRate) const {
        return sound(instrument, sampleRate);
    }

    /// What undrivenSound() is called, as soundName().
    [[nodiscard]] virtual std::string undrivenSoundName(const core::Instrument& instrument) const {
        return soundName(instrument);
    }

    /// What makes the sound for `instrument`: two banks that give the same
    /// source for an instrument make the same sound for it, so that a player
    /// keeps a track's sound when its bank changes only for other tracks. The
    /// bank itself, unless it hands the instrument to another bank. Compared
    /// only while the bank that gave it is alive.
    [[nodiscard]] virtual const void* source(const core::Instrument& instrument) const noexcept;
};

/// The built-in synthesizer as a sound bank: a Synth in the instrument's
/// timbre (timbreFor()). The bank every renderer and player starts with.
[[nodiscard]] std::shared_ptr<const SoundBank> builtinBank();

} // namespace ghostnote::audio
