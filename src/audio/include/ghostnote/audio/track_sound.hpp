// SPDX-License-Identifier: AGPL-3.0-or-later
// The sound of a track as it plays, and what sounds are made of (ADR-0043).
#pragma once

#include <ghostnote/audio/synth.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace ghostnote::audio {

/// The sound of one track as it plays: what the renderer and the player strike
/// the track's notes on.
///
/// Every call is asked of whoever writes a sound: none has an answer of its
/// own here, so that a sound that plays through others cannot leave one out
/// unnoticed. One made here, not of others, starts from InstrumentSound; one
/// heard through something from WrappedSound; one of several from SoundSet.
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

    /// Strikes a note. A sound plays what it has of what the note asks (its
    /// touch, its string, its attack) and leaves the rest.
    virtual void noteOn(NoteStrike note) noexcept = 0;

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
    virtual void legato(int key, double cents, int velocity) noexcept = 0;

    /// Plays the notes struck from now on with General MIDI program
    /// `program` (ADR-0208), when it holds a sound for it; the notes still
    /// sounding keep theirs. A sound of one program has nothing to change.
    virtual void changeProgram(int program) noexcept = 0;

    /// Audio thread: its next frames are the song's from `frame` on, for a
    /// sound that follows the song itself (the whammy pedal's layer, ADR-0410,
    /// section 7); called before every block a player plays. A frame other
    /// than the one its last frames led to is a jump. Most sounds ignore it.
    virtual void position(std::int64_t frame) noexcept = 0;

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
    [[nodiscard]] virtual bool stereo() const noexcept = 0;

    /// Adds the next `left.size()` frames of each channel to `left` and
    /// `right`, which are as long as each other and apart. The two add up to
    /// the frames render() would give: what sounds in the middle is half in
    /// each, and so is all of a mono sound.
    virtual void renderStereo(std::span<float> left, std::span<float> right) noexcept = 0;

    /// Voices still sounding, released ones included, and anything else
    /// render() would still add: a paused player stops running a sound once
    /// it has none.
    [[nodiscard]] virtual std::size_t activeVoices() const noexcept = 0;
};

/// Adds the next `left.size()` frames of `sound`, rendered as one channel, to
/// the middle of `left` and `right`: how a mono sound answers renderStereo().
void renderInMiddle(TrackSound& sound, std::span<float> left, std::span<float> right) noexcept;

/// A sound made here, not of others, with what most of them answer: one
/// program, no samples for joined notes, no eye on the song, and one channel,
/// heard in the middle of two.
class InstrumentSound : public TrackSound {
public:
    void legato(int key, double cents, int velocity) noexcept override;
    void changeProgram(int program) noexcept override;
    void position(std::int64_t frame) noexcept override;
    [[nodiscard]] bool stereo() const noexcept override;
    void renderStereo(std::span<float> left, std::span<float> right) noexcept override;
};

/// Another sound heard through something. Every note goes to it as it comes;
/// what is heard of it is for the class derived from this one to say: how it
/// renders, and on how many channels.
class WrappedSound : public TrackSound {
public:
    explicit WrappedSound(std::unique_ptr<TrackSound> sound) noexcept;

    void noteOn(NoteStrike note) noexcept override;
    void noteOff(int key) noexcept override;
    void glide(int key, double cents, double seconds) noexcept override;
    void legato(int key, double cents, int velocity) noexcept override;
    void changeProgram(int program) noexcept override;
    void position(std::int64_t frame) noexcept override;
    void releaseAll() noexcept override;
    void reset() noexcept override;
    [[nodiscard]] std::size_t activeVoices() const noexcept override;

protected:
    [[nodiscard]] TrackSound& inner() const noexcept { return *sound_; }

private:
    std::unique_ptr<TrackSound> sound_;
};

/// Several sounds, each note struck on one of them: which one is for the class
/// derived from this one to say (noteOn(), through strikeOn()). A key's
/// release, glides and joined notes go to the sound that struck it last, and
/// every sound renders, so notes struck on one ring on through it. It is
/// stereo when any of them is; a mono one is then heard in the middle.
class SoundSet : public TrackSound {
public:
    /// At least one sound and at most 256, none null.
    explicit SoundSet(std::vector<std::unique_ptr<TrackSound>> sounds);

    void noteOff(int key) noexcept override;
    void glide(int key, double cents, double seconds) noexcept override;
    void legato(int key, double cents, int velocity) noexcept override;
    void position(std::int64_t frame) noexcept override;
    void releaseAll() noexcept override;
    void reset() noexcept override;
    void render(std::span<float> out) noexcept override;
    [[nodiscard]] bool stereo() const noexcept override { return stereo_; }
    void renderStereo(std::span<float> left, std::span<float> right) noexcept override;
    [[nodiscard]] std::size_t activeVoices() const noexcept override;

protected:
    /// Strikes `note` on sound `index`, which holds its key from now on.
    void strikeOn(std::size_t index, NoteStrike note) noexcept;

private:
    [[nodiscard]] TrackSound& holder(int key) const noexcept;

    std::vector<std::unique_ptr<TrackSound>> sounds_;
    std::vector<std::uint8_t> struck_; // by key: the sound that struck it last
    bool stereo_;
};

} // namespace ghostnote::audio
