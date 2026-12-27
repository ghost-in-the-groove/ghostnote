// SPDX-License-Identifier: AGPL-3.0-or-later
// The sound of a track as it plays, and what sounds are made of (ADR-0043).
#pragma once

#include <ghostnote/audio/note_table.hpp>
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

    /// Releases `note` (ADR-0486).
    virtual void noteOff(NoteRef note) noexcept = 0;

    /// `next` is about to be struck on another sound of the track: a sound
    /// struck as strings are lets go what the string of `next` was playing on
    /// it (soundByString()). One that knows its notes by key has nothing to do.
    virtual void takeString(NoteStrike next) noexcept = 0;

    /// Moves the pitch of `note`, still held, to `cents` from its key, in a
    /// straight line over `seconds` (at once for 0), as Synth::glide.
    virtual void glide(NoteRef note, double cents, double seconds) noexcept = 0;

    /// Sounds the note `cents` above the key of `note`, still held, on its
    /// string, without picking it: a hammer-on, a pull-off or the end of a
    /// legato slide, at `note`'s velocity (ADR-0070). It is still `note`: later
    /// glides are from its key, and its release ends it. A sound with no
    /// samples of its own for it moves the note there at once, as
    /// glide(note, cents, 0) does.
    virtual void legato(NoteStrike note, double cents) noexcept = 0;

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

    /// Plays everything at `gain` times its own level, 1 to start with. Told
    /// once, before its first note, off the audio thread: a sound multiplies
    /// by a gain already, so its level costs nothing a frame (ADR-0506).
    virtual void setLevel(float gain) noexcept = 0;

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
    void takeString(NoteStrike next) noexcept override;
    void legato(NoteStrike note, double cents) noexcept override;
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
    void noteOff(NoteRef note) noexcept override;
    void takeString(NoteStrike next) noexcept override;
    void glide(NoteRef note, double cents, double seconds) noexcept override;
    void legato(NoteStrike note, double cents) noexcept override;
    void changeProgram(int program) noexcept override;
    void position(std::int64_t frame) noexcept override;
    void releaseAll() noexcept override;
    void reset() noexcept override;
    void setLevel(float gain) noexcept override;
    [[nodiscard]] std::size_t activeVoices() const noexcept override;

protected:
    [[nodiscard]] TrackSound& inner() const noexcept { return *sound_; }

private:
    std::unique_ptr<TrackSound> sound_;
};

/// `sound`, which tells the notes it holds apart by their identity, struck as
/// strings are (ADR-0486): striking a string ends what it was playing, and the
/// others ring on.
[[nodiscard]] std::unique_ptr<TrackSound> soundByString(std::unique_ptr<TrackSound> sound);

/// `sound`, which knows its notes by their keys alone, told of a track's notes
/// as one hand on a keyboard plays them (ADR-0486): notes of one key struck
/// together are one, a key struck again while held is let go first, and it is
/// let go with the last of its notes. It never sees an identity.
[[nodiscard]] std::unique_ptr<TrackSound> soundByKey(std::unique_ptr<TrackSound> sound);

/// Several sounds, each note struck on one of them: which one is for the class
/// derived from this one to say (noteOn(), through strikeOn()). A note's
/// release, glides and joined notes go to the sound that struck it, and
/// every sound renders, so notes struck on one ring on through it. It is
/// stereo when any of them is; a mono one is then heard in the middle.
class SoundSet : public TrackSound {
public:
    /// At least one sound and at most 256, none null.
    explicit SoundSet(std::vector<std::unique_ptr<TrackSound>> sounds);

    void noteOff(NoteRef note) noexcept override;
    void takeString(NoteStrike next) noexcept override;
    void glide(NoteRef note, double cents, double seconds) noexcept override;
    void legato(NoteStrike note, double cents) noexcept override;
    void position(std::int64_t frame) noexcept override;
    void releaseAll() noexcept override;
    void reset() noexcept override;
    void setLevel(float gain) noexcept override;
    void render(std::span<float> out) noexcept override;
    [[nodiscard]] bool stereo() const noexcept override { return stereo_; }
    void renderStereo(std::span<float> left, std::span<float> right) noexcept override;
    [[nodiscard]] std::size_t activeVoices() const noexcept override;

protected:
    /// Strikes `note` on sound `index`, which holds it from now on, its string
    /// taken from the others.
    void strikeOn(std::size_t index, NoteStrike note) noexcept;

private:
    // The sound that struck `note`, or for one struck on none, such as before
    // a seek, the one struck last.
    [[nodiscard]] TrackSound& holder(NoteRef note) noexcept;

    std::vector<std::unique_ptr<TrackSound>> sounds_;
    NoteTable<std::uint8_t> struck_; // the sound that struck each note held
    std::uint8_t last_ = 0;          // the one struck last
    bool stereo_;
};

} // namespace ghostnote::audio
