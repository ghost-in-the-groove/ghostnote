// SPDX-License-Identifier: AGPL-3.0-or-later
// Whether a song is well formed (ADR-0399). One walk over the song that stops
// at the first broken invariant; a measure shared by several staves or
// measures (ADR-0051) is checked once while it stays among the recent ones.
#include <ghostnote/core/midi.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/mix_parameter_facts.hpp>
#include <ghostnote/core/names.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/utf8.hpp>
#include <ghostnote/core/well_formed.hpp>

#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_set>
#include <utility>
#include <vector>

namespace ghostnote::core {

namespace {

static_assert(std::to_underlying(HarmonicKind::None) == 0);
static_assert(std::to_underlying(SlideIn::None) == 0);
static_assert(std::to_underlying(SlideOut::None) == 0);
static_assert(std::to_underlying(Vibrato::None) == 0);
static_assert(std::to_underlying(Accent::None) == 0);
static_assert(std::to_underlying(Ornament::None) == 0);
static_assert(std::to_underlying(Finger::None) == 0);
static_assert(std::to_underlying(PickStroke::None) == 0);
static_assert(std::to_underlying(Strum::None) == 0);
static_assert(std::to_underlying(BassTechnique::None) == 0);
static_assert(std::to_underlying(Hairpin::None) == 0);
static_assert(std::to_underlying(Fermata::None) == 0);
static_assert(std::to_underlying(Ottava::None) == 0);
static_assert(std::to_underlying(Pedal::None) == 0);
static_assert(std::to_underlying(Breath::None) == 0);
static_assert(std::to_underlying(Wah::None) == 0);
static_assert(std::to_underlying(Sticking::None) == 0);
static_assert(std::to_underlying(StrumStyle::Brush) == 0);
static_assert(std::to_underlying(Fade::None) == 0);
static_assert(std::to_underlying(Stress::None) == 0);
static_assert(std::to_underlying(PickScrape::None) == 0);
static_assert(std::to_underlying(Pizzicato::None) == 0);
static_assert(std::to_underlying(VelocityMode::Dynamic) == 0);
static_assert(sizeof(NoteTiming) == sizeof(std::uint32_t));

/// The first broken invariant found, as malformation() gives it; thrown to
/// leave the walk at once, never out of this file.
class Malformed : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

struct Context {
    std::string_view scope{};
    std::size_t track = 0;   // 1-based when non-zero
    std::size_t staff = 0;   // 1-based when non-zero
    std::size_t measure = 0; // 1-based when non-zero
    const ChordSymbol* chord = nullptr;
    const std::string* text = nullptr;
    const std::vector<Syllable>* lyrics = nullptr;
};

[[nodiscard]] constexpr bool inClosedRange(int value, int lo, int hi) noexcept {
    return static_cast<unsigned>(value) - static_cast<unsigned>(lo) <=
           static_cast<unsigned>(hi - lo);
}

template <typename Enum>
    requires std::is_enum_v<Enum>
[[nodiscard]] constexpr bool validEnum(Enum value, Enum last) noexcept {
    return static_cast<unsigned>(std::to_underlying(value)) <=
           static_cast<unsigned>(std::to_underlying(last));
}

[[noreturn]] void failAt(std::string_view scope, std::size_t track, std::size_t staff,
                         std::size_t measure, std::string_view message) {
    std::string where;
    const auto append = [&](std::string_view part) {
        if (!where.empty()) {
            where += ' ';
        }
        where += part;
    };
    if (track > 0) {
        append(std::format("track {}", track));
    }
    if (staff > 0) {
        append(std::format("staff {}", staff));
    }
    if (measure > 0) {
        append(std::format("measure {}", measure));
    }
    if (!scope.empty()) {
        append(scope);
    }
    throw Malformed(where.empty() ? std::string(message) : std::format("{} {}", where, message));
}

[[noreturn]] void failMsg(const Context& ctx, std::string_view message) {
    failAt(ctx.scope, ctx.track, ctx.staff, ctx.measure, message);
}

[[noreturn]] void failOffset(const Context& ctx, const Fraction& offset, const Fraction& limit) {
    if (offset < Fraction(0) || offset >= limit) {
        failMsg(ctx,
                std::format("offset {} is outside [0, {})", offset.toString(), limit.toString()));
    }
    failMsg(ctx, std::format("offset denominator {} exceeds {}", offset.denominator(),
                             kMaxOffsetDenominator));
}

[[noreturn]] void failLimit(const Context& ctx, std::size_t count, std::string_view what,
                            std::size_t limit) {
    failMsg(ctx, std::format("{} {} exceeds limit of {}", count, what, limit));
}

inline void checkCount(const Context& ctx, std::size_t count, std::string_view what,
                       std::size_t limit) {
    if (count > limit) {
        failLimit(ctx, count, what, limit);
    }
}

[[noreturn]] void failDuration(const Context& ctx, const Duration& duration) {
    if (!validEnum(duration.value(), NoteValue::HundredTwentyEighth)) {
        failMsg(ctx, "has an unknown enum value");
    }
    if (!inClosedRange(duration.dots(), 0, Duration::kMaxDots)) {
        failMsg(ctx, std::format("has {} dots", duration.dots()));
    }
    failMsg(ctx, "has an out-of-range tuplet");
}

[[noreturn]] void failTempo(const Context& ctx, const Tempo& tempo) {
    failMsg(ctx,
            std::format("bpm {} is outside {}..{}", tempo.bpm(), Tempo::kMinBpm, Tempo::kMaxBpm));
}

[[noreturn]] void failLayoutCount(const Context& ctx, std::size_t count, std::size_t measures) {
    failMsg(ctx, std::format("has {} layouts for {} measures", count, measures));
}

[[noreturn]] void failLayoutSpacing(const Context& ctx, std::size_t measure, int spacing) {
    failAt(ctx.scope, ctx.track, 0, measure,
           std::format("spacing {} is outside {}..{}", spacing, MeasureLayout::kMinSpacing,
                       MeasureLayout::kMaxSpacing));
}

[[noreturn]] void failBendCount(const Context& ctx, std::size_t count) {
    failMsg(ctx, std::format("has {} bend points", count));
}

[[noreturn]] void failBendCents(const Context& ctx, int cents) {
    failMsg(ctx, std::format("has bend cents {} out of range", cents));
}

[[noreturn]] void failPosition(const Context& ctx, const FretPosition& pos, int strings) {
    if (!inClosedRange(pos.string, 1, strings)) {
        failMsg(ctx,
                std::format("uses string {} when the staff allows 1..{}", pos.string, strings));
    }
    failMsg(ctx, std::format("uses fret {} outside 0..{}", pos.fret, Tuning::kMaxFret));
}

[[noreturn]] void failNoteEffects(const Context& ctx, const NoteEffects& fx) {
    if (!inClosedRange(fx.harmonic.fretTenths, 0, Tuning::kMaxFret * 10)) {
        failMsg(ctx, std::format("harmonic fret tenths {} out of range", fx.harmonic.fretTenths));
    }
    if (!Trill::inRange(fx.trill.semitones)) {
        failMsg(ctx, std::format("trill semitones {} out of range", fx.trill.semitones));
    }
    if (!validEnum(fx.velocity.mode, VelocityMode::Value)) {
        failMsg(ctx, "has an unknown enum value");
    }
    if (!fx.velocity.isValid()) {
        failMsg(ctx, std::format("note velocity ({}, {}) out of range", nameOf(fx.velocity.mode),
                                 fx.velocity.value));
    }
    if (!fx.timing.isValid()) {
        failMsg(ctx, std::format("note timing ({}, {}) out of range", fx.timing.startOffset,
                                 fx.timing.playedLength));
    }
    failMsg(ctx, "has an unknown enum value");
}

[[noreturn]] void failRoom(const Context& ctx, int room) {
    failMsg(ctx, std::format("room {} is out of range", room));
}

[[noreturn]] void failChordDiagram(const Context& ctx, const ChordDiagram& grid) {
    if (!inClosedRange(grid.firstFret, 1, Tuning::kMaxFret)) {
        failMsg(ctx, std::format("chord firstFret {} out of range", grid.firstFret));
    }
    if (grid.frets.empty() || grid.frets.size() > static_cast<std::size_t>(Tuning::kMaxStrings)) {
        failMsg(ctx, std::format("chord diagram has {} strings", grid.frets.size()));
    }
    for (const std::int8_t fret : grid.frets) {
        if (!inClosedRange(fret, ChordDiagram::kMuted, Tuning::kMaxFret)) {
            failMsg(ctx, std::format("chord fret {} out of range", fret));
        }
    }
    failMsg(ctx, "invalid chord diagram");
}

[[noreturn]] void failMixMeasure(const Context& ctx, std::size_t measure, std::size_t count) {
    failMsg(ctx, std::format("mix change measure {} past {}", measure + 1, count));
}

[[noreturn]] void failMixValue(const Context& ctx, MixParameter param, double value) {
    const MixParameterFacts& row = mixParameterFacts(param);
    if (!row.accepts(value)) {
        failMsg(ctx,
                std::format("mix {} {} outside {}..{}", nameOf(param), value, row.low, row.high));
    }
    failMsg(ctx, std::format("invalid {} mix change", nameOf(param)));
}

[[noreturn]] void failTimeSignature(const Context& ctx, int num, int den) {
    failMsg(ctx, std::format("invalid time signature {}/{}", num, den));
}

[[noreturn]] void failRepeatTimes(const Context& ctx, int repeatTimes) {
    failMsg(ctx, std::format("invalid repeatTimes {}", repeatTimes));
}

[[noreturn]] void failLoopRange(const Context& ctx, std::string_view name, std::size_t first,
                                std::size_t last) {
    failMsg(ctx, std::format("\"{}\" measure range {}..{} out of bounds", name, first, last));
}

[[noreturn]] void failDuplicateLoop(const Context& ctx, std::string_view name) {
    failMsg(ctx, std::format("duplicate name \"{}\"", name));
}

[[noreturn]] void failTrackHeader(const Context& ctx, const Track& track) {
    const Instrument& inst = track.instrument();
    if (!isMidi(inst.midiProgram)) {
        failMsg(ctx, std::format("invalid MIDI program {}", inst.midiProgram));
    }
    if (!inClosedRange(inst.writtenOffset, -kMidiMax, kMidiMax)) {
        failMsg(ctx, std::format("writtenOffset {} out of range", inst.writtenOffset));
    }
    for (const MixParameter parameter : {MixParameter::Volume, MixParameter::Pan}) {
        const MixParameterFacts& row = mixParameterFacts(parameter);
        const double value = track.mix().*row.inMix;
        if (!row.accepts(value)) {
            failMsg(ctx, std::format("{} {} outside {}..{}", nameOf(parameter), value, row.low,
                                     row.high));
        }
    }
    failMsg(ctx, "invalid track mix");
}

[[noreturn]] void failStaffHeader(const Context& ctx, const Staff& staff, std::size_t measures) {
    if (!inClosedRange(staff.capo(), 0, Tuning::kMaxFret)) {
        failMsg(ctx, std::format("capo {} out of range", staff.capo()));
    }
    if (staff.measureCount() != measures) {
        failMsg(ctx, std::format("has {} measures for {}", staff.measureCount(), measures));
    }
    failMsg(ctx, "invalid tuning string count");
}

[[noreturn]] void failMeasureTuning(const Context& ctx, int got, int expected) {
    failMsg(ctx, std::format("retunes to {} strings when staff has {}", got, expected));
}

inline void checkUtf8(const Context& ctx, std::string_view text) {
    if (!isValidUtf8(text)) {
        failMsg(ctx, "is not valid UTF-8");
    }
}

inline void checkDuration(const Context& ctx, const Duration& duration) {
    const Tuplet tuplet = duration.tuplet();
    const unsigned bad =
        static_cast<unsigned>(!validEnum(duration.value(), NoteValue::HundredTwentyEighth)) |
        static_cast<unsigned>(!inClosedRange(duration.dots(), 0, Duration::kMaxDots)) |
        static_cast<unsigned>(!inClosedRange(tuplet.actual(), 1, Tuplet::kMaxCount)) |
        static_cast<unsigned>(!inClosedRange(tuplet.normal(), 1, Tuplet::kMaxCount));
    if (bad != 0U) {
        failDuration(ctx, duration);
    }
}

void checkTempo(const Context& ctx, const Tempo& tempo) {
    if (!Tempo::inRange(tempo.bpm())) {
        failTempo(ctx, tempo);
    }
    checkDuration(ctx, tempo.beatUnit());
}

void checkLayouts(const Context& ctx, const MeasureLayouts& layouts, std::size_t measureCount) {
    if (!layouts) {
        return;
    }
    if (layouts->size() != measureCount) {
        failLayoutCount(ctx, layouts->size(), measureCount);
    }
    for (std::size_t m = 0; m < layouts->size(); ++m) {
        const MeasureLayout& layout = (*layouts)[m];
        if (!validEnum(layout.breakBefore, Break::Keep)) {
            failMsg(ctx, "has an unknown enum value");
        }
        if (!inClosedRange(layout.spacing, MeasureLayout::kMinSpacing,
                           MeasureLayout::kMaxSpacing)) {
            failLayoutSpacing(ctx, m + 1, layout.spacing);
        }
    }
}

void checkBendCurve(const Context& ctx, const BendCurve& curve) {
    const auto& points = curve.points();
    if (points.size() > BendCurve::kMaxPoints) {
        failBendCount(ctx, points.size());
    }
    int previous = -1;
    for (const BendPoint& point : points) {
        if (point.position < 0 || point.position > 100 || point.position <= previous) {
            failMsg(ctx, "has non-increasing bend positions");
        }
        if (!inClosedRange(point.cents, -BendCurve::kMaxCents, BendCurve::kMaxCents)) {
            failBendCents(ctx, point.cents);
        }
        previous = point.position;
    }
}

void checkNonDefaultNoteEffects(const Context& ctx, const NoteEffects& fx) {
    const unsigned bad =
        static_cast<unsigned>(!inClosedRange(fx.harmonic.fretTenths, 0, Tuning::kMaxFret * 10)) |
        static_cast<unsigned>(!Trill::inRange(fx.trill.semitones)) |
        static_cast<unsigned>(!validEnum(fx.harmonic.kind, HarmonicKind::Semi)) |
        static_cast<unsigned>(!validEnum(fx.trill.speed, NoteValue::HundredTwentyEighth)) |
        static_cast<unsigned>(!validEnum(fx.slideIn, SlideIn::FromAbove)) |
        static_cast<unsigned>(!validEnum(fx.slideOut, SlideOut::Upwards)) |
        static_cast<unsigned>(!validEnum(fx.vibrato, Vibrato::Wide)) |
        static_cast<unsigned>(!validEnum(fx.accent, Accent::Marcato)) |
        static_cast<unsigned>(!validEnum(fx.ornament, Ornament::InvertedTurn)) |
        static_cast<unsigned>(!validEnum(fx.fingering, Finger::Little)) |
        static_cast<unsigned>(!validEnum(fx.pluck, Finger::Little)) |
        static_cast<unsigned>(!validEnum(fx.sticking, Sticking::Left)) |
        static_cast<unsigned>(!validEnum(fx.dynamic, Dynamic::FFF)) |
        static_cast<unsigned>(!fx.velocity.isValid()) | static_cast<unsigned>(!fx.timing.isValid());
    if (bad != 0U) {
        failNoteEffects(ctx, fx);
    }
}

void checkNonDefaultBeatEffects(const Context& ctx, const BeatEffects& fx) {
    const unsigned bad =
        static_cast<unsigned>(!validEnum(fx.pickStroke, PickStroke::Up)) |
        static_cast<unsigned>(!validEnum(fx.strum, Strum::Up)) |
        static_cast<unsigned>(fx.tremoloPicking &&
                              !validEnum(*fx.tremoloPicking, NoteValue::HundredTwentyEighth)) |
        static_cast<unsigned>(!validEnum(fx.bassTechnique, BassTechnique::LeftTap)) |
        static_cast<unsigned>(!validEnum(fx.hairpin, Hairpin::Diminuendo)) |
        static_cast<unsigned>(!validEnum(fx.fermata, Fermata::Long)) |
        static_cast<unsigned>(!validEnum(fx.ottava, Ottava::QuindicesimaBassa)) |
        static_cast<unsigned>(!validEnum(fx.pedal, Pedal::Change)) |
        static_cast<unsigned>(!validEnum(fx.breath, Breath::Caesura)) |
        static_cast<unsigned>(!validEnum(fx.wah, Wah::Closed)) |
        static_cast<unsigned>(!fx.strumTiming.isValid()) |
        static_cast<unsigned>(!validEnum(fx.strumStyle, StrumStyle::Rasgueado)) |
        static_cast<unsigned>(!validEnum(fx.fade, Fade::Swell)) |
        static_cast<unsigned>(!validEnum(fx.stress, Stress::Fortepiano)) |
        static_cast<unsigned>(!validEnum(fx.pickScrape, PickScrape::Up)) |
        static_cast<unsigned>(!validEnum(fx.pizzicato, Pizzicato::Arco)) |
        static_cast<unsigned>(!validEnum(fx.barVibrato, Vibrato::Wide));
    if (bad != 0U) {
        failMsg(ctx, "has an unknown enum value");
    }
}

inline void checkNote(const Context& ctx, const Note& note, int strings) {
    const unsigned badPitch = static_cast<unsigned>(!validEnum(note.pitch.step(), Step::B)) |
                              static_cast<unsigned>(!inClosedRange(
                                  note.pitch.alter(), Pitch::kMinAlter, Pitch::kMaxAlter));
    if (badPitch != 0U || !inClosedRange(note.pitch.midiNumber(), 0, kMidiMax)) {
        failMsg(ctx, "has a pitch outside MIDI 0..127");
    }
    if (note.position) {
        if ((static_cast<unsigned>(!inClosedRange(note.position->string, 1, strings)) |
             static_cast<unsigned>(!inClosedRange(note.position->fret, 0, Tuning::kMaxFret))) !=
            0U) {
            failPosition(ctx, *note.position, strings);
        }
    }
    const NoteEffects& fx = note.effects;
    if (!fx.bend.points().empty()) {
        checkBendCurve(ctx, fx.bend);
    }
    // NoteEffects defaults are 0 except Dynamic::MF and Trill speed ThirtySecond;
    // XOR folds those two defaults to 0 so all default effects validate in one branch.
    const unsigned nonDefault =
        static_cast<unsigned>(fx.harmonic.fretTenths) | static_cast<unsigned>(fx.trill.semitones) |
        static_cast<unsigned>(std::to_underlying(fx.harmonic.kind)) |
        static_cast<unsigned>(std::to_underlying(fx.slideIn)) |
        static_cast<unsigned>(std::to_underlying(fx.slideOut)) |
        static_cast<unsigned>(std::to_underlying(fx.vibrato)) |
        static_cast<unsigned>(std::to_underlying(fx.accent)) |
        static_cast<unsigned>(std::to_underlying(fx.ornament)) |
        static_cast<unsigned>(std::to_underlying(fx.fingering)) |
        static_cast<unsigned>(std::to_underlying(fx.pluck)) |
        static_cast<unsigned>(std::to_underlying(fx.sticking)) |
        static_cast<unsigned>(std::to_underlying(fx.trill.speed) ^
                              std::to_underlying(NoteValue::ThirtySecond)) |
        static_cast<unsigned>(std::to_underlying(fx.dynamic) ^ std::to_underlying(Dynamic::MF)) |
        static_cast<unsigned>(std::to_underlying(fx.velocity.mode)) |
        static_cast<unsigned>(fx.velocity.value) | std::bit_cast<std::uint32_t>(fx.timing);
    if (nonDefault != 0U) {
        checkNonDefaultNoteEffects(ctx, fx);
    }
}

void checkChord(const Context& ctx, const ChordSymbol& symbol) {
    if (!symbol.name.empty()) {
        checkUtf8(ctx, symbol.name);
    }
    if (symbol.diagram) {
        const ChordDiagram& grid = *symbol.diagram;
        if (!inClosedRange(grid.firstFret, 1, Tuning::kMaxFret) || grid.frets.empty() ||
            grid.frets.size() > static_cast<std::size_t>(Tuning::kMaxStrings)) {
            failChordDiagram(ctx, grid);
        }
        for (const std::int8_t fret : grid.frets) {
            if (!inClosedRange(fret, ChordDiagram::kMuted, Tuning::kMaxFret)) {
                failChordDiagram(ctx, grid);
            }
        }
    }
}

inline void checkBeat(Context& ctx, const Beat& beat, int strings) {
    checkDuration(ctx, beat.duration);
    if (!Beat::roomInRange(beat.room)) {
        failRoom(ctx, beat.room);
    }
    if (beat.chord && beat.chord.operator->() != ctx.chord) {
        checkChord(ctx, *beat.chord);
        ctx.chord = beat.chord.operator->();
    }
    if (beat.text && beat.text.operator->() != ctx.text) {
        checkUtf8(ctx, *beat.text);
        ctx.text = beat.text.operator->();
    }
    if (beat.lyrics && beat.lyrics.operator->() != ctx.lyrics) {
        for (const Syllable& syllable : *beat.lyrics) {
            if (!syllable.text.empty()) {
                checkUtf8(ctx, syllable.text);
            }
        }
        ctx.lyrics = beat.lyrics.operator->();
    }
    checkCount(ctx, beat.notes.size(), "notes per beat", kMaxBeatNotes);
    if (!beat.graces.empty()) {
        checkCount(ctx, beat.graces.size(), "grace notes per beat", kMaxBeatGraces);
        for (const Grace& grace : beat.graces) {
            checkCount(ctx, grace.notes.size(), "notes per beat", kMaxBeatNotes);
            checkDuration(ctx, grace.duration);
            for (const Note& note : grace.notes) {
                checkNote(ctx, note, strings);
            }
        }
    }
    for (const Note& note : beat.notes) {
        checkNote(ctx, note, strings);
    }
    const BeatEffects& fx = beat.effects;
    if (!fx.whammyBar.points().empty()) {
        checkBendCurve(ctx, fx.whammyBar);
    }
    const unsigned nonDefault = static_cast<unsigned>(std::to_underlying(fx.pickStroke)) |
                                static_cast<unsigned>(std::to_underlying(fx.strum)) |
                                static_cast<unsigned>(fx.tremoloPicking.has_value()) |
                                static_cast<unsigned>(std::to_underlying(fx.bassTechnique)) |
                                static_cast<unsigned>(std::to_underlying(fx.hairpin)) |
                                static_cast<unsigned>(std::to_underlying(fx.fermata)) |
                                static_cast<unsigned>(std::to_underlying(fx.ottava)) |
                                static_cast<unsigned>(std::to_underlying(fx.pedal)) |
                                static_cast<unsigned>(std::to_underlying(fx.breath)) |
                                static_cast<unsigned>(std::to_underlying(fx.wah)) |
                                static_cast<unsigned>(fx.strumTiming != StrumTiming{}) |
                                static_cast<unsigned>(std::to_underlying(fx.strumStyle)) |
                                static_cast<unsigned>(std::to_underlying(fx.fade)) |
                                static_cast<unsigned>(std::to_underlying(fx.stress)) |
                                static_cast<unsigned>(std::to_underlying(fx.pickScrape)) |
                                static_cast<unsigned>(std::to_underlying(fx.pizzicato)) |
                                static_cast<unsigned>(std::to_underlying(fx.barVibrato));
    if (nonDefault != 0U) {
        checkNonDefaultBeatEffects(ctx, fx);
    }
}

void checkMixChanges(const Context& ctx, const Track& track, const Song& song) {
    const auto& changes = track.mixChanges();
    if (changes.empty()) {
        return;
    }
    std::size_t cachedMeasure = SIZE_MAX;
    Fraction cachedLength;
    for (std::size_t i = 0; i < changes.size(); ++i) {
        const MixChange& change = changes[i];
        if (!validEnum(change.parameter, MixParameter::DelaySend)) {
            failMsg(ctx, "has an unknown enum value");
        }
        if (change.measure >= song.measureCount()) {
            failMixMeasure(ctx, change.measure, song.measureCount());
        }
        if (change.measure != cachedMeasure) {
            cachedMeasure = change.measure;
            cachedLength = song.measureHeader(change.measure).timeSignature.measureLength();
        }
        if (change.offset < Fraction(0) || change.offset >= cachedLength ||
            change.offset.denominator() > kMaxOffsetDenominator) {
            failOffset(ctx, change.offset, cachedLength);
        }
        const MixParameterFacts& row = mixParameterFacts(change.parameter);
        if (!row.accepts(change.value) || (change.gradual && !row.mayBeGradual) ||
            (row.role == MixRole::Sound && track.instrument().kind == InstrumentKind::Percussion)) {
            failMixValue(ctx, change.parameter, change.value);
        }
        if (i > 0 && !mixChangeBefore(changes[i - 1], change)) {
            failMsg(ctx, "mix changes are out of order or duplicated");
        }
    }
}

void checkHeaders(Context& ctx, const Song& song) {
    int cachedNum = 0;
    int cachedDen = 0;
    Fraction cachedLength;
    ctx.track = 0;
    ctx.staff = 0;
    for (std::size_t m = 0; m < song.measureCount(); ++m) {
        ctx.measure = m + 1;
        const MeasureHeader& header = song.measureHeader(m);
        const int num = header.timeSignature.numerator();
        const int den = header.timeSignature.denominator();
        if (!inClosedRange(num, 1, TimeSignature::kMaxNumerator) || !inClosedRange(den, 1, 64) ||
            (den & (den - 1)) != 0) {
            failTimeSignature(ctx, num, den);
        }
        if (!inClosedRange(header.keySignature.fifths(), -KeySignature::kMaxFifths,
                           KeySignature::kMaxFifths)) {
            failMsg(ctx, "invalid key signature");
        }
        if (!header.tempoChanges.empty()) {
            if (num != cachedNum || den != cachedDen) {
                cachedNum = num;
                cachedDen = den;
                cachedLength = header.timeSignature.measureLength();
            }
            for (std::size_t i = 0; i < header.tempoChanges.size(); ++i) {
                const TempoChange& change = header.tempoChanges[i];
                if (change.offset < Fraction(0) || change.offset >= cachedLength ||
                    change.offset.denominator() > kMaxOffsetDenominator) {
                    failOffset(ctx, change.offset, cachedLength);
                }
                checkTempo(ctx, change.tempo);
                if (i > 0 && !(header.tempoChanges[i - 1].offset < change.offset)) {
                    failMsg(ctx, "tempo changes are not strictly ascending");
                }
            }
        }
        if (header.repeatTimes != 0 && header.repeatTimes < 2) {
            failRepeatTimes(ctx, header.repeatTimes);
        }
        const unsigned badEnums =
            static_cast<unsigned>(!validEnum(header.tripletFeel, TripletFeel::ScottishSixteenth)) |
            static_cast<unsigned>(!validEnum(header.jump, JumpTo::SegnoSegno)) |
            static_cast<unsigned>(!validEnum(header.jumpThen, JumpThen::DoubleCoda));
        if (badEnums != 0U) {
            failMsg(ctx, "has an unknown enum value");
        }
        if (!header.section.empty()) {
            checkUtf8(ctx, header.section);
        }
    }
    ctx.measure = 0;
}

void checkLoops(Context& ctx, const Song& song) {
    const auto& loops = song.loops();
    if (loops.empty()) {
        return;
    }
    ctx.scope = "loop";
    for (std::size_t i = 0; i < loops.size(); ++i) {
        const NamedLoop& loop = loops[i];
        if (loop.name.empty()) {
            failMsg(ctx, "name must not be empty");
        }
        checkUtf8(ctx, loop.name);
        if (loop.first > loop.last || loop.last >= song.measureCount()) {
            failLoopRange(ctx, loop.name, loop.first, loop.last);
        }
        if (loops.size() <= 8) {
            for (std::size_t j = 0; j < i; ++j) {
                if (loops[j].name == loop.name) {
                    failDuplicateLoop(ctx, loop.name);
                }
            }
        }
    }
    if (loops.size() > 8) {
        std::unordered_set<std::string_view> names;
        names.reserve(loops.size());
        for (const NamedLoop& loop : loops) {
            if (!names.insert(loop.name).second) {
                failDuplicateLoop(ctx, loop.name);
            }
        }
    }
    ctx.scope = {};
}

void checkRecording(Context& ctx, const Song& song) {
    const auto& recording = song.recording();
    if (!recording) {
        return;
    }
    ctx.scope = "recording";
    checkUtf8(ctx, recording->path);
    try {
        checkRecordingAttachment(*recording, song.measureCount());
    } catch (const std::invalid_argument& error) {
        failMsg(ctx, error.what());
    }
    ctx.scope = {};
}

// A chain of effects as a song may hold it (ADR-0340), its effects' changes
// in the song's measures (ADR-0342).
void checkChain(const Context& ctx, std::span<const Effect> chain, const Song& song) {
    try {
        checkEffects(chain);
    } catch (const std::invalid_argument& error) {
        failMsg(ctx, error.what());
    }
    for (const Effect& effect : chain) {
        for (const EffectChange& change : effect.changes) {
            if (change.measure >= song.measureCount()) {
                failMsg(ctx, "has an effect change past the last measure");
            }
            const Fraction length =
                song.measureHeader(change.measure).timeSignature.measureLength();
            if (change.offset < Fraction(0) || change.offset >= length ||
                change.offset.denominator() > kMaxOffsetDenominator) {
                failOffset(ctx, change.offset, length);
            }
        }
    }
}

/// The beats and notes of one staff's measure, grace chords counted.
struct Tally {
    std::size_t beats = 0;
    std::size_t notes = 0;
};

void checkTracks(Context& ctx, const Song& song) {
    checkCount(ctx, song.trackCount(), "tracks", kMaxSongTracks);
    Tally total;
    std::size_t staves = 0;
    std::array<Tally, 8> recentTallies{};
    std::array<const Measure*, 8> recentMeasures{};
    std::size_t recentCount = 0;
    std::size_t recentNext = 0;
    int recentStrings = -1;
    bool recentHasTuning = false;

    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        const Track& track = song.track(t);
        ctx.track = t + 1;
        ctx.staff = 0;
        ctx.measure = 0;
        if (!track.name().empty()) {
            checkUtf8(ctx, track.name());
        }
        if (!track.shortName().empty()) {
            checkUtf8(ctx, track.shortName());
        }
        if (!track.icon().empty()) {
            checkUtf8(ctx, track.icon());
        }
        const Instrument& inst = track.instrument();
        if (!inst.name.empty()) {
            checkUtf8(ctx, inst.name);
        }
        if (!validEnum(inst.kind, InstrumentKind::Pitched)) {
            failMsg(ctx, "has an unknown enum value");
        }
        const bool badHeader = !isMidi(inst.midiProgram) ||
                               !inClosedRange(inst.writtenOffset, -kMidiMax, kMidiMax) ||
                               !mixAccepted(track.mix());
        if (badHeader) {
            failTrackHeader(ctx, track);
        }
        checkMixChanges(ctx, track, song);
        checkChain(ctx, track.effects(), song);
        try {
            checkRigs(track.rigs());
        } catch (const std::invalid_argument& error) {
            failMsg(ctx, error.what());
        }
        for (const Rig& rig : track.rigs()) {
            checkUtf8(ctx, rig.name);
            for (const RigMacro& macro : rig.macros) {
                checkUtf8(ctx, macro.name);
            }
            for (const RigSnapshot& snapshot : rig.snapshots) {
                checkUtf8(ctx, snapshot.name);
            }
            const auto inside = [&](const std::vector<EffectChange>& list) {
                for (const EffectChange& change : list) {
                    if (change.measure >= song.measureCount()) {
                        failMixMeasure(ctx, change.measure, song.measureCount());
                    }
                    const Fraction length =
                        song.measureHeader(change.measure).timeSignature.measureLength();
                    if (change.offset < Fraction(0) || change.offset >= length ||
                        change.offset.denominator() > kMaxOffsetDenominator) {
                        failOffset(ctx, change.offset, length);
                    }
                }
            };
            for (const RigBlock& block : rig.blocks) {
                inside(block.effect.changes);
            }
            for (const RigMacro& macro : rig.macros) {
                inside(macro.changes);
            }
        }
        // Its rig changes as Song::setRigChanges() takes them (ADR-0410).
        const std::vector<RigChange>& rigChanges = track.rigChanges();
        for (std::size_t i = 0; i < rigChanges.size(); ++i) {
            const RigChange& change = rigChanges[i];
            if (change.measure >= song.measureCount()) {
                failMixMeasure(ctx, change.measure, song.measureCount());
            }
            const Fraction length =
                song.measureHeader(change.measure).timeSignature.measureLength();
            if (change.offset < Fraction(0) || change.offset >= length ||
                change.offset.denominator() > kMaxOffsetDenominator) {
                failOffset(ctx, change.offset, length);
            }
            const Rig* named = findRig(track.rigs(), change.rig);
            if (named == nullptr ||
                (change.snapshot && (*change.snapshot >= kMaxSnapshots ||
                                     named->snapshot(*change.snapshot) == nullptr)) ||
                (i > 0 && !rigChangeBefore(rigChanges[i - 1], change))) {
                failMsg(ctx, std::format("has a rig change in measure {} that cannot be",
                                         change.measure + 1));
            }
        }
        try {
            checkSends(track.sends());
        } catch (const std::invalid_argument& error) {
            failMsg(ctx, error.what());
        }
        checkLayouts(ctx, track.measureLayouts(), song.measureCount());
        if (track.staffCount() == 0) {
            failMsg(ctx, "has no staves");
        }
        checkCount(ctx, track.staffCount(), "staves per track", kMaxTrackStaves);
        staves += track.staffCount();
        for (std::size_t s = 0; s < track.staffCount(); ++s) {
            const Staff& staff = track.staff(s);
            ctx.staff = s + 1;
            ctx.measure = 0;
            if (!validEnum(staff.clef(), Clef::Percussion)) {
                failMsg(ctx, "has an unknown enum value");
            }
            const bool hasTuning = staff.tuning().has_value();
            const bool badTuning =
                hasTuning && !inClosedRange(staff.tuning()->stringCount(), 1, Tuning::kMaxStrings);
            if (!inClosedRange(staff.capo(), 0, Tuning::kMaxFret) ||
                staff.measureCount() != song.measureCount() || badTuning) {
                failStaffHeader(ctx, staff, song.measureCount());
            }
            const int strings = hasTuning ? staff.tuning()->stringCount() : Tuning::kMaxStrings;
            if (strings != recentStrings || hasTuning != recentHasTuning) {
                recentCount = 0;
                recentNext = 0;
                recentStrings = strings;
                recentHasTuning = hasTuning;
            }
            for (std::size_t m = 0; m < staff.measureCount(); ++m) {
                const SharedValue<Measure>& shared = staff.sharedMeasure(m);
                const Measure& measure = shared.get();
                if (!measure.clef && !measure.tuning && measure.repeat == MeasureRepeat::None &&
                    measure.voices.empty()) {
                    continue;
                }
                const bool isSharedBlock = shared.isShared();
                const Measure* const ptr = &measure;
                if (isSharedBlock) {
                    bool cached = false;
                    for (std::size_t r = 0; r < recentCount; ++r) {
                        if (recentMeasures[r] == ptr) {
                            total.beats += recentTallies[r].beats;
                            total.notes += recentTallies[r].notes;
                            cached = true;
                            break;
                        }
                    }
                    if (cached) {
                        continue;
                    }
                }
                ctx.measure = m + 1;
                if ((measure.clef && !validEnum(*measure.clef, Clef::Percussion)) ||
                    !validEnum(measure.repeat, MeasureRepeat::TwoSecond)) {
                    failMsg(ctx, "has an unknown enum value");
                }
                if (measure.tuning) {
                    if (!hasTuning) {
                        failMsg(ctx, "sets a tuning on a staff without strings");
                    }
                    if (measure.tuning->stringCount() != strings) {
                        failMeasureTuning(ctx, measure.tuning->stringCount(), strings);
                    }
                }
                Tally tally;
                for (const Voice& voice : measure.voices) {
                    if (!voice.beats.empty()) {
                        checkCount(ctx, voice.beats.size(), "beats per voice", kMaxVoiceBeats);
                        for (const Beat& beat : voice.beats) {
                            checkBeat(ctx, beat, strings);
                            tally.beats += 1 + beat.graces.size();
                            tally.notes += beat.notes.size();
                            for (const Grace& grace : beat.graces) {
                                tally.notes += grace.notes.size();
                            }
                        }
                    }
                }
                total.beats += tally.beats;
                total.notes += tally.notes;
                if (isSharedBlock) {
                    recentTallies[recentNext] = tally;
                    recentMeasures[recentNext] = ptr;
                    recentNext = (recentNext + 1) % recentMeasures.size();
                    if (recentCount < recentMeasures.size()) {
                        ++recentCount;
                    }
                }
            }
        }
    }
    ctx.track = 0;
    ctx.staff = 0;
    ctx.measure = 0;
    checkCount(ctx, staves * song.measureCount(), "measure slots (tracks * staves * measures)",
               kMaxSongMeasureSlots);
    checkCount(ctx, total.beats, "total beats", kMaxSongBeats);
    checkCount(ctx, total.notes, "total notes", kMaxSongNotes);
}

void checkSong(const Song& song) {
    Context ctx{};
    for (const Credit credit : enumValues<Credit>()) {
        const std::string& text = creditOf(song.info(), credit);
        if (!text.empty()) {
            ctx.scope = nameOf(credit);
            checkUtf8(ctx, text);
        }
    }
    ctx.scope = "startTempo";
    checkTempo(ctx, song.startTempo());
    ctx.scope = "layoutSettings";
    try {
        checkLayoutSettings(song.layoutSettings());
    } catch (const std::invalid_argument& error) {
        failMsg(ctx, error.what());
    }
    ctx.scope = "song layout";
    checkLayouts(ctx, song.measureLayouts(LayoutScope::song()), song.measureCount());
    ctx.scope = {};
    checkCount(ctx, song.measureCount(), "measures", kMaxFileMeasures);
    checkLoops(ctx, song);
    checkRecording(ctx, song);
    for (const Bus bus : enumValues<Bus>()) {
        ctx.scope = nameOf(bus);
        checkChain(ctx, song.effects(ChainPlace::ofBus(bus)), song);
    }
    ctx.scope = {};
    checkHeaders(ctx, song);
    checkTracks(ctx, song);
}

} // namespace

namespace {

std::size_t staffTotal(const Song& song) noexcept {
    std::size_t staves = 0;
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        staves += song.track(t).staffCount();
    }
    return staves;
}

} // namespace

bool hasRoomForMeasures(const Song& song, std::size_t added) noexcept {
    const std::size_t measures = song.measureCount();
    if (measures > kMaxFileMeasures || added > kMaxFileMeasures - measures) {
        return false;
    }
    const std::size_t staves = staffTotal(song);
    return staves == 0 || measures + added <= kMaxSongMeasureSlots / staves;
}

bool hasRoomForTrack(const Song& song, std::size_t staves) noexcept {
    const std::size_t measures = song.measureCount();
    return song.trackCount() < kMaxSongTracks &&
           (measures == 0 || staffTotal(song) + staves <= kMaxSongMeasureSlots / measures);
}

std::optional<std::string> malformation(const Song& song) {
    try {
        checkSong(song);
    } catch (const Malformed& found) {
        return std::string(found.what());
    }
    return std::nullopt;
}

} // namespace ghostnote::core
