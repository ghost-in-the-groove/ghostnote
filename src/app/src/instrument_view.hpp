// SPDX-License-Identifier: AGPL-3.0-or-later
// Pure C++ model, change-tracked snapshot extraction, geometry and hit-testing
// for the lower panel's instrument view (ADR-0377, ADR-0497): the neck, the
// keyboard, the bars, the wind or the voice of the caret's track, apart from Qt
// Quick so they are tested without a window. InstrumentArt paints them.
#pragma once

#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/signature.hpp>

#include <QRectF>
#include <QString>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace ghostnote::audio {
class Sequence;
} // namespace ghostnote::audio

namespace ghostnote::core {
struct Instrument;
class Song;
class Tuning;
} // namespace ghostnote::core

namespace ghostnote::app {

/// The frets a neck shows, and the positions of one without frets, when no note
/// lies higher.
inline constexpr int kDefaultFretCount = 19;

/// The last fret of the longest neck a hand is asked to play on.
inline constexpr int kLastFret = 24;
inline constexpr int kDefaultPositions = 12;

/// The strings are about this far apart at least and at most, however high the
/// view.
inline constexpr double kLeastStringGap = 21.0;
inline constexpr double kMostStringGap = 42.0;

/// The frets a hand reaches without moving, one apart from its lowest.
inline constexpr int kHandReach = 4;

/// 88-key piano MIDI range (A0..C8).
inline constexpr int kPianoMinMidi = 21;
inline constexpr int kPianoMaxMidi = 108;

/// How the instrument of the caret's track is shown.
enum class InstrumentViewKind : std::uint8_t { None, Fretboard, Keyboard, Bars, Wind, Voice };

/// The instrument drawn: what its sound and its strings make of the track.
enum class InstrumentBody : std::uint8_t {
    None,
    Guitar,
    Bass,
    Folk, ///< ukulele, banjo, mandolin
    Fretless,
    Piano,
    Other, ///< no drawing of its own: a keyboard
    Marimba,
    Xylophone,
    Vibraphone,
    Flute,
    Saxophone,
    Clarinet,
    Trumpet,
    Voice,
};

/// Its name in the options and for QML: "guitar", "fretless", "marimba"...
[[nodiscard]] QString instrumentBodyName(InstrumentBody body);

/// The body of a track with `instrument` whose staff has `tuning`, or none.
[[nodiscard]] InstrumentBody instrumentBody(const core::Instrument& instrument,
                                            const core::Tuning* tuning);

/// Pitch text shown on the notes. `Solfege` writes Do, Re, Mi.
enum class InstrumentLabelMode : std::uint8_t { None, NoteNames, ScaleDegrees, Solfege, Midi };

/// Harmonic backdrop drawn across the whole neck, keyboard or bars.
enum class InstrumentOverlayMode : std::uint8_t { None, Scale, Chord };

/// Which keys and bars have their name on them.
enum class InstrumentNamed : std::uint8_t { All, OnlyC, Played };

/// What the "Show" menu chooses. The first ones are of every instrument; the
/// others each instrument keeps for itself.
struct InstrumentViewOptions {
    bool showNextNotes = true;
    bool showOtherTracks = false;
    bool showHand = false;
    bool keySound = true;
    bool pedals = true; ///< of a piano, under it
    bool leftHanded = false;
    InstrumentLabelMode labelMode = InstrumentLabelMode::NoteNames;
    InstrumentOverlayMode overlayMode = InstrumentOverlayMode::None;

    bool keyboard = false;         ///< a keyboard in place of the instrument
    int style = -1;                ///< one of the styles of its kind, -1 as it comes
    int material = -1;             ///< the wood of the neck, -1 the style's
    int frets = kDefaultFretCount; ///< 0 as many as the passage needs
    int keys = 49;                 ///< 0 as many as the passage needs
    InstrumentNamed named = InstrumentNamed::All;

    /// Reads "next=0;left=1;guitar.material=2" for `body`, ignoring what it does
    /// not know. Names of notes are first as the language of the interface has
    /// them.
    [[nodiscard]] static InstrumentViewOptions decode(const QString& text, InstrumentBody body);

    friend bool operator==(const InstrumentViewOptions&, const InstrumentViewOptions&) = default;
};

/// `text` with only its well-formed "key=value" words, to keep.
[[nodiscard]] QString plainInstrumentOptions(const QString& text);

/// `text` with `key` at `value`, for the instruments all or for `body` alone as
/// the option is; an empty `value` takes it back to its first one.
[[nodiscard]] QString withInstrumentOption(const QString& text, InstrumentBody body,
                                           const QString& key, const QString& value);

/// Musical beat location of the caret without `string`, so moving between
/// strings on the same beat does not trigger redundant snapshot repaints.
struct CaretPlace {
    std::size_t track = 0;
    std::size_t staff = 0;
    std::size_t measure = 0;
    std::size_t voice = 0;
    std::size_t beat = 0;

    friend bool operator==(const CaretPlace&, const CaretPlace&) = default;
};

/// One sounding or upcoming note prepared for painting.
struct InstrumentNote {
    std::size_t track = 0;
    int midi = 60;
    int string = 0; ///< 1..stringCount on a neck, 0 otherwise
    int fret = -1;  ///< 0..maxFret relative to the capo, or -1 if unknown / without a neck
    core::Finger finger = core::Finger::None;
    bool tied = false;
    bool dead = false;
    QString label{}; ///< note name, scale degree or MIDI number, empty when None

    friend bool operator==(const InstrumentNote&, const InstrumentNote&) = default;
};

/// A note of the four measures around, for the line a voice draws.
struct PassageNote {
    double at = 0.0; ///< measures from the first of them
    int midi = 60;

    friend bool operator==(const PassageNote&, const PassageNote&) = default;
};

/// Complete visual state of the instrument at one instant. Compared with
/// `operator==` so Qt Quick repaints only when visible state changes.
struct InstrumentSnapshot {
    InstrumentViewKind kind = InstrumentViewKind::None;
    InstrumentBody body = InstrumentBody::None;
    std::size_t track = 0;
    std::size_t staff = 0;
    std::size_t measure = 0;
    int capo = 0;
    int writtenOffset = 0; ///< semitones the written note sits above the sound
    int program = 0;       ///< the General MIDI sound of the track
    /// The frets from the capo, or the positions of a neck without them.
    int fretCount = kDefaultFretCount;
    /// Un-capoed open-string MIDI pitches in string order `1..N` (highest tab
    /// line first). Sounding pitch at `fret` is `openStringMidis[s-1] + capo + fret`.
    std::vector<int> openStringMidis{};
    core::KeySignature key{};
    QString chordName{}; ///< the latest chord symbol
    std::array<bool, 12> highlightedPitchClasses{};
    std::array<QString, 12> pitchClassLabels{};
    std::vector<InstrumentNote> active{};
    /// The next ones: asked for, or shown because none sounds at the caret.
    std::vector<InstrumentNote> upcoming{};
    /// The lowest and the highest fret of the hand's place around them, from the
    /// capo, as far as the measure goes; none without frets or when not asked for.
    std::optional<std::pair<int, int>> hand{};
    std::vector<InstrumentNote> otherTracks{};
    /// The lowest and the highest note of the four measures around; the first is
    /// over the second when they have none.
    int lowest = 128;
    int highest = -1;
    /// Those of the caret's voice, and which of them sounds, or -1: a voice's.
    std::vector<PassageNote> passage{};
    int passageMeasures = 0;
    int passageAt = -1;

    friend bool operator==(const InstrumentSnapshot&, const InstrumentSnapshot&) = default;
};

/// Formats the pitch class of `midi` according to `key` and `mode` (without
/// octave for names, or chromatic degree relative to the key's tonic for
/// `ScaleDegrees`; `midi` itself for `Midi`). Returns empty when `mode == None`.
[[nodiscard]] QString instrumentPitchClassLabel(int midi, const core::KeySignature& key,
                                                InstrumentLabelMode mode);

/// `mode` where it names the notes, else the names the language of the interface
/// has for them.
[[nodiscard]] InstrumentLabelMode instrumentNames(InstrumentLabelMode mode);

/// The label of `midi` in `snapshot`, with its octave when it is a name.
[[nodiscard]] QString instrumentNoteLabel(int midi, const InstrumentSnapshot& snapshot,
                                          InstrumentLabelMode mode, bool octave);

/// Text shown for `finger` on `kind` (`"T"`, `"1".."4"` on fretted necks;
/// `"1".."5"` on keyboards; empty for `Finger::None` or `InstrumentViewKind::None`).
[[nodiscard]] QString instrumentFingerLabel(core::Finger finger, InstrumentViewKind kind);

/// The valves a trumpet has down for the note `written`, or which of the six
/// holes the fingers of a flute, a saxophone or a clarinet shut from the top: the
/// first fingering a player learns, without the small keys.
[[nodiscard]] std::array<bool, 6> instrumentFingering(InstrumentBody body, int written) noexcept;

/// Seven diatonic pitch classes `[0..11]` of `key`.
[[nodiscard]] std::array<bool, 12>
instrumentScalePitchClasses(const core::KeySignature& key) noexcept;

/// Pitch classes `[0..11]` of the tones `core::describeChordName()` gives
/// `chordName`, the optional ones and the slash bass included. Returns all false
/// for empty or unrecognised symbols (`"N.C."`).
[[nodiscard]] std::array<bool, 12> instrumentChordPitchClasses(std::string_view chordName);

/// Builds the complete `InstrumentSnapshot` for `caret` when stopped
/// (`!playSeconds.has_value()`) or at `playSeconds` during playback.
/// Passing `maxNoteDur >= 0.0` (e.g. cached from `maxNoteDuration(*sequence)`)
/// bounds the backward search in `sequence->notes()` to `O(log N + window)` even
/// for long held notes; when negative, a bounded lookback window is used so the
/// full song is never scanned.
[[nodiscard]] InstrumentSnapshot
instrumentSnapshot(const core::Song& song, const audio::Sequence* sequence, const CaretPlace& caret,
                   std::optional<double> playSeconds, const InstrumentViewOptions& options,
                   double maxNoteDur = -1.0);

/// The body of the caret's track as `instrumentSnapshot()` tells it, None for a
/// track of percussion.
[[nodiscard]] InstrumentBody instrumentBodyAt(const core::Song& song, const CaretPlace& caret);

/// Horizontal span of one fret slot from the capo (`0` = the open string beside
/// the nut, `1..fretCount` = fretted spaces).
struct FretSlot {
    int fret = 0;
    double left = 0.0;
    double right = 0.0;

    [[nodiscard]] double center() const noexcept { return 0.5 * (left + right); }
    [[nodiscard]] bool contains(double x) const noexcept { return x >= left && x <= right; }

    friend bool operator==(const FretSlot&, const FretSlot&) = default;
};

/// Computed 2D layout of a neck, `width` by `height` as it takes them.
struct FretboardGeometry {
    double width = 0.0;
    double height = 0.0;
    int fretCount = 0;
    bool leftHanded = false;
    std::vector<int> openMidis{};      ///< of each string, at the capo
    QRectF boardRect{};                ///< from the nut to the last fret
    std::vector<double> fretX{};       ///< `fretCount + 1` fretwire X coordinates (`0` = nut edge)
    std::vector<FretSlot> fretSlots{}; ///< `fretCount + 1` slots
    std::vector<double> stringY{};     ///< string Y coordinates (`1..N` top-to-bottom)
    double stringGap = 0.0;

    friend bool operator==(const FretboardGeometry&, const FretboardGeometry&) = default;
};

/// Target resolved by `hitFretboard()`.
struct FretboardHit {
    int string = 1; ///< `1..stringCount`
    int fret = 0;   ///< relative to capo (`0` = open / at capo)
    int midi = 60;  ///< sounding MIDI key (`openString + capo + fret`)

    friend bool operator==(const FretboardHit&, const FretboardHit&) = default;
};

/// Lays out the neck of `snapshot` for a view of `width` by `height`: at least
/// as wide as its frets need, which may be more, and at most as wide as they
/// look right; `evenly` spaced or as on an instrument, with their numbers over
/// it or below.
[[nodiscard]] FretboardGeometry fretboardGeometry(const InstrumentSnapshot& snapshot, double width,
                                                  double height, bool leftHanded = false,
                                                  bool evenly = false, bool numbersBelow = false);

/// Maps pointer `(x, y)` to `{string, fret, midi}`, or none outside the strings.
[[nodiscard]] std::optional<FretboardHit> hitFretboard(const FretboardGeometry& geometry, double x,
                                                       double y) noexcept;

/// One key, bar or cell of a strip.
struct InstrumentKey {
    int midi = 60;
    bool sharp = false;
    QRectF rect{};

    friend bool operator==(const InstrumentKey&, const InstrumentKey&) = default;
};

/// Computed 2D layout of a keyboard, of bars, or of a wind or a voice with its
/// strip of notes, `width` by `height` as it takes them.
struct KeyboardGeometry {
    double width = 0.0;
    double height = 0.0;
    double unit = 0.0;  ///< the width of a white key, of a bar with its gap, of a cell
    double line = 0.0;  ///< where the bars' rows meet, or the strip starts
    double split = 0.0; ///< where the notes start beside a wind, 0 when under it
    int rows = 0;       ///< of the strip
    int count = 0;      ///< the keys, from the first one
    std::vector<InstrumentKey> keys{}; ///< sharps after the naturals, which they lie on

    friend bool operator==(const KeyboardGeometry&, const KeyboardGeometry&) = default;
};

/// The first key and how many, of `chosen` (25, 49, 61, 76 or 88; 0 as many as
/// needed), moved or widened to hold the notes from `lowest` to `highest`.
[[nodiscard]] std::pair<int, int> instrumentKeyRange(int chosen, int lowest, int highest) noexcept;

/// Lays out `snapshot`'s keyboard, bars, wind or voice for a view of `width` by
/// `height`.
[[nodiscard]] KeyboardGeometry keyboardGeometry(const InstrumentSnapshot& snapshot, int keys,
                                                double width, double height);

/// Returns the MIDI key under `(x, y)`, testing sharps before naturals.
[[nodiscard]] std::optional<int> hitKeyboard(const KeyboardGeometry& geometry, double x,
                                             double y) noexcept;

/// The height under which `snapshot`'s instrument is made smaller instead of
/// tighter.
[[nodiscard]] double instrumentLeastHeight(const InstrumentSnapshot& snapshot) noexcept;

} // namespace ghostnote::app
