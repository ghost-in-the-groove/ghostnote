// SPDX-License-Identifier: AGPL-3.0-or-later
// Pure C++ model, change-tracked snapshot extraction, fretboard/keyboard
// geometry, and hit-testing for the lower panel's fretboard and keyboard view
// (ADR-0377), apart from Qt Quick so they are tested without a window.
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
class Song;
} // namespace ghostnote::core

namespace ghostnote::app {

/// Default number of frets shown on a fretted neck when no note lies higher.
inline constexpr int kDefaultFretCount = 24;

/// The strings are never further apart than this, however high the view is.
inline constexpr double kMostStringGap = 38.0;

/// The frets a hand reaches without moving, one apart from its lowest.
inline constexpr int kHandReach = 4;

/// 88-key piano MIDI range (A0..C8).
inline constexpr int kPianoMinMidi = 21;
inline constexpr int kPianoMaxMidi = 108;

/// Default keyboard display range (C2..C6) when all visible notes fit inside.
inline constexpr int kKeyboardDefaultMinMidi = 36;
inline constexpr int kKeyboardDefaultMaxMidi = 84;

/// Which instrument visualization fits the caret's track.
enum class InstrumentViewKind : std::uint8_t { None, Fretboard, Keyboard };

/// Pitch text shown on active notes and overlay markers.
enum class InstrumentLabelMode : std::uint8_t { None, NoteNames, ScaleDegrees };

/// Harmonic backdrop drawn across the whole fretboard or keyboard.
enum class InstrumentOverlayMode : std::uint8_t { None, Scale, Chord };

/// Persisted "Show" options for the fretboard / keyboard view.
struct InstrumentViewOptions {
    bool showNextNotes = false;
    bool showOtherTracks = false;
    InstrumentLabelMode labelMode = InstrumentLabelMode::None;
    InstrumentOverlayMode overlayMode = InstrumentOverlayMode::None;
    bool leftHanded = false;

    /// Encodes non-default options in a compact semicolon-separated `key=value`
    /// form (empty when all options are at their defaults).
    [[nodiscard]] QString encode() const;

    /// Parses options from `encode()` output, safely ignoring unknown or
    /// malformed tokens.
    [[nodiscard]] static InstrumentViewOptions decode(const QString& text);

    friend bool operator==(const InstrumentViewOptions&, const InstrumentViewOptions&) = default;
};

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

/// One sounding or upcoming note prepared for painting on the fretboard or
/// keyboard.
struct InstrumentNote {
    std::size_t track = 0;
    int midi = 60;
    int string = 0; ///< 1..stringCount on fretted instruments, 0 otherwise
    int fret = -1;  ///< 0..maxFret relative to the capo, or -1 if unknown / non-fretted
    core::Finger finger = core::Finger::None;
    bool tied = false;
    bool dead = false;
    QString label{}; ///< note name or scale degree when enabled, empty when None

    friend bool operator==(const InstrumentNote&, const InstrumentNote&) = default;
};

/// Complete visual state of the fretboard or keyboard at one instant. Compared
/// with `operator==` so Qt Quick repaints only when visible state changes.
struct InstrumentSnapshot {
    InstrumentViewKind kind = InstrumentViewKind::None;
    std::size_t track = 0;
    std::size_t staff = 0;
    std::size_t measure = 0;
    int capo = 0;
    int fretCount = kDefaultFretCount;
    /// Un-capoed open-string MIDI pitches in string order `1..N` (highest tab
    /// line first). Sounding pitch at physical fret `f` is `openStringMidis[s-1] + f`,
    /// or `openStringMidis[s-1] + capo + relativeFret`.
    std::vector<int> openStringMidis{};
    core::KeySignature key{};
    QString chordName{}; ///< active chord symbol when `overlayMode == Chord`
    std::array<bool, 12> highlightedPitchClasses{};
    std::array<QString, 12> overlayPitchClassLabels{};
    std::vector<InstrumentNote> active{};
    /// The next ones: asked for, or shown because none sounds at the caret.
    std::vector<InstrumentNote> upcoming{};
    /// The lowest and the highest fret of the hand's place around them, on the
    /// neck (the capo counted), as far as the measure goes; none without frets.
    std::optional<std::pair<int, int>> hand{};
    std::vector<InstrumentNote> otherTracks{};

    friend bool operator==(const InstrumentSnapshot&, const InstrumentSnapshot&) = default;
};

/// Formats the pitch class of `midi` according to `key` and `mode` (without
/// octave for `NoteNames`, or chromatic degree relative to key tonic for
/// `ScaleDegrees`). Returns empty when `mode == None`.
[[nodiscard]] QString instrumentPitchClassLabel(int midi, const core::KeySignature& key,
                                                InstrumentLabelMode mode);

/// Text shown for `finger` on `kind` (`"T"`, `"1".."4"` on fretted necks;
/// `"1".."5"` on keyboards; empty for `Finger::None` or `InstrumentViewKind::None`).
[[nodiscard]] QString instrumentFingerLabel(core::Finger finger, InstrumentViewKind kind);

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

/// Horizontal span of one physical fret slot (`0` = open-string nut zone,
/// `1..fretCount` = fretted spaces).
struct FretSlot {
    int fret = 0;
    double left = 0.0;
    double right = 0.0;

    [[nodiscard]] double center() const noexcept { return 0.5 * (left + right); }
    [[nodiscard]] bool contains(double x) const noexcept { return x >= left && x <= right; }

    friend bool operator==(const FretSlot&, const FretSlot&) = default;
};

/// Position of a fret-marker inlay dot on the neck.
struct FretInlay {
    int fret = 3;
    bool doubleDot = false;
    double x = 0.0;

    friend bool operator==(const FretInlay&, const FretInlay&) = default;
};

/// Computed 2D layout of a fretted neck inside `(width, height)`.
struct FretboardGeometry {
    double width = 0.0;
    double height = 0.0;
    int stringCount = 0;
    int fretCount = 0;
    int capo = 0;
    bool leftHanded = false;
    std::vector<int> openStringMidis{};
    QRectF boardRect{};
    QRectF nutRect{};
    QRectF capoRect{};
    std::vector<double> fretX{}; ///< `fretCount + 1` fretwire X coordinates (`0` = nut edge)
    std::vector<FretSlot>
        fretSlots{};               ///< `fretCount + 1` slots (`[0]` = open zone, `[1..fretCount]`)
    std::vector<double> stringY{}; ///< `stringCount` string Y coordinates (`1..N` top-to-bottom)
    std::vector<FretInlay> inlays{};

    friend bool operator==(const FretboardGeometry&, const FretboardGeometry&) = default;
};

/// Target resolved by `hitFretboard()`.
struct FretboardHit {
    int string = 1; ///< `1..stringCount`
    int fret = 0;   ///< relative to capo (`0` = open / at capo)
    int midi = 60;  ///< sounding MIDI key (`openString + capo + fret`)

    friend bool operator==(const FretboardHit&, const FretboardHit&) = default;
};

/// Lays out a fretboard with logarithmic 12-TET fret spacing, its strings at
/// most `kMostStringGap` apart and centred, open-string nut zone, optional
/// `capo` bar, inlay dots, and optional `leftHanded` mirroring.
[[nodiscard]] FretboardGeometry fretboardGeometry(std::span<const int> openStringMidis, int capo,
                                                  int fretCount, double width, double height,
                                                  bool leftHanded = false);

/// Convenience overload laying out `snapshot` directly.
[[nodiscard]] FretboardGeometry fretboardGeometry(const InstrumentSnapshot& snapshot, double width,
                                                  double height, bool leftHanded = false);

/// Maps pointer `(x, y)` in view coordinates to `{string, fret, midi}`.
/// Returns `std::nullopt` outside the board or on physical frets behind `capo`.
[[nodiscard]] std::optional<FretboardHit> hitFretboard(const FretboardGeometry& geometry, double x,
                                                       double y) noexcept;

/// One white or black key rectangle on the keyboard.
struct KeyboardKey {
    int midi = 60;
    bool black = false;
    QRectF rect{};

    friend bool operator==(const KeyboardKey&, const KeyboardKey&) = default;
};

/// Computed 2D layout of a piano keyboard inside `(width, height)`.
struct KeyboardGeometry {
    double width = 0.0;
    double height = 0.0;
    int minMidi = kKeyboardDefaultMinMidi;
    int maxMidi = kKeyboardDefaultMaxMidi;
    std::vector<KeyboardKey> whiteKeys{};
    std::vector<KeyboardKey> blackKeys{};

    friend bool operator==(const KeyboardGeometry&, const KeyboardGeometry&) = default;
};

/// Computes the MIDI range covering `C2..C6` (`36..84`) expanded by octave to
/// enclose any active, upcoming, or other-track notes, clamped to `21..108`.
[[nodiscard]] std::pair<int, int> keyboardMidiRange(const InstrumentSnapshot& snapshot) noexcept;

/// Lays out white and black keys across `[minMidi, maxMidi]` (clamped to
/// `21..108`) fitting `(width, height)`.
[[nodiscard]] KeyboardGeometry keyboardGeometry(double width, double height,
                                                int minMidi = kKeyboardDefaultMinMidi,
                                                int maxMidi = kKeyboardDefaultMaxMidi);

/// Lays out a keyboard automatically sized for `snapshot`'s visible notes.
[[nodiscard]] KeyboardGeometry keyboardGeometry(const InstrumentSnapshot& snapshot, double width,
                                                double height);

/// Returns the MIDI key under `(x, y)`, testing black keys before white keys.
[[nodiscard]] std::optional<int> hitKeyboard(const KeyboardGeometry& geometry, double x,
                                             double y) noexcept;

} // namespace ghostnote::app
