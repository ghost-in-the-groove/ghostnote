// SPDX-License-Identifier: AGPL-3.0-or-later
// The sequencer: a song as it is played, in seconds (ADR-0017).
#pragma once

#include <ghostnote/audio/synth.hpp>
#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/percussion.hpp>
#include <ghostnote/core/performance.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/tempo_map.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace ghostnote::core {
class Song;
struct PitchTouch;
enum class MixParameter : std::uint8_t;
} // namespace ghostnote::core

namespace ghostnote::audio {

/// A written measure as it is played: its index in the song and when it
/// starts and ends, in seconds from the start of the performance.
struct PlayedMeasure {
    std::size_t measure = 0;
    double start = 0.0;
    double end = 0.0;
    friend bool operator==(const PlayedMeasure&, const PlayedMeasure&) = default;
};

/// A note as it is played, in seconds from the start of the performance,
/// with its articulations applied (ADR-0022): its key is the pitch it sounds
/// (a harmonic's partial), its velocity includes accents and ghosting, its end
/// staccato and let ring, and its touch says how the string is struck.
///
/// It knows where it is written (ADR-0211): note `note` of beat `beat` of its
/// voice in written measure `measure`, or of the beat's grace `grace - 1` when
/// `grace` is not 0, on `string` of a fretted staff (0 without a fret
/// position). Every note played from one written note points at it: each
/// attack of a tremolo, a trill or an ornament, and each pass of a repeat. A
/// tied chain plays as one note, which points at the chain's first note.
/// Indices take 32 bits, a voice's, a note's and a grace's 16,
/// so that a played note is 64 bytes, as it was before it knew its place.
struct PlayedNote {
    std::uint32_t track = 0;
    std::uint32_t staff = 0;
    std::uint8_t voice = 0;
    std::uint8_t palm : 7 = 0;   ///< NoteStrike's: how much of the palm is on the string
    bool eased : 1 = false;      ///< NoteStrike's: its pick only brushes the string
    std::uint8_t written = 0;    ///< NoteStrike's: the velocity its player strays from, or 0
    std::uint8_t leaves : 4 = 0; ///< ...and how the hand lets go of its string, or 0
    bool sustained : 1 = false;  ///< struck with the sustain pedal down (ADR-0516)
    bool hushed : 1 = false;     ///< a ghost note takes its string: the finger is not heard leaving
    /// `vibrates`, with the whammy bar.
    bool barShakes : 1 = false;
    bool palmed : 1 = false; ///< the palm of the picking hand stops it, not the finger that leaves
    std::uint32_t pass = 0;  ///< index in measures() of the played measure of its attack
    /// The written measure: measures()[pass].measure, or for a measure repeat
    /// (ADR-0102) the measure whose notes it plays.
    std::uint32_t measure = 0;
    std::uint32_t beat = 0;
    std::uint16_t grace = 0;
    std::uint16_t note = 0;
    core::NoteTiming timingOverride{};
    double start = 0.0;
    double end = 0.0;
    int key = 60; ///< sounding MIDI key; percussion: the General MIDI percussion key
    int velocity = 80;
    Touch touch : 2 = Touch::Normal;
    /// False when it continues the previous note on its string without a new
    /// attack: a hammer-on, a pull-off or the end of a legato slide (ADR-0023).
    bool struck : 1 = true;
    bool slideIn : 1 = false;
    bool slideOut : 1 = false;
    bool slideJoin : 1 = false;
    bool artificial : 1 = false;
    /// Its player shakes it a little though nothing says so (core::Track::smartArticulations()).
    bool vibrates : 1 = false;
    std::int8_t string = 0;    ///< below 0, where a hi-hat's pedal goes: use hatPedalTo()
    std::int8_t hatPedal = -1; ///< a hi-hat's that says it (core::HatPedal, ADR-0508)
    core::NoteVelocity velocityOverride{};
    /// The bass technique of the note's beat for the sampler and performed MIDI (ADR-0445).
    core::BassTechnique bass = core::BassTechnique::None;
    Attack pick = Attack::Auto;
    std::uint8_t drumArticulation = 0; // the strike, even when two share a MIDI pitch
    /// The key of its kit a drum is struck on: one of the kit's own
    /// (core::drumKitKey()), or the place of a hi-hat that says where its pedal
    /// is; 0 for a stroke every kit has.
    [[nodiscard]] int kitKey() const noexcept {
        return drumArticulation != 0 && (core::drumKitKey(key) || hatPedal >= 0) ? key : 0;
    }
    /// Where the pedal of a hi-hat has gone by the end of the note (ADR-0511), -1
    /// when it stays.
    [[nodiscard]] int hatPedalTo() const noexcept { return string < 0 ? string + 128 : -1; }
    void setHatPedalTo(int pedal) noexcept { string = static_cast<std::int8_t>(pedal - 128); }
    [[nodiscard]] int strikeKey() const noexcept {
        return drumArticulation ? drumArticulation : key;
    }
    friend bool operator==(const PlayedNote&, const PlayedNote&) = default;
};

/// How the hand that plays `note` of `song` moves its pitch (ADR-0513), for
/// core::pitchLine(): one way for every attack of a written note.
[[nodiscard]] core::PitchTouch pitchTouchOf(const core::Song& song, const PlayedNote& note);

/// NoteOff and NoteOn release and strike a note; Pitch moves the pitch of the
/// voice it struck (ADR-0023).
enum class EventKind : std::uint8_t { Pedal, NoteOff, NoteOn, Legato, Pitch, Program };

/// What a synthesizer is told, track by track: a key struck again on its
/// string while it sounds there is released and struck again, and released when
/// the last of its notes ends. The same key on two strings is two notes, and
/// every event says by `note.id` which strike it is about (ADR-0486); notes on
/// no string share their keys. A Pitch event moves the voice struck as `key` to `cents` above
/// that key over `glide` seconds (Synth::glide()): bends, slides and vibrato.
/// A Legato event sounds the next note on the string of the voice struck as
/// `key`, `cents` above that key, without picking it: a hammer-on, a pull-off
/// or the end of a legato slide, with that note's `velocity` (ADR-0070). Its
/// voice keeps answering to `key`. A Pedal event moves the pedal of a hi-hat
/// that rings to `note.hatPedal()` (ADR-0511). At one time, pedals come first,
/// then releases, attacks, notes joined, and pitch changes. A Program event plays the notes
/// struck after it with General MIDI program `key` (ADR-0208): playback makes
/// them from the track's program changes, after the releases at their time and
/// before the attacks; a sequence's events hold none.
struct NoteEvent {
    double time = 0.0; ///< seconds from the start of the performance
    std::uint32_t track = 0;
    float glide = 0.0f;     ///< Pitch: seconds to reach `cents`; 0 at once
    std::int16_t cents = 0; ///< Pitch: the offset to reach
    /// The key, the string and the strike every kind speaks of; for a NoteOn,
    /// all of how it is struck, and for a Legato, the velocity of the note
    /// joined.
    NoteStrike note{};
    EventKind kind = EventKind::NoteOn;
    friend bool operator==(const NoteEvent&, const NoteEvent&) = default;
};

/// A track's volume, pan or send as it is played (ADR-0191, ADR-0456): from
/// `time` seconds on, `value` (TrackMix's or TrackSends' range). A gradual point moves in a
/// straight line to the next point's value, reached at that point's time.
struct MixPoint {
    double time = 0.0;
    double value = 0.0;
    bool gradual = false;
    friend bool operator==(const MixPoint&, const MixPoint&) = default;
};

/// How one parameter of one effect of a chain changes as the song is played
/// (ADR-0342): the effect's changes of that parameter every time their
/// measure is played, ordered by time, as a volume's are (MixPoint).
struct EffectLane {
    std::size_t effect = 0;    ///< the effect's place in its chain
    std::size_t parameter = 0; ///< the parameter's place in effectParameters()
    std::vector<MixPoint> points{};
    friend bool operator==(const EffectLane&, const EffectLane&) = default;
};

/// How much of a track's sound goes into one of its rigs as the song is
/// played (ADR-0410, section 5): 1 while the rig is in force, 0 otherwise,
/// from a point at 0 s, each change of rig a sudden point where it starts,
/// every time its measure is played.
struct RigLane {
    core::RigId rig = 0;
    std::vector<MixPoint> points{};
    friend bool operator==(const RigLane&, const RigLane&) = default;
};

/// The place of a block's bypass among its parameters in a lane
/// (RigMotionLane::parameter): its values are 0 (on) and 1 (bypassed).
inline constexpr std::size_t kBypassLane = static_cast<std::size_t>(-1);

/// How one parameter of one block of a rig, or its bypass (kBypassLane),
/// moves as the song is played (ADR-0410, section 2): what core::rigValue()
/// answers worked out into the lanes of ADR-0342, so that the audio thread
/// learns nothing new. A macro's lane goes through each of its targets'
/// ranges, a snapshot's values are steps where its change plays, each in the
/// parameter's own units; a point is gradual where the lane that gives the
/// value moves in a straight line to the next.
struct RigMotionLane {
    core::RigBlockId block = 0; ///< the block's identifier
    std::size_t parameter = 0;  ///< its place in effectParameters(), or kBypassLane
    std::vector<MixPoint> points{};
    friend bool operator==(const RigMotionLane&, const RigMotionLane&) = default;
};

/// A tempo as the song is played: from `time` seconds on, `perWhole` seconds
/// a whole note.
struct TempoPoint {
    double time = 0.0;
    double perWhole = 0.0;
    friend bool operator==(const TempoPoint&, const TempoPoint&) = default;
};

/// The seconds a whole note lasts at `seconds` along `tempi` (ordered by
/// time): the first point's before it, `none` when there is no point.
[[nodiscard]] double perWholeAt(std::span<const TempoPoint> tempi, double seconds,
                                double none) noexcept;

/// The value at `seconds` of a volume or pan that changes at `points`
/// (ordered by time) and is `start` before the first of them.
[[nodiscard]] double mixValueAt(std::span<const MixPoint> points, double seconds,
                                double start) noexcept;

/// The playback speed's range: a quarter of the written tempo to twice it.
inline constexpr double kMinSpeed = 0.25;
inline constexpr double kMaxSpeed = 2.0;

/// The metronome's keys (General MIDI percussion): a high wood block on the
/// first beat of a measure, a low one on the others.
inline constexpr int kMetronomeAccentKey = 76;
inline constexpr int kMetronomeKey = 77;

/// How a song is played for practice (ADR-0024).
struct SequenceOptions {
    /// Times every written tempo, from kMinSpeed to kMaxSpeed (clamped; 1
    /// when it is not a number). Effects timed in seconds, such as vibrato
    /// and slides, keep their pace.
    double speed = 1.0;
    /// A click on every beat, as events on Sequence::metronomeTrack().
    bool metronome = false;
    /// Keeps what moves each voice's pitch as core::PerformedPitch for
    /// performedPitch() (ADR-0443): costs a list of the pitch events, so only
    /// the export that writes a channel a string asks for it.
    bool keepPitch = false;
};

/// The clicks before playback starts (ADR-0024): `clicks` of them,
/// `interval` seconds apart, the first one of every `perMeasure` higher (only
/// the very first for 0).
struct CountIn {
    int clicks = 0;
    double interval = 0.0;
    int perMeasure = 0;
    friend bool operator==(const CountIn&, const CountIn&) = default;
};

/// A song as it is played: its measures in play order (repeats unrolled,
/// core::Song::playOrder()), its notes and the note events for a
/// synthesizer, all in seconds. Every measure plays at the tempo written in
/// it, and a note lasts its length in whole notes over the measures played
/// after its attack. What a measure holds past its end sounds as far into the
/// measures played after it, over their own notes; past the last one, the song
/// goes on until it has sounded.
///
/// Built once, away from the audio thread; afterwards it is only read, so the
/// audio thread can read it without locks.
class Sequence {
public:
    explicit Sequence(const core::Song& song, SequenceOptions options = {});

    /// The speed played at, as clamped from the options.
    [[nodiscard]] double speed() const noexcept { return speed_; }
    /// Whether the metronome's clicks are among the events.
    [[nodiscard]] bool metronome() const noexcept { return metronome_; }
    /// The track the metronome's events are on: one past the song's last.
    [[nodiscard]] std::size_t metronomeTrack() const noexcept { return metronomeTrack_; }

    [[nodiscard]] const std::vector<PlayedMeasure>& measures() const noexcept { return measures_; }
    /// Ordered by start, then track, staff, voice and key.
    [[nodiscard]] const std::vector<PlayedNote>& notes() const noexcept { return notes_; }
    /// The time from which a start of playback has still to strike note `i` of notes(),
    /// though its attack is before it: the bar line of its measure, or where it is written
    /// when a human touch has moved it (ADR-0513).
    [[nodiscard]] double dueAt(std::size_t i) const noexcept {
        const double bar = measures_[notes_[i].pass].start;
        return due_.empty() ? bar : std::max(bar, due_[i]);
    }
    /// Where note `i` of notes() starts as written, wherever a human touch strikes it: the
    /// same time for the notes of a chord, but in a strum that is written.
    [[nodiscard]] double writtenAt(std::size_t i) const noexcept {
        return due_.empty() ? notes_[i].start : due_[i];
    }
    /// The events of `track` (the metronome's on metronomeTrack()), ordered by
    /// time, releases before attacks before pitch changes, then by key, then in
    /// the order they were struck; none for a track with none. What playback
    /// reads.
    [[nodiscard]] std::span<const NoteEvent> trackEvents(std::size_t track) const noexcept;
    /// How many events there are on every track.
    [[nodiscard]] std::size_t eventCount() const noexcept { return eventCount_; }
    /// Every track's events in one list, ordered by time, releases before
    /// attacks before pitch changes, then by track and key: merged on each
    /// call, for what needs a single list.
    [[nodiscard]] std::vector<NoteEvent> events() const;
    /// The notes() as core::PerformedNote, in the same order: what the MIDI
    /// export as it sounds writes (ADR-0440), which cannot read audio types.
    /// Notes whose key is outside MIDI's range, which playback does not
    /// strike either, are left out.
    [[nodiscard]] std::vector<core::PerformedNote> performance() const;
    /// The pitch events of every voice as core::PerformedPitch, by track and
    /// time, pointing at the notes of performance(); empty unless the sequence
    /// was made with SequenceOptions::keepPitch (ADR-0443).
    [[nodiscard]] std::vector<core::PerformedPitch> performedPitch() const;
    /// Seconds from the start to the end of the last played measure, or of
    /// what is written or played past it.
    [[nodiscard]] double duration() const noexcept { return duration_; }

    /// How `parameter` of `track` changes as the song is played (ADR-0191):
    /// each of the track's mix changes every time its measure is played,
    /// ordered by time; none for a track without any. Its program changes
    /// too (ADR-0208) and its sends' (ADR-0456).
    [[nodiscard]] std::span<const MixPoint> mixPoints(std::size_t track,
                                                      core::MixParameter parameter) const noexcept;

    /// The volume within the beats of `track` that fade or fall from a loud
    /// attack (ADR-0478), over its fader: points from 0 to 1 ordered by time,
    /// 1 before the first; none for a track without any.
    [[nodiscard]] std::span<const MixPoint> swell(std::size_t track) const noexcept;

    /// A lane read from `track`'s score (ADR-0427), in seconds like the other
    /// lanes: for LaneSource::Notes, whether a note of the track sounds,
    /// known ahead of time, as points from 0 to 1 (0 between notes; while
    /// one sounds, the velocity of the latest struck over 127, never 0); for
    /// LaneSource::Wah, where its wah marks put the pedal (ADR-0429): 1 open,
    /// 0 closed, held until the next mark, from a point at 0 s with the
    /// first mark's value, empty without marks. Only a track whose rigs hold
    /// a gate (notes) or a block that follows the lane has one (it may be
    /// empty); nothing for any other.
    [[nodiscard]] std::optional<std::span<const MixPoint>>
    scoreLane(std::size_t track, core::LaneSource source) const noexcept;

    /// How `track`'s sound goes into its rigs as the song is played
    /// (ADR-0410, section 5): a lane for each rig it plays (core::usedRigs()),
    /// in the order of its rigs; none for a track that does not change rig.
    [[nodiscard]] std::span<const RigLane> rigLanes(std::size_t track) const noexcept;

    /// How the blocks of rig `rig` of track `track` move as the song is
    /// played (ADR-0410, section 2): the lanes of the parameters and bypass
    /// flags that do not stand still, ordered by block and parameter; empty
    /// for a rig whose blocks do.
    [[nodiscard]] std::span<const RigMotionLane> rigMotion(std::size_t track,
                                                           core::RigId rig) const noexcept;

    /// The same for the blocks a rig makes at its source (core::madeAtSource()):
    /// the whammy pedal's position, 0 to 100, which bends its layer in the
    /// track's sound (ADR-0434). Kept apart because the chain does not run
    /// those blocks.
    [[nodiscard]] std::span<const RigMotionLane> sourceMotion(std::size_t track,
                                                              core::RigId rig) const noexcept;

    /// How the effects of the chain at `place` change as the song is played
    /// (ADR-0342): a lane for each parameter of an effect that has changes,
    /// by effect then parameter; none for a chain without any.
    [[nodiscard]] std::span<const EffectLane> effectLanes(core::ChainPlace place) const noexcept;

    /// The tempo as the song is played, by time: what an effect times in
    /// note values follows (ADR-0345).
    [[nodiscard]] std::span<const TempoPoint> tempi() const noexcept { return tempi_; }

    /// A count-in for playback from `seconds`: the beats of `measures` times the
    /// measure played there (its time signature's pulse), at the tempo there.
    /// Before the start, the first measure's; after the end, the last one's.
    /// No clicks when there is no measure.
    [[nodiscard]] CountIn countInAt(double seconds, int measures = 1) const noexcept;

    /// The index in measures() of the measure played at `seconds`: the first
    /// one for earlier times, the last one at its very end, and
    /// measures().size() after that or when there is none.
    [[nodiscard]] std::size_t playedMeasureAt(double seconds) const noexcept;

    /// The written measure played after the `played`th of measures() when
    /// playback leaves the order of the page there (ADR-0198): a repeat going
    /// back, an ending skipped, a sign or a coda; nothing when the measure
    /// written after it follows, or it is the last.
    [[nodiscard]] std::optional<std::size_t> jumpAfter(std::size_t played) const noexcept;

    /// When the place `share` of the way through the `played`th of measures(),
    /// as it is written (0 at its start, 1 at its end, clamped), is played: its
    /// fermatas held, its tempo changes and triplet feel followed, so that a
    /// note's place in the measure gives the time it starts. The end of the
    /// song for a `played` past the last.
    [[nodiscard]] double secondsIn(std::size_t played, double share) const noexcept;

    /// The inverse of secondsIn(): how far through the `played`th of
    /// measures(), as it is written, playback is at `seconds`, from 0 to 1.
    [[nodiscard]] double shareAt(std::size_t played, double seconds) const noexcept;

    /// secondsIn() of written measure `measure` the first time it is played;
    /// nothing when it never is.
    [[nodiscard]] std::optional<double> secondsAt(std::size_t measure,
                                                  double fraction) const noexcept;

    /// When written measures `first` to `last` play as a passage, a named
    /// loop's (ADR-0197): from the first time `first` starts to the end of
    /// the first `last` played from then on; nothing when either never plays
    /// then. `from` and `to` are how far into each it starts and ends, from 0
    /// to 1.
    [[nodiscard]] std::optional<std::pair<double, double>>
    passage(std::size_t first, std::size_t last, double from = 0.0, double to = 1.0) const noexcept;

    /// Equal when they play the same notes, written in the same places
    /// (ADR-0211): a song whose mix or title changed plays as before, so
    /// playback can carry on (ADR-0039).
    friend bool operator==(const Sequence&, const Sequence&) = default;

private:
    // The beats of a played measure: `count` of `length` whole notes.
    struct Pulse {
        double length = 0.0;
        int count = 0;
        friend bool operator==(const Pulse&, const Pulse&) = default;
    };

    // How time runs through a written measure beside its tempo: its length in
    // whole notes, and where its triplet feel plays what is written.
    struct Written {
        double length = 0.0;
        std::vector<core::PlayedPlace> places{};
        friend bool operator==(const Written&, const Written&) = default;
    };

    std::vector<PlayedMeasure> measures_;
    std::vector<PlayedNote> notes_;
    std::vector<double> due_; // by note, writtenAt(); empty without a human touch
    std::vector<std::vector<NoteEvent>> trackEvents_; // by track, the metronome's last
    // By track, then by core::MixParameter (volume, pan, program, the reverb's
    // send, the delay's); empty when no track has mix changes.
    std::vector<std::array<std::vector<MixPoint>, 5>> mixPoints_;
    std::vector<std::vector<MixPoint>> swells_; // by track, when any has one (ADR-0478)
    // By track, then by bus (reverb, delay, master); empty when no effect has
    // changes.
    std::vector<std::vector<EffectLane>> trackLanes_;
    std::array<std::vector<EffectLane>, 3> busLanes_;
    // By track, the notes lane (ADR-0427) of the tracks that need one; empty
    // when none does.
    std::array<std::vector<std::optional<std::vector<MixPoint>>>,
               core::kEnumCount<core::LaneSource>>
        scoreLanes_;
    // By track, the lanes into its rigs (ADR-0410); empty when no track
    // changes rig.
    std::vector<std::vector<RigLane>> rigLanes_;
    // By track, the motion of each rig that has some (ADR-0410, section 2).
    struct RigMotion {
        core::RigId rig = 0;
        std::vector<RigMotionLane> lanes{};
        std::vector<RigMotionLane> source{};
        friend bool operator==(const RigMotion&, const RigMotion&) = default;
    };
    std::vector<std::vector<RigMotion>> rigMotion_;
    // The pitch events by track and time as they are made, pointing at notes_
    // (performedPitch() points them at performance()); kept only on request.
    std::vector<core::PerformedPitch> pitched_;
    std::size_t eventCount_ = 0;
    double duration_ = 0.0;
    double speed_ = 1.0;
    core::TempoMap tempo_;         // of the song at speed_
    std::vector<Written> written_; // by written measure
    bool metronome_ = false;
    std::size_t metronomeTrack_ = 0;
    std::vector<TempoPoint> tempi_; // ordered by time
    std::vector<Pulse> pulses_;     // one per played measure
};

/// Where playback at `seconds` of `from` goes on in `to`: the same place in
/// the same played measure, as it is written, when both play the same measures
/// in the same order (another speed, a tempo edit), including the same share of
/// any time past the last measure; the same time otherwise. Always inside `to`,
/// at its end from the end of `from`.
[[nodiscard]] double carriedPosition(const Sequence& from, double seconds,
                                     const Sequence& to) noexcept;

} // namespace ghostnote::audio
