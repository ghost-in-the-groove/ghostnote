// SPDX-License-Identifier: AGPL-3.0-or-later
// The sound of a track as it plays, and what sounds are made of (ADR-0043).
#pragma once

#include <ghostnote/audio/note_table.hpp>
#include <ghostnote/audio/synth.hpp>
#include <ghostnote/core/percussion.hpp>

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

    /// How many frames before its time `note` is to be struck with
    /// noteOnAhead(): a recorded pluck that opens with the rub of the pick on
    /// the string starts that early. 0 for most sounds. Off the audio thread,
    /// before the first note.
    [[nodiscard]] virtual std::int64_t leadOf(NoteStrike note) const noexcept = 0;

    /// Strikes a note whose time comes `frames` from now, up to its leadOf():
    /// what comes before the note sounds now, as much of it as fits, over the
    /// end of what its string was playing.
    virtual void noteOnAhead(NoteStrike note, std::int64_t frames) noexcept = 0;

    /// Ends a note where one struck ahead begins, as early as that one: it
    /// fades under what comes before it, with no release of its own.
    virtual void noteOffAhead(NoteRef note) noexcept = 0;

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

    /// The pedal of `note`, a hi-hat still held, is now at `pedal`
    /// (core::HatPedal, ADR-0511). A sound without the hat at several openings
    /// leaves it ringing as it was struck.
    virtual void pedal(NoteRef /*note*/, int /*pedal*/) noexcept {}

    /// Whether it has the sound of the finger dragging the string of `note`
    /// from the fret before to `key`, `up` the neck or down it; for a note
    /// with slideOut, the whole slide off `key` that way, and for one with
    /// slideIn, the noise of the finger alone as it passes `key`. Off the audio
    /// thread, which may be running the sound.
    [[nodiscard]] virtual bool drags(NoteStrike note, int key, bool up) const noexcept = 0;

    /// Drags the finger that holds `note` to the fret `cents` above its key, on
    /// its way along the string or at its end, at `note`'s velocity: only of a
    /// sound that drags() there. The legato() of a slide's own note then finds
    /// it there. With slideOut it leaves the note for good, that way. With
    /// slideIn the note sounds on, and only the finger on that fret is heard.
    virtual void drag(NoteStrike note, double cents) noexcept = 0;

    /// Whether it has a hammer-on (`up`) or a pull-off of its own to `key` on
    /// the string of `note`, for legato(); for a note with slideIn, the whole
    /// slide into it from below (`up`) or above, which a strike with slideJoin
    /// plays. Off the audio thread, as drags().
    [[nodiscard]] virtual bool joins(NoteStrike note, int key, bool up) const noexcept = 0;

    /// The key it plays the pick scraped along the strings with, -1 for none.
    [[nodiscard]] virtual int scrapeKey() const noexcept = 0;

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

    /// From now on it only notes the samples that what it is told may need, where
    /// its bank left them for later (SoundChoice::asPlayed), and sounds nothing:
    /// a song told to it so, all its notes at once, has them read by goLive().
    virtual void rehearse() = 0;

    /// From now on the audio thread plays it, and it reads no file, those it
    /// rehearsed read first. One not told so may read the samples a note needs as
    /// it is struck, and waits for them.
    virtual void goLive() noexcept = 0;

    /// The groups of microphones of a sampled kit are now as loud as `levels`
    /// says, and those it leaves out as the kit has them (ADR-0515). Told by the
    /// control thread, also while the audio thread plays the sound: what rings
    /// follows, without a click. Most sounds have none.
    virtual void setMicrophones(std::span<const core::DrumMicrophone> levels) noexcept = 0;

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
    [[nodiscard]] std::int64_t leadOf(NoteStrike note) const noexcept override;
    void noteOnAhead(NoteStrike note, std::int64_t frames) noexcept override;
    void noteOffAhead(NoteRef note) noexcept override;
    void takeString(NoteStrike next) noexcept override;
    void legato(NoteStrike note, double cents) noexcept override;
    [[nodiscard]] bool drags(NoteStrike note, int key, bool up) const noexcept override;
    void drag(NoteStrike note, double cents) noexcept override;
    [[nodiscard]] bool joins(NoteStrike note, int key, bool up) const noexcept override;
    [[nodiscard]] int scrapeKey() const noexcept override;
    void changeProgram(int program) noexcept override;
    void position(std::int64_t frame) noexcept override;
    void rehearse() override {}
    void goLive() noexcept override {}
    void setMicrophones(std::span<const core::DrumMicrophone> levels) noexcept override;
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
    [[nodiscard]] std::int64_t leadOf(NoteStrike note) const noexcept override;
    void noteOnAhead(NoteStrike note, std::int64_t frames) noexcept override;
    void noteOffAhead(NoteRef note) noexcept override;
    void noteOff(NoteRef note) noexcept override;
    void takeString(NoteStrike next) noexcept override;
    void glide(NoteRef note, double cents, double seconds) noexcept override;
    void pedal(NoteRef note, int pedal) noexcept override;
    void legato(NoteStrike note, double cents) noexcept override;
    [[nodiscard]] bool drags(NoteStrike note, int key, bool up) const noexcept override;
    void drag(NoteStrike note, double cents) noexcept override;
    [[nodiscard]] bool joins(NoteStrike note, int key, bool up) const noexcept override;
    [[nodiscard]] int scrapeKey() const noexcept override;
    void changeProgram(int program) noexcept override;
    void position(std::int64_t frame) noexcept override;
    void releaseAll() noexcept override;
    void reset() noexcept override;
    void setLevel(float gain) noexcept override;
    void rehearse() override;
    void goLive() noexcept override;
    void setMicrophones(std::span<const core::DrumMicrophone> levels) noexcept override;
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

    /// 0: which sound strikes the note is only known when it is struck.
    [[nodiscard]] std::int64_t leadOf(NoteStrike note) const noexcept override;
    void noteOnAhead(NoteStrike note, std::int64_t frames) noexcept override;
    void noteOffAhead(NoteRef note) noexcept override;
    void noteOff(NoteRef note) noexcept override;
    void takeString(NoteStrike next) noexcept override;
    void glide(NoteRef note, double cents, double seconds) noexcept override;
    void pedal(NoteRef note, int pedal) noexcept override;
    void legato(NoteStrike note, double cents) noexcept override;
    /// False, as leadOf() is 0.
    [[nodiscard]] bool drags(NoteStrike note, int key, bool up) const noexcept override;
    void drag(NoteStrike note, double cents) noexcept override;
    [[nodiscard]] bool joins(NoteStrike note, int key, bool up) const noexcept override;
    [[nodiscard]] int scrapeKey() const noexcept override;
    void position(std::int64_t frame) noexcept override;
    void releaseAll() noexcept override;
    void reset() noexcept override;
    void setLevel(float gain) noexcept override;
    void rehearse() override;
    void goLive() noexcept override;
    void setMicrophones(std::span<const core::DrumMicrophone> levels) noexcept override;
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
