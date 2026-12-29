// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/duration.hpp>
#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/measure.hpp>
#include <ghostnote/core/midi.hpp>
#include <ghostnote/core/percussion.hpp>
#include <ghostnote/core/pitch.hpp>
#include <ghostnote/core/signature.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tie_chain.hpp>
#include <ghostnote/core/transpose.hpp>

#include "layout_common.hpp"
#include "technique_rows.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <memory>
#include <numeric>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace ghostnote::notation::detail {

namespace {

using core::Beat;
using core::Clef;
using core::Fraction;
using core::KeySignature;
using core::NoteValue;
using core::Pitch;
using core::Step;
using core::TimeSignature;

// ---- Engraving constants, in staff spaces (ADR-0012) ------------------------

constexpr double kKeyAccidentalGap = 0.12; // between the accidentals of a key signature
constexpr double kAccidentalGap = 0.2;     // between an accidental and its notehead
constexpr double kAccidentalColumnGap = 0.12;
constexpr double kDotGap = 0.3; // between a notehead and its first dot
constexpr double kDotSeparation = 0.25;
constexpr double kStemLength = 3.5;
constexpr double kExtraFlagStem = 0.75; // per flag beyond the second
constexpr double kBeamExtraStem = 0.5;  // per beam beyond the first
// Between tremolo slashes and the notehead, tip, flag or beam (ADR-0101), and
// the share of a flag's height the slashes keep clear of.
constexpr double kTremoloGap = 0.4;
constexpr double kTremoloFlagShare = 0.9;
constexpr double kMaxBeamSlant = 1.0;
constexpr double kVoiceRestShift = 2.0;
constexpr double kRestClear = 0.2; // at least between a rest and the notes of other voices
constexpr double kMiddleLine = 2.0;
constexpr int kMiddleStep = 4;
constexpr int kAccidentalClearance = 6; // steps two accidentals in one column keep apart
constexpr double kStaffHeight = 4.0;
constexpr double kTieOffset = 0.35; // tie ends off the notehead's centre
constexpr double kTieGap = 0.12;    // between a tie end and its notehead
constexpr double kTieRise = 0.1;    // tie height per staff space of length
constexpr double kTieMinHeight = 0.35;
constexpr double kTieMaxHeight = 0.8;
constexpr double kSlurGap = 0.3;       // between a slur end and its notehead or stem
constexpr double kSlurClearance = 0.4; // between a slur and the notes under it
constexpr double kSlurRise = 0.08;     // slur height per staff space of length
constexpr double kSlurMinHeight = 0.5;
constexpr double kSlurNaturalHeight = 1.5; // the most it rises unless notes are in the way
constexpr double kSlurMaxHeight = 2.5;     // beyond it the whole slur moves away instead
constexpr double kSlurLineGap = 0.4;       // between a slur cut by a line and its edge
constexpr double kSlurAhead = 2.0;         // from a barline to the note after it, about
constexpr double kGraceSlurHeight = 0.35;  // a slur from a grace note to its chord
// Slides (ADR-0098): the gap between a line and its noteheads or accidental,
// how far a slide into or out of a note goes across and up or down, how far a
// line cut at a system break goes up or down, and their thickness.
constexpr double kSlideGap = 0.2;
constexpr double kSlideOff = 1.2;
constexpr double kSlideDrop = 0.75;
constexpr double kSlideBreak = 0.75;
constexpr double kSlideThickness = 0.12;
constexpr double kGraceSlideGap = 0.9;   // between a grace note sliding to its chord and the chord
constexpr double kParenthesisGap = 0.08; // between a ghost note's notehead and its parentheses
constexpr int kSideReach =
    2; // steps from a notehead at which another meets its parentheses or dots
constexpr double kVoiceGap = 0.25;        // beside the notes of a voice with stems the same way
constexpr double kClefChangeScale = 0.75; // a clef change against the line's clef (ADR-0087)
constexpr double kClefChangeGap = 0.5;    // between a clef change and the barline after it
constexpr double kArticulationGap = 0.3;  // between a notehead and its articulation
constexpr double kRunEndGap = 0.3;        // a technique run ends before the next column
constexpr double kOctaveGap = 0.5;        // between an octave line and the ink it clears (ADR-0089)
constexpr double kOctaveLineGap = 0.3;    // between an octave line's mark and its dashes
constexpr double kOctaveDash = 0.4;       // dashes and gaps of an octave line
constexpr double kOctaveMinLine = 1.0;    // the dashes of a line over a single short note
constexpr double kPedalGap = 0.5;         // between the pedal and the ink above it (ADR-0092)
constexpr double kPedalMinLine = 0.5;     // the line of a pedalling over a single short note
constexpr double kPedalHook = 1.0;        // the hook up at its end
constexpr double kPedalNotchHeight = 0.8;
constexpr double kTrillGap = 0.5;     // between a trill and the ink it clears (ADR-0090)
constexpr double kTrillWaveGap = 0.2; // between a trill's "tr" and its wavy line
constexpr double kTrillEndGap = 0.5;  // a wavy line ends before the next column

// The hands of drum strokes, "R" and "L", under the staff (ADR-0478).
constexpr double kStickSize = 1.5;
constexpr double kStickGap = 0.45;

// A rolled chord's wavy line (ADR-0076), StaffWriter::spread(): it goes about
// 0.2 staff spaces either side, from half a space above the top notehead to
// half a space below the bottom one.
constexpr double kArpeggioGap = 0.25;      // between the line's room and the chord
constexpr double kArpeggioOverhang = 0.5;  // beyond the outer noteheads' centres
constexpr double kArpeggioMinLength = 2.0; // a single note's line, centred on it
constexpr double kGraceGap = 0.35;         // between grace notes, and before their chord
// The small notes a bend goes to, after its chord (ADR-0476).
constexpr double kReachGap = 0.45;         // before each of them
constexpr double kReachArcOff = 0.15;      // between a notehead and the arc of its bend
constexpr double kReachArcHeight = 0.45;   // of the arc
constexpr std::size_t kReachesWritten = 4; // of a bend that goes up and down many times
constexpr int kSemitoneCents = 100;
// An acciaccatura's slash, at full size: its centre down the stem from the
// tip and off the stem, and half its run and rise.
constexpr double kSlashDrop = 1.1;
constexpr double kSlashOff = 0.2;
constexpr double kSlashRun = 0.6;
constexpr double kSlashRise = 0.5;

// ---- Staff positions ----------------------------------------------------------

constexpr int kTrebleTopLine = 38; // F5 as octave * 7 + step

int diatonicIndex(Step step, int octave) {
    return octave * 7 + static_cast<int>(step);
}

int diatonicIndex(const Pitch& pitch) {
    return diatonicIndex(pitch.step(), pitch.octave());
}

int floorDiv(int a, int b) {
    return a >= 0 ? a / b : -((-a + b - 1) / b);
}

double yOf(int step) {
    return step * 0.5;
}

// A clef's glyph and the y of the line it sits on.
struct ClefGlyph {
    Glyph glyph = Glyph::GClef;
    double y = 3.0;
};

ClefGlyph clefGlyph(Clef clef) {
    switch (clef) {
    case Clef::Treble:
        break;
    case Clef::Treble8vb:
        return {.glyph = Glyph::GClef8vb, .y = 3.0};
    case Clef::Bass:
        return {.glyph = Glyph::FClef, .y = 1.0};
    case Clef::Bass8vb:
        return {.glyph = Glyph::FClef8vb, .y = 1.0};
    case Clef::Alto:
        return {.glyph = Glyph::CClef, .y = 2.0};
    case Clef::Tenor:
        return {.glyph = Glyph::CClef, .y = 1.0};
    case Clef::Percussion:
        return {.glyph = Glyph::PercussionClef, .y = 2.0};
    }
    return {};
}

// A note at half staff spaces from the C of octave 0, and its alteration.
struct WrittenNote {
    int diatonic = 0;
    int alter = 0;
};

// `from` moved by `semitones`, as a bend does: on the letter that interval
// usually has, a half step on the letter `key` writes or else, sharp or flat, as
// it alters notes.
WrittenNote bentNote(WrittenNote from, int semitones, const KeySignature& key) {
    constexpr std::array<int, 7> kNatural{0, 2, 4, 5, 7, 9, 11};
    const auto midiOf = [&](int diatonic) {
        const int octave = floorDiv(diatonic, 7);
        return kNatural[static_cast<std::size_t>(diatonic - 7 * octave)] +
               core::kSemitonesPerOctave * octave;
    };
    const int sounding = midiOf(from.diatonic) + from.alter + semitones;
    const auto on = [&](int diatonic) {
        return WrittenNote{.diatonic = diatonic, .alter = sounding - midiOf(diatonic)};
    };
    const WrittenNote next =
        on(from.diatonic + static_cast<int>(std::lround(semitones * 7.0 / 12.0)));
    const auto inKey = [&](const WrittenNote& note) {
        return note.alter ==
               key.alterFor(static_cast<Step>(note.diatonic - 7 * floorDiv(note.diatonic, 7)));
    };
    if (std::abs(semitones) % core::kSemitonesPerOctave == 1 && !inKey(next)) {
        const WrittenNote same = on(next.diatonic - (semitones > 0 ? 1 : -1));
        const bool sharps = key.fifths() >= 0;
        if (std::abs(same.alter) <= 1 &&
            (inKey(same) || same.alter == 0 || (next.alter != 0 && (same.alter > 0) == sharps))) {
            return same;
        }
    }
    if (const int midi = sounding + core::kSemitonesPerOctave;
        std::abs(next.alter) > Pitch::kMaxAlter && core::isMidi(midi)) { // of one altered twice
        const Pitch plain = Pitch::fromMidi(midi);
        return {.diatonic = diatonicIndex(plain), .alter = plain.alter()};
    }
    return next;
}

// Where the pitch of a bend turns or stops, in cents from the written note: the
// top of a bend, then where a release takes it.
void bendReaches(const core::BendCurve& curve, std::vector<int>& reaches) {
    reaches.clear();
    int last = 0;
    for (const core::BendPoint& point : curve.points()) {
        if (std::abs(point.cents - last) < kSemitoneCents / 4) {
            continue;
        }
        const std::size_t count = reaches.size();
        const int before = count > 1 ? reaches[count - 2] : 0;
        if (count > 0 && (point.cents > last) == (last > before)) {
            reaches.back() = point.cents; // still going the same way
        } else {
            reaches.push_back(point.cents);
        }
        last = point.cents;
    }
}

// Steps of the key signature accidentals in the treble clef, in writing order.
constexpr std::array<int, 7> kSharpSteps{0, 3, -1, 2, 5, 1, 4}; // F C G D A E B
constexpr std::array<int, 7> kFlatSteps{4, 1, 5, 2, 6, 3, 7};   // B E A D G C F

// Where the key signature accidental `index` goes in `clef`.
int keyStep(Clef clef, bool sharp, std::size_t index) {
    int shift = ((topLineIndex(clef) - kTrebleTopLine) % 7 + 7) % 7;
    if (shift > 3) {
        shift -= 7;
    }
    int step = (sharp ? kSharpSteps : kFlatSteps)[index] + shift;
    if (step < -1) {
        step += 7;
    } else if (step > 8) {
        step -= 7;
    }
    return step;
}

// ---- Glyph choice ---------------------------------------------------------------

int valueIndex(NoteValue value) {
    return static_cast<int>(value);
}

bool hasStem(NoteValue value) {
    return valueIndex(value) >= valueIndex(NoteValue::Half);
}

Glyph noteheadFor(NoteValue value, core::DrumHead head) {
    const int shape = value == NoteValue::DoubleWhole || value == NoteValue::Whole ? 0
                      : value == NoteValue::Half                                   ? 1
                                                                                   : 2;
    switch (head) {
    case core::DrumHead::X:
    case core::DrumHead::CircleX: // drawn as an x until the font has the circled one
        return offsetGlyph(Glyph::NoteheadXWhole, shape);
    case core::DrumHead::Diamond:
        return offsetGlyph(Glyph::NoteheadDiamondWhole, shape);
    case core::DrumHead::Normal:
        break;
    }
    return value == NoteValue::DoubleWhole ? Glyph::NoteheadDoubleWhole
                                           : offsetGlyph(Glyph::NoteheadWhole, shape);
}

Glyph accidentalFor(int alter) {
    switch (alter) {
    case -2:
        return Glyph::AccidentalDoubleFlat;
    case -1:
        return Glyph::AccidentalFlat;
    case 1:
        return Glyph::AccidentalSharp;
    case 2:
        return Glyph::AccidentalDoubleSharp;
    default:
        return Glyph::AccidentalNatural;
    }
}

Glyph restFor(NoteValue value) {
    return offsetGlyph(Glyph::RestDoubleWhole, valueIndex(value));
}

Glyph flagFor(NoteValue value, bool up) {
    return offsetGlyph(Glyph::Flag8thUp, 2 * (beamCount(value) - 1) + (up ? 0 : 1));
}

double stemLengthFor(NoteValue value) {
    return kStemLength + kExtraFlagStem * std::max(0, beamCount(value) - 2);
}

// ---- Measure contents -------------------------------------------------------------

struct Head {
    int step = 0; // half staff spaces below the top line
    int diatonic = 0;
    int alter = 0;
    bool tied = false; // its tie continues a note of the beat before
    bool foot = false; // a drum played with a foot
    Glyph glyph = Glyph::NoteheadBlack;
    std::optional<Glyph> accidental;
    double accidentalX = 0.0; // accidental origin, from the chord's x
    double dx = 0.0;          // notehead origin, from the chord's x
    int place = 0;            // columns of noteheads between it and the stem's own
    const core::Note* note = nullptr;
    bool ghost = false; // drawn between parentheses (ADR-0099)
    // The finger of a fretting hand, small left of the notehead (ADR-0093).
    std::optional<Glyph> fingering;
    double fingeringX = 0.0; // its origin, from the chord's x
    int bentFrom = 0;        // a note a bend goes to: the step of the one it comes from
};

// The number or the bracket of a tuplet beyond the notes of its group, for their
// slurs to clear.
struct TupletBox {
    double left = 0.0;
    double right = 0.0;
    double inner = 0.0; // its edge towards the notes
    double outer = 0.0; // and the far one
    bool above = true;
};

struct Chord {
    const core::Beat* beat = nullptr;
    std::size_t voice = 0;
    Fraction start;
    Fraction length;
    core::Duration duration;
    bool rest = false;
    bool measureRest = false; // a rest filling its voice's measure, centred
    std::vector<Head> heads;  // top to bottom
    bool stemUp = true;
    int beamGroup = -1;
    double headLeft = 0.0;
    double headRight = 0.0;
    // Beside the noteheads, the room the parentheses of its ghost notes take
    // on each side, gap included; 0 without ghost notes (ADR-0099).
    double ghostPad = 0.0;
    // As far beside them go its dots, past the parentheses of another voice.
    double dotPad = 0.0;
    double left = 0.0; // ink extents from the chord's x
    double right = 0.0;
    // From its column's x: a lower voice's chord moved beside an upper one's
    // that starts with it (ADR-0151).
    double shift = 0.0;
    double x = 0.0;
    double stemX = 0.0; // centre of the stem
    double stemStart = 0.0;
    double inkTop = 0.0; // noteheads, accidentals, stem and flag, or the rest
    double inkBottom = 0.0;
    // The grace notes drawn small before it (ADR-0079), each shaped at full
    // size around its own x, which is from this chord's x.
    std::vector<Chord> graces;
    bool slash = false; // a grace note before the beat: its stem is slashed
    // The notes its bends go to, small, one after the other, each around its own
    // x, which is from this chord's x (ADR-0476).
    std::vector<Chord> reaches;
    bool bent = false;       // one of its notes is
    bool struckBent = false; // the first of them is where the string is struck
    double reachRight = 0.0; // where the last of them ends, from x
    // The outer edge of its staccato and accents, on the notehead side.
    std::optional<double> marks;
    double breathX = 0.0;            // a breath mark's or a caesura's left, from x (ADR-0095)
    std::optional<TupletBox> tuplet; // of its group
};

// What a slur needs of a beat under it (ADR-0086): where its end goes and
// what it has to clear.
struct SlurNote {
    double x = 0.0; // the middle of its noteheads or rest
    double halfWidth = 0.0;
    double stemX = 0.0;
    double headTop = 0.0; // its noteheads and the marks on their side
    double headBottom = 0.0;
    double inkTop = 0.0; // all its ink and marks
    double inkBottom = 0.0;
    bool stemUp = true;
    bool stem = false;
    bool rest = false;
    int voiceSide = 0; // -1: the upper voice of several, 1: a lower one, 0: alone
    std::optional<TupletBox> tuplet;
};

// Whether a note of `notes` is on the string of `note`; notes without a
// string, off a fretted staff, are on any.
[[nodiscard]] bool onStringOf(const core::Note& note, std::span<const core::Note> notes) {
    return std::ranges::any_of(notes, [&](const core::Note& other) {
        return !note.position || !other.position || other.position->string == note.position->string;
    });
}

// Whether a note of `from` goes on legato to a note of `to` on its string
// (ADR-0097): it slides legato into it, or that note is hammered on or
// pulled off from it.
[[nodiscard]] bool legatoBetween(std::span<const core::Note> from, std::span<const core::Note> to) {
    return std::ranges::any_of(from,
                               [&](const core::Note& note) {
                                   return note.effects.slideOut == core::SlideOut::Legato &&
                                          onStringOf(note, to);
                               }) ||
           std::ranges::any_of(to, [&](const core::Note& note) {
               return note.effects.legatoFromPrevious && onStringOf(note, from);
           });
}

// Whether `beat` is slurred to `next`, the beat after it in its voice: marked
// so (ADR-0086), or joined to it by a hammer-on, a pull-off or a legato slide
// (ADR-0097). A beat with grace notes is played legato from them instead, and
// its slur starts at them (graceSlur).
[[nodiscard]] bool slurredTo(const core::Beat& beat, const core::Beat* next) {
    return beat.effects.slur ||
           (next != nullptr && next->graces.empty() && legatoBetween(beat.notes, next->notes));
}

// Whether the notes of `beat` go on legato from its last grace note
// (ADR-0097).
[[nodiscard]] bool legatoFromGrace(const core::Beat& beat) {
    return !beat.graces.empty() && legatoBetween(beat.graces.back().notes, beat.notes);
}

// Whether `note` slides on to the next note on its string (ADR-0098).
[[nodiscard]] bool slidesOn(const core::Note& note) {
    return note.effects.slideOut == core::SlideOut::Shift ||
           note.effects.slideOut == core::SlideOut::Legato;
}

// Of `count` notes, `noteAt(i)` the i-th (null for none), the index of the
// one `from` slides to (ADR-0098): the one on its string, or where strings
// are not known the one nearest in pitch.
[[nodiscard]] std::optional<std::size_t> slideTarget(const core::Note& from, std::size_t count,
                                                     const auto& noteAt) {
    std::optional<std::size_t> nearest;
    int distance = std::numeric_limits<int>::max();
    for (std::size_t i = 0; i < count; ++i) {
        const core::Note* to = noteAt(i);
        if (to == nullptr) {
            continue;
        }
        if (from.position && to->position) {
            if (from.position->string == to->position->string) {
                return i;
            }
            continue;
        }
        const int apart = std::abs(to->pitch.midiNumber() - from.pitch.midiNumber());
        if (apart < distance) {
            distance = apart;
            nearest = i;
        }
    }
    return nearest;
}

// Up the page (-1), down (1) or level (0): the way a line from `from` to `to`
// goes.
[[nodiscard]] double slideDirection(const core::Note& from, const core::Note& to) {
    const int rise = to.pitch.midiNumber() - from.pitch.midiNumber();
    return rise > 0 ? -1.0 : rise < 0 ? 1.0 : 0.0;
}

// The outer edge of a beam group's primary beam: y = edge + slope * (x - x0).
struct BeamLine {
    double edge = 0.0;
    double slope = 0.0;
    double x0 = 0.0;
    bool up = true;

    [[nodiscard]] double at(double x) const { return edge + slope * (x - x0); }
};

struct Column {
    Fraction start;
    std::span<const std::size_t> chords; // of the writer's list in time order
    double left = 0.0;
    double right = 0.0;
    double x = 0.0;
    core::Strum roll = core::Strum::None; // a strum written with a line beside the chord
    bool wavy = true;                     // that line, on a fretted staff (ADR-0478)
    double rollX = 0.0;                   // the line's centre, from the column's x
};

// An accidental of a column's chords of several voices, and the column of
// accidentals it stands in, from the right.
struct HeldAccidental {
    Head* head = nullptr;
    double shift = 0.0; // of its chord
    std::size_t column = 0;
};

class StandardWriter final : public StaffWriter {
public:
    StandardWriter(const core::Song& song, const core::Track& track, const core::Staff& staff,
                   bool lowerStaff, const EngravingFont& font, bool techniques,
                   const SymbolDrawings& drawings)
        : StaffWriter(font, kStaffHeight, 5), song_(song), staff_(staff), clef_(staff.clef()),
          fretting_(track.instrument().kind == core::InstrumentKind::Fretted),
          lowerStaff_(lowerStaff),
          percussion_(staff.clef() == Clef::Percussion ||
                      track.instrument().kind == core::InstrumentKind::Percussion),
          offset_(percussion_ ? 0 : track.instrument().writtenOffset), techniques_(techniques),
          rolls_(!percussion_ &&
                 (techniques || track.instrument().kind != core::InstrumentKind::Fretted)),
          strokes_(track, drawings.playedStrokes), rows_(font, overStaff(drawings)),
          dynamics_(font),
          aboveRow_(font, staff.isFretted() && !percussion_, lowerStaff ? nullptr : &track),
          lyrics_(staff) {}

    double header(std::size_t first, HeaderPart part, double x) override;
    double changes(std::size_t m, HeaderPart part, double x) override;
    double ending(std::size_t m, double x) override { return endingAt(m, x); }
    void collect(std::size_t m, std::vector<ColumnInk>& ink) override;
    [[nodiscard]] double emptyWidth() const override {
        return std::max(widthOf(Glyph::RestWhole), repeatWidth(repeat_));
    }
    void draw(std::span<const ColumnPosition> positions, double start, double barline) override;

private:
    // Without strings to draw on, a sleeve round the numbers is a bar and the
    // arc of each ringing note one line.
    [[nodiscard]] static SymbolDrawings overStaff(SymbolDrawings drawings) {
        if (drawings.palmMute == PalmMuteDrawing::Sleeve) {
            drawings.palmMute = PalmMuteDrawing::Bar;
        }
        drawings.letRing = LetRingDrawing::Line;
        return drawings;
    }

    void close(double width) override {
        tiesOut(width - defaults_.thinBarlineThickness - kTieGap);
        slidesOut(width - defaults_.thinBarlineThickness - kSlideGap);
        slursOut(width - defaults_.thinBarlineThickness - kSlurLineGap);
        octaveLinesOut(width);
        if (techniques_ && !rows_.empty()) {
            const std::size_t next = measureIndex_ + 1;
            rows_.place(list_, inkTop(), width - defaults_.thinBarlineThickness,
                        next < song_.measureCount() ? openingTechniques(staff_.measure(next))
                                                    : ColumnTechniques{});
        }
        if (!aboveRow_.empty()) {
            aboveRow_.place(list_, inkTop(), width);
        }
        // Lyrics right under the notes, dynamics under them (ADR-0084).
        if (!lyrics_.empty()) {
            lyrics_.place(list_, inkBottom(), height(), width - defaults_.thinBarlineThickness);
        }
        if (!sticks_.empty()) {
            placeSticks();
        }
        if (!dynamics_.empty()) {
            dynamics_.place(list_, inkBottom(), height(), width);
        }
        pedalLinesOut(width); // under the dynamics (ADR-0092)
    }

    // ---- Signatures ----

    [[nodiscard]] KeySignature keyAt(std::size_t m) const {
        return core::transposed(song_.measureHeader(m).keySignature,
                                core::writtenInterval(offset_));
    }

    // The clef in force at measure m (ADR-0087).
    Clef clefIn(std::size_t m) {
        if (percussion_) {
            return staff_.clef(); // drums keep theirs
        }
        return context_.at(m).clef;
    }

    double headerAt(std::size_t first, HeaderPart part, double x) {
        measure_ = first;
        switch (part) {
        case HeaderPart::Clef: {
            startLine(first);
            const ClefGlyph clef = clefGlyph(clef_);
            x = glyphFrom(clef.glyph, x + kClefX, clef.y, Role::Clef);
            break;
        }
        case HeaderPart::Key:
            x = keySignature(keyAt(first), x);
            break;
        case HeaderPart::Time:
            if (first > 0 && song_.measureHeader(first - 1).timeSignature ==
                                 song_.measureHeader(first).timeSignature) {
                return x;
            }
            x = timeSignature(song_.measureHeader(first).timeSignature, x + kHeaderGap,
                              kMiddleLine);
            break;
        }
        // Ties from the line before start after the header, and so do the
        // slurs its last beats were slurred into (ADR-0086).
        lineStart_ = x;
        return x;
    }

    // Forgets the line before the one starting at measure `first`.
    void startLine(std::size_t first) {
        clef_ = clefIn(first);
        lineFirst_ = first;
        slideIncoming_.fill(first > 0);
        for (auto& starts : slideStarts_) {
            starts.clear();
        }
        for (std::size_t v = 0; v < core::Measure::kMaxVoices; ++v) {
            slurNotes_[v].clear();
            bool carried = false;
            if (first > 0) {
                const std::vector<core::Beat>& before = staff_.measure(first - 1).voices[v].beats;
                carried = !before.empty() &&
                          slurredTo(before.back(), beatAfter(first - 1, v, before.back()));
            }
            slurOpen_[v] = carried;
            slurIncoming_[v] = carried;
        }
    }

    // Draws a key signature after `x`; returns the new x (unchanged when empty).
    double keySignature(const KeySignature& key, double x, bool cancel = false) {
        if (percussion_ || key.fifths() == 0) {
            return x;
        }
        const bool sharp = key.fifths() > 0;
        const Glyph accidental = cancel  ? Glyph::AccidentalNatural
                                 : sharp ? Glyph::AccidentalSharp
                                         : Glyph::AccidentalFlat;
        x += kHeaderGap;
        const auto count = static_cast<std::size_t>(std::abs(key.fifths()));
        for (std::size_t i = 0; i < count; ++i) {
            x = glyphFrom(accidental, x, yOf(keyStep(clef_, sharp, i)), Role::KeySignature);
            if (i + 1 < count) {
                x += kKeyAccidentalGap;
            }
        }
        return x;
    }

    // Signature changes at the start of measure m, drawn after the barline.
    double changesAt(std::size_t m, HeaderPart part, double x) {
        measure_ = m;
        if (part == HeaderPart::Key) {
            clef_ = clefIn(m);
            const KeySignature before = keyAt(m - 1);
            const KeySignature now = keyAt(m);
            if (now.fifths() != before.fifths()) {
                x = now.fifths() == 0 ? keySignature(before, x, true) : keySignature(now, x);
            }
        } else if (song_.measureHeader(m).timeSignature !=
                   song_.measureHeader(m - 1).timeSignature) {
            x = timeSignature(song_.measureHeader(m).timeSignature, x + kHeaderGap, kMiddleLine);
        }
        return x;
    }

    // ---- One measure ----

    // ---- One measure ----

    // The ink of the columns read by read().
    void columnInk(std::vector<ColumnInk>& ink) const {
        ink.clear();
        for (const Column& column : columns_) {
            Fraction longest;
            std::int8_t room = 0;
            for (const std::size_t c : column.chords) {
                longest = std::max(longest, chords_[c].length);
                if (chords_[c].beat != nullptr) { // an empty measure's rest has none
                    room = roomOf(room, chords_[c].beat->room);
                }
            }
            ink.push_back(ColumnInk{.start = column.start,
                                    .longest = longest,
                                    .left = column.left,
                                    .right = column.right,
                                    .room = room});
        }
    }

    void drawMeasure(std::span<const ColumnPosition> positions, double start, double barline) {
        measure_ = measureIndex_;
        measureStart_ = start;
        for (Column& column : columns_) {
            column.x = columnX(positions, column.start);
            for (const std::size_t c : column.chords) {
                chords_[c].x = column.x + chords_[c].shift;
            }
        }
        for (Chord& chord : chords_) {
            if (chord.measureRest) {
                tieStarts_[chord.voice].clear();
                slideStarts_[chord.voice].clear();
                slideIncoming_[chord.voice] = false;
                continue;
            }
            const ScopedVoice scopedVoice(*this, static_cast<std::uint8_t>(chord.voice + 1));
            draw(chord);
            drawGraces(chord);
            drawReaches(chord);
            ties(chord);
            slides(chord);
            articulations(chord);
            breath(chord);
        }
        for (const Column& column : columns_) {
            if (column.roll != core::Strum::None) {
                const std::uint8_t rollVoice =
                    !column.chords.empty()
                        ? static_cast<std::uint8_t>(chords_[column.chords.front()].voice + 1)
                        : 0;
                const ScopedVoice scopedVoice(*this, rollVoice);
                arpeggio(column);
            }
        }
        if (voiceCount_ == 0) {
            for (auto& starts : tieStarts_) {
                starts.clear();
            }
            for (auto& starts : slideStarts_) {
                starts.clear();
            }
            slideIncoming_.fill(false);
        }
        beamLines_.clear();
        for (const BeamGroup& group : beamGroups_) {
            const ScopedVoice scopedVoice(
                *this, static_cast<std::uint8_t>(chords_[group.first].voice + 1));
            beamLines_.push_back(beam(group));
        }
        for (const TupletSpan& group : tuplets_) {
            const ScopedVoice scopedVoice(
                *this, static_cast<std::uint8_t>(chords_[group.first].voice + 1));
            tuplet(group);
        }
        outerArticulations();
        fingerings();
        slurs();
        centreMeasureRests(start, barline);
        measureRepeat(repeat_, start, barline);
        const std::size_t curves = list_.curves.size();
        slursAhead(barline);
        fermatas(start, barline);
        ornaments(positions, barline);
        list_.curves.erase(list_.curves.begin() + static_cast<std::ptrdiff_t>(curves),
                           list_.curves.end());
        if (techniques_) {
            markTechniques(positions, barline);
        }
    }

    // The fingerings over a chord's notes, or for a fretted instrument the
    // plucking fingers (ADR-0093): one over the other in the order of the
    // notes, centred on the noteheads, clear of the ink; under the notes on a
    // lower staff of the track and for the lower voice of two. Slurs go round
    // them.
    void fingerings() {
        std::vector<Glyph> marks;
        for (Chord& chord : chords_) {
            if (chord.beat == nullptr || chord.rest || percussion_) {
                continue;
            }
            marks.clear();
            for (const Head& head : chord.heads) { // top to bottom
                if (head.note == nullptr) {
                    continue;
                }
                const core::Finger finger =
                    fretting_ ? head.note->effects.pluck : head.note->effects.fingering;
                if (finger != core::Finger::None) {
                    marks.push_back(fretting_ ? pluckGlyph(finger) : fingerGlyph(finger));
                }
            }
            if (marks.empty()) {
                continue;
            }
            const ScopedVoice scopedVoice(*this, static_cast<std::uint8_t>(chord.voice + 1));
            const bool below = voiceCount_ > 1 ? !voiceUp_[chord.voice] : lowerStaff_;
            const double middle = chord.x + (chord.headLeft + chord.headRight) / 2;
            double half = 0.0;
            for (const Glyph mark : marks) {
                half = std::max(half, metrics(mark).box.width() / 2);
            }
            const Extents ink = inkBetween(middle - half, middle + half);
            double edge = below ? ink.bottom + kFingeringGap : ink.top - kFingeringGap;
            // Outwards from the notes: under them the highest note's first,
            // over them the lowest note's.
            for (std::size_t k = 0; k < marks.size(); ++k) {
                const Glyph mark = below ? marks[k] : marks[marks.size() - 1 - k];
                const BoundingBox& box = metrics(mark).box;
                const double x = middle - (box.southWest.x + box.northEast.x) / 2;
                const double y = below ? edge + box.northEast.y : edge + box.southWest.y;
                glyph(mark, x, y, Role::Fingering);
                edge = below ? y - box.southWest.y + kFingeringStackGap
                             : y - box.northEast.y - kFingeringStackGap;
            }
            const double outer = below ? edge - kFingeringStackGap : edge + kFingeringStackGap;
            if (below) {
                chord.inkBottom = std::max(chord.inkBottom, outer);
            } else {
                chord.inkTop = std::min(chord.inkTop, outer);
            }
            if (below == chord.stemUp) { // on the notehead side
                chord.marks = outer;
            }
        }
    }

    // The mark over a chord: "tr" for a trill (ADR-0090), else the glyph of a
    // mordent or a turn (ADR-0091); nullopt without either.
    static std::optional<Glyph> ornamentOf(const Chord& chord) {
        std::optional<Glyph> found;
        for (const Head& head : chord.heads) {
            if (head.note == nullptr) {
                continue;
            }
            if (head.note->effects.trill.isTrill()) {
                return Glyph::OrnamentTrill;
            }
            if (!found && head.note->effects.ornament != core::Ornament::None) {
                found = ornamentGlyph(head.note->effects.ornament);
            }
        }
        return found;
    }

    // The trills, mordents and turns of the measure's beats (ADR-0090,
    // ADR-0091): the mark centred over the notehead, clear of the ink, under
    // the staff for the lower voice of two; after "tr", a wavy line on to the
    // next column when there is room for it.
    void ornaments(std::span<const ColumnPosition> positions, double barline) {
        const double centre = widthOf(Glyph::NoteheadBlack) / 2;
        const BoundingBox& wave = metrics(Glyph::WiggleTrill).box;
        const double advance = metrics(Glyph::WiggleTrill).advanceWidth > 0.0
                                   ? metrics(Glyph::WiggleTrill).advanceWidth
                                   : wave.width();
        for (const Chord& chord : chords_) {
            if (chord.beat == nullptr || chord.rest) {
                continue;
            }
            const std::optional<Glyph> mark = ornamentOf(chord);
            if (!mark) {
                continue;
            }
            const ScopedVoice scopedVoice(*this, static_cast<std::uint8_t>(chord.voice + 1));
            const BoundingBox& box = metrics(*mark).box;
            const bool below = voiceCount_ > 1 && !voiceUp_[chord.voice];
            const double x = chord.x + centre - (box.southWest.x + box.northEast.x) / 2;
            const double from = x + box.northEast.x + kTrillWaveGap;
            const double to = nextColumnX(positions, chord.start, barline) - kTrillEndGap;
            // Each wave reaches past its advance into the next: n of them span
            // (n - 1) advances and one wave's width.
            const int waves =
                *mark != Glyph::OrnamentTrill
                    ? 0
                    : static_cast<int>(std::floor((to - from - wave.width()) / advance)) + 1;
            const double reach =
                waves >= 1 ? from + (waves - 1) * advance + wave.width() : x + box.northEast.x;
            const Extents ink = inkBetween(x + box.southWest.x, reach);
            const double y = below ? ink.bottom + kTrillGap + box.northEast.y
                                   : ink.top - kTrillGap + box.southWest.y;
            glyph(*mark, x, y, Role::Ornament);
            if (waves < 1) {
                continue;
            }
            // The wavy line through the middle of the letters.
            const double middle = y - (box.southWest.y + box.northEast.y) / 2;
            const double waveY = middle + (wave.southWest.y + wave.northEast.y) / 2;
            for (int i = 0; i < waves; ++i) {
                glyph(Glyph::WiggleTrill, from + i * advance - wave.southWest.x, waveY,
                      Role::Ornament);
            }
        }
    }

    // The fermatas of the measure's beats (ADR-0085), centred on the notehead
    // or the rest: above, or under the staff for the lower voice of two.
    void fermatas(double start, double barline) {
        const double centre = widthOf(Glyph::NoteheadBlack) / 2;
        for (const Chord& chord : chords_) {
            if (chord.beat == nullptr || chord.beat->effects.fermata == core::Fermata::None) {
                continue;
            }
            const ScopedVoice scopedVoice(*this, static_cast<std::uint8_t>(chord.voice + 1));
            const bool below = voiceCount_ > 1 && !voiceUp_[chord.voice];
            fermata(chord.beat->effects.fermata,
                    chord.measureRest ? (start + barline) / 2 : chord.x + centre, below);
        }
    }

    void centreMeasureRests(double start, double barline) {
        if (repeat_ != core::MeasureRepeat::None) { // its sign instead (ADR-0102)
            return;
        }
        for (const Chord& chord : chords_) {
            const RestOf of = restOf(chord);
            if (chord.measureRest && of != RestOf::Another) {
                const ScopedVoice scopedVoice(*this, ownerOf(chord, of));
                const BoundingBox& box = metrics(Glyph::RestWhole).box;
                const double left = (start + barline - box.width()) / 2;
                const double y = restY(chord, Glyph::RestWhole, left);
                glyph(Glyph::RestWhole, left - box.southWest.x, y, Role::Rest);
                restLedger(Glyph::RestWhole, left, y);
            }
        }
    }

    // The clef measure m + 1 changes to, smaller, before the barline closing
    // m: engravers warn of a change before the measure, and at the end of a
    // line before the next (ADR-0087).
    double endingAt(std::size_t m, double x) {
        if (percussion_ || m + 1 >= staff_.measureCount()) {
            return x;
        }
        const std::optional<Clef>& next = context_.at(m).closingClef;
        if (!next) {
            return x;
        }
        measure_ = m;
        const ClefGlyph clef = clefGlyph(*next);
        const BoundingBox& box = metrics(clef.glyph).box;
        glyph(clef.glyph, x - box.southWest.x * kClefChangeScale, clef.y, Role::Clef,
              kClefChangeScale);
        return x + box.width() * kClefChangeScale + kClefChangeGap;
    }

    // Drops the last measure's chords and keeps the room of their noteheads.
    void clearChords() {
        for (Chord& chord : chords_) {
            if (chord.heads.capacity() > 0) {
                chord.heads.clear();
                spareHeads_.push_back(std::move(chord.heads));
            }
        }
        chords_.clear();
    }

    // Reads measure m into chords_, columns_ and beamGroups_.
    void read(std::size_t m) {
        measure_ = m;
        measureIndex_ = m;
        clef_ = clefIn(m);
        clearChords();
        columns_.clear();
        beamGroups_.clear();
        tuplets_.clear();
        const core::Measure& measure = staff_.measure(m);
        const TimeSignature time = song_.measureHeader(m).timeSignature;
        const Fraction length = time.measureLength();
        repeat_ = context_.at(m).repeat;
        voiceCount_ = 0;
        for (const core::Voice& voice : measure.voices) {
            if (!voice.isEmpty()) {
                ++voiceCount_;
            }
        }
        if (voiceCount_ == 0) {
            Chord rest;
            rest.length = length;
            rest.rest = true;
            rest.measureRest = true;
            chords_.push_back(std::move(rest));
            return;
        }
        for (std::size_t v = 0; v < measure.voices.size(); ++v) {
            const auto& beats = measure.voices[v].beats;
            Fraction at;
            const std::size_t voiceStart = chords_.size();
            const core::TieChains chains(song_, staff_, v, core::TieReading::Sounding);
            for (std::size_t b = 0; b < beats.size(); ++b) {
                const Beat& beat = beats[b];
                Chord chord;
                chord.beat = &beat;
                chord.voice = v;
                chord.start = at;
                chord.length = beat.duration.length();
                chord.duration = beat.duration;
                chord.rest = beat.isRest();
                chord.measureRest = chord.rest && beats.size() == 1 && chord.length >= length;
                if (!beat.notes.empty() && !spareHeads_.empty()) {
                    chord.heads = std::move(spareHeads_.back());
                    spareHeads_.pop_back();
                }
                chord.heads.reserve(beat.notes.size());
                for (std::size_t n = 0; n < beat.notes.size(); ++n) {
                    Head head = headOf(beat.notes[n], beat.duration.value(), beat.effects.ottava);
                    // A tie that continues nothing (ADR-0394) has no arc, and
                    // its note its accidental.
                    head.tied = chains.previous({.measure = m, .beat = b, .note = n}).has_value();
                    chord.heads.push_back(head);
                }
                std::ranges::sort(chord.heads, {}, &Head::step);
                readBends(chord, m);
                for (const core::Grace& grace : beat.graces) {
                    if (grace.notes.empty()) {
                        continue;
                    }
                    Chord small;
                    small.voice = v;
                    small.duration = grace.duration;
                    small.slash = !grace.onBeat;
                    for (const core::Note& note : grace.notes) {
                        small.heads.push_back(
                            headOf(note, grace.duration.value(), beat.effects.ottava));
                    }
                    std::ranges::sort(small.heads, {}, &Head::step);
                    chord.graces.push_back(std::move(small));
                }
                at += chord.length;
                chords_.push_back(std::move(chord));
            }
            groupVoice(voiceStart, time);
        }
        order_.resize(chords_.size());
        std::iota(order_.begin(), order_.end(), std::size_t{0});
        const auto startOf = [this](std::size_t c) {
            return chords_[c].start;
        };
        if (voiceCount_ > 1) { // the chords of one voice are in order as they are read
            std::ranges::stable_sort(order_, {}, startOf);
        }
        accidentals(m);
        voiceDirections();
        for (std::size_t c = 0; c < chords_.size(); ++c) {
            if (chords_[c].beamGroup < 0) {
                chords_[c].stemUp = stemUpFor({.first = c, .last = c});
            }
        }
        for (const BeamGroup& group : beamGroups_) {
            const bool up = stemUpFor(group);
            for (std::size_t c = group.first; c <= group.last; ++c) {
                chords_[c].stemUp = up;
            }
        }
        for (Chord& chord : chords_) {
            if (!chord.measureRest) {
                shape(chord);
                makeRoomForSlides(chord);
                placeGraces(chord);
            }
        }
        // Columns: chords starting together.
        std::erase_if(order_, [this](std::size_t c) { return chords_[c].measureRest; });
        for (std::size_t i = 0; i < order_.size(); ++i) {
            const std::size_t c = order_[i];
            if (columns_.empty() || columns_.back().start != chords_[c].start) {
                Column column;
                column.start = chords_[c].start;
                column.left = std::numeric_limits<double>::max();
                column.right = std::numeric_limits<double>::lowest();
                columns_.push_back(std::move(column));
            }
            Column& column = columns_.back();
            const std::size_t before = column.chords.size();
            column.chords = std::span<const std::size_t>(order_).subspan(i - before, before + 1);
            column.left = std::min(column.left, chords_[c].left);
            column.right = std::max(column.right, chords_[c].right);
        }
        if (voiceCount_ > 1) {
            for (Column& column : columns_) {
                if (column.chords.size() > 1) {
                    separateVoices(column);
                }
            }
        }
        if (rolls_) {
            for (Column& column : columns_) {
                rollRoom(column);
            }
        }
    }

    // ---- Two voices on one staff (ADR-0151) ----

    // How far right of its column `lower`, a chord of a voice with stems down,
    // goes so that its noteheads clear those of `upper`, a chord of a voice
    // with stems up that starts with it. Nothing when every note of one is a
    // third or more from every note of the other, or their unisons share one
    // notehead (the same notehead, alteration and dots). A second apart: beside
    // it, the two stems in one line. Otherwise (a unison of different noteheads,
    // alterations or dots, or a unison and a second together) right of its
    // noteheads and dots.
    [[nodiscard]] double voiceShift(const Chord& upper, const Chord& lower) const {
        bool second = false;
        bool unison = false;
        bool apart = false;
        for (const Head& high : upper.heads) {
            for (const Head& low : lower.heads) {
                const int steps = low.step - high.step;
                if (steps == 0) {
                    unison = true;
                    apart = apart || high.glyph != low.glyph || high.alter != low.alter ||
                            upper.duration.dots() != lower.duration.dots() || high.ghost ||
                            low.ghost || high.dx != 0.0 || low.dx != 0.0;
                } else if (steps == 1 || steps == -1) {
                    second = true;
                }
            }
        }
        if (!second && !apart) {
            return 0.0;
        }
        const bool stems = hasStem(upper.duration.value()) && hasStem(lower.duration.value());
        const bool flippedOut =
            std::ranges::any_of(upper.heads, [](const Head& head) { return head.dx > 0.0; }) ||
            std::ranges::any_of(lower.heads, [](const Head& head) { return head.dx < 0.0; });
        if (!unison && stems && upper.duration.dots() == 0 && !flippedOut &&
            upper.ghostPad == 0.0 && lower.ghostPad == 0.0) {
            const double up = stemAnchor(upper.heads.back(), true).x - defaults_.stemThickness;
            return up - stemAnchor(lower.heads.front(), false).x;
        }
        double right = upper.headRight + upper.ghostPad;
        if (upper.duration.dots() > 0) {
            right += dotsWidth(upper.duration.dots()) + kDotGap;
        }
        return right - (lower.headLeft - lower.ghostPad);
    }

    // Whether the two chords have a note on one line or space with different
    // alterations: F and F sharp.
    [[nodiscard]] static bool alteredUnison(const Chord& a, const Chord& b) {
        return std::ranges::any_of(a.heads, [&b](const Head& head) {
            return std::ranges::any_of(b.heads, [&head](const Head& other) {
                return other.step == head.step && other.alter != head.alter;
            });
        });
    }

    // Whether `chord`, at `shift` from the column of `other`, would have its
    // noteheads, parentheses or dots drawn over those of `other`. A notehead
    // both share, with the same alteration and dots, is one.
    [[nodiscard]] bool meets(const Chord& other, const Chord& chord, double shift) const {
        struct Span {
            double left = 0.0;
            double right = 0.0;
            [[nodiscard]] bool over(const Span& to) const {
                return left < right - kEpsilon && left < to.right - kEpsilon &&
                       to.left < right - kEpsilon;
            }
        };
        const auto headAt = [this](const Head& head, double at) {
            const BoundingBox& box = metrics(head.glyph).box;
            return Span{at + head.dx + box.southWest.x, at + head.dx + box.northEast.x};
        };
        // What a chord has on each side of its noteheads.
        const auto sidesMeet = [this](const Chord& of, double at, const Span& head) {
            const Span before{at + of.headLeft - of.ghostPad, at + of.headLeft};
            const Span after{at + of.headRight, at + headsEnd(of)};
            return before.over(head) || after.over(head);
        };
        for (const Head& mine : chord.heads) {
            for (const Head& theirs : other.heads) {
                const int steps = std::abs(mine.step - theirs.step);
                if (steps > kSideReach) {
                    continue;
                }
                const Span me = headAt(mine, shift);
                const Span them = headAt(theirs, other.shift);
                const bool shared = steps == 0 && mine.glyph == theirs.glyph &&
                                    mine.alter == theirs.alter && mine.ghost == theirs.ghost &&
                                    chord.duration.dots() == other.duration.dots() &&
                                    std::abs(me.left - them.left) < kEpsilon;
                if ((steps <= 1 && !shared && me.over(them)) || sidesMeet(other, other.shift, me) ||
                    sidesMeet(chord, shift, them)) {
                    return true;
                }
            }
        }
        return false;
    }

    // Where the parentheses and dots right of a chord's noteheads end, from
    // its x.
    [[nodiscard]] double headsEnd(const Chord& chord) const {
        const int count = chord.duration.dots();
        return chord.headRight +
               (count > 0 ? std::max(chord.ghostPad, chord.dotPad) + dotsWidth(count) + kDotGap
                          : chord.ghostPad);
    }

    // Moves the chords in `column` whose notes would collide with those of a
    // voice before beside them: the first voice with stems down for the first
    // with stems up, then the other voices for all before them. Stacks the
    // accidentals of the chords that stay as one chord's, and widens the
    // column's ink.
    void separateVoices(Column& column) {
        std::array<std::size_t, core::Measure::kMaxVoices> notes{}; // chords with notes, placed
        std::size_t count = 0;
        std::size_t up = chords_.size(); // the first chord with its stem up, and down
        std::size_t down = chords_.size();
        for (const std::size_t c : column.chords) {
            const Chord& chord = chords_[c];
            if (chord.rest || chord.heads.empty() || count == notes.size()) {
                continue;
            }
            notes[count++] = c;
            std::size_t& first = chord.stemUp ? up : down;
            first = std::min(first, c);
        }
        // Each chord that moves, beside each chord it moves for.
        std::array<std::pair<std::size_t, std::size_t>, 16> beside{};
        std::size_t besides = 0;
        const bool pair = up < chords_.size() && down < chords_.size();
        if (pair) {
            const Chord& upper = chords_[up];
            const Chord& lower = chords_[down];
            double needed = voiceShift(upper, lower);
            if (needed == 0.0 && (upper.ghostPad > 0.0 || lower.ghostPad > 0.0) &&
                meets(upper, lower, 0.0)) { // parentheses over a notehead that flipped
                needed = headsEnd(upper) + kVoiceGap - (lower.headLeft - lower.ghostPad);
            }
            if (needed > 0.0) {
                chords_[down].shift = needed;
                beside[besides++] = {down, up};
            }
        }
        const auto before = [&](std::size_t c) {
            return c == up || (pair && c == down);
        };
        std::stable_partition(notes.begin(), notes.begin() + static_cast<std::ptrdiff_t>(count),
                              before);
        for (std::size_t i = pair ? 2 : 1; i < count; ++i) {
            Chord& chord = chords_[notes[i]];
            for (std::size_t j = 0; j < i;) {
                const Chord& other = chords_[notes[j]];
                if (!meets(other, chord, chord.shift)) {
                    ++j;
                    continue;
                }
                chord.shift =
                    other.shift + headsEnd(other) + kVoiceGap - (chord.headLeft - chord.ghostPad);
                if (besides < beside.size()) {
                    beside[besides++] = {notes[i], notes[j]};
                }
                j = 0; // and clear of the others where it is now
            }
        }
        // Of three voices or more, one stack for them all.
        const bool together = count > 2 && besides > 0;
        const bool stacked = stackAccidentals(column, together);
        // What a chord that moved has left of its noteheads goes left of the
        // ink of the chords it moved beside, accidentals stacked above
        // included. Two alterations of one note stand in the order of their
        // noteheads, so there those of the chord that stayed go left of its own.
        for (std::size_t b = 0; b < besides && !(together && stacked);) {
            const std::size_t l = beside[b].first;
            const std::size_t from = b;
            Chord& lower = chords_[l];
            double clear = std::numeric_limits<double>::max();
            for (; b < besides && beside[b].first == l; ++b) {
                const Chord& upper = chords_[beside[b].second];
                clear = std::min(clear, upper.shift + (alteredUnison(upper, lower)
                                                           ? upper.headLeft - upper.ghostPad
                                                           : upper.left));
            }
            for (std::size_t i = 0; i < count && together; ++i) { // moved past them too
                const Chord& other = chords_[notes[i]];
                if (other.shift < lower.shift) {
                    clear = std::min(clear, other.shift + other.left);
                }
            }
            moveLeftOf(lower, clear);
            for (std::size_t k = from; k < b; ++k) {
                Chord& upper = chords_[beside[k].second];
                if (alteredUnison(upper, lower)) {
                    moveLeftOf(upper, lower.shift + accidentalsLeft(lower));
                }
            }
        }
        // Then the fingerings and grace notes of each voice go left of those of
        // the voices before it, and of any voice's notes, that are in their way.
        bool moved = false;
        for (std::size_t i = 0; i < count; ++i) {
            Chord& chord = chords_[notes[i]];
            for (std::size_t j = 0; j < count;) {
                const Chord& other = chords_[notes[j]];
                if (j == i || !leftmostMeets(chord, other, j < i)) {
                    ++j;
                    continue;
                }
                moveLeftOf(chord, other.shift + other.left, false);
                moved = true;
                j = 0;
            }
        }
        for (std::size_t i = 0; i < count; ++i) {
            moved = dotsPastOthers(column, chords_[notes[i]]) || moved;
        }
        for (std::size_t i = 0; i < count; ++i) {
            moved =
                reachesPastOthers(chords_[notes[i]],
                                  [&](auto&& visit) {
                                      for (std::size_t j = 0; j < count; ++j) {
                                          if (j != i && anyInk(chords_[notes[j]], j < i, visit)) {
                                              return true;
                                          }
                                      }
                                      return false;
                                  }) ||
                moved;
        }
        for (std::size_t i = 0; i < count; ++i) {
            moved = breathPastOthers(column, chords_[notes[i]]) || moved;
        }
        if (besides == 0 && !stacked && !moved) {
            return;
        }
        column.left = std::numeric_limits<double>::max();
        column.right = std::numeric_limits<double>::lowest();
        for (const std::size_t c : column.chords) {
            column.left = std::min(column.left, chords_[c].shift + chords_[c].left);
            column.right = std::max(column.right, chords_[c].shift + chords_[c].right);
        }
    }

    // Puts the dots of `chord` right of what another voice has at their height:
    // parentheses beside the same noteheads, and noteheads that flipped.
    // Returns whether they moved.
    bool dotsPastOthers(const Column& column, Chord& chord) const {
        if (chord.duration.dots() == 0) {
            return false;
        }
        // A dot is level with its note or a step off it, and parentheses reach
        // two steps over and under theirs.
        const auto beside = [&chord](const Chord& other) {
            return std::ranges::any_of(other.heads, [&chord](const Head& ghost) {
                return ghost.ghost && std::ranges::any_of(chord.heads, [&ghost](const Head& head) {
                           return std::abs(head.step - ghost.step) <= 3;
                       });
            });
        };
        for (const std::size_t c : column.chords) {
            const Chord& other = chords_[c];
            if (other.ghostPad > 0.0 && other.voice != chord.voice &&
                std::abs(other.shift - chord.shift) < kEpsilon && beside(other)) {
                chord.dotPad =
                    std::max(chord.dotPad, other.headRight + other.ghostPad - chord.headRight);
            }
        }
        // Past the noteheads of another voice that flipped into their way.
        const double width = dotsWidth(chord.duration.dots());
        const auto start = [&chord] { // of the dots, from the column's x
            return chord.shift + chord.headRight + std::max(chord.ghostPad, chord.dotPad);
        };
        for (std::size_t i = 0; i < column.chords.size();) {
            const Chord& other = chords_[column.chords[i++]];
            if (other.rest || other.voice == chord.voice) {
                continue;
            }
            for (const Head& theirs : other.heads) {
                const BoundingBox& box = metrics(theirs.glyph).box;
                const double right = other.shift + theirs.dx + box.northEast.x;
                if (right <= start() + kEpsilon ||
                    other.shift + theirs.dx + box.southWest.x >= start() + width - kEpsilon ||
                    std::ranges::none_of(chord.heads, [&theirs](const Head& head) {
                        return std::abs(head.step - theirs.step) <= kSideReach;
                    })) {
                    continue;
                }
                chord.dotPad = right - chord.shift - chord.headRight;
                i = 0; // and clear of the others where they are now
            }
        }
        if (chord.dotPad <= chord.ghostPad) {
            return false;
        }
        chord.right = std::max(chord.right,
                               chord.headRight + chord.dotPad + dotsWidth(chord.duration.dots()));
        return true;
    }

    // Puts the breath mark or the caesura of `chord` after the notes and dots of
    // every voice, where those reach past it. Returns whether it moved.
    bool breathPastOthers(const Column& column, Chord& chord) const {
        const std::optional<Glyph> mark = breathGlyph(chord);
        if (!mark) {
            return false;
        }
        double right = chord.headRight + std::max(chord.ghostPad, chord.dotPad) +
                       dotsWidth(chord.duration.dots());
        for (const std::size_t c : column.chords) {
            const Chord& other = chords_[c];
            if (&other != &chord && !other.rest) {
                right = std::max(
                    right, other.shift - chord.shift +
                               (breathGlyph(other) ? other.breathX - kBreathGap : other.right));
            }
        }
        if (right + kBreathGap <= chord.breathX + kEpsilon) {
            return false;
        }
        chord.breathX = right + kBreathGap;
        chord.right = std::max(chord.right, chord.breathX + metrics(*mark).box.width());
        return true;
    }

    // Puts the notes that the bends of `chord` go to right of its dots, where
    // those went past another voice, and of what the other voices have at
    // their height: `anyOther(visit)` calls visit(ink) for that until it
    // returns true, and returns whether it did. Returns whether they moved.
    template <typename AnyOther>
    bool reachesPastOthers(Chord& chord, AnyOther&& anyOther) const {
        if (chord.reaches.empty()) {
            return false;
        }
        const auto move = [&chord](std::size_t from, double by) {
            for (std::size_t r = from; r < chord.reaches.size(); ++r) {
                chord.reaches[r].x += by;
            }
            chord.reachRight += by;
            chord.breathX += by; // it comes after them
            chord.right += by;
        };
        bool moved = chord.dotPad > chord.ghostPad;
        if (moved) {
            move(0, chord.dotPad - chord.ghostPad);
        }
        for (std::size_t r = 0; r < chord.reaches.size();) {
            const Chord& reach = chord.reaches[r];
            const double left = chord.shift + reach.x + reach.left * kGraceScale;
            double right = left; // of what is in its way
            const bool meets =
                anyNote(reach, chord.shift + reach.x, kGraceScale, [&](const Ink& ink) {
                    return anyOther([&](const Ink& theirs) {
                        right = theirs.right;
                        return ink.meets(theirs);
                    });
                });
            if (!meets) {
                ++r;
                continue;
            }
            move(r, right + kReachGap - left); // and looked at again where it is now
            moved = true;
        }
        return moved;
    }

    // What a chord has left of its noteheads (accidentals, fingerings, grace
    // notes) goes left of `clear`, from the column's x: where the ink starts
    // that is in its way. Without `accidentals`, those stay.
    void moveLeftOf(Chord& chord, double clear, bool accidentals = true) {
        double right = std::numeric_limits<double>::lowest();
        if (!chord.graces.empty()) {
            const Chord& last = chord.graces.back();
            right = last.x + last.right * kGraceScale;
        }
        for (const Head& head : chord.heads) {
            if (head.accidental && accidentals) {
                right =
                    std::max(right, head.accidentalX + metrics(*head.accidental).box.northEast.x);
            }
            if (head.fingering) {
                right = std::max(right, head.fingeringX + metrics(*head.fingering).box.northEast.x *
                                                              kFingeringLeftScale);
            }
        }
        if (right == std::numeric_limits<double>::lowest()) {
            return;
        }
        const double by = clear - kAccidentalGap - chord.shift - right;
        if (by >= 0.0) {
            return;
        }
        for (Head& head : chord.heads) {
            if (head.accidental && accidentals) {
                head.accidentalX += by;
            }
            if (head.fingering) {
                head.fingeringX += by;
            }
        }
        for (Chord& grace : chord.graces) {
            grace.x += by;
        }
        chord.left += by;
    }

    // The ink of a glyph drawn at `scale`: from the column's x, and in steps
    // from the top line down, as Head::step.
    struct Ink {
        double left = 0.0;
        double right = 0.0;
        double top = 0.0;
        double bottom = 0.0;

        [[nodiscard]] bool meets(const Ink& other) const noexcept {
            return left < other.right - kEpsilon && other.left < right - kEpsilon &&
                   top < other.bottom - kEpsilon && other.top < bottom - kEpsilon;
        }
    };
    [[nodiscard]] Ink inkAt(Glyph glyph, double x, double step, double scale) const {
        const BoundingBox& box = metrics(glyph).box;
        return {.left = x + box.southWest.x * scale,
                .right = x + box.northEast.x * scale,
                .top = step - 2 * box.northEast.y * scale,
                .bottom = step - 2 * box.southWest.y * scale};
    }

    // Calls visit(ink) for the noteheads and accidentals of `chord`, drawn at
    // `x` and at `scale` of its size, until it returns true. Returns whether it
    // did.
    template <typename Visit>
    bool anyNote(const Chord& chord, double x, double scale, Visit&& visit) const {
        return std::ranges::any_of(chord.heads, [&](const Head& head) {
            return visit(inkAt(head.glyph, x + head.dx * scale, head.step, scale)) ||
                   (head.accidental &&
                    visit(inkAt(*head.accidental, x + head.accidentalX * scale, head.step, scale)));
        });
    }

    // The same for all that `chord` has level with its notes, where its column
    // has it, and with `bends` for the notes its bends go to.
    template <typename Visit>
    bool anyInk(const Chord& chord, bool bends, Visit&& visit) const {
        if (anyNote(chord, chord.shift, 1.0, visit) || anyLeftmost(chord, visit)) {
            return true;
        }
        // Parentheses and dots, about as high as the notehead they are beside.
        const double start = chord.shift + chord.headLeft - chord.ghostPad;
        const double end = chord.shift + headsEnd(chord);
        const bool sides = chord.ghostPad > 0.0 || chord.duration.dots() > 0;
        if (sides && std::ranges::any_of(chord.heads, [&](const Head& head) {
                return visit(Ink{.left = start,
                                 .right = end,
                                 .top = head.step - 1.5,
                                 .bottom = head.step + 1.5});
            })) {
            return true;
        }
        return bends && std::ranges::any_of(chord.reaches, [&](const Chord& reach) {
                   return anyNote(reach, chord.shift + reach.x, kGraceScale, visit);
               });
    }

    // Calls visit(ink) for the fingerings and grace notes left of `chord`,
    // until it returns true. Returns whether it did.
    template <typename Visit>
    bool anyLeftmost(const Chord& chord, Visit&& visit) const {
        for (const Head& head : chord.heads) {
            if (head.fingering) { // level with the middle of its notehead
                Ink ink =
                    inkAt(*head.fingering, chord.shift + head.fingeringX, 0.0, kFingeringLeftScale);
                const double half = (ink.bottom - ink.top) / 2;
                ink.top = head.step - half;
                ink.bottom = head.step + half;
                if (visit(ink)) {
                    return true;
                }
            }
        }
        return std::ranges::any_of(chord.graces, [&](const Chord& grace) {
            return anyNote(grace, chord.shift + grace.x, kGraceScale, visit);
        });
    }

    // Whether the fingerings or grace notes of `chord` would be drawn over the
    // notes of `other`, a chord of its column, or with `all` over its own
    // fingerings and grace notes.
    [[nodiscard]] bool leftmostMeets(const Chord& chord, const Chord& other, bool all) const {
        return anyLeftmost(chord, [&](const Ink& ink) {
            const auto meets = [&ink](const Ink& theirs) {
                return ink.meets(theirs);
            };
            return anyNote(other, other.shift, 1.0, meets) || (all && anyLeftmost(other, meets));
        });
    }

    // The left of the ink of `chord`'s accidentals from its x, or of its
    // noteheads when it has none.
    [[nodiscard]] double accidentalsLeft(const Chord& chord) const {
        double left = chord.headLeft - chord.ghostPad;
        for (const Head& head : chord.heads) {
            if (head.accidental) {
                left = std::min(left, head.accidentalX + metrics(*head.accidental).box.southWest.x);
            }
        }
        return left;
    }

    // Stacks the accidentals of the chords of `column` that stay at its x, of
    // several voices, as placeAccidentals() stacks one chord's: in columns
    // left of the leftmost notehead, two in one column three staff spaces
    // apart, so that the accidentals of one voice never sit on another's. A
    // unison's accidental, the same on both notes, is drawn once there. What
    // was left of a chord's accidentals goes left of them all, so that the
    // grace notes or fingerings of one voice never sit on the accidentals of
    // another. With `moved`, those of the chords that moved beside them too.
    // Returns whether there were accidentals and chords of two voices.
    bool stackAccidentals(Column& column, bool moved) {
        const auto leftOut = [moved](const Chord& chord) {
            return (chord.shift != 0.0 && !moved) || chord.rest || chord.heads.empty();
        };
        std::size_t stay = 0;
        std::size_t holders = 0;
        for (const std::size_t c : column.chords) {
            const Chord& chord = chords_[c];
            if (leftOut(chord)) {
                continue;
            }
            ++stay;
            holders += std::ranges::any_of(
                chord.heads, [](const Head& head) { return head.accidental.has_value(); });
        }
        if (stay < 2 || holders == 0) {
            return false;
        }
        std::vector<HeldAccidental>& held = heldAccidentals_;
        held.clear();
        double edge = std::numeric_limits<double>::max();       // where the noteheads start
        std::array<double, core::Measure::kMaxVoices> before{}; // each chord's accidentals' left
        std::size_t staying = 0;
        for (const std::size_t c : column.chords) {
            Chord& chord = chords_[c];
            if (leftOut(chord)) {
                continue;
            }
            edge = std::min(edge, chord.shift + chord.headLeft - chord.ghostPad);
            before[std::min(staying++, before.size() - 1)] = accidentalsLeft(chord);
            for (Head& head : chord.heads) {
                if (head.accidental) {
                    held.push_back(HeldAccidental{.head = &head, .shift = chord.shift});
                }
            }
        }
        // Two alterations of one note stand in the order of their noteheads.
        std::ranges::stable_sort(
            held, {}, [](const HeldAccidental& h) { return std::pair(h.head->step, -h.shift); });
        const double left = stackHeld(edge - kAccidentalGap); // of them all
        // What each chord had left of its own accidentals (fingerings, room
        // for a slide in, grace notes) goes left of them all, and its ink
        // reaches as far.
        staying = 0;
        for (const std::size_t c : column.chords) {
            Chord& chord = chords_[c];
            if (leftOut(chord)) {
                continue;
            }
            const double was = before[std::min(staying++, before.size() - 1)];
            const double by = std::min(0.0, left - chord.shift - was);
            if (chord.left < was && by < 0.0) {
                for (Head& head : chord.heads) {
                    if (head.fingering) {
                        head.fingeringX += by;
                    }
                }
                for (Chord& grace : chord.graces) {
                    grace.x += by;
                }
                chord.left += by;
            } else {
                chord.left = std::min(chord.left, accidentalsLeft(chord));
            }
        }
        return true;
    }

    // Whether the chord of `beat` is spread by a line beside it. On a fretted
    // staff a rasgueado is written with its name and a single note's strum with
    // its arrow over the staff (ADR-0478).
    [[nodiscard]] bool rolled(const core::Beat& beat) const {
        return beat.effects.strum != core::Strum::None &&
               (!fretting_ ||
                (beat.notes.size() > 1 && beat.effects.strumStyle != core::StrumStyle::Rasgueado));
    }

    // A strum of a keyboard or another instrument without frets is a rolled
    // chord: the column keeps room for its arpeggio line left of the ink of
    // all its chords (ADR-0076). So does a fretted staff without a tablature
    // for its strums and arpeggios (ADR-0478).
    void rollRoom(Column& column) const {
        for (const std::size_t c : column.chords) {
            const Chord& chord = chords_[c];
            if (!chord.rest && rolled(*chord.beat)) {
                column.roll = chord.beat->effects.strum;
                column.wavy = chord.beat->effects.strumStyle == core::StrumStyle::Arpeggio;
                break;
            }
        }
        if (column.roll == core::Strum::None) {
            return;
        }
        column.rollX = column.left - kArpeggioGap - kSpreadWidth / 2;
        column.left -= kArpeggioGap + kSpreadWidth;
    }

    // The arpeggio line of a rolled column, from above its top notehead to
    // below its bottom one: plain when the chord rolls upwards (the way a
    // downstroke plays it, ADR-0025), with an arrowhead at the bottom when it
    // rolls downwards.
    void arpeggio(const Column& column) {
        int top = std::numeric_limits<int>::max();
        int bottom = std::numeric_limits<int>::lowest();
        for (const std::size_t c : column.chords) {
            for (const Head& head : chords_[c].heads) {
                top = std::min(top, head.step);
                bottom = std::max(bottom, head.step);
            }
        }
        const double x = column.x + column.rollX;
        double from = yOf(top) - kArpeggioOverhang;
        double to = yOf(bottom) + kArpeggioOverhang;
        if (to - from < kArpeggioMinLength) {
            const double grow = (kArpeggioMinLength - (to - from)) / 2;
            from -= grow;
            to += grow;
        }
        spread(x, from, to, column.roll == core::Strum::Down, !fretting_ || column.wavy,
               !fretting_);
    }

    // Under an octave line the note is written one or two octaves nearer the
    // staff (ADR-0089).
    [[nodiscard]] Head headOf(const core::Note& note, NoteValue value, core::Ottava ottava) const {
        Head head;
        head.note = &note;
        head.ghost = note.effects.ghost;
        if (percussion_) {
            const core::DrumSound drum = core::drumSound(core::drumId(note));
            head.step = drum.step;
            head.foot = drum.foot;
            head.glyph = noteheadFor(value, drum.head);
            return head;
        }
        const Pitch written =
            core::transposed(note.pitch,
                             core::writtenInterval(offset_ - core::kSemitonesPerOctave *
                                                                 core::ottavaOctaves(ottava)))
                .value_or(note.pitch);
        head.diatonic = diatonicIndex(written);
        head.step = topLineIndex(clef_) - head.diatonic;
        head.alter = written.alter();
        // A dead note is a cross; a natural harmonic, written where it is
        // touched, a diamond (ADR-0100).
        const core::DrumHead shape = note.effects.deadNote ? core::DrumHead::X
                                     : note.effects.harmonic.kind == core::HarmonicKind::Natural
                                         ? core::DrumHead::Diamond
                                         : core::DrumHead::Normal;
        head.glyph = noteheadFor(value, shape);
        return head;
    }

    // The beam groups and tuplets of the voice whose chords start at `from`.
    void groupVoice(std::size_t from, const TimeSignature& time) {
        rhythm_.clear();
        for (std::size_t c = from; c < chords_.size(); ++c) {
            rhythm_.push_back(RhythmItem{.start = chords_[c].start,
                                         .duration = chords_[c].duration,
                                         .rest = chords_[c].rest});
        }
        std::size_t g = beamGroups_.size();
        beamGroups(rhythm_, time, beamGroups_);
        for (; g < beamGroups_.size(); ++g) {
            BeamGroup& group = beamGroups_[g];
            group = {.first = from + group.first, .last = from + group.last};
            for (std::size_t c = group.first; c <= group.last; ++c) {
                chords_[c].beamGroup = static_cast<int>(g);
            }
        }
        for (const TupletSpan& span : tupletSpans(rhythm_)) {
            if (!chords_[from + span.first].measureRest) {
                tuplets_.push_back(TupletSpan{
                    .first = from + span.first, .last = from + span.last, .tuplet = span.tuplet});
            }
        }
    }

    // Marks the accidentals the key signature and earlier notes of the measure
    // do not already give, going through the voices in time order. Two notes
    // struck together on one line or space with different alterations both show
    // theirs, and so does the next note there.
    void accidentals(std::size_t m) {
        const std::vector<std::size_t>& order = order_;
        if (percussion_) {
            return;
        }
        const KeySignature key = keyAt(m);
        constexpr std::int8_t kUnset = std::numeric_limits<std::int8_t>::max();
        constexpr std::int8_t kSeveral = kUnset - 1; // no alteration a note can have
        std::array<std::int8_t, 128> state{};
        state.fill(kUnset);
        const auto mark = [&](Head& head) {
            if (head.tied || head.diatonic < 0 || head.diatonic >= static_cast<int>(state.size())) {
                return;
            }
            std::int8_t& current = state[static_cast<std::size_t>(head.diatonic)];
            const int expected =
                current == kUnset ? key.alterFor(static_cast<Step>(head.diatonic % 7)) : current;
            if (head.alter != expected) {
                head.accidental = accidentalFor(head.alter);
            }
            current = static_cast<std::int8_t>(head.alter);
        };
        // The notes struck together: which of the runs of chords starting at one
        // time last had a note on each line or space, and its alteration.
        struct Struck {
            std::size_t run = 0;
            int alter = 0;
        };
        std::array<Struck, 128> struck{};
        for (std::size_t i = 0; i < order.size();) {
            const std::size_t run = i + 1;
            bool several = false;
            std::size_t next = i;
            for (; next < order.size() && chords_[order[next]].start == chords_[order[i]].start;
                 ++next) {
                Chord& chord = chords_[order[next]];
                // Grace notes come before their chord (ADR-0079).
                for (Chord& grace : chord.graces) {
                    std::ranges::for_each(grace.heads, mark);
                }
                for (Head& head : chord.heads) {
                    mark(head);
                    if (head.diatonic >= 0 && head.diatonic < static_cast<int>(struck.size())) {
                        Struck& at = struck[static_cast<std::size_t>(head.diatonic)];
                        several = several || (at.run == run && at.alter != head.alter);
                        at = Struck{.run = run, .alter = head.alter};
                    }
                }
                for (Chord& reach : chord.reaches) { // bends go to theirs after it
                    std::ranges::for_each(reach.heads, mark);
                }
            }
            if (several) {
                const std::span<const std::size_t> together(order.data() + i, next - i);
                for (const std::size_t c : together) {
                    for (Head& head : chords_[c].heads) {
                        if (head.diatonic < 0 || head.diatonic >= static_cast<int>(state.size()) ||
                            !alteredIn(head, together)) {
                            continue;
                        }
                        if (!head.tied) {
                            head.accidental = accidentalFor(head.alter);
                        }
                        state[static_cast<std::size_t>(head.diatonic)] = kSeveral;
                    }
                }
            }
            i = next;
        }
    }

    // Whether a note of `chords` is on the line or space of `head` with another
    // alteration.
    [[nodiscard]] bool alteredIn(const Head& head, std::span<const std::size_t> chords) const {
        return std::ranges::any_of(chords, [&](std::size_t c) {
            return std::ranges::any_of(chords_[c].heads, [&head](const Head& other) {
                return other.diatonic == head.diatonic && other.alter != head.alter;
            });
        });
    }

    // With several voices, the first and third point up and the others down.
    // On a drum staff the drum map decides instead when hands and feet have
    // voices of their own: hands up, feet down.
    void voiceDirections() {
        for (std::size_t v = 0; v < voiceUp_.size(); ++v) {
            voiceUp_[v] = v % 2 == 0;
        }
        if (!percussion_ || voiceCount_ < 2) {
            return;
        }
        std::array<bool, core::Measure::kMaxVoices> feet{};
        std::array<bool, core::Measure::kMaxVoices> hands{};
        for (const Chord& chord : chords_) {
            for (const Head& head : chord.heads) {
                (head.foot ? feet : hands)[chord.voice] = true;
            }
        }
        bool footVoice = false;
        bool handVoice = false;
        for (std::size_t v = 0; v < voiceUp_.size(); ++v) {
            footVoice = footVoice || (feet[v] && !hands[v]);
            handVoice = handVoice || hands[v];
        }
        if (footVoice && handVoice) {
            for (std::size_t v = 0; v < voiceUp_.size(); ++v) {
                voiceUp_[v] = !(feet[v] && !hands[v]);
            }
        }
    }

    // Stems of several voices follow their voice; otherwise they point away
    // from the middle line, judged by the note farthest from it.
    [[nodiscard]] bool stemUpFor(const BeamGroup& group) const {
        const Chord& first = chords_[group.first];
        if (voiceCount_ > 1) {
            return voiceUp_[first.voice];
        }
        if (percussion_) {
            return true;
        }
        int highest = std::numeric_limits<int>::max();
        int lowest = std::numeric_limits<int>::min();
        for (std::size_t c = group.first; c <= group.last; ++c) {
            for (const Head& head : chords_[c].heads) {
                highest = std::min(highest, head.step);
                lowest = std::max(lowest, head.step);
            }
        }
        if (first.heads.empty()) {
            return true;
        }
        return lowest - kMiddleStep > kMiddleStep - highest;
    }

    [[nodiscard]] Point stemAnchor(const Head& head, bool up) const {
        const GlyphMetrics& m = metrics(head.glyph);
        if (up) {
            return m.anchor(Anchor::StemUpSE).value_or(Point{m.box.northEast.x, 0.0});
        }
        return m.anchor(Anchor::StemDownNW).value_or(Point{m.box.southWest.x, 0.0});
    }

    // Whose a rest is: its voice's or, when every voice of the measure rests
    // there as long, that of all of them, written once with the first (ADR-0518).
    enum class RestOf : std::uint8_t { Voice, All, Another };

    [[nodiscard]] RestOf restOf(const Chord& chord) const {
        if (!chord.rest || voiceCount_ < 2) {
            return RestOf::Voice;
        }
        std::size_t alike = 0;
        std::size_t first = chord.voice;
        for (const Chord& other : chords_) {
            if (other.rest && other.start == chord.start && other.duration == chord.duration) {
                ++alike;
                first = std::min(first, other.voice);
            }
        }
        return alike < voiceCount_    ? RestOf::Voice
               : first == chord.voice ? RestOf::All
                                      : RestOf::Another;
    }

    // The voice that the rest of `chord` is drawn as: none when it is of all, so
    // that it is never dimmed nor coloured as one of them.
    [[nodiscard]] static std::uint8_t ownerOf(const Chord& chord, RestOf of) {
        return of == RestOf::Voice ? static_cast<std::uint8_t>(chord.voice + 1) : 0;
    }

    // Where the rest of `chord` goes, its ink from `left`: in the middle of the
    // staff or, with several voices, two spaces to the side of its voice, and as
    // many more as leave it clear of what the other voices have there.
    [[nodiscard]] double restY(const Chord& chord, Glyph rest, double left) const {
        double y = rest == Glyph::RestWhole || rest == Glyph::RestDoubleWhole ? 1.0 : kMiddleLine;
        if (voiceCount_ < 2 || restOf(chord) != RestOf::Voice) {
            return y;
        }
        const bool up = voiceUp_[chord.voice];
        y += up ? -kVoiceRestShift : kVoiceRestShift;
        const BoundingBox& box = metrics(rest).box;
        const double right =
            left + box.width() + (chord.measureRest ? 0.0 : dotsWidth(chord.duration.dots()));
        for (bool moved = true; moved;) {
            moved = false;
            for (const Chord& other : chords_) {
                const std::optional<Extents> taken =
                    besideRest(chord, other, left - kRestClear, right + kRestClear);
                if (!taken) {
                    continue;
                }
                const double top = y - box.northEast.y - kRestClear;
                const double bottom = y - box.southWest.y + kRestClear;
                if (bottom <= taken->top + kEpsilon || top >= taken->bottom - kEpsilon) {
                    continue;
                }
                const double by = up ? bottom - taken->top : taken->bottom - top;
                y += std::ceil(by - kEpsilon) * (up ? -1.0 : 1.0);
                moved = true; // away from every one before, not back
            }
        }
        return y;
    }

    // What `other` has between `from` and `to` that a rest of `chord` keeps
    // clear of: its noteheads and its stem, or a rest of a voice before.
    [[nodiscard]] std::optional<Extents> besideRest(const Chord& chord, const Chord& other,
                                                    double from, double to) const {
        if (other.voice == chord.voice || other.measureRest) {
            return std::nullopt;
        }
        const double left = other.x + other.headLeft - other.ghostPad;
        const double right = other.x + other.headRight + other.ghostPad;
        if (left >= to || right <= from) {
            return std::nullopt;
        }
        if (other.rest || other.heads.empty()) {
            if (!other.rest || other.voice > chord.voice) {
                return std::nullopt;
            }
            return Extents{.top = other.inkTop, .bottom = other.inkBottom};
        }
        const double highest = yOf(other.heads.front().step);
        const double lowest = yOf(other.heads.back().step);
        Extents taken{.top = highest - 0.5, .bottom = lowest + 0.5};
        if (hasStem(other.duration.value())) {
            const double stem = stemLengthFor(other.duration.value());
            if (other.stemUp) {
                taken.top = std::min(highest - stem, kMiddleLine);
            } else {
                taken.bottom = std::max(lowest + stem, kMiddleLine);
            }
        }
        return taken;
    }

    // The ledger line that a whole or a half rest off the staff hangs from or
    // sits on.
    void restLedger(Glyph rest, double left, double y) {
        const bool onLine = rest == Glyph::RestWhole || rest == Glyph::RestHalf;
        if (!onLine || (y > -kEpsilon && y < kStaffHeight + kEpsilon)) {
            return;
        }
        const double extension = defaults_.legerLineExtension;
        line({left - extension, y}, {left + widthOf(rest) + extension, y},
             defaults_.legerLineThickness, Role::LedgerLine);
    }

    // Places the noteheads, accidentals and dots of a chord around its x and
    // measures its ink.
    void shape(Chord& chord) {
        if (chord.rest) {
            const Glyph rest = restFor(chord.duration.value());
            const BoundingBox& box = metrics(rest).box;
            chord.headLeft = 0.0;
            chord.headRight = box.width();
            chord.left = 0.0;
            chord.right = box.width() + dotsWidth(chord.duration.dots());
            makeRoomForBreath(chord);
            return;
        }
        auto& heads = chord.heads;
        const bool stem = hasStem(chord.duration.value());
        const double stemWidth = defaults_.stemThickness;
        // Seconds: alternate notes move to the other side of the stem, and one
        // more beside a note and its alteration (C, C# and D) past those.
        const auto flipOffset = [&](const Head& head) {
            const double width = widthOf(head.glyph);
            if (chord.stemUp) {
                return stem ? stemAnchor(head, true).x - stemWidth : width;
            }
            return stem ? -(width - stemWidth) : -width;
        };
        const std::size_t count = heads.size();
        const auto fromStem = [&](std::size_t i) -> Head& {
            return heads[chord.stemUp ? count - 1 - i : i];
        };
        // The places of the three heads before: two alterations on each of two
        // steps are the most that stand beside one another.
        std::array<int, 3> before{};
        int places = 0;
        for (std::size_t i = 0; i < count; ++i) {
            Head& head = fromStem(i);
            const auto taken = [&](int place) {
                for (std::size_t back = 1; back <= std::min(i, before.size()); ++back) {
                    if (before[back - 1] == place &&
                        std::abs(fromStem(i - back).step - head.step) <= 1) {
                        return true;
                    }
                }
                return false;
            };
            int place = 0;
            while (taken(place)) {
                ++place;
            }
            head.place = place;
            places = std::max(places, place);
            head.dx = place == 0 ? 0.0
                                 : flipOffset(head) + std::copysign(widthOf(head.glyph),
                                                                    chord.stemUp ? 1.0 : -1.0) *
                                                          (place - 1);
            before = {place, before[0], before[1]};
        }
        // Noteheads of several widths, as a drum's crosses among round ones:
        // one that moved clears those it is beside, not one as wide as itself.
        for (int place = 1; place <= places; ++place) {
            for (Head& head : heads) {
                if (head.place != place) {
                    continue;
                }
                const BoundingBox& box = metrics(head.glyph).box;
                for (const Head& other : heads) {
                    if (other.place >= place || other.glyph == head.glyph ||
                        std::abs(other.step - head.step) > 1) {
                        continue;
                    }
                    const BoundingBox& near = metrics(other.glyph).box;
                    head.dx = chord.stemUp ? std::max(head.dx, other.dx + near.northEast.x -
                                                                   stemWidth - box.southWest.x)
                                           : std::min(head.dx, other.dx + near.southWest.x +
                                                                   stemWidth - box.northEast.x);
                }
            }
        }
        chord.headLeft = std::numeric_limits<double>::max();
        chord.headRight = std::numeric_limits<double>::lowest();
        for (const Head& head : heads) {
            const BoundingBox& box = metrics(head.glyph).box;
            chord.headLeft = std::min(chord.headLeft, head.dx + box.southWest.x);
            chord.headRight = std::max(chord.headRight, head.dx + box.northEast.x);
        }
        chord.ghostPad =
            std::ranges::any_of(heads, &Head::ghost)
                ? kParenthesisGap + std::max(metrics(Glyph::NoteheadParenthesisLeft).box.width(),
                                             metrics(Glyph::NoteheadParenthesisRight).box.width())
                : 0.0;
        chord.left = chord.headLeft - chord.ghostPad - placeAccidentals(chord);
        if (fretting_ && !percussion_) {
            chord.left -= placeFingerings(chord, chord.left);
        }
        chord.right = chord.headRight + chord.ghostPad + dotsWidth(chord.duration.dots());
        if (stem && chord.beamGroup < 0 && beamCount(chord.duration.value()) > 0) {
            const Glyph flag = flagFor(chord.duration.value(), chord.stemUp);
            const Head& base = chord.stemUp ? heads.back() : heads.front();
            const double stemLeft =
                stemAnchor(base, chord.stemUp).x - (chord.stemUp ? stemWidth : 0.0);
            chord.right = std::max(chord.right, stemLeft + metrics(flag).box.northEast.x);
        }
        if (const auto slashes = tremoloOf(chord)) {
            const double half = metrics(*slashes).box.width() / 2;
            double centre = (chord.headLeft + chord.headRight) / 2;
            if (stem) {
                const Head& base = chord.stemUp ? heads.back() : heads.front();
                centre = stemAnchor(base, chord.stemUp).x +
                         (chord.stemUp ? -stemWidth / 2 : stemWidth / 2);
            }
            chord.left = std::min(chord.left, centre - half);
            chord.right = std::max(chord.right, centre + half);
        }
        placeReaches(chord);
        makeRoomForBreath(chord);
    }

    // The slashes of a chord's tremolo picking (ADR-0101), if any.
    [[nodiscard]] static std::optional<Glyph> tremoloOf(const Chord& chord) {
        if (!chord.rest && chord.beat != nullptr && chord.beat->effects.buzzRoll) {
            return Glyph::BuzzRoll;
        }
        if (chord.rest || chord.beat == nullptr || !chord.beat->effects.tremoloPicking) {
            return std::nullopt;
        }
        return tremoloGlyph(tremoloStrokes(*chord.beat->effects.tremoloPicking));
    }

    // The edge of the notehead nearest the stem's tip, or where it would be.
    [[nodiscard]] double headEdge(const Chord& chord) const {
        if (chord.stemUp) {
            const Head& head = chord.heads.front();
            return yOf(head.step) - metrics(head.glyph).box.northEast.y;
        }
        const Head& head = chord.heads.back();
        return yOf(head.step) - metrics(head.glyph).box.southWest.y;
    }

    // The stem a chord needs from its notehead nearest the tip for its
    // tremolo slashes, their gaps and `zone`, the flag or beams at the tip;
    // 0 without tremolo picking.
    [[nodiscard]] double tremoloStem(const Chord& chord, double zone) const {
        const double room = tremoloRoom(chord);
        if (room == 0.0) {
            return 0.0;
        }
        const Head& head = chord.stemUp ? chord.heads.front() : chord.heads.back();
        return std::abs(headEdge(chord) - yOf(head.step)) + room + zone;
    }

    // The height of a chord's tremolo slashes and their gaps; 0 without them.
    [[nodiscard]] double tremoloRoom(const Chord& chord) const {
        const auto slashes = tremoloOf(chord);
        return slashes ? metrics(*slashes).box.height() + 2 * kTremoloGap : 0.0;
    }

    // A chord's tremolo slashes centred on `x`, midway between its notehead
    // and `inner`, where the stem's tip or the flag or beams at it begin.
    void tremolo(Chord& chord, double x, double inner) {
        const auto slashes = tremoloOf(chord);
        if (!slashes) {
            return;
        }
        const BoundingBox& box = metrics(*slashes).box;
        const double y = (headEdge(chord) + inner) / 2;
        glyph(*slashes, x - (box.southWest.x + box.northEast.x) / 2,
              y + (box.southWest.y + box.northEast.y) / 2, Role::Technique);
        chord.inkTop = std::min(chord.inkTop, y - box.height() / 2);
        chord.inkBottom = std::max(chord.inkBottom, y + box.height() / 2);
    }

    // The glyph of the break after a chord's beat, if any (ADR-0095).
    [[nodiscard]] static std::optional<Glyph> breathGlyph(const Chord& chord) {
        if (chord.beat == nullptr) {
            return std::nullopt;
        }
        switch (chord.beat->effects.breath) {
        case core::Breath::Comma:
            return Glyph::BreathMarkComma;
        case core::Breath::Caesura:
            return Glyph::Caesura;
        case core::Breath::None:
            break;
        }
        return std::nullopt;
    }

    // A breath mark or a caesura goes right of the chord's ink, which then
    // reaches over it so that the next beat makes room.
    void makeRoomForBreath(Chord& chord) {
        if (const std::optional<Glyph> mark = breathGlyph(chord)) {
            chord.breathX = chord.right + kBreathGap;
            chord.right = chord.breathX + metrics(*mark).box.width();
        }
    }

    // Draws it: a comma over the staff, clear of the chord's notes and marks;
    // a caesura through the top line, from the space under it.
    void breath(const Chord& chord) {
        const std::optional<Glyph> mark = breathGlyph(chord);
        if (!mark) {
            return;
        }
        const BoundingBox& box = metrics(*mark).box;
        const double x = chord.x + chord.breathX - box.southWest.x;
        if (*mark == Glyph::Caesura) {
            glyph(*mark, x, yOf(2) + box.southWest.y, Role::Articulation);
            return;
        }
        double bottom = std::min(yOf(0), chord.rest ? yOf(0) : chord.inkTop);
        if (chord.marks && *chord.marks < bottom) {
            bottom = *chord.marks;
        }
        glyph(*mark, x, bottom - kBreathRaise + box.southWest.y, Role::Articulation);
    }

    [[nodiscard]] double dotsWidth(int dots) const {
        if (dots == 0) {
            return 0.0;
        }
        const double dot = widthOf(Glyph::AugmentationDot);
        return kDotGap + dots * dot + (dots - 1) * kDotSeparation;
    }

    // Stacks heldAccidentals_, in the order of their steps, in columns left of
    // `right`, so that two accidentals in one column keep three staff spaces
    // apart; returns the left edge of them all.
    double stackHeld(double right) {
        std::vector<HeldAccidental>& held = heldAccidentals_;
        std::vector<double>& columns = accidentalColumns_; // widths, then right edges
        columns.clear();
        for (std::size_t i = 0; i < held.size(); ++i) {
            const Head& head = *held[i].head;
            // Whether an accidental placed before this one in column `c` passes `test`.
            const auto any = [&](std::size_t c, auto&& test) {
                return std::any_of(held.begin(), held.begin() + static_cast<std::ptrdiff_t>(i),
                                   [&](const HeldAccidental& other) {
                                       return other.column == c && test(*other.head);
                                   });
            };
            const auto shared = [&](const Head& other) {
                return other.step == head.step && other.accidental == head.accidental;
            };
            const auto near = [&](const Head& other) {
                return std::abs(other.step - head.step) < kAccidentalClearance;
            };
            std::size_t c = 0;
            while (c < columns.size() && !any(c, shared) && any(c, near)) {
                ++c;
            }
            if (c == columns.size()) {
                columns.push_back(0.0);
            }
            columns[c] = std::max(columns[c], widthOf(*head.accidental));
            held[i].column = c;
        }
        for (double& at : columns) {
            const double width = at;
            at = right;
            right -= width + kAccidentalColumnGap;
        }
        for (const HeldAccidental& accidental : held) {
            Head& head = *accidental.head;
            head.accidentalX = columns[accidental.column] -
                               metrics(*head.accidental).box.northEast.x - accidental.shift;
        }
        return right + kAccidentalColumnGap;
    }

    // Stacks the chord's accidentals in columns left of its noteheads; returns
    // the width they take, gaps included.
    double placeAccidentals(Chord& chord) {
        heldAccidentals_.clear();
        for (Head& head : chord.heads) {
            if (head.accidental) {
                heldAccidentals_.push_back(HeldAccidental{.head = &head});
            }
        }
        if (heldAccidentals_.empty()) {
            return 0.0;
        }
        const double edge = chord.headLeft - chord.ghostPad;
        return edge - stackHeld(edge - kAccidentalGap);
    }

    // The glyph of a finger: 1 to 5 from the thumb, or for a fretting hand T
    // and 1 to 4 from the index (ADR-0093).
    [[nodiscard]] Glyph fingerGlyph(core::Finger finger) const {
        static constexpr std::array kFrom{Glyph::Fingering1, Glyph::Fingering1, Glyph::Fingering2,
                                          Glyph::Fingering3, Glyph::Fingering4, Glyph::Fingering5};
        static constexpr std::array kFretting{Glyph::FingeringTUpper, Glyph::FingeringTUpper,
                                              Glyph::Fingering1,      Glyph::Fingering2,
                                              Glyph::Fingering3,      Glyph::Fingering4};
        return (fretting_ ? kFretting : kFrom)[static_cast<std::size_t>(finger) % kFrom.size()];
    }

    // The letter of a plucking finger: p, i, m, a, c.
    [[nodiscard]] static Glyph pluckGlyph(core::Finger finger) {
        static constexpr std::array kLetters{Glyph::FingeringPLower, Glyph::FingeringPLower,
                                             Glyph::FingeringILower, Glyph::FingeringMLower,
                                             Glyph::FingeringALower, Glyph::FingeringCLower};
        return kLetters[static_cast<std::size_t>(finger) % kLetters.size()];
    }

    // The fingerings of a fretting hand (ADR-0093), small, each level with its
    // notehead in columns left of `left`, the accidentals' edge, so that two in
    // a column keep a staff space apart; returns the width they take, gaps
    // included.
    double placeFingerings(Chord& chord, double left) {
        constexpr int kClearance = 2; // steps: a staff space
        const auto fingered = [](const Head& head) {
            return head.note != nullptr && head.note->effects.fingering != core::Finger::None;
        };
        if (std::ranges::none_of(chord.heads, fingered)) {
            for (Head& head : chord.heads) {
                head.fingering.reset();
            }
            return 0.0;
        }
        struct FingerColumn {
            std::vector<int> steps;
            double width = 0.0;
        };
        std::vector<FingerColumn> columns;
        std::vector<std::size_t> columnOf(chord.heads.size(), 0);
        for (std::size_t i = 0; i < chord.heads.size(); ++i) {
            Head& head = chord.heads[i];
            head.fingering.reset();
            if (!fingered(head)) {
                continue;
            }
            head.fingering = fingerGlyph(head.note->effects.fingering);
            std::size_t c = 0;
            while (c < columns.size() &&
                   std::ranges::any_of(
                       columns[c].steps,
                       [&](int step) { return std::abs(step - head.step) < kClearance; })) {
                ++c;
            }
            if (c == columns.size()) {
                columns.emplace_back();
            }
            columns[c].steps.push_back(head.step);
            columns[c].width = std::max(columns[c].width,
                                        metrics(*head.fingering).box.width() * kFingeringLeftScale);
            columnOf[i] = c;
        }
        if (columns.empty()) {
            return 0.0;
        }
        // Clear of the ledger lines, which reach left of the noteheads.
        const bool ledgers = chord.heads.front().step <= -2 || chord.heads.back().step >= 10;
        const double from =
            ledgers ? std::min(left, chord.headLeft - defaults_.legerLineExtension) : left;
        std::vector<double> rightEdge(columns.size());
        double edge = from - kFingeringGap;
        for (std::size_t c = 0; c < columns.size(); ++c) {
            rightEdge[c] = edge;
            edge -= columns[c].width + kFingeringGap;
        }
        for (std::size_t i = 0; i < chord.heads.size(); ++i) {
            Head& head = chord.heads[i];
            if (head.fingering) {
                head.fingeringX = rightEdge[columnOf[i]] -
                                  metrics(*head.fingering).box.northEast.x * kFingeringLeftScale;
            }
        }
        return left - (edge + kFingeringGap);
    }

    // The parentheses round `head`, the notehead of a ghost note of `chord`
    // (ADR-0099), the chord at x, at `scale` of their size: outside the
    // notehead beside it when the chord has one at their height.
    void parentheses(const Chord& chord, const Head& head, double x, double scale) {
        double left = head.dx + metrics(head.glyph).box.southWest.x;
        double right = head.dx + metrics(head.glyph).box.northEast.x;
        for (const Head& other : chord.heads) {
            if (std::abs(other.step - head.step) > kSideReach) {
                continue;
            }
            const BoundingBox& box = metrics(other.glyph).box;
            if (other.dx <= head.dx) {
                left = std::min(left, other.dx + box.southWest.x);
            }
            if (other.dx >= head.dx) { // in line with it, one may be wider
                right = std::max(right, other.dx + box.northEast.x);
            }
        }
        const BoundingBox& opening = metrics(Glyph::NoteheadParenthesisLeft).box;
        const BoundingBox& closing = metrics(Glyph::NoteheadParenthesisRight).box;
        const double y = yOf(head.step);
        glyph(Glyph::NoteheadParenthesisLeft,
              x + (left - kParenthesisGap - opening.northEast.x) * scale, y, Role::Parenthesis,
              scale);
        glyph(Glyph::NoteheadParenthesisRight,
              x + (right + kParenthesisGap - closing.southWest.x) * scale, y, Role::Parenthesis,
              scale);
    }

    void draw(Chord& chord) {
        const double x = chord.x;
        if (chord.rest) {
            const Glyph rest = restFor(chord.duration.value());
            const double y = restY(chord, rest, x);
            chord.inkTop = y - metrics(rest).box.northEast.y;
            chord.inkBottom = y - metrics(rest).box.southWest.y;
            const RestOf of = restOf(chord);
            if (of == RestOf::Another) {
                return;
            }
            const ScopedVoice scopedVoice(*this, ownerOf(chord, of));
            glyph(rest, x - metrics(rest).box.southWest.x, y, Role::Rest);
            restLedger(rest, x, y);
            dots(x + chord.headRight, std::array{y - 0.5}, chord.duration.dots());
            return;
        }
        dotYs_.clear();
        chord.inkTop = std::numeric_limits<double>::max();
        chord.inkBottom = std::numeric_limits<double>::lowest();
        const auto ink = [&chord](const BoundingBox& box, double y) {
            chord.inkTop = std::min(chord.inkTop, y - box.northEast.y);
            chord.inkBottom = std::max(chord.inkBottom, y - box.southWest.y);
        };
        for (const Head& head : chord.heads) {
            glyph(head.glyph, x + head.dx, yOf(head.step), Role::Notehead);
            ink(metrics(head.glyph).box, yOf(head.step));
            if (head.ghost) {
                parentheses(chord, head, x, 1.0);
                ink(metrics(Glyph::NoteheadParenthesisLeft).box, yOf(head.step));
            }
            if (head.accidental) {
                glyph(*head.accidental, x + head.accidentalX, yOf(head.step), Role::Accidental);
                ink(metrics(*head.accidental).box, yOf(head.step));
            }
            if (head.fingering) { // level with the middle of its notehead
                const BoundingBox& box = metrics(*head.fingering).box;
                const double y =
                    yOf(head.step) + (box.southWest.y + box.northEast.y) * kFingeringLeftScale / 2;
                glyph(*head.fingering, x + head.fingeringX, y, Role::Fingering,
                      kFingeringLeftScale);
                chord.inkTop = std::min(chord.inkTop, y - box.northEast.y * kFingeringLeftScale);
                chord.inkBottom =
                    std::max(chord.inkBottom, y - box.southWest.y * kFingeringLeftScale);
            }
            const bool onLine = head.step % 2 == 0;
            const bool lower = voiceCount_ > 1 && !voiceUp_[chord.voice];
            const double dotY = yOf(head.step) + (onLine ? (lower ? 0.5 : -0.5) : 0.0);
            if (std::ranges::find(dotYs_, dotY) == dotYs_.end()) {
                dotYs_.push_back(dotY);
            }
        }
        dots(x + chord.headRight + std::max(chord.ghostPad, chord.dotPad), dotYs_,
             chord.duration.dots());
        ledgerLines(chord, x);
        if (!hasStem(chord.duration.value())) {
            // Tremolo slashes where its stem would be.
            const double room = tremoloRoom(chord);
            tremolo(chord, x + (chord.headLeft + chord.headRight) / 2,
                    headEdge(chord) + (chord.stemUp ? -room : room));
            return;
        }
        const double stemWidth = defaults_.stemThickness;
        const Head& base = chord.stemUp ? chord.heads.back() : chord.heads.front();
        const Point anchor = stemAnchor(base, chord.stemUp);
        chord.stemX = x + anchor.x + (chord.stemUp ? -stemWidth / 2 : stemWidth / 2);
        chord.stemStart = yOf(base.step) - anchor.y;
        if (chord.beamGroup >= 0) {
            return; // the beam decides where the stem ends
        }
        // Tremolo slashes lengthen the stem to stay clear of the flag.
        const NoteValue value = chord.duration.value();
        const double flagZone =
            beamCount(value) > 0
                ? metrics(flagFor(value, chord.stemUp)).box.height() * kTremoloFlagShare
                : 0.0;
        const double length = std::max(stemLengthFor(value), tremoloStem(chord, flagZone));
        const double tip = chord.stemUp
                               ? std::min(yOf(chord.heads.front().step) - length, kMiddleLine)
                               : std::max(yOf(chord.heads.back().step) + length, kMiddleLine);
        line({chord.stemX, chord.stemStart}, {chord.stemX, tip}, stemWidth, Role::Stem);
        chord.inkTop = std::min(chord.inkTop, tip);
        chord.inkBottom = std::max(chord.inkBottom, tip);
        tremolo(chord, chord.stemX, tip + (chord.stemUp ? flagZone : -flagZone));
        if (beamCount(chord.duration.value()) > 0) {
            const Glyph flag = flagFor(chord.duration.value(), chord.stemUp);
            const Point attach = metrics(flag)
                                     .anchor(chord.stemUp ? Anchor::StemUpNW : Anchor::StemDownSW)
                                     .value_or(Point{});
            glyph(flag, chord.stemX - stemWidth / 2 - attach.x, tip + attach.y, Role::Flag);
        }
    }

    void dots(double headRight, std::span<const double> ys, int count) {
        if (count == 0) {
            return;
        }
        const double width = widthOf(Glyph::AugmentationDot);
        for (const double y : ys) {
            double x = headRight + kDotGap;
            for (int i = 0; i < count; ++i) {
                glyphFrom(Glyph::AugmentationDot, x, y, Role::Dot);
                x += width + kDotSeparation;
            }
        }
    }

    // The ledger lines of a chord at x drawn at `scale` of its size.
    void ledgerLines(const Chord& chord, double x, double scale = 1.0) {
        const double extension = defaults_.legerLineExtension;
        const auto ledger = [&](int step, bool above) {
            double from = std::numeric_limits<double>::max();
            double to = std::numeric_limits<double>::lowest();
            for (const Head& head : chord.heads) {
                if (above ? head.step <= step : head.step >= step) {
                    const BoundingBox& box = metrics(head.glyph).box;
                    from = std::min(from, x + (head.dx + box.southWest.x - extension) * scale);
                    to = std::max(to, x + (head.dx + box.northEast.x + extension) * scale);
                }
            }
            line({from, yOf(step)}, {to, yOf(step)}, defaults_.legerLineThickness,
                 Role::LedgerLine);
        };
        for (int step = -2; step >= chord.heads.front().step; step -= 2) {
            ledger(step, true);
        }
        for (int step = 10; step <= chord.heads.back().step; step += 2) {
            ledger(step, false);
        }
    }

    // ---- Grace notes (ADR-0079) ----

    // Shapes the grace notes of a chord and puts them left of its ink, its
    // left then reaching over them. Their stems point up, or down in a voice
    // pointing down; two or more flagged grace notes share their beams.
    void placeGraces(Chord& chord) {
        if (chord.graces.empty()) {
            return;
        }
        const bool up = voiceCount_ < 2 || voiceUp_[chord.voice];
        const bool beamed =
            chord.graces.size() > 1 && std::ranges::all_of(chord.graces, [](const Chord& grace) {
                return beamCount(grace.duration.value()) > 0;
            });
        const bool sliding = std::ranges::any_of(chord.graces.back().heads, [](const Head& head) {
            return head.note != nullptr && slidesOn(*head.note);
        });
        double right = chord.left - (sliding ? kGraceSlideGap : kGraceGap);
        for (auto grace = chord.graces.rbegin(); grace != chord.graces.rend(); ++grace) {
            grace->stemUp = up;
            grace->beamGroup = beamed ? 0 : -1;
            shape(*grace);
            grace->x = right - grace->right * kGraceScale;
            right = grace->x + grace->left * kGraceScale - kGraceGap;
        }
        chord.left = right + kGraceGap;
    }

    // Draws the grace notes of a chord: noteheads, accidentals and ledger lines
    // at their size, then their stems with a flag each or beams across them,
    // and a slash through the first stem of grace notes before the beat.
    void drawGraces(Chord& chord) {
        if (chord.graces.empty()) {
            return;
        }
        constexpr double kScale = kGraceScale;
        const double stemWidth = defaults_.stemThickness * kScale;
        const bool beamed = chord.graces.front().beamGroup >= 0;
        const bool up = chord.graces.front().stemUp;
        int beams = 0;
        double beamTip =
            up ? std::numeric_limits<double>::max() : std::numeric_limits<double>::lowest();
        if (beamed) {
            beams = std::numeric_limits<int>::max();
            for (const Chord& grace : chord.graces) {
                beams = std::min(beams, beamCount(grace.duration.value()));
            }
            const double length = (kStemLength + kBeamExtraStem * (beams - 1)) * kScale;
            for (const Chord& grace : chord.graces) {
                beamTip = up ? std::min(beamTip, yOf(grace.heads.front().step) - length)
                             : std::max(beamTip, yOf(grace.heads.back().step) + length);
            }
        }
        for (Chord& grace : chord.graces) {
            const double x = chord.x + grace.x;
            for (const Head& head : grace.heads) {
                glyph(head.glyph, x + head.dx * kScale, yOf(head.step), Role::Notehead, kScale);
                if (head.ghost) {
                    parentheses(grace, head, x, kScale);
                }
                if (head.accidental) {
                    glyph(*head.accidental, x + head.accidentalX * kScale, yOf(head.step),
                          Role::Accidental, kScale);
                }
            }
            ledgerLines(grace, x, kScale);
            if (!hasStem(grace.duration.value())) {
                continue;
            }
            const Head& base = up ? grace.heads.back() : grace.heads.front();
            const Point anchor = stemAnchor(base, up);
            grace.stemX = x + anchor.x * kScale + (up ? -stemWidth / 2 : stemWidth / 2);
            grace.stemStart = yOf(base.step) - anchor.y * kScale;
            const double length = stemLengthFor(grace.duration.value()) * kScale;
            const double tip = beamed ? beamTip
                               : up   ? yOf(grace.heads.front().step) - length
                                      : yOf(grace.heads.back().step) + length;
            line({grace.stemX, grace.stemStart}, {grace.stemX, tip}, stemWidth, Role::Stem);
            if (!beamed && beamCount(grace.duration.value()) > 0) {
                const Glyph flag = flagFor(grace.duration.value(), up);
                const Point attach = metrics(flag)
                                         .anchor(up ? Anchor::StemUpNW : Anchor::StemDownSW)
                                         .value_or(Point{});
                glyph(flag, grace.stemX - stemWidth / 2 - attach.x * kScale,
                      tip + attach.y * kScale, Role::Flag, kScale);
            }
            if (grace.slash && (!beamed || &grace == &chord.graces.front())) {
                const double cx = grace.stemX + (up ? kSlashOff : -kSlashOff) * kScale;
                const double cy = tip + (up ? kSlashDrop : -kSlashDrop) * kScale;
                line({cx - kSlashRun * kScale, cy + kSlashRise * kScale},
                     {cx + kSlashRun * kScale, cy - kSlashRise * kScale}, stemWidth, Role::Flag);
            }
        }
        if (beamed) {
            const double thickness = defaults_.beamThickness * kScale;
            const double step = (defaults_.beamThickness + defaults_.beamSpacing) * kScale;
            const double left = chord.graces.front().stemX - stemWidth / 2;
            const double right = chord.graces.back().stemX + stemWidth / 2;
            for (int level = 0; level < beams; ++level) {
                const double y = up ? beamTip + thickness / 2 + level * step
                                    : beamTip - thickness / 2 - level * step;
                StaffWriter::beam({left, y}, {right, y}, thickness);
            }
        }
        if (legatoFromGrace(*chord.beat)) {
            graceSlur(chord, up);
        }
        graceSlides(chord);
    }

    // ---- Bends (ADR-0476) ----

    // The notes the bends of `chord` go to. One that stops between two notes of
    // the staff has none: how far it goes is written over it.
    void readBends(Chord& chord, std::size_t m) {
        if (percussion_) {
            return;
        }
        for (const Head& head : chord.heads) {
            if (head.note->effects.bend.isEmpty() || head.note->effects.deadNote) {
                continue;
            }
            chord.bent = true;
            const core::BendCurve& bend = head.note->effects.bend;
            bendReaches(bend, reachesOf_);
            int from = head.step;
            for (std::size_t i = 0; i < std::min(reachesOf_.size(), kReachesWritten); ++i) {
                const int semitones = semitonesOf(reachesOf_[i]);
                if (std::abs(reachesOf_[i] - semitones * kSemitoneCents) > kSemitoneCents / 4) {
                    break;
                }
                const WrittenNote note =
                    semitones == 0 ? WrittenNote{.diatonic = head.diatonic, .alter = head.alter}
                                   : bentNote({.diatonic = head.diatonic, .alter = head.alter},
                                              semitones, keyAt(m));
                if (chord.reaches.size() == i) {
                    Chord reach;
                    reach.voice = chord.voice;
                    reach.duration = core::Duration(NoteValue::Quarter);
                    chord.reaches.push_back(std::move(reach));
                }
                Head small;
                small.diatonic = note.diatonic;
                small.step = topLineIndex(clef_) - note.diatonic;
                small.alter = note.alter;
                small.bentFrom = from;
                from = small.step;
                chord.reaches[i].heads.push_back(small);
            }
            chord.struckBent = chord.struckBent || bend.points().front().cents != 0;
        }
        for (Chord& reach : chord.reaches) {
            std::ranges::sort(reach.heads, {}, &Head::step);
        }
    }

    [[nodiscard]] static int semitonesOf(int cents) {
        return static_cast<int>(std::lround(cents / static_cast<double>(kSemitoneCents)));
    }

    // Puts them right of the chord's ink, which then reaches over them.
    void placeReaches(Chord& chord) {
        for (Chord& reach : chord.reaches) {
            reach.stemUp = chord.stemUp;
            shape(reach);
            reach.x = chord.right + kReachGap - reach.left * kGraceScale;
            chord.right = chord.reachRight = reach.x + reach.right * kGraceScale;
        }
    }

    // Draws them without stems, for they are not struck, with the arc of the
    // bend from each note to the next; none to the first when the string is
    // bent before it is struck.
    void drawReaches(Chord& chord) {
        constexpr double kScale = kGraceScale;
        const Chord* before = &chord;
        for (Chord& reach : chord.reaches) {
            const double x = chord.x + reach.x;
            for (const Head& head : reach.heads) {
                const double y = yOf(head.step);
                glyph(head.glyph, x + head.dx * kScale, y, Role::Bend, kScale);
                chord.inkTop = std::min(chord.inkTop, y - 0.5 * kScale);
                chord.inkBottom = std::max(chord.inkBottom, y + 0.5 * kScale);
                if (head.accidental) {
                    const BoundingBox& box = metrics(*head.accidental).box;
                    glyph(*head.accidental, x + head.accidentalX * kScale, y, Role::Bend, kScale);
                    chord.inkTop = std::min(chord.inkTop, y - box.northEast.y * kScale);
                    chord.inkBottom = std::max(chord.inkBottom, y - box.southWest.y * kScale);
                }
            }
            ledgerLines(reach, x, kScale);
            const bool first = before == &chord;
            if (!first || !chord.struckBent) {
                const double from = first ? chord.x + (chord.headLeft + chord.headRight) / 2
                                          : chord.x + before->x + middle(*before) * kScale;
                for (std::size_t i = 0; i < reach.heads.size(); ++i) {
                    const Head& head = reach.heads[i];
                    const double way = tieAbove(reach, i) ? -1.0 : 1.0;
                    const double near = (first ? 0.5 : 0.5 * kScale) + kReachArcOff;
                    curve({from, yOf(head.bentFrom) + way * near},
                          {x + middle(reach) * kScale,
                           yOf(head.step) + way * (0.5 * kScale + kReachArcOff)},
                          way * kReachArcHeight, defaults_.slurMidpointThickness * kScale,
                          defaults_.slurEndpointThickness, Role::Bend);
                }
            }
            before = &reach;
        }
    }

    [[nodiscard]] static double middle(const Chord& chord) {
        return (chord.headLeft + chord.headRight) / 2;
    }

    // ---- Slides (ADR-0098) ----

    // A slide into a note goes left of the chord's ink and one out of it right
    // of it, which then reach over them so that the beats around make room.
    void makeRoomForSlides(Chord& chord) const {
        bool in = false;
        bool out = false;
        for (const Head& head : chord.heads) {
            if (head.note != nullptr) {
                const core::NoteEffects& effects = head.note->effects;
                in = in || effects.slideIn != core::SlideIn::None;
                out = out || effects.slideOut == core::SlideOut::Downwards ||
                      effects.slideOut == core::SlideOut::Upwards;
            }
        }
        if (in) {
            chord.left -= kSlideOff + kSlideGap;
        }
        if (out) {
            chord.right += kSlideGap + kSlideOff;
        }
    }

    // The left of a notehead of the chord, or of its accidental.
    [[nodiscard]] double inkLeftOf(const Chord& chord, const Head& head) const {
        if (head.accidental) {
            return chord.x + head.accidentalX + metrics(*head.accidental).box.southWest.x;
        }
        return chord.x + head.dx + metrics(head.glyph).box.southWest.x -
               (head.ghost ? chord.ghostPad : 0.0);
    }

    // The right of a notehead of the chord, after its parentheses, its dots and
    // the notes it is bent to.
    [[nodiscard]] double inkRightOf(const Chord& chord, const Head& head) const {
        if (!chord.reaches.empty() && head.note != nullptr && !head.note->effects.bend.isEmpty()) {
            return chord.x + chord.reachRight;
        }
        return chord.x + head.dx + metrics(head.glyph).box.northEast.x +
               std::max(chord.ghostPad, chord.dotPad) + dotsWidth(chord.duration.dots());
    }

    void slideLine(Point from, Point to) {
        if (to.x - from.x > kEpsilon) {
            line(from, to, kSlideThickness, Role::Slide);
        }
    }

    // Draws the slides of a chord: the lines from the notes of its voice's
    // chord before to the notes they slide to in it, from the start of the
    // line when that chord ended the line before, and its notes' slides in
    // and out; then keeps where its notes' slides to the next chord start.
    void slides(const Chord& chord) {
        std::vector<SlideStart>& starts = slideStarts_[chord.voice];
        const bool incoming = std::exchange(slideIncoming_[chord.voice], false);
        if (chord.rest || chord.heads.empty()) {
            starts.clear();
            return;
        }
        const std::vector<core::Beat>& beats =
            staff_.measure(measureIndex_).voices[chord.voice].beats;
        if (incoming && measureIndex_ == lineFirst_ && measureIndex_ > 0 &&
            chord.beat == &beats.front()) {
            const std::vector<core::Beat>& before =
                staff_.measure(measureIndex_ - 1).voices[chord.voice].beats;
            if (!before.empty()) {
                for (const core::Note& note : before.back().notes) {
                    if (slidesOn(note)) {
                        starts.push_back(SlideStart{.at = {lineStart_ + kSlideGap, 0.0},
                                                    .note = &note,
                                                    .measure = measureIndex_ - 1,
                                                    .cut = true});
                    }
                }
            }
        }
        for (const SlideStart& start : starts) {
            if (start.measure + 1 < measureIndex_) {
                continue; // the voice had no beats in between
            }
            const auto target = slideTarget(*start.note, chord.heads.size(),
                                            [&](std::size_t i) { return chord.heads[i].note; });
            if (!target) {
                continue;
            }
            const Head& head = chord.heads[*target];
            const Point to{inkLeftOf(chord, head) - kSlideGap, yOf(head.step)};
            Point from = start.at;
            if (start.cut) {
                from.y = to.y - slideDirection(*start.note, *head.note) * kSlideBreak;
            }
            slideLine(from, to);
        }
        starts.clear();
        for (const Head& head : chord.heads) {
            if (head.note == nullptr) {
                continue;
            }
            const core::NoteEffects& effects = head.note->effects;
            const double y = yOf(head.step);
            if (effects.slideIn != core::SlideIn::None) {
                const double end = inkLeftOf(chord, head) - kSlideGap;
                const double below = effects.slideIn == core::SlideIn::FromBelow ? 1.0 : -1.0;
                slideLine({end - kSlideOff, y + below * kSlideDrop}, {end, y});
            }
            const double begin = inkRightOf(chord, head) + kSlideGap;
            if (effects.slideOut == core::SlideOut::Downwards ||
                effects.slideOut == core::SlideOut::Upwards) {
                const double down = effects.slideOut == core::SlideOut::Downwards ? 1.0 : -1.0;
                slideLine({begin, y}, {begin + kSlideOff, y + down * kSlideDrop});
            } else if (slidesOn(*head.note)) {
                starts.push_back(
                    SlideStart{.at = {begin, y}, .note = head.note, .measure = measureIndex_});
            }
        }
    }

    // At the end of a line: the lines from the last notes of each voice to
    // the notes of the next measure they slide to, cut at `end`.
    void slidesOut(double end) {
        measure_ = measureIndex_;
        const std::size_t next = measureIndex_ + 1;
        for (std::size_t v = 0; v < slideStarts_.size(); ++v) {
            std::vector<SlideStart>& starts = slideStarts_[v];
            if (next < song_.measureCount() && !staff_.measure(next).voices[v].beats.empty()) {
                const ScopedVoice scopedVoice(*this, static_cast<std::uint8_t>(v + 1));
                const std::vector<core::Note>& notes =
                    staff_.measure(next).voices[v].beats.front().notes;
                for (const SlideStart& start : starts) {
                    if (start.measure != measureIndex_) {
                        continue;
                    }
                    const auto target = slideTarget(*start.note, notes.size(),
                                                    [&](std::size_t i) { return &notes[i]; });
                    if (target) {
                        const double way = slideDirection(*start.note, notes[*target]);
                        slideLine(start.at, {end, start.at.y + way * kSlideBreak});
                    }
                }
            }
            starts.clear();
        }
    }

    // Lines from the last grace note of a chord to the notes it slides to.
    void graceSlides(const Chord& chord) {
        const Chord& grace = chord.graces.back();
        for (const Head& from : grace.heads) {
            if (from.note == nullptr || !slidesOn(*from.note)) {
                continue;
            }
            const auto target = slideTarget(*from.note, chord.heads.size(),
                                            [&](std::size_t i) { return chord.heads[i].note; });
            if (!target) {
                continue;
            }
            const Head& to = chord.heads[*target];
            const double x =
                chord.x + grace.x +
                (from.dx + metrics(from.glyph).box.northEast.x + kSlideGap) * kGraceScale;
            slideLine({x, yOf(from.step)}, {inkLeftOf(chord, to) - kSlideGap, yOf(to.step)});
        }
    }

    // Stems and beams of a beam group: the beam follows the melody, slanted by
    // half the interval between its outer notes (one staff space at most, flat
    // when an inner note reaches beyond both), and lies far enough from every
    // notehead.
    BeamLine beam(const BeamGroup& group) {
        const bool up = chords_[group.first].stemUp;
        const double stemWidth = defaults_.stemThickness;
        const double thickness = defaults_.beamThickness;
        int levels = 1;
        for (std::size_t c = group.first; c <= group.last; ++c) {
            levels = std::max(levels, beamCount(chords_[c].duration.value()));
        }
        const auto end = [&](const Chord& chord) {
            return yOf(up ? chord.heads.front().step : chord.heads.back().step);
        };
        const Chord& first = chords_[group.first];
        const Chord& last = chords_[group.last];
        double slant = std::clamp((end(last) - end(first)) / 2, -kMaxBeamSlant, kMaxBeamSlant);
        for (std::size_t c = group.first + 1; c < group.last; ++c) {
            const double inner = end(chords_[c]);
            if (up ? inner < std::min(end(first), end(last)) - kEpsilon
                   : inner > std::max(end(first), end(last)) + kEpsilon) {
                slant = 0.0;
            }
        }
        const double span = last.stemX - first.stemX;
        if (span <= kEpsilon) {
            slant = 0.0;
        }
        const double slope = slant == 0.0 ? 0.0 : slant / span;
        const double minimum = kStemLength + kBeamExtraStem * (levels - 1);
        // The beams over a chord's stem, from the outer edge of the primary one.
        const double step = thickness + defaults_.beamSpacing;
        const auto zone = [&](const Chord& chord) {
            return thickness + (beamCount(chord.duration.value()) - 1) * step;
        };
        // The outer edge of the primary beam: y = edge + slope * (x - first.stemX).
        double edge =
            up ? std::numeric_limits<double>::max() : std::numeric_limits<double>::lowest();
        for (std::size_t c = group.first; c <= group.last; ++c) {
            const Chord& chord = chords_[c];
            // Tremolo slashes lengthen the stem to stay clear of the beams.
            const double length = std::max(minimum, tremoloStem(chord, zone(chord)));
            const double needed =
                end(chord) + (up ? -length : length) - slope * (chord.stemX - first.stemX);
            edge = up ? std::min(edge, needed) : std::max(edge, needed);
        }
        // Notes far outside the staff: the beam still reaches the middle line.
        const double nearest = up ? std::max(edge, edge + slant) : std::min(edge, edge + slant);
        if (up && nearest > kMiddleLine) {
            edge -= nearest - kMiddleLine;
        } else if (!up && nearest < kMiddleLine) {
            edge += kMiddleLine - nearest;
        }
        const BeamLine beamLine{.edge = edge, .slope = slope, .x0 = first.stemX, .up = up};
        const auto edgeAt = [&](double x) {
            return beamLine.at(x);
        };
        for (std::size_t c = group.first; c <= group.last; ++c) {
            Chord& chord = chords_[c];
            const double tip = edgeAt(chord.stemX);
            line({chord.stemX, chord.stemStart}, {chord.stemX, tip}, stemWidth, Role::Stem);
            chord.inkTop = std::min(chord.inkTop, tip);
            chord.inkBottom = std::max(chord.inkBottom, tip);
            tremolo(chord, chord.stemX, tip + (up ? zone(chord) : -zone(chord)));
        }
        groupBeams(
            group, [this](std::size_t c) { return beamCount(chords_[c].duration.value()); },
            [this](std::size_t c) { return chords_[c].stemX; },
            [&](int level, double left, double right) {
                const double offset = (up ? 1.0 : -1.0) * (thickness / 2 + (level - 1) * step);
                StaffWriter::beam({left, edgeAt(left) + offset}, {right, edgeAt(right) + offset},
                                  thickness);
            });
        return beamLine;
    }

    // ---- Tuplets ----

    // The number of a tuplet on the stem side: alone beyond the beam when one
    // beam carries the whole group and only tuplets, else in the gap of a
    // bracket beyond the notes from the first notehead to the last.
    void tuplet(const TupletSpan& group) {
        const Chord& first = chords_[group.first];
        const Chord& last = chords_[group.last];
        const int beamGroup = first.beamGroup;
        const bool beamed = numberOnBeam(
            group, beamGroups_, [this](std::size_t c) { return chords_[c].beamGroup; },
            [this](std::size_t c) { return !chords_[c].duration.tuplet().isNone(); });
        const TupletNumber number = tupletNumber(group.tuplet.actual());
        const auto taken = [&](const TupletBox& box) {
            for (std::size_t c = group.first; c <= group.last; ++c) {
                chords_[c].tuplet = box;
            }
        };
        if (beamed) {
            const BeamLine& beam = beamLines_[static_cast<std::size_t>(beamGroup)];
            const double x = (first.stemX + last.stemX) / 2;
            const double edge = beam.at(x);
            const double origin =
                beam.up ? edge - kTupletGap + number.bottom : edge + kTupletGap + number.top;
            drawTupletNumber(number, x, origin);
            const double top = origin - number.top;
            const double bottom = origin - number.bottom;
            taken({.left = x - number.width / 2,
                   .right = x + number.width / 2,
                   .inner = beam.up ? bottom : top,
                   .outer = beam.up ? top : bottom,
                   .above = beam.up});
            return;
        }
        bool up = voiceCount_ > 1 ? voiceUp_[first.voice] : true;
        for (std::size_t c = group.first; c <= group.last; ++c) {
            if (!chords_[c].rest) {
                up = chords_[c].stemUp;
                break;
            }
        }
        double closest =
            up ? std::numeric_limits<double>::max() : std::numeric_limits<double>::lowest();
        for (std::size_t c = group.first; c <= group.last; ++c) {
            closest =
                up ? std::min(closest, chords_[c].inkTop) : std::max(closest, chords_[c].inkBottom);
        }
        const double reach = bracketReach(number);
        const double left = first.x + first.headLeft;
        const double right = last.x + last.headRight;
        const double y = up ? closest - reach : closest + reach;
        tupletBracket(number, left, right, y, up);
        // As high as its number, which stands out on both sides of the line.
        const double half = (number.top - number.bottom) / 2;
        taken({.left = left,
               .right = right,
               .inner = up ? y + half : y - half,
               .outer = up ? y - half : y + half,
               .above = up});
    }

    // ---- Ties, articulations and techniques ----

    struct TieStart {
        const core::Note* note = nullptr;
        int step = 0;
        double right = 0.0; // after the notehead and its dots
        bool above = false; // the side the tie leaves on
    };

    // The notehead a tie on `note` continues (ADR-0394), by pitch and not by
    // staff position: a clef or an octave line between them moves the latter.
    [[nodiscard]] static std::vector<TieStart>::const_iterator
    tiedFrom(const std::vector<TieStart>& starts, const core::Note& note) {
        return std::ranges::find_if(starts, [&note](const TieStart& start) {
            return core::continuesTie(*start.note, note);
        });
    }

    // Ties the tied noteheads of `chord` to the same notes of the previous chord
    // of its voice (or to the start of its measure, when the line before or a repeat
    // sign holds it), then remembers its noteheads for the next chord.
    void ties(const Chord& chord) {
        std::vector<TieStart>& previous = tieStarts_[chord.voice];
        const std::size_t count = chord.heads.size();
        for (std::size_t i = 0; i < count; ++i) {
            const Head& head = chord.heads[i];
            if (!head.tied) {
                continue;
            }
            const auto from = tiedFrom(previous, *head.note);
            // From the line before, or from the music a repeat sign plays.
            const bool incoming = from == previous.end();
            const double left = incoming ? std::max(lineStart_, measureStart_) : from->right;
            const double right = chord.x + head.dx + metrics(head.glyph).box.southWest.x -
                                 (head.ghost ? chord.ghostPad : 0.0);
            tie(incoming ? head.step : from->step, head.step, tieAbove(chord, i), left + kTieGap,
                right - kTieGap);
        }
        previous.clear();
        if (chord.rest) {
            return;
        }
        for (std::size_t i = 0; i < count; ++i) {
            const Head& head = chord.heads[i];
            previous.push_back(TieStart{.note = head.note,
                                        .step = head.step,
                                        .right = inkRightOf(chord, head),
                                        .above = tieAbove(chord, i)});
        }
    }

    // The outer notes of a chord tie away from it; a single note (and the
    // middle one) away from its stem.
    [[nodiscard]] static bool tieAbove(const Chord& chord, std::size_t head) {
        const std::size_t count = chord.heads.size();
        if (2 * head + 1 != count) {
            return 2 * head + 1 < count;
        }
        return !chord.stemUp;
    }

    void tie(int fromStep, int toStep, bool above, double left, double right) {
        if (right - left < kEpsilon) {
            return;
        }
        const double direction = above ? -1.0 : 1.0;
        const double lift = direction * kTieOffset;
        const double height = std::clamp((right - left) * kTieRise, kTieMinHeight, kTieMaxHeight);
        curve({left, yOf(fromStep) + lift}, {right, yOf(toStep) + lift}, direction * height,
              defaults_.tieMidpointThickness, defaults_.tieEndpointThickness, Role::Tie);
    }

    // At the end of a line: the first half of the ties the first notes of the
    // next measure continue, up to `end`.
    void tiesOut(double end) {
        const std::size_t next = measureIndex_ + 1;
        if (next >= song_.measureCount()) {
            return;
        }
        measure_ = measureIndex_;
        const core::Measure& measure = staff_.measure(next);
        for (std::size_t v = 0; v < measure.voices.size(); ++v) {
            const std::vector<TieStart>& starts = tieStarts_[v];
            const std::vector<Beat>& beats = measure.voices[v].beats;
            if (starts.empty() || beats.empty()) {
                continue;
            }
            const ScopedVoice scopedVoice(*this, static_cast<std::uint8_t>(v + 1));
            const core::TieChains chains(song_, staff_, v, core::TieReading::Sounding);
            const std::vector<core::Note>& notes = beats.front().notes;
            for (std::size_t n = 0; n < notes.size(); ++n) {
                if (!chains.previous({.measure = next, .beat = 0, .note = n})) {
                    continue;
                }
                const auto from = tiedFrom(starts, notes[n]);
                if (from != starts.end()) {
                    tie(from->step, from->step, from->above, from->right + kTieGap, end);
                }
            }
        }
    }

    // What the notes of a chord carry between them.
    struct Articulations {
        bool staccato = false;
        bool staccatissimo = false;
        bool tenuto = false;
        core::Accent accent = core::Accent::None;

        [[nodiscard]] bool none() const {
            return !staccato && !staccatissimo && !tenuto && accent == core::Accent::None;
        }
    };

    static Articulations articulationsOf(const Chord& chord) {
        Articulations found;
        for (const Head& head : chord.heads) {
            found.staccato = found.staccato || head.note->effects.staccato;
            found.staccatissimo = found.staccatissimo || head.note->effects.staccatissimo;
            found.tenuto = found.tenuto || head.note->effects.tenuto;
            found.accent = std::max(found.accent, head.note->effects.accent);
        }
        return found;
    }

    // The articulations of two voices, once their beams and tuplets are drawn:
    // outside the staff and the ink, on the side of the voice's stems, since the
    // other voice is on that of its noteheads (ADR-0478). A dot alone goes on
    // the stem, the others over the notehead.
    void outerArticulations() {
        if (voiceCount_ < 2) {
            return;
        }
        for (Chord& chord : chords_) {
            if (chord.rest || chord.heads.empty()) {
                continue;
            }
            const Articulations found = articulationsOf(chord);
            if (found.none()) {
                continue;
            }
            const ScopedVoice scopedVoice(*this, static_cast<std::uint8_t>(chord.voice + 1));
            const bool above = chord.stemUp;
            std::array<Glyph, 3> marks{};
            std::size_t count = 0;
            if (found.staccatissimo) {
                marks[count++] =
                    above ? Glyph::ArticStaccatissimoAbove : Glyph::ArticStaccatissimoBelow;
            } else if (found.staccato) {
                marks[count++] = above ? Glyph::ArticStaccatoAbove : Glyph::ArticStaccatoBelow;
            }
            if (found.tenuto) {
                marks[count++] = above ? Glyph::ArticTenutoAbove : Glyph::ArticTenutoBelow;
            }
            if (found.accent == core::Accent::Marcato) {
                marks[count++] = above ? Glyph::ArticMarcatoAbove : Glyph::ArticMarcatoBelow;
            } else if (found.accent != core::Accent::None) {
                marks[count++] = above ? Glyph::ArticAccentAbove : Glyph::ArticAccentBelow;
            }
            const bool dotAlone = count == 1 && (found.staccato || found.staccatissimo) &&
                                  hasStem(chord.duration.value());
            const double middle =
                dotAlone ? chord.stemX : chord.x + (chord.headLeft + chord.headRight) / 2;
            double half = 0.0;
            for (std::size_t i = 0; i < count; ++i) {
                half = std::max(half, metrics(marks[i]).box.width() / 2);
            }
            const Extents ink = inkBetween(middle - half, middle + half);
            double edge = above ? std::min({ink.top, chord.inkTop, yOf(0)}) - kArticulationGap
                                : std::max({ink.bottom, chord.inkBottom, yOf(2 * kMiddleStep)}) +
                                      kArticulationGap;
            for (std::size_t i = 0; i < count; ++i) {
                const BoundingBox& box = metrics(marks[i]).box;
                glyph(marks[i], middle - (box.southWest.x + box.northEast.x) / 2,
                      edge + (above ? box.southWest.y : box.northEast.y), Role::Articulation);
                edge += (above ? -1.0 : 1.0) * (box.height() + kArticulationGap);
            }
            if (above) {
                chord.inkTop = edge + kArticulationGap;
            } else {
                chord.inkBottom = edge - kArticulationGap;
            }
        }
    }

    // Staccato, tenuto and accents on the notehead side of the chord: the
    // staccato dot nearest, or the staccatissimo wedge in its place (ADR-0094),
    // the tenuto line beyond it (both: portato, ADR-0088), each in a space
    // when inside the staff, the accent outside.
    void articulations(Chord& chord) {
        if (chord.rest || chord.heads.empty() || voiceCount_ > 1) {
            return; // of two voices: outerArticulations()
        }
        const auto [staccato, staccatissimo, tenuto, accent] = articulationsOf(chord);
        if (!staccato && !staccatissimo && !tenuto && accent == core::Accent::None) {
            return;
        }
        const bool above = !chord.stemUp;
        const double direction = above ? -1.0 : 1.0;
        const Head& outer = above ? chord.heads.front() : chord.heads.back();
        const BoundingBox& head = metrics(outer.glyph).box;
        const double centre = chord.x + outer.dx + (head.southWest.x + head.northEast.x) / 2;
        double edge = yOf(outer.step) + direction * (0.5 + kArticulationGap);
        int target = outer.step;
        const auto inSpace = [&](Glyph mark) {
            target += above ? -2 : 2;
            if (target % 2 == 0 && target >= 0 && target <= 2 * kMiddleStep) {
                target += above ? -1 : 1;
            }
            glyphCentred(mark, centre, yOf(target), Role::Articulation);
            chord.marks = yOf(target) + direction * metrics(mark).box.height() / 2;
            edge = *chord.marks + direction * kArticulationGap;
        };
        if (staccatissimo) {
            inSpace(above ? Glyph::ArticStaccatissimoAbove : Glyph::ArticStaccatissimoBelow);
        } else if (staccato) {
            inSpace(above ? Glyph::ArticStaccatoAbove : Glyph::ArticStaccatoBelow);
        }
        if (tenuto) {
            inSpace(above ? Glyph::ArticTenutoAbove : Glyph::ArticTenutoBelow);
        }
        if (accent == core::Accent::None) {
            return;
        }
        const Glyph mark = accent == core::Accent::Marcato
                               ? (above ? Glyph::ArticMarcatoAbove : Glyph::ArticMarcatoBelow)
                               : (above ? Glyph::ArticAccentAbove : Glyph::ArticAccentBelow);
        const BoundingBox& box = metrics(mark).box;
        glyph(mark, centre - (box.southWest.x + box.northEast.x) / 2,
              edge + (above ? box.southWest.y : box.northEast.y), Role::Articulation);
        chord.marks = edge + direction * box.height();
    }

    // ---- Slurs (ADR-0086) ----

    [[nodiscard]] SlurNote slurNote(const Chord& chord) const {
        SlurNote note;
        note.tuplet = chord.tuplet;
        note.voiceSide = voiceCount_ > 1 ? (voiceUp_[chord.voice] ? -1 : 1) : 0;
        note.rest = chord.rest || chord.heads.empty();
        if (chord.measureRest) { // drawn later, in the middle of its measure
            note.x = chord.x;
            note.headTop = note.inkTop = 1.0;
            note.headBottom = note.inkBottom = 2.0;
            return note;
        }
        if (note.rest) {
            note.x = chord.x + (chord.left + chord.right) / 2;
            note.halfWidth = (chord.right - chord.left) / 2;
            note.headTop = note.inkTop = chord.inkTop;
            note.headBottom = note.inkBottom = chord.inkBottom;
            return note;
        }
        note.x = chord.x + (chord.headLeft + chord.headRight) / 2;
        note.halfWidth = (chord.headRight - chord.headLeft) / 2;
        note.stemUp = chord.stemUp;
        note.stem = hasStem(chord.duration.value());
        note.stemX = chord.stemX;
        note.headTop = yOf(chord.heads.front().step) - 0.5;
        note.headBottom = yOf(chord.heads.back().step) + 0.5;
        note.inkTop = chord.inkTop;
        note.inkBottom = chord.inkBottom;
        if (chord.marks) {
            if (chord.stemUp) {
                note.headBottom = std::max(note.headBottom, *chord.marks);
                note.inkBottom = std::max(note.inkBottom, *chord.marks);
            } else {
                note.headTop = std::min(note.headTop, *chord.marks);
                note.inkTop = std::min(note.inkTop, *chord.marks);
            }
        }
        return note;
    }

    // The beat after `beat` of voice v in measure m: the next in the measure,
    // else the voice's first in the next measure; null at the end of the song
    // or of the voice.
    [[nodiscard]] const core::Beat* beatAfter(std::size_t m, std::size_t v,
                                              const core::Beat& beat) const {
        const std::vector<core::Beat>& beats = staff_.measure(m).voices[v].beats;
        const auto i = static_cast<std::size_t>(&beat - beats.data());
        if (i + 1 < beats.size()) {
            return &beats[i + 1];
        }
        if (m + 1 < song_.measureCount()) {
            const std::vector<core::Beat>& next = staff_.measure(m + 1).voices[v].beats;
            return next.empty() ? nullptr : &next.front();
        }
        return nullptr;
    }

    // A slur from the last grace note of a chord to its noteheads, played
    // legato from it (ADR-0097): on the side away from the grace notes' stems,
    // ending before the chord's stem where that comes down on the same side.
    void graceSlur(const Chord& chord, bool graceUp) {
        const Chord& grace = chord.graces.back();
        if (grace.heads.empty() || chord.heads.empty()) {
            return;
        }
        const double direction = graceUp ? 1.0 : -1.0;
        const Head& start = graceUp ? grace.heads.back() : grace.heads.front();
        const Head& end = graceUp ? chord.heads.back() : chord.heads.front();
        const Point from{chord.x + grace.x + (start.dx + widthOf(start.glyph) / 2) * kGraceScale,
                         yOf(start.step) + direction * (0.5 * kGraceScale + kSlurGap)};
        Point to{chord.x + (chord.headLeft + chord.headRight) / 2,
                 yOf(end.step) + direction * (0.5 + kSlurGap)};
        if (hasStem(chord.duration.value()) && chord.stemUp != graceUp) {
            to = {chord.stemX - kSlurGap, yOf(end.step) + direction * 0.5};
        }
        if (to.x - from.x < kEpsilon) {
            return;
        }
        curve(from, to, direction * kGraceSlurHeight, defaults_.slurMidpointThickness * kGraceScale,
              defaults_.slurEndpointThickness, Role::Slur);
    }

    // Gathers the beats of the slur going on in each voice and draws it when
    // the beat after its last slurred beat comes. A voice without beats in the
    // measure ends its slur at its last beat.
    void slurs() {
        std::array<bool, core::Measure::kMaxVoices> seen{};
        for (const Chord& chord : chords_) {
            if (chord.beat == nullptr) {
                continue; // a measure no voice has notes in
            }
            const std::size_t v = chord.voice;
            seen[v] = true;
            const bool slurred = slurredTo(*chord.beat, beatAfter(measureIndex_, v, *chord.beat));
            if (!slurOpen_[v] && !slurred) {
                continue;
            }
            slurOpen_[v] = true;
            slurNotes_[v].push_back(slurNote(chord));
            if (!slurred) {
                slur(v, std::nullopt);
            }
        }
        for (std::size_t v = 0; v < seen.size(); ++v) {
            if (slurOpen_[v] && !seen[v]) {
                slur(v, std::nullopt);
            }
        }
    }

    // Draws the slurs that go on into the next measure as they are to leave this
    // one, for the marks over their notes to stand clear of: taken away again,
    // as each is drawn whole at its last note.
    void slursAhead(double barline) {
        for (std::size_t v = 0; v < slurOpen_.size(); ++v) {
            if (slurOpen_[v]) {
                drawSlur(v, slurNotes_[v], slurIncoming_[v], barline + kSlurAhead);
            }
        }
    }

    // At the end of a line: the slurs that go on into the next measure, cut
    // at `end`; those with nothing after them end at their last beat.
    void slursOut(double end) {
        measure_ = measureIndex_;
        const std::size_t next = measureIndex_ + 1;
        for (std::size_t v = 0; v < slurOpen_.size(); ++v) {
            if (!slurOpen_[v]) {
                continue;
            }
            const bool goesOn =
                next < song_.measureCount() && !staff_.measure(next).voices[v].beats.empty();
            slur(v, goesOn ? std::optional(end) : std::nullopt);
        }
    }

    // How far up its height a curve() is a fraction u of the way across:
    // 4t(1 - t) at the t where its x reaches u.
    [[nodiscard]] static double slurBulge(double u) {
        double low = 0.0;
        double high = 1.0;
        for (int i = 0; i < 40; ++i) {
            const double t = (low + high) / 2;
            const double s = 1.0 - t;
            const double x = 0.75 * t * s * s + 2.25 * t * t * s + t * t * t;
            (x < u ? low : high) = t;
        }
        const double t = (low + high) / 2;
        return 4.0 * t * (1.0 - t);
    }

    // Draws the slur of voice v over the beats gathered for it, from the start
    // of the line when it came from the line before and to `lineEnd` when it
    // goes on in the next. It goes on the notehead side when all its stems go
    // up, above otherwise, and above (below) for the upper (lower) voice of
    // several; it arches over the notes between its ends, and when that would
    // take it too high it moves away from them whole.
    void slur(std::size_t v, std::optional<double> lineEnd) {
        const std::vector<SlurNote> notes = std::exchange(slurNotes_[v], {});
        slurOpen_[v] = false;
        const bool incoming = std::exchange(slurIncoming_[v], false);
        drawSlur(v, notes, incoming, lineEnd);
    }

    void drawSlur(std::size_t v, std::span<const SlurNote> notes, bool incoming,
                  std::optional<double> lineEnd) {
        const std::size_t ends = notes.size() + (incoming ? 1 : 0) + (lineEnd ? 1 : 0);
        if (notes.empty() || ends < 2) {
            return;
        }
        const ScopedVoice scopedVoice(*this, static_cast<std::uint8_t>(v + 1));
        bool above = true;
        if (notes.front().voiceSide != 0) {
            above = notes.front().voiceSide < 0;
        } else {
            bool sounding = false;
            bool allUp = true;
            for (const SlurNote& note : notes) {
                if (!note.rest) {
                    sounding = true;
                    allUp = allUp && note.stemUp;
                }
            }
            above = !(sounding && allUp);
        }
        const double direction = above ? -1.0 : 1.0;
        const auto endOf = [&](const SlurNote& note) {
            if (!note.rest && note.stem && note.stemUp == above) { // at the tip of its stem
                return Point{note.stemX,
                             (above ? note.inkTop : note.inkBottom) + direction * kSlurGap};
            }
            if (note.rest) {
                return Point{note.x, (above ? note.inkTop : note.inkBottom) + direction * kSlurGap};
            }
            return Point{note.x, (above ? note.headTop : note.headBottom) + direction * kSlurGap};
        };
        Point from = endOf(notes.front());
        Point to = endOf(notes.back());
        if (incoming) {
            from.x = lineStart_ + kSlurLineGap;
        }
        if (lineEnd) {
            to.x = *lineEnd;
        }
        const double width = to.x - from.x;
        if (width < kEpsilon) {
            return;
        }
        // What lies between its ends: each note's sides, where the slur has to
        // clear its ink.
        struct Clear {
            double u = 0.0;
            double y = 0.0;
            double bulge = slurBulge(u); // kept, as each arch() asks it
        };
        std::vector<Clear> between;
        const std::size_t first = incoming ? 0 : 1;
        const std::size_t last = lineEnd ? notes.size() : notes.size() - 1;
        for (std::size_t i = first; i < last; ++i) {
            const SlurNote& note = notes[i];
            const double y = (above ? note.inkTop : note.inkBottom) + direction * kSlurClearance;
            for (const double x : {note.x - note.halfWidth, note.x + note.halfWidth}) {
                const double u = (x - from.x) / width;
                if (u > 0.0 && u < 1.0) {
                    between.push_back({.u = u, .y = y});
                }
            }
        }
        const auto lineAt = [&](double u) {
            return from.y + (to.y - from.y) * u;
        };
        double height = 0.0;
        double away = 0.0; // how far the whole slur moves off its notes
        const auto arch = [&] {
            height = direction * std::clamp(width * kSlurRise, kSlurMinHeight, kSlurNaturalHeight);
            for (const Clear& clear : between) {
                const double needed = (clear.y - lineAt(clear.u)) / clear.bulge;
                height = above ? std::min(height, needed) : std::max(height, needed);
            }
            away = 0.0;
            if (std::abs(height) > kSlurMaxHeight) {
                height = direction * kSlurMaxHeight;
                for (const Clear& clear : between) {
                    const double curveY = lineAt(clear.u) + height * clear.bulge;
                    away = std::max(away, direction * (clear.y - curveY));
                }
            }
        };
        arch();
        std::vector<TupletBox> ahead; // the tuplets on its side that it has not cleared
        for (const SlurNote& note : notes) {
            if (note.tuplet && note.tuplet->above == above &&
                (ahead.empty() || ahead.back().left != note.tuplet->left)) { // its notes share it
                ahead.push_back(*note.tuplet);
            }
        }
        const auto reaches = [&](const TupletBox& box) {
            const double left = std::max(box.left, from.x);
            const double right = std::min(box.right, to.x);
            if (left >= right) {
                return false;
            }
            const std::array xs{left, std::clamp((from.x + to.x) / 2, left, right), right};
            return std::ranges::any_of(xs, [&](double x) {
                const double u = (x - from.x) / width;
                const double curveY = lineAt(u) + direction * away + height * slurBulge(u);
                return direction * (curveY - box.inner) > 0.0;
            });
        };
        // A tuplet's number or bracket the slur would run into: it goes beyond
        // it, from an end under it too. One that stays short of it is left be,
        // until going beyond another takes the slur into it.
        for (auto it = std::ranges::find_if(ahead, reaches); it != ahead.end();
             it = std::ranges::find_if(ahead, reaches)) {
            const TupletBox box = *it;
            ahead.erase(it);
            const double y = box.outer + direction * kSlurClearance;
            const auto beyond = [&](Point& end) {
                if (box.left <= end.x && end.x <= box.right) {
                    end.y = above ? std::min(end.y, y) : std::max(end.y, y);
                }
            };
            beyond(from);
            beyond(to);
            for (const double x : {box.left, box.right}) {
                const double u = (x - from.x) / width;
                if (u > 0.0 && u < 1.0) {
                    between.push_back({.u = u, .y = y});
                }
            }
            arch();
        }
        from.y += direction * away;
        to.y += direction * away;
        curve(from, to, height, defaults_.slurMidpointThickness, defaults_.slurEndpointThickness,
              Role::Slur);
    }

    // Palm mutes, let ring, vibrato, harmonics and strokes of the measure's
    // columns, in the rows of a tablature (ADR-0476).
    void markTechniques(std::span<const ColumnPosition> positions, double barline) {
        if (columns_.empty()) {
            rows_.column({}, {.centre = barline, .end = barline, .measure = measure_});
            return;
        }
        const double centre = widthOf(Glyph::NoteheadBlack) / 2;
        strokes_.read(staff_.measure(measureIndex_));
        for (const Column& column : columns_) {
            ColumnTechniques marks;
            for (const std::size_t c : column.chords) {
                const Chord& chord = chords_[c];
                addTechniques(marks, *chord.beat, static_cast<std::uint8_t>(chord.voice + 1));
                strokes_.add(marks, *chord.beat, static_cast<std::uint8_t>(chord.voice + 1));
                if (percussion_) {
                    drumMark(marks, chord);
                }
            }
            if (column.roll != core::Strum::None) {
                marks.strum = core::Strum::None; // a line beside the chord instead of an arrow
            }
            marks.tremoloStrokes = 0; // slashes through the stems instead (ADR-0101)
            const double end = nextColumnX(positions, column.start, barline) - kRunEndGap;
            const MarkPlace place{.centre = column.x + centre, .end = end, .measure = measure_};
            for (const std::size_t c : column.chords) {
                bendFigures(chords_[c], place);
            }
            if (marks.harmonic != core::HarmonicKind::None &&
                marks.harmonic != core::HarmonicKind::Natural) {
                rows_.harmonic(marks.harmonic, {}, place.of(marks.voices.harmonic));
            }
            if (marks.vibrato != core::Vibrato::None) {
                rows_.vibrato(marks.vibrato, place.of(marks.voices.vibrato));
            }
            if (rows_.wants(marks)) {
                rows_.column(marks, place);
            }
        }
    }

    // The "o" of an open hi-hat, or the "+" of a muted stroke: the signs of a
    // pedal, which no drum has.
    static void drumMark(ColumnTechniques& marks, const Chord& chord) {
        for (const Head& head : chord.heads) {
            if (head.note == nullptr) {
                continue;
            }
            const core::DrumMark mark = core::drumSound(core::drumId(*head.note)).mark;
            if (mark != core::DrumMark::None && marks.wah == core::Wah::None) {
                marks.wah = mark == core::DrumMark::Open ? core::Wah::Open : core::Wah::Closed;
                marks.voices.wah = static_cast<std::uint8_t>(chord.voice + 1);
            }
        }
    }

    // How far the bends of `chord` go that stop between two notes of the staff.
    void bendFigures(const Chord& chord, const MarkPlace& place) {
        if (!chord.bent) {
            return;
        }
        for (const Head& head : chord.heads) {
            if (!head.note->effects.deadNote) {
                const int cents = head.note->effects.bend.maxCents();
                if (std::abs(cents - semitonesOf(cents) * kSemitoneCents) > kSemitoneCents / 4) {
                    rows_.bend(cents, place.of(static_cast<std::uint8_t>(chord.voice + 1)));
                }
            }
        }
    }

    // The dynamics of the measure's columns (ADR-0044) and their stresses, and
    // the hands that play a drum staff's strokes (ADR-0478).
    void strikeDynamics() {
        const double centre = widthOf(Glyph::NoteheadBlack) / 2;
        for (const Column& column : columns_) {
            std::optional<core::Dynamic> loudest;
            core::Stress stress = core::Stress::None;
            for (const std::size_t c : column.chords) {
                if (!chords_[c].rest) {
                    addStruck(loudest, *chords_[c].beat);
                    stress = std::max(stress, chords_[c].beat->effects.stress);
                    if (percussion_) {
                        stick(chords_[c], column.x + centre);
                    }
                }
            }
            if (loudest) {
                dynamics_.strike(*loudest, column.x + centre, measure_);
            }
            if (stress != core::Stress::None) {
                dynamics_.stress(stress, column.x + centre, measure_);
            }
        }
    }

    // Keeps the hands of a column's strokes, "R", "L" or "RL" for both at once,
    // for the row under the staff.
    void stick(const Chord& chord, double centre) {
        std::string letters;
        for (const Head& head : chord.heads) {
            const core::Sticking hand = head.note->effects.sticking;
            if (hand != core::Sticking::None) {
                const char letter = hand == core::Sticking::Right ? 'R' : 'L';
                if (!letters.contains(letter)) {
                    letters += letter;
                }
            }
        }
        if (letters.empty()) {
            return;
        }
        if (!sticks_.empty() && sticks_.back().centre == centre) { // another voice's
            sticks_.back().letters += letters;
            return;
        }
        sticks_.push_back({.letters = std::move(letters),
                           .centre = centre,
                           .measure = measure_,
                           .voice = static_cast<std::uint8_t>(chord.voice + 1)});
    }

    // Those letters in one row under the lowest ink of the line.
    void placeSticks() {
        const double y = std::max(inkBottom(), height()) + kStickGap + capHeight(kStickSize);
        const std::size_t here = measure_;
        for (Stick& stick : sticks_) {
            measure_ = stick.measure;
            const ScopedVoice scopedVoice(*this, stick.voice);
            text(std::move(stick.letters), {stick.centre, y}, kStickSize, Role::Fingering);
        }
        measure_ = here;
        sticks_.clear();
    }

    // ---- Octave lines (ADR-0089) ----

    struct OctaveSpan {
        Fraction start;
        Fraction lastStart; // of its last beat
        Fraction end;
        core::Ottava ottava = core::Ottava::None;
    };

    struct OctaveRun {
        core::Ottava ottava = core::Ottava::None;
        double left = 0.0;       // the column of its first beat
        double right = 0.0;      // the end of the notehead of its last beat
        std::size_t measure = 0; // where it starts
        std::size_t last = 0;    // where it ends
        bool toBarline = false;  // its last beat ends `last`
    };

    // Whether a voice of measure m starts with a beat under `ottava`.
    [[nodiscard]] bool startsUnder(std::size_t m, core::Ottava ottava) const {
        return m < staff_.measureCount() &&
               std::ranges::any_of(
                   staff_.measure(m).voices,
                   [ottava](const core::Voice& voice) {
                       return !voice.beats.empty() && voice.beats.front().effects.ottava == ottava;
                   });
    }

    // The octave lines of the measure drawn last, one per run of beats under
    // the same line in any voice; a run reaching the barline goes on into the
    // next measure when it starts under the same line.
    void octaveLines(std::span<const ColumnPosition> positions) {
        if (percussion_) {
            return;
        }
        octaveSpans_.clear();
        for (const core::Voice& voice : staff_.measure(measureIndex_).voices) {
            Fraction at;
            for (const Beat& beat : voice.beats) {
                const Fraction end = at + beat.duration.length();
                if (beat.effects.ottava != core::Ottava::None) {
                    octaveSpans_.push_back(OctaveSpan{
                        .start = at, .lastStart = at, .end = end, .ottava = beat.effects.ottava});
                }
                at = end;
            }
        }
        if (octaveSpans_.empty()) {
            return;
        }
        std::ranges::stable_sort(octaveSpans_, std::less<>{}, &OctaveSpan::start);
        std::size_t kept = 0;
        for (std::size_t i = 1; i < octaveSpans_.size(); ++i) {
            OctaveSpan& last = octaveSpans_[kept];
            if (octaveSpans_[i].ottava == last.ottava && octaveSpans_[i].start <= last.end) {
                last.end = std::max(last.end, octaveSpans_[i].end);
                last.lastStart = std::max(last.lastStart, octaveSpans_[i].lastStart);
            } else {
                octaveSpans_[++kept] = octaveSpans_[i];
            }
        }
        octaveSpans_.resize(kept + 1);
        const double headWidth = metrics(Glyph::NoteheadBlack).box.northEast.x;
        for (const OctaveSpan& span : octaveSpans_) {
            const double right = columnX(positions, span.lastStart) + headWidth;
            const bool toBarline =
                std::ranges::lower_bound(positions, span.end, std::less<>{},
                                         &ColumnPosition::start) == positions.end();
            if (span.start.isZero() && !octaveRuns_.empty()) {
                OctaveRun& last = octaveRuns_.back();
                if (last.ottava == span.ottava && last.toBarline &&
                    last.last + 1 == measureIndex_) {
                    last.right = right; // over the barline
                    last.last = measureIndex_;
                    last.toBarline = toBarline;
                    continue;
                }
            }
            octaveRuns_.push_back(OctaveRun{.ottava = span.ottava,
                                            .left = columnX(positions, span.start),
                                            .right = right,
                                            .measure = measureIndex_,
                                            .last = measureIndex_,
                                            .toBarline = toBarline});
        }
    }

    // Draws the octave lines of the line ending at `width`: the mark over (or
    // under) the first beat, clear of the ink, then dashes to the end of the
    // last note and a hook towards the staff. A line going on into the next
    // system runs to the end of this one without a hook; the next starts with
    // the mark again.
    void octaveLinesOut(double width) {
        const double thickness = defaults_.octaveLineThickness;
        for (const OctaveRun& run : octaveRuns_) {
            using enum core::Ottava;
            const bool above = run.ottava == Alta || run.ottava == QuindicesimaAlta;
            const Glyph mark = run.ottava == Alta               ? Glyph::OttavaAlta
                               : run.ottava == Bassa            ? Glyph::OttavaBassaVb
                               : run.ottava == QuindicesimaAlta ? Glyph::QuindicesimaAlta
                                                                : Glyph::QuindicesimaBassaMb;
            const BoundingBox& box = metrics(mark).box;
            const bool cut = run.toBarline && startsUnder(run.last + 1, run.ottava);
            const double from = run.left + box.width() + kOctaveLineGap;
            const double to = cut ? width : std::max(run.right, from + kOctaveMinLine);
            const Extents ink = inkBetween(run.left, to);
            // The mark kOctaveGap off the ink, the dashes through its middle
            // and the hook back to the level of its edge nearest the staff.
            const double edge = above ? std::min(ink.top, 0.0) - kOctaveGap
                                      : std::max(ink.bottom, height()) + kOctaveGap;
            const double y = above ? edge + box.southWest.y : edge + box.northEast.y;
            const double middle = y - (box.southWest.y + box.northEast.y) / 2;
            measure_ = run.measure;
            glyph(mark, run.left - box.southWest.x, y, Role::OctaveLine);
            line({from, middle}, {to, middle}, thickness, Role::OctaveLine, kOctaveDash);
            if (!cut) {
                line({to, middle}, {to, edge}, thickness, Role::OctaveLine);
            }
        }
    }

    struct PedalRun {
        double left = 0.0;           // the column of its first beat
        double right = 0.0;          // just before the column where it comes up
        std::vector<double> changes; // the columns where it is changed
        std::size_t measure = 0;     // where it starts
        std::size_t last = 0;        // where it ends
        Fraction end;                // where it comes up in `last`
        bool toBarline = false;      // at the barline of `last`
    };

    // What the pedal of measure m reaches under its columns (ADR-0092): "Ped."
    // and the start of its line right of where it goes down, a notch on both
    // sides of a change, the end of the line left of where it comes up.
    void pedalInk(std::size_t m, std::vector<ColumnInk>& ink) const {
        if (percussion_) {
            return;
        }
        const std::vector<core::PedalSpan> spans = core::pedalSpans(staff_.measure(m));
        const double mark = widthOf(Glyph::KeyboardPedalPed) + kPedalLineGap;
        const auto reach = [&ink](const Fraction& start, double left, double right) {
            const auto column = std::ranges::lower_bound(ink, start, {}, &ColumnInk::start);
            if (column == ink.end() || column->start != start) {
                return; // no beat starts there
            }
            column->pedal.add({.left = left, .right = right});
        };
        std::optional<Fraction> end; // of the span before
        for (const core::PedalSpan& span : spans) {
            if (span.change && end == span.start) {
                reach(span.start, -kPedalNotch, kPedalNotch);
            } else {
                reach(span.start, 0.0, mark);
            }
            reach(span.end, -kPedalEndGap, 0.0);
            end = span.end;
        }
    }

    // Whether measure m starts with a beat under the pedal.
    [[nodiscard]] bool startsPedalled(std::size_t m) const {
        if (m >= staff_.measureCount()) {
            return false;
        }
        const std::vector<core::PedalSpan> spans = core::pedalSpans(staff_.measure(m));
        return !spans.empty() && spans.front().start.isZero();
    }

    // The pedallings of the measure drawn last: the beats of the staff's
    // voices under the pedal, a change in one notching it; one coming up at the
    // barline goes on into the next measure when that starts under it.
    void pedalLines(std::span<const ColumnPosition> positions, double barline) {
        if (percussion_) {
            return;
        }
        for (const core::PedalSpan& span : core::pedalSpans(staff_.measure(measureIndex_))) {
            const double from = columnX(positions, span.start);
            const bool toBarline =
                std::ranges::lower_bound(positions, span.end, std::less<>{},
                                         &ColumnPosition::start) == positions.end();
            const double right = toBarline ? barline : columnX(positions, span.end) - kPedalEndGap;
            if (!pedalRuns_.empty()) {
                PedalRun& last = pedalRuns_.back();
                const bool meets = span.start.isZero()
                                       ? last.toBarline && last.last + 1 == measureIndex_
                                       : last.last == measureIndex_ && last.end == span.start;
                if (meets) {
                    if (span.change) {
                        last.changes.push_back(from);
                    }
                    last.right = right;
                    last.last = measureIndex_;
                    last.end = span.end;
                    last.toBarline = toBarline;
                    continue;
                }
            }
            pedalRuns_.push_back(PedalRun{.left = from,
                                          .right = right,
                                          .changes = {},
                                          .measure = measureIndex_,
                                          .last = measureIndex_,
                                          .end = span.end,
                                          .toBarline = toBarline});
        }
    }

    // Draws the pedallings of the line ending at `width` under the ink and the
    // dynamics: "Ped." at the first beat, a line along its foot to where the
    // pedal comes up and a hook up, a notch at each change. One going on into
    // the next system runs to the end of this one without a hook; the next
    // starts with "Ped." again.
    void pedalLinesOut(double width) {
        const double thickness = defaults_.pedalLineThickness;
        const BoundingBox& box = metrics(Glyph::KeyboardPedalPed).box;
        for (const PedalRun& run : pedalRuns_) {
            const bool cut = run.toBarline && startsPedalled(run.last + 1);
            const double from = run.left + box.width() + kPedalLineGap;
            const double to = cut ? width : std::max(run.right, from + kPedalMinLine);
            const Extents ink = inkBetween(run.left, to);
            const double y = std::max(ink.bottom, height()) + kPedalGap + box.northEast.y;
            const double level = y - box.southWest.y; // the foot of "Ped."
            measure_ = run.measure;
            glyph(Glyph::KeyboardPedalPed, run.left - box.southWest.x, y, Role::Pedal);
            double x = from;
            for (const double change : run.changes) {
                if (change - kPedalNotch < x || change + kPedalNotch > to) {
                    continue; // no room for it next to "Ped." or the end
                }
                const Point peak{change, level - kPedalNotchHeight};
                line({x, level}, {change - kPedalNotch, level}, thickness, Role::Pedal);
                line({change - kPedalNotch, level}, peak, thickness, Role::Pedal);
                line(peak, {change + kPedalNotch, level}, thickness, Role::Pedal);
                x = change + kPedalNotch;
            }
            line({x, level}, {to, level}, thickness, Role::Pedal);
            if (!cut) {
                line({to, level}, {to, level - kPedalHook}, thickness, Role::Pedal);
            }
        }
    }

    // The hands of a column's drum strokes, for the row under the line.
    struct Stick {
        std::string letters;
        double centre = 0.0;
        std::size_t measure = 0;
        std::uint8_t voice = 0;
    };

    // A note sliding to the next note on its string (ADR-0098): where its line
    // starts, in which measure, and whether the line is cut, coming from the
    // line before (its height then follows the note it goes to).
    struct SlideStart {
        Point at;
        const core::Note* note = nullptr;
        std::size_t measure = 0;
        bool cut = false;
    };

    const core::Song& song_;
    const core::Staff& staff_;
    Clef clef_;                           // in force at the measure being drawn
    StaffContext context_{song_, staff_}; // what a measure reads from others (ADR-0396)
    bool fretting_;   // fingerings are of a fretting hand, the plucking one's apart (ADR-0093)
    bool lowerStaff_; // a staff under the track's first, whose fingerings go under it
    bool percussion_;
    int offset_;
    bool techniques_;
    bool rolls_; // strums are lines beside their chords (ADR-0076, ADR-0478)
    StyledStrokes strokes_;
    TechniqueRows rows_;
    std::vector<int> reachesOf_; // of the bend being read
    DynamicMarks dynamics_;
    AboveRow aboveRow_; // chord symbols, beat text, tuning and sound changes
    LyricsRow lyrics_;  // ADR-0084
    std::size_t measureIndex_ = 0;
    core::MeasureRepeat repeat_ = core::MeasureRepeat::None; // the sign of the measure read
    std::size_t voiceCount_ = 0;
    std::array<std::vector<TieStart>, core::Measure::kMaxVoices> tieStarts_{};
    // Per voice, the slides of its last chord to the next, and whether its
    // first chord on the line takes slides from the line before (ADR-0098).
    std::array<std::vector<SlideStart>, core::Measure::kMaxVoices> slideStarts_{};
    std::array<bool, core::Measure::kMaxVoices> slideIncoming_{};
    std::size_t lineFirst_ = 0; // the line's first measure
    // Per voice, the beats of the slur going on (ADR-0086), whether one is
    // going on and whether it came from the line before.
    std::array<std::vector<SlurNote>, core::Measure::kMaxVoices> slurNotes_{};
    std::array<bool, core::Measure::kMaxVoices> slurOpen_{};
    std::array<bool, core::Measure::kMaxVoices> slurIncoming_{};
    double lineStart_ = 0.0;              // where the header ends
    double measureStart_ = 0.0;           // the barline before the measure drawn
    std::vector<OctaveSpan> octaveSpans_; // of the measure being drawn
    std::vector<OctaveRun> octaveRuns_;   // of the line
    std::vector<PedalRun> pedalRuns_;     // of the line (ADR-0092)
    std::vector<Stick> sticks_;           // of the line (ADR-0478)
    std::array<bool, core::Measure::kMaxVoices> voiceUp_{};
    std::vector<Chord> chords_;
    std::vector<Column> columns_;
    std::vector<std::size_t> order_; // the chords in time order; the columns hold parts of it
    // Buffers, kept from one measure to the next.
    std::vector<std::vector<Head>> spareHeads_;
    std::vector<double> dotYs_;
    std::vector<HeldAccidental> heldAccidentals_;
    std::vector<double> accidentalColumns_;
    std::vector<BeamGroup> beamGroups_;
    std::vector<BeamLine> beamLines_; // of the beam groups, as drawn
    std::vector<TupletSpan> tuplets_;
    std::vector<RhythmItem> rhythm_; // of the voice being grouped
};

double StandardWriter::header(std::size_t first, HeaderPart part, double x) {
    if (part == HeaderPart::Clef) {
        dynamics_.start(staff_, first);
        lyrics_.start(first);
        octaveRuns_.clear();
        pedalRuns_.clear();
        sticks_.clear();
    }
    return headerAt(first, part, x);
}

double StandardWriter::changes(std::size_t m, HeaderPart part, double x) {
    return changesAt(m, part, x);
}

void StandardWriter::collect(std::size_t m, std::vector<ColumnInk>& ink) {
    read(m);
    columnInk(ink);
    pedalInk(m, ink);
    aboveRow_.collect(staff_, m, context_.at(m), ink, widthOf(Glyph::NoteheadBlack) / 2);
    lyrics_.collect(m, ink, widthOf(Glyph::NoteheadBlack) / 2);
}

void StandardWriter::draw(std::span<const ColumnPosition> positions, double start, double barline) {
    drawMeasure(positions, start, barline);
    aboveRow_.draw(positions, widthOf(Glyph::NoteheadBlack) / 2, start, measureIndex_);
    lyrics_.draw(positions, widthOf(Glyph::NoteheadBlack) / 2);
    strikeDynamics();
    dynamics_.hairpins(staff_.measure(measureIndex_), measureIndex_, positions, barline);
    octaveLines(positions);
    pedalLines(positions, barline);
}

} // namespace

std::unique_ptr<StaffWriter> makeStandardWriter(const core::Song& song, std::size_t track,
                                                std::size_t staff, const EngravingFont& font,
                                                bool techniques, const SymbolDrawings& drawings) {
    const core::Track& part = song.track(track);
    return std::make_unique<StandardWriter>(song, part, part.staff(staff), staff > 0, font,
                                            techniques, drawings);
}

} // namespace ghostnote::notation::detail
