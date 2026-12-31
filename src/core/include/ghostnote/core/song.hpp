// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <ghostnote/core/colour.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/layout_settings.hpp>
#include <ghostnote/core/measure.hpp>
#include <ghostnote/core/measure_layout.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/names.hpp>
#include <ghostnote/core/pitch.hpp>
#include <ghostnote/core/playing_style.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/shared_value.hpp>
#include <ghostnote/core/signature.hpp>
#include <ghostnote/core/tempo.hpp>
#include <ghostnote/core/tuning.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace ghostnote::core {

/// The members of Song, Track and Staff listed one by one. Only the writers'
/// conformance suite defines it, so that a member added does not compile until
/// each writer has decided what to do with it (ADR-0397).
struct Members;

/// One staff of a track: its measures and, for fretted instruments, the tuning
/// and capo. Tablature is a view of a fretted staff (ADR-0004). The number of
/// measures is controlled by the Song.
class Staff {
public:
    /// Throws std::invalid_argument for a capo outside 0..Tuning::kMaxFret.
    explicit Staff(Clef clef = Clef::Treble, std::optional<Tuning> tuning = std::nullopt,
                   int capo = 0);

    /// The staff's own clef: the one in force until a measure changes it.
    [[nodiscard]] Clef clef() const noexcept { return clef_; }
    void setClef(Clef clef) noexcept { clef_ = clef; }

    /// The clef in force at measure m: the latest change at or before it
    /// (Measure::clef, ADR-0087), else the staff's own. Throws
    /// std::out_of_range for a missing measure.
    [[nodiscard]] Clef clefAt(std::size_t m) const;

    /// The staff's own tuning: the one its strings start with, in force until
    /// a measure changes it (ADR-0201); none for a staff without strings.
    [[nodiscard]] const std::optional<Tuning>& tuning() const noexcept { return tuning_; }
    [[nodiscard]] bool isFretted() const noexcept { return tuning_.has_value(); }
    [[nodiscard]] int capo() const noexcept { return capo_; }

    /// Gives the staff another tuning (none: no strings) and capo. Its notes keep
    /// their positions; makeRetune moves them with it. Throws
    /// std::invalid_argument for a capo outside 0..Tuning::kMaxFret.
    void setTuning(std::optional<Tuning> tuning, int capo = 0);

    /// The tuning in force at measure m: the latest change at or before it
    /// (Measure::tuning, ADR-0201), else the staff's own; null for a staff
    /// without strings. It points into the staff, valid until the staff
    /// changes. Throws std::out_of_range for a missing measure.
    [[nodiscard]] const Tuning* tuningAt(std::size_t m) const;

    [[nodiscard]] std::size_t measureCount() const noexcept { return measures_.size(); }

    /// Throws std::out_of_range for a missing measure.
    [[nodiscard]] Measure& measure(std::size_t index);
    [[nodiscard]] const Measure& measure(std::size_t index) const;

    /// The measure as the staff's copies share it (ADR-0051), so that a
    /// command keeps it or puts it back without copying it. Throws
    /// std::out_of_range for a missing measure.
    [[nodiscard]] const SharedValue<Measure>& sharedMeasure(std::size_t index) const;
    /// Exchanges measure `index` and `other`, each shared as it was: nothing
    /// is copied. Throws std::out_of_range for a missing measure.
    void swapMeasure(std::size_t index, SharedValue<Measure>& other);

    /// The note played at `fret` on `string` (frets relative to the capo) under
    /// the staff's own tuning, spelled with `preference`. Throws
    /// std::logic_error on a staff without a tuning and std::out_of_range for a
    /// position off the neck.
    [[nodiscard]] Note
    frettedNote(int string, int fret,
                SpellingPreference preference = SpellingPreference::Sharps) const;

    /// The same under the tuning in force at measure m (ADR-0201). Throws
    /// std::out_of_range for a missing measure too.
    [[nodiscard]] Note
    frettedNoteAt(std::size_t m, int string, int fret,
                  SpellingPreference preference = SpellingPreference::Sharps) const;

    friend bool operator==(const Staff&, const Staff&) = default;

private:
    friend class Song;
    friend struct Members;

    Clef clef_;
    std::optional<Tuning> tuning_;
    int capo_ = 0;
    // Shared with the staff's copies until either changes one (ADR-0051).
    std::vector<SharedValue<Measure>> measures_;
};

/// One instrument with one or more staves.
/// How a track sits in the mix (ADR-0020): what the mixer shows and playback
/// follows. A fader position, not a gain: playback turns it into one.
struct TrackMix {
    /// General MIDI's default channel volume (100 of 127), rounded.
    static constexpr double kDefaultVolume = 0.8;

    double volume = kDefaultVolume; ///< from 0 (silent) to 1
    double pan = 0.0;               ///< from -1 (left) through 0 (centre) to 1 (right)
    bool mute = false;
    bool solo = false;
    /// Whether its two sides are heard as one, their sum, which the pan then
    /// places as a mono track's. A sound with one side stays as it is.
    bool mono = false;

    /// Whether a track with this mix sounds when `anySolo` tracks of its song
    /// are soloed: it is not muted and, when any is soloed, it is one of them.
    [[nodiscard]] bool audible(bool anySolo) const noexcept { return !mute && (solo || !anySolo); }

    friend bool operator==(const TrackMix&, const TrackMix&) = default;
};

/// What a mix change sets (ADR-0191): the fader or the pan of TrackMix, or
/// the General MIDI program the track plays (ADR-0208), as Guitar Pro's mix
/// table holds them together.
enum class MixParameter : std::uint8_t {
    Volume,
    Pan,
    Program,
    ReverbSend,
    DelaySend,
};
template <>
struct EnumNames<MixParameter> {
    static constexpr auto kNames =
        std::to_array<std::string_view>({"volume", "pan", "program", "reverb-send", "delay-send"});
};
static_assert(namesEnd(MixParameter::DelaySend));

/// A track's volume, pan or send changing during the song (ADR-0191,
/// ADR-0456): from `offset` whole notes into `measure` on, the parameter is
/// `value`, in TrackMix's range (volume 0 to 1, pan -1 to 1) or TrackSends'
/// (0 to 1). A gradual change moves from
/// there to the next change of the same parameter, reached at that change; with
/// none after it, it holds. Before a parameter's first change, TrackMix holds.
/// A program change (ADR-0208) is a whole number from 0 to 127 and never
/// gradual; before the first one, the instrument's program holds. Before a
/// send's first change, the track's TrackSends holds.
struct MixChange {
    std::size_t measure = 0;
    Fraction offset{};
    MixParameter parameter = MixParameter::Volume;
    double value = 0.0;
    bool gradual = false;

    friend bool operator==(const MixChange&, const MixChange&) = default;
};

/// True when `a` comes before `b` in a track's list of mix changes: by
/// measure, offset, then parameter.
[[nodiscard]] bool mixChangeBefore(const MixChange& a, const MixChange& b) noexcept;

class Track;

/// Roughly how many bytes `track` holds: its staves' measures
/// (approximateBytes(const Measure&)) and its own objects (ADR-0121).
[[nodiscard]] std::size_t approximateBytes(const Track& track) noexcept;

class Track {
public:
    /// Throws std::invalid_argument when `staves` is empty.
    Track(std::string name, Instrument instrument, std::vector<Staff> staves);

    /// A new track with the preset's instrument, clefs and tuning.
    [[nodiscard]] static Track fromPreset(const InstrumentPreset& preset);

    [[nodiscard]] const std::string& name() const noexcept { return name_; }
    void setName(std::string name) { name_ = std::move(name); }

    /// Optional label for narrow track lists (ADR-0460).
    [[nodiscard]] const std::string& shortName() const noexcept { return shortName_; }
    void setShortName(std::string name) { shortName_ = std::move(name); }

    /// The chosen instrument silhouette or icon key override, empty for automatic (ADR-0474).
    [[nodiscard]] const std::string& icon() const noexcept { return icon_; }
    void setIcon(std::string key) { icon_ = std::move(key); }
    void swapIcon(std::string& key) noexcept { icon_.swap(key); }

    /// How its strings are plucked where nothing is written (ADR-0495); Auto
    /// is the instrument's own way. playingStyleOf() is the one it plays in.
    [[nodiscard]] PlayingStyle playingStyle() const noexcept { return playingStyle_; }
    void setPlayingStyle(PlayingStyle style) noexcept { playingStyle_ = style; }

    /// Whether a sampled instrument takes its takes of a note by turns and
    /// changes each a little, so that a repeated note is never the same sound
    /// twice (ADR-0495).
    [[nodiscard]] bool variedTakes() const noexcept { return variedTakes_; }
    void setVariedTakes(bool varied) noexcept { variedTakes_ = varied; }

    /// Whether a sampled instrument plays takes of its own, not those of
    /// another track on the same library, so that two on one part sound as two
    /// players (ADR-0495).
    [[nodiscard]] bool doubled() const noexcept { return doubled_; }
    void setDoubled(bool on) noexcept { doubled_ = on; }

    /// Whether it is played as a person plays it, no two notes quite alike in
    /// time and force (ADR-0513).
    [[nodiscard]] bool humanTouch() const noexcept { return humanTouch_; }
    void setHumanTouch(bool on) noexcept { humanTouch_ = on; }

    /// Whether the player chooses the articulations the score leaves open, as
    /// where a hi-hat is struck or a vibrato on a long note (ADR-0514).
    [[nodiscard]] bool smartArticulations() const noexcept { return smartArticulations_; }
    void setSmartArticulations(bool on) noexcept { smartArticulations_ = on; }

    /// The colour it shows in, in the window's lists, lanes and panels
    /// (ADR-0419). A track in a song always has one: Song::insertTrack()
    /// gives one without nextTrackColour(). Until then a track may have none
    /// and answers the first of trackColours().
    [[nodiscard]] Colour colour() const noexcept;
    [[nodiscard]] bool hasColour() const noexcept { return colour_.has_value(); }
    void setColour(Colour colour) noexcept { colour_ = colour; }

    [[nodiscard]] const Instrument& instrument() const noexcept { return instrument_; }
    void swapDrumKit(SharedOptional<DrumKit>& kit) {
        if (instrument_.kind != InstrumentKind::Percussion) {
            throw std::invalid_argument("Only a percussion track can have a drum kit");
        }
        std::swap(instrument_.kit, kit);
    }
    /// Gives the track another General MIDI program (ADR-0206): the sound it
    /// plays with, its kind, staves and notes as they are. Throws
    /// std::invalid_argument outside 0 to 127, and on a drum track, which
    /// plays the kit whatever its program.
    void setMidiProgram(int program);
    /// Changes only what the instrument and its kit's sounds are called, not
    /// what they play: `kit` is the track's own with other names.
    void setInstrumentText(std::string name, SharedOptional<DrumKit> kit) {
        instrument_.name = std::move(name);
        instrument_.kit = std::move(kit);
    }

    [[nodiscard]] const TrackMix& mix() const noexcept { return mix_; }
    /// Throws std::invalid_argument when the volume is outside [0, 1] or the pan
    /// outside [-1, 1] (or either is not a number).
    void setMix(const TrackMix& mix);

    /// How the volume and pan change during the song (ADR-0191), in order
    /// (mixChangeBefore()), at most one per position and parameter.
    /// Song::setMixChanges() sets them; they move with their measures.
    [[nodiscard]] const std::vector<MixChange>& mixChanges() const noexcept { return mixChanges_; }

    /// The effects its sound goes through before its fader and pan (ADR-0340),
    /// in order. Song::setEffects() sets them.
    [[nodiscard]] const std::vector<Effect>& effects() const noexcept { return effects_; }

    /// Its rigs (ADR-0410), at most kMaxRigs: the first is its sound from
    /// the start. Song::setRigs() sets them.
    [[nodiscard]] const std::vector<Rig>& rigs() const noexcept { return rigs_; }

    /// Where it changes rig during the song (ADR-0410, section 5), in order
    /// (rigChangeBefore()), at most one a place, each naming one of its
    /// rigs. Song::setRigChanges() sets them; they move with their measures.
    [[nodiscard]] const std::vector<RigChange>& rigChanges() const noexcept { return rigChanges_; }

    /// How much of it goes to the song's reverb and delay buses (ADR-0340).
    [[nodiscard]] const TrackSends& sends() const noexcept { return sends_; }
    /// Throws std::invalid_argument as checkSends() does; the track keeps its
    /// sends then.
    void setSends(const TrackSends& sends);

    [[nodiscard]] std::size_t staffCount() const noexcept { return staves_.size(); }

    /// Throws std::out_of_range for a missing staff.
    [[nodiscard]] Staff& staff(std::size_t index);
    [[nodiscard]] const Staff& staff(std::size_t index) const;

    /// The measure layouts used when staves of this track only are shown
    /// (ADR-0152): none, or one per measure. Song::setMeasureLayouts() sets them.
    [[nodiscard]] const MeasureLayouts& measureLayouts() const noexcept { return layouts_; }

    friend bool operator==(const Track&, const Track&) = default;

private:
    friend class Song;
    friend struct Members;

    std::string name_;
    std::string shortName_;
    std::string icon_;
    std::optional<Colour> colour_;
    PlayingStyle playingStyle_ = PlayingStyle::Auto;
    bool variedTakes_ = true;
    bool doubled_ = false;
    bool humanTouch_ = false;
    bool smartArticulations_ = false;
    Instrument instrument_;
    std::vector<Staff> staves_;
    TrackMix mix_;
    std::vector<MixChange> mixChanges_;
    MeasureLayouts layouts_;
    std::vector<Effect> effects_;
    TrackSends sends_;
    std::vector<Rig> rigs_;
    std::vector<RigChange> rigChanges_;
};

/// Where a jump sends the music back to (ADR-0049).
enum class JumpTo : std::uint8_t {
    None,
    Start,      ///< da capo (D.C.): the first measure
    Segno,      ///< dal segno (D.S.): the nearest segno before the jump
    SegnoSegno, ///< dal segno segno (D.S.S.): the nearest segno segno before it
};
template <>
struct EnumNames<JumpTo> {
    static constexpr auto kNames =
        std::to_array<std::string_view>({"none", "da-capo", "dal-segno", "dal-segno-segno"});
};
static_assert(namesEnd(JumpTo::SegnoSegno));

/// Where the music ends, or leaves for a coda, once a jump was taken.
enum class JumpThen : std::uint8_t {
    End,        ///< plays on to the end of the song
    Fine,       ///< al Fine: ends with the first measure marked fine
    Coda,       ///< al Coda: leaves the measure marked to coda for the coda sign
    DoubleCoda, ///< al Double Coda: the same with the double coda signs
};
template <>
struct EnumNames<JumpThen> {
    static constexpr auto kNames =
        std::to_array<std::string_view>({"end", "al-fine", "al-coda", "al-double-coda"});
};
static_assert(namesEnd(JumpThen::DoubleCoda));

/// A navigation sign of a measure (ADR-0049), each a flag of MeasureHeader
/// (signFlag()): the signs that open it, where jumps go, then what closes it.
enum class NavigationSign : std::uint8_t {
    Segno,
    SegnoSegno,
    Coda,
    DoubleCoda,
    Fine,
    ToCoda,
    ToDoubleCoda,
};
template <>
struct EnumNames<NavigationSign> {
    static constexpr auto kNames = std::to_array<std::string_view>(
        {"segno", "segno-segno", "coda", "double-coda", "fine", "to-coda", "to-double-coda"});
};
static_assert(namesEnd(NavigationSign::ToDoubleCoda));

/// Song-wide information about one measure, shared by every staff. Tempo changes,
/// repeats (ADR-0016), signs and jumps (ADR-0049) live here so they move with
/// their measure.
struct MeasureHeader {
    /// Alternate endings name times through a repeat from 1 to this.
    static constexpr int kMaxEnding = 8;

    TimeSignature timeSignature{};
    KeySignature keySignature{};             // concert key
    std::vector<TempoChange> tempoChanges{}; // ascending offsets inside the measure
    /// A start repeat barline opens the measure.
    bool repeatStart = false;
    /// 2 or more when an end repeat barline closes the measure: how many times
    /// its section is played. 0 (or 1) for none.
    std::uint8_t repeatTimes = 0;
    /// The measure belongs to the alternate endings of these times through the
    /// repeat: bit n - 1 for the n-th time. 0 for a measure played every time.
    std::uint8_t alternateEndings = 0;
    /// A double barline closes the measure, the end of a section (ADR-0103);
    /// an end repeat, or the song's final barline, shows instead of it.
    bool doubleBar = false;
    /// How the measure plays the pairs of a note value (ADR-0104).
    TripletFeel tripletFeel = TripletFeel::None;

    // Signs that open the measure: where jumps go.
    bool segno = false;
    bool segnoSegno = false;
    bool coda = false;
    bool doubleCoda = false;
    // What closes the measure, after its repeat (if any) is done.
    bool fine = false;         ///< after a jump al Fine, the music ends here
    bool toCoda = false;       ///< after a jump al Coda, the music leaves here for the coda
    bool toDoubleCoda = false; ///< after a jump al Double Coda, for the double coda
    JumpTo jump = JumpTo::None;
    JumpThen jumpThen = JumpThen::End;

    /// The name of the section of the song that starts here ("Intro",
    /// "Chorus"; ADR-0062), empty when none does.
    std::string section{};

    /// True when an end repeat barline closes the measure.
    [[nodiscard]] bool repeatEnd() const noexcept { return repeatTimes >= 2; }
    /// True when the measure is played the `time`-th time through its repeat.
    [[nodiscard]] bool playedOnTime(int time) const noexcept {
        return alternateEndings == 0 ||
               (time >= 1 && time <= kMaxEnding &&
                ((static_cast<unsigned>(alternateEndings) >> static_cast<unsigned>(time - 1)) &
                 1U) != 0);
    }

    /// The header a new measure after this one starts with: same meter, key
    /// and triplet feel, no events.
    [[nodiscard]] MeasureHeader continuation() const {
        return MeasureHeader{.timeSignature = timeSignature,
                             .keySignature = keySignature,
                             .tripletFeel = tripletFeel};
    }

    friend bool operator==(const MeasureHeader&, const MeasureHeader&) = default;
};

/// The flag of MeasureHeader that holds a navigation sign, and its name there.
struct SignFlag {
    bool MeasureHeader::* flag;
    std::string_view field; ///< as MeasureHeader spells it: "segnoSegno"
};

/// The flags of the navigation signs, in the order of NavigationSign: the one
/// list of them that everything reading or writing the signs goes through.
inline constexpr std::array<SignFlag, kEnumCount<NavigationSign>> kSignFlags{{
    {.flag = &MeasureHeader::segno, .field = "segno"},
    {.flag = &MeasureHeader::segnoSegno, .field = "segnoSegno"},
    {.flag = &MeasureHeader::coda, .field = "coda"},
    {.flag = &MeasureHeader::doubleCoda, .field = "doubleCoda"},
    {.flag = &MeasureHeader::fine, .field = "fine"},
    {.flag = &MeasureHeader::toCoda, .field = "toCoda"},
    {.flag = &MeasureHeader::toDoubleCoda, .field = "toDoubleCoda"},
}};

/// The flag of MeasureHeader that holds `sign`: `header.*signFlag(sign)`.
[[nodiscard]] constexpr bool MeasureHeader::* signFlag(NavigationSign sign) noexcept {
    return kSignFlags.at(std::to_underlying(sign)).flag;
}

/// The name of that flag ("segnoSegno"), the key the native format and the
/// app's measure popup give the sign.
[[nodiscard]] constexpr std::string_view signField(NavigationSign sign) noexcept {
    return kSignFlags.at(std::to_underlying(sign)).field;
}

/// The navigation marks of a measure (ADR-0049) as one edit changes them
/// (changeNavigation()): its signs and its jump.
struct NavigationMarks {
    std::array<bool, kEnumCount<NavigationSign>> signs{}; ///< by NavigationSign
    JumpTo jump = JumpTo::None;
    JumpThen jumpThen = JumpThen::End; ///< what ends the music once the jump was taken

    [[nodiscard]] constexpr bool has(NavigationSign sign) const noexcept {
        return signs.at(std::to_underlying(sign));
    }
    constexpr void set(NavigationSign sign, bool on) noexcept {
        signs.at(std::to_underlying(sign)) = on;
    }

    friend constexpr bool operator==(const NavigationMarks&, const NavigationMarks&) = default;
};

/// The navigation marks `header` holds.
[[nodiscard]] inline NavigationMarks navigationOf(const MeasureHeader& header) noexcept {
    NavigationMarks marks{.jump = header.jump, .jumpThen = header.jumpThen};
    for (const NavigationSign sign : enumValues<NavigationSign>()) {
        marks.set(sign, header.*signFlag(sign));
    }
    return marks;
}

/// The repeat marks of a measure (ADR-0016) as one edit changes them
/// (changeRepeats()).
struct RepeatMarks {
    bool start = false; ///< a start repeat barline opens the measure
    /// How many times the section an end repeat barline closing the measure
    /// plays, 2 to 255 (checkRepeatTimes()), or 0 for none.
    int times = 0;
    /// The times through the repeat that play the measure, as
    /// MeasureHeader::alternateEndings holds them (endingBit()); 0 for every time.
    std::uint8_t endings = 0;

    friend constexpr bool operator==(const RepeatMarks&, const RepeatMarks&) = default;
};

/// The repeat marks `header` holds.
[[nodiscard]] inline RepeatMarks repeatsOf(const MeasureHeader& header) noexcept {
    return RepeatMarks{.start = header.repeatStart,
                       .times = header.repeatEnd() ? header.repeatTimes : 0,
                       .endings = header.alternateEndings};
}

/// Throws std::invalid_argument unless a repeated section can play `times`
/// times, 2 to 255. The message says so ("a section plays 2 to 255 times, not
/// 1") without naming the edit, for the caller to put its own name before it.
void checkRepeatTimes(int times);

/// The bit of MeasureHeader::alternateEndings for the `time`-th time through a
/// repeat. Throws std::invalid_argument for a time outside 1 to
/// MeasureHeader::kMaxEnding ("times through are 1 to 8, not 9", without
/// naming the edit).
[[nodiscard]] std::uint8_t endingBit(int time);

/// A passage saved with the song to practise, by name (ADR-0197): measures
/// `first` to `last` as written. The transport loops it from the first time
/// `first` plays to the end of `last` played after it.
struct NamedLoop {
    std::string name{};
    std::size_t first = 0;
    std::size_t last = 0;

    friend bool operator==(const NamedLoop&, const NamedLoop&) = default;
};

inline constexpr double kMinRecordingVolume = 0.0;
inline constexpr double kMaxRecordingVolume = 2.0;
inline constexpr double kMinRecordingReferenceA4Hz = 415.0;
inline constexpr double kMaxRecordingReferenceA4Hz = 466.0;
inline constexpr double kDefaultRecordingReferenceA4Hz = 440.0;

/// Anchors a place in the score to a timestamp in seconds inside an external
/// audio recording: `position` of the way into measure `measure`, or the song's
/// end at `measure == song.measureCount()`. In a recording that follows the
/// play order it is the measure the time it is played after `occurrence` others.
struct RecordingSyncAnchor {
    std::size_t measure = 0;
    double recordingSeconds = 0.0;
    double position = 0.0; ///< Fraction of the measure, in [0, 1).
    std::size_t occurrence = 0;

    friend bool operator==(const RecordingSyncAnchor&, const RecordingSyncAnchor&) = default;
};

/// The order anchors are kept in: by measure, then the time it is played, then
/// the place inside it.
[[nodiscard]] inline bool anchoredBefore(const RecordingSyncAnchor& a,
                                         const RecordingSyncAnchor& b) noexcept {
    return std::tie(a.measure, a.occurrence, a.position) <
           std::tie(b.measure, b.occurrence, b.position);
}

/// External audio recording attached to a song: path, optional SHA-256 content
/// hash for relocation, playback mix/tuning settings, and measure-to-recording
/// sync anchors.
struct RecordingAttachment {
    std::string path{};
    std::array<std::uint8_t, 32> sha256{};
    double volume = 0.8;
    bool muted = false;
    /// The recording runs on through repeats and jumps, as a backing track
    /// does; otherwise it goes back with the score to what was recorded of a
    /// written measure (ADR-0381).
    bool followsPlayOrder = false;
    double referenceA4Hz = kDefaultRecordingReferenceA4Hz;
    std::vector<RecordingSyncAnchor> syncPoints{};

    friend bool operator==(const RecordingAttachment&, const RecordingAttachment&) = default;
};

/// Checks `recording` against a song of `measureCount` measures. Throws
/// std::invalid_argument when the path is empty, volume or referenceA4Hz is
/// outside range or non-finite, or syncPoints are past `measureCount`,
/// negative/non-finite, or not in the order of anchoredBefore(). Pinned by
/// written measure, their seconds must increase too and none names an
/// occurrence; following the play order, what they say is left to who plays
/// them, for an edit of the repeats never to make them invalid.
void checkRecordingAttachment(const RecordingAttachment& recording, std::size_t measureCount);

struct SongInfo {
    std::string title{};
    std::string subtitle{};
    std::string artist{};
    std::string album{};
    std::string words{};
    std::string music{};
    std::string copyright{};
    std::string transcriber{};
    std::string notes{};

    friend bool operator==(const SongInfo&, const SongInfo&) = default;
};

/// One line of a song's credits, a field of SongInfo.
enum class Credit : std::uint8_t {
    Title,
    Subtitle,
    Artist,
    Album,
    Words,
    Music,
    Copyright,
    Transcriber,
    Notes,
};
template <>
struct EnumNames<Credit> {
    static constexpr auto kNames =
        std::to_array<std::string_view>({"title", "subtitle", "artist", "album", "words", "music",
                                         "copyright", "transcriber", "notes"});
};
static_assert(namesEnd(Credit::Notes));

/// The text of `credit` in `info`.
[[nodiscard]] const std::string& creditOf(const SongInfo& info, Credit credit);
[[nodiscard]] std::string& creditOf(SongInfo& info, Credit credit);

/// A stretch of a measure held by fermatas (ADR-0085): from `start` to `end`
/// whole notes into the measure, time runs `stretch` times slower.
struct FermataHold {
    Fraction start;
    Fraction end;
    double stretch = 1.0;

    friend bool operator==(const FermataHold&, const FermataHold&) = default;
};

/// A stretch of a measure under a track's sustain pedal (ADR-0092): from
/// `start` to `end` whole notes into the measure. `change`: the pedal comes up
/// and goes straight down again at `start`, so the span does not go on from
/// one ending there.
struct PedalSpan {
    Fraction start;
    Fraction end;
    bool change = false;

    friend bool operator==(const PedalSpan&, const PedalSpan&) = default;
};

/// A wah pedal mark of a track's measure (ADR-0429): the pedal put open or
/// closed `start` whole notes into the measure.
struct WahMark {
    Fraction start;
    Wah wah = Wah::None;

    friend bool operator==(const WahMark&, const WahMark&) = default;
};

/// A change of how a track's bowed strings are played (ADR-0478): plucked or
/// bowed again from `start` whole notes into the measure.
struct PizzicatoMark {
    Fraction start;
    Pizzicato pizzicato = Pizzicato::None;

    friend bool operator==(const PizzicatoMark&, const PizzicatoMark&) = default;
};

/// Where the beats of one staff's measure are under the sustain pedal
/// (ADR-0092), its voices joined as Song::pedalSpans() joins staves.
[[nodiscard]] std::vector<PedalSpan> pedalSpans(const Measure& measure);

class Song;

/// An opaque reversible slice removed by Song::takeMeasures() and put back by
/// Song::restoreMeasures() (ADR-0005, ADR-0306). Holds removed measures as
/// shared handles along with headers, layout adjustments, mix changes, the
/// effects' changes (ADR-0342), named loops, and the tuning
/// and the clef carried over the gap (ADR-0201, ADR-0087).
class RemovedMeasures {
public:
    [[nodiscard]] std::size_t count() const noexcept { return headers_.size(); }
    [[nodiscard]] bool empty() const noexcept { return headers_.empty(); }
    [[nodiscard]] std::size_t heldBytes() const noexcept;

private:
    friend class Song;

    struct Carried {
        std::size_t track = 0;
        std::size_t staff = 0;
        std::optional<SharedValue<Measure>> measure;
        std::optional<Tuning> initial;
    };

    std::vector<MeasureHeader> headers_;
    // Track by track, staff by staff, shared as the song held them (ADR-0051).
    std::vector<SharedValue<Measure>> measures_;
    // The song's measure layouts, then each track's, as they were (ADR-0152).
    std::vector<MeasureLayouts> layouts_;
    // Each track's mix changes as they were (ADR-0191).
    std::vector<std::vector<MixChange>> mixChanges_;
    // Each track's rig changes as they were (ADR-0410, section 5).
    std::vector<std::vector<RigChange>> rigChanges_;
    // Every effect's changes as they were (ADR-0342), the tracks' chains'
    // in order then the buses': none when no effect had any.
    std::vector<std::vector<EffectChange>> effectChanges_;
    // The named loops as they were (ADR-0197).
    std::vector<NamedLoop> loops_;
    // The attached external recording as it was.
    std::optional<RecordingAttachment> recording_;
    // The measures after the gap that a tuning or a clef change moved onto
    // (ADR-0201, ADR-0087).
    std::vector<Carried> carried_;
};

/// The whole document (ADR-0004). Keeps every staff of every track at exactly
/// measureCount() measures.
class Song {
public:
    [[nodiscard]] SongInfo& info() noexcept { return info_; }
    [[nodiscard]] const SongInfo& info() const noexcept { return info_; }

    [[nodiscard]] std::size_t trackCount() const noexcept { return tracks_.size(); }
    [[nodiscard]] std::size_t measureCount() const noexcept { return headers_.size(); }

    /// Appends a track and returns its index. Its staves get measureCount() empty
    /// measures. Throws std::invalid_argument if a staff, or its measure layouts,
    /// already hold a different number of measures (e.g. a track copied from
    /// another song).
    std::size_t addTrack(Track track) { return insertTrack(trackCount(), std::move(track)); }

    /// Inserts a track before track `at` (at == trackCount() appends), with the
    /// same rules as addTrack(). Throws std::out_of_range when at > trackCount().
    /// A track without a colour takes nextTrackColour() (ADR-0419).
    std::size_t insertTrack(std::size_t at, Track track);

    /// Removes a track and returns it. Throws std::out_of_range for a missing track.
    Track takeTrack(std::size_t index);

    /// Throws std::out_of_range for a missing track.
    void removeTrack(std::size_t index) { (void)takeTrack(index); }
    [[nodiscard]] Track& track(std::size_t index);
    [[nodiscard]] const Track& track(std::size_t index) const;

    /// True when track `index` sounds: it is not muted and, when any track is
    /// soloed, it is one of them. Throws std::out_of_range for a missing track.
    [[nodiscard]] bool audible(std::size_t index) const;

    /// Replaces the mix changes of track `index` (ADR-0191), sorted here.
    /// Throws std::out_of_range for a missing track and std::invalid_argument
    /// for a change outside the song's measures (an offset past its measure's
    /// length), a value outside TrackMix's range, two changes of one parameter
    /// at one position, or a program change that is not a whole number from 0
    /// to 127, is gradual or is on a drum track (ADR-0208); the track keeps
    /// its changes then.
    void setMixChanges(std::size_t index, std::vector<MixChange> changes);

    /// The chain of effects at `place` (ADR-0340): a track's, or a bus's.
    /// Throws std::out_of_range for a missing track.
    [[nodiscard]] const std::vector<Effect>& effects(ChainPlace place) const;

    /// Replaces the chain at `place`, each effect with no identifier yet
    /// given the next one, in order (nextEffectId(), ADR-0415): every effect
    /// a song holds has one. Throws std::out_of_range for a missing track and
    /// std::invalid_argument as checkEffects() does; the chain stays as it
    /// was then.
    void setEffects(ChainPlace place, std::vector<Effect> effects);

    /// Replaces the rigs of track `index` (ADR-0410). Throws std::out_of_range
    /// for a missing track and std::invalid_argument as checkRigs() does, or
    /// when a rig change of the track names a rig it would no longer hold;
    /// the track keeps its rigs then.
    void setRigs(std::size_t index, std::vector<Rig> rigs);

    /// Replaces the rig changes of track `index` (ADR-0410, section 5),
    /// sorted here. Throws std::out_of_range for a missing track and
    /// std::invalid_argument for a change outside the song's measures, two
    /// at one place, one naming a rig the track does not hold or a snapshot
    /// slot from kMaxSnapshots on; the track keeps its changes then.
    void setRigChanges(std::size_t index, std::vector<RigChange> changes);

    /// Inserts `count` empty measures before measure `at` (at == measureCount()
    /// appends) in every staff. Their headers continue the measure before them
    /// (or the first measure when inserting at 0), in the alternate endings of
    /// endingsAt(at). Throws std::out_of_range when at > measureCount().
    void insertMeasures(std::size_t at, std::size_t count = 1);
    void appendMeasures(std::size_t count) { insertMeasures(measureCount(), count); }
    /// The alternateEndings of a measure put in before measure `at`, so that
    /// the run of endings there is still one (ADR-0016): those of the measures
    /// on both sides of it, or, after an end repeat, those of the ending that
    /// follows. 0 anywhere else, and at measureCount().
    [[nodiscard]] std::uint8_t endingsAt(std::size_t at) const noexcept;

    /// Removes measures [at, at + count) from every staff. A staff's strings
    /// stay tuned, and its clef stays, as they were after the gap: the last
    /// tuning and clef change removed move to the measure after it (ADR-0201,
    /// ADR-0087). Throws std::out_of_range when the range is not inside the
    /// song.
    void removeMeasures(std::size_t at, std::size_t count = 1);

    /// Removes measures [at, at + count) from every staff and returns them in
    /// a snapshot that restoreMeasures() can put back atomically.
    [[nodiscard]] RemovedMeasures takeMeasures(std::size_t at, std::size_t count = 1);

    /// Restores a slice taken by takeMeasures() before measure `at`, leaving
    /// both `*this` and `removed` unchanged if allocation fails. Throws
    /// std::out_of_range when `at > measureCount()` and std::invalid_argument
    /// if `removed` does not match this song's track and staff structure.
    void restoreMeasures(std::size_t at, RemovedMeasures&& removed);

    /// Throws std::out_of_range for a missing measure.
    [[nodiscard]] MeasureHeader& measureHeader(std::size_t index);
    [[nodiscard]] const MeasureHeader& measureHeader(std::size_t index) const;

    // ---- Layout adjustments (ADR-0152) -------------------------------------
    // Each scope holds none, or one MeasureLayout per measure: measures
    // inserted get the default, measures removed take theirs with them, and a
    // scope whose entries are all the default holds none.

    /// The measure layouts of `scope`. Throws std::out_of_range for a missing
    /// track.
    [[nodiscard]] const MeasureLayouts& measureLayouts(LayoutScope scope) const;

    /// Measure m's layout in `scope`, the default when the scope holds none.
    /// Throws std::out_of_range for a missing track or measure.
    [[nodiscard]] MeasureLayout measureLayout(LayoutScope scope, std::size_t measure) const;

    /// Replaces the measure layouts of `scope` as a whole; all of them the
    /// default is stored as none. Throws std::out_of_range for a missing track
    /// and std::invalid_argument when they are not one per measure.
    void setMeasureLayouts(LayoutScope scope, MeasureLayouts layouts);

    // ---- Named loops (ADR-0197) --------------------------------------------
    // They stay on their measures: measures inserted before a loop move it,
    // inside it make it longer; measures removed make it shorter, or take it
    // away with its last measure.

    /// The passages saved to practise, in the order of their measures.
    [[nodiscard]] const std::vector<NamedLoop>& loops() const noexcept { return loops_; }
    /// Replaces the named loops, sorted here by their measures. Throws
    /// std::invalid_argument for an empty name, two loops of one name, or a
    /// loop whose measures are outside the song or the wrong way round; the
    /// song keeps its loops then.
    void setLoops(std::vector<NamedLoop> loops);

    /// Paper, staff size, margins, spacing and least distances (ADR-0153).
    [[nodiscard]] const LayoutSettings& layoutSettings() const noexcept { return settings_; }
    /// Throws std::invalid_argument as checkLayoutSettings() does.
    void setLayoutSettings(const LayoutSettings& settings);

    // ---- Attached recording ------------------------------------------------

    /// The external audio recording attached to the song, if any.
    [[nodiscard]] const std::optional<RecordingAttachment>& recording() const noexcept {
        return recording_;
    }
    /// Replaces or clears the song's attached recording. Throws
    /// std::invalid_argument as checkRecordingAttachment() does; the song keeps
    /// its recording then.
    void setRecording(std::optional<RecordingAttachment> recording);

    // ---- Timeline ----------------------------------------------------------
    // Positions are (measure, offset in whole notes); measure == measureCount()
    // with offset 0 is the end of the song. Positions and times count measures
    // as written; playOrder() unrolls the repeats.

    /// The measures in the order they are played (ADR-0016): a repeat plays its
    /// section as many times as it says, and each time through only the
    /// alternate endings of that time. An end repeat without a start repeat
    /// goes back to the start of the song, or to the start of the section after
    /// the previous repeat.
    ///
    /// A jump (ADR-0049) is taken once, when its measure is done: back to the
    /// start or to the nearest sign of its kind before it (none: it is not
    /// taken). From then on repeats are not taken, a run of alternate endings
    /// plays only its last ending, and the music ends at the first fine (al
    /// Fine) or leaves the first measure marked to coda for the first coda sign
    /// after it (al Coda). Never longer than 256 times the measures.
    [[nodiscard]] std::vector<std::size_t> playOrder() const;

    /// The song's own tempo. A tempo change at the very start of the first
    /// measure, as Guitar Pro files write, replaces it (ADR-0042): tempoAt(0)
    /// is the one heard.
    [[nodiscard]] const Tempo& startTempo() const noexcept { return startTempo_; }
    void setStartTempo(const Tempo& tempo) noexcept { startTempo_ = tempo; }

    /// Start of `measure` in whole notes from the start of the song. Throws
    /// std::out_of_range when measure > measureCount().
    [[nodiscard]] Fraction measureStart(std::size_t measure) const;
    /// Length of the whole song in whole notes.
    [[nodiscard]] Fraction length() const { return measureStart(measureCount()); }

    /// Seconds from the start of the song to a position, its fermatas held.
    /// Throws std::out_of_range for a position outside the song.
    [[nodiscard]] double secondsAt(std::size_t measure, const Fraction& offset = {}) const;

    /// What the fermatas of measure m hold (ADR-0085): the beats of every staff
    /// and voice under one, the longest stretch where they overlap, in order and
    /// apart. What a voice holds past the end of its measure is not held: that
    /// time is the next measure's. Throws std::out_of_range for
    /// m >= measureCount().
    [[nodiscard]] std::vector<FermataHold> fermataHolds(std::size_t measure) const;

    /// Where measure m of a track is under its sustain pedal (ADR-0092): the
    /// beats of every staff and voice under it, joined where they overlap or
    /// meet, cut where a change starts, in order; a measure repeat holds those
    /// of the measure it repeats (ADR-0102). Throws std::out_of_range for a
    /// track or a measure out of range.
    [[nodiscard]] std::vector<PedalSpan> pedalSpans(std::size_t track, std::size_t measure) const;
    /// The same for a loop over the measures, with repeatSources() of every
    /// staff of the track.
    [[nodiscard]] std::vector<PedalSpan>
    pedalSpans(std::size_t track, std::size_t measure,
               std::span<const std::vector<std::size_t>> sources) const;

    /// The wah pedal's marks in measure m of a track (ADR-0429): those of
    /// every staff and voice, by where they start (at one place, the last
    /// staff's and voice's last); a measure repeat holds those of the measure
    /// it repeats (ADR-0102). Throws std::out_of_range for a track or a
    /// measure out of range.
    [[nodiscard]] std::vector<WahMark> wahMarks(std::size_t track, std::size_t measure) const;

    /// The pizzicato and arco marks in measure m of a track (ADR-0478),
    /// gathered and ordered as wahMarks() are.
    [[nodiscard]] std::vector<PizzicatoMark> pizzicatoMarks(std::size_t track,
                                                            std::size_t measure) const;
    [[nodiscard]] double durationSeconds() const { return secondsAt(measureCount()); }

    /// Tempo in force at a position (a change exactly there counts).
    [[nodiscard]] Tempo tempoAt(std::size_t measure, const Fraction& offset = {}) const;

    friend bool operator==(const Song&, const Song&) = default;

private:
    friend class SetMixChanges;
    friend class SetEffects;
    friend class SetRigs;
    friend class SetRigChanges;
    friend class SetRecording;
    friend struct Members;

    // Share validation with the setter; the edit gets the old list by swap.
    void swapMixChanges(std::size_t index, std::vector<MixChange>& changes);
    void swapEffects(ChainPlace place, std::vector<Effect>& effects);
    void swapRigs(std::size_t index, std::vector<Rig>& rigs);
    void swapRigChanges(std::size_t index, std::vector<RigChange>& changes);
    void swapRecording(std::optional<RecordingAttachment>& recording);
    [[nodiscard]] std::vector<Effect>& chainAt(ChainPlace place);

    void removeMeasuresImpl(std::size_t at, std::size_t count, RemovedMeasures* taken);
    void checkPosition(std::size_t measure, const Fraction& offset) const;

    // Calls `visit(changes)` for each list of effect changes of `song`: the
    // tracks' chains', the buses', then the rigs' lanes, in this order, so
    // that what is taken from a song and put back is matched list for list.
    template <class Self, class Visit>
    static void forEachEffectLane(Self& song, Visit&& visit);

    [[nodiscard]] MeasureLayouts& layoutsOf(LayoutScope scope);

    SongInfo info_;
    Tempo startTempo_;
    std::vector<MeasureHeader> headers_;
    std::vector<Track> tracks_;
    MeasureLayouts layouts_; // used when staves of several tracks are shown
    LayoutSettings settings_;
    std::vector<NamedLoop> loops_;
    std::optional<RecordingAttachment> recording_;
    // The reverb, delay and master chains, by Bus (ADR-0340).
    std::array<std::vector<Effect>, 3> busEffects_;
};

/// The measure that measure `measure` of `staff`, a staff of `song`, repeats
/// (ADR-0102): the one or two before it, or `measure` itself when it plays its
/// own music. A repeat counts on a measure with no beats of its own, after
/// enough measures, repeating measures of its length.
/// Throws std::out_of_range for a missing measure.
[[nodiscard]] std::size_t repeatedMeasure(const Song& song, const Staff& staff,
                                          std::size_t measure);

/// The measure whose music measure `measure` of `staff` plays: repeatedMeasure()
/// followed through repeats of repeats. Its cost is the length of the run: a
/// loop over a whole staff takes repeatSources() instead.
[[nodiscard]] std::size_t repeatSource(const Song& song, const Staff& staff, std::size_t measure);

/// repeatSource() of every measure of `staff`, in one pass.
[[nodiscard]] std::vector<std::size_t> repeatSources(const Song& song, const Staff& staff);

/// Policy for written fret positions when expanding a measure repeat across
/// a tuning change (`expandMeasureRepeat()`).
enum class RepeatFretPolicy : std::uint8_t {
    RequirePlayable, ///< throw std::invalid_argument if a repeated note has no string/fret
    DropUnplayable,  ///< drop inconsistent fret positions and set `droppedFrets`
};

/// Result of expanding a measure repeat into its written voices.
struct ExpandedMeasureRepeat {
    Measure measure{};
    std::size_t source = 0;
    bool droppedFrets = false;
};

/// Expands repeated `sourceMeasure` into `original` (optionally clearing its
/// `repeat` sign and re-fretting across `sourceTuning -> targetTuning`).
[[nodiscard]] ExpandedMeasureRepeat expandMeasureRepeat(
    const Measure& original, const Measure& sourceMeasure, std::size_t targetMeasure,
    std::size_t sourceIndex, const Tuning* sourceTuning, const Tuning* targetTuning, int capo,
    RepeatFretPolicy policy = RepeatFretPolicy::RequirePlayable, bool clearRepeat = true);

/// Resolves `repeatSource()` and the effective tunings for `measure` of
/// `staff` in `song`, then expands via the tuning-aware `expandMeasureRepeat()`.
[[nodiscard]] ExpandedMeasureRepeat
expandMeasureRepeat(const Song& song, const Staff& staff, std::size_t measure,
                    RepeatFretPolicy policy = RepeatFretPolicy::RequirePlayable,
                    bool clearRepeat = true);

} // namespace ghostnote::core
