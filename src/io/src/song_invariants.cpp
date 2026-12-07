// SPDX-License-Identifier: AGPL-3.0-or-later
#include "song_invariants.hpp"

#include <ghostnote/core/midi.hpp>
#include <ghostnote/core/names.hpp>
#include <ghostnote/io/open.hpp>

#include "utf8.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_set>
#include <utility>
#include <vector>

namespace ghostnote::io::detail {

namespace {

using namespace core;

struct Location {
    std::string_view scope{};
    std::size_t track = 0;   // 1-based when non-zero
    std::size_t staff = 0;   // 1-based when non-zero
    std::size_t measure = 0; // 1-based when non-zero
};

struct BeatCache {
    const ChordSymbol* chord = nullptr;
    const std::string* text = nullptr;
    const std::vector<Syllable>* lyrics = nullptr;
};

template <typename Enum>
    requires std::is_enum_v<Enum>
[[nodiscard]] constexpr bool validEnum(Enum value, Enum last) noexcept {
    return static_cast<std::size_t>(std::to_underlying(value)) <=
           static_cast<std::size_t>(std::to_underlying(last));
}

[[noreturn]] void fail(std::string_view format, const Location& loc, std::string_view message) {
    std::string where;
    const auto append = [&](std::string_view part) {
        if (!where.empty()) {
            where += ' ';
        }
        where += part;
    };
    if (loc.track > 0) {
        append(std::format("track {}", loc.track));
    }
    if (loc.staff > 0) {
        append(std::format("staff {}", loc.staff));
    }
    if (loc.measure > 0) {
        append(std::format("measure {}", loc.measure));
    }
    if (!loc.scope.empty()) {
        append(loc.scope);
    }
    throw FormatError{
        where.empty() ? std::format("{}: invalid song invariant: {}", format, message)
                      : std::format("{}: invalid song invariant: {} {}", format, where, message)};
}

template <typename Enum>
    requires std::is_enum_v<Enum>
void checkEnum(std::string_view format, Enum value, Enum last, const Location& loc) {
    if (!validEnum(value, last)) {
        fail(format, loc, "has an unknown enum value");
    }
}

void checkUtf8(std::string_view format, std::string_view text, const Location& loc) {
    if (!isValidUtf8(text)) {
        fail(format, loc, "is not valid UTF-8");
    }
}

void checkOffset(std::string_view format, const Fraction& offset, const Fraction& limit,
                 const Location& loc) {
    if (offset < Fraction(0) || offset >= limit) {
        fail(format, loc,
             std::format("offset {} is outside [0, {})", offset.toString(), limit.toString()));
    }
    if (offset.denominator() > kMaxOffsetDenominator) {
        fail(format, loc,
             std::format("offset denominator {} exceeds {}", offset.denominator(),
                         kMaxOffsetDenominator));
    }
}

void checkDuration(std::string_view format, const Duration& duration, const Location& loc) {
    if (!validEnum(duration.value(), NoteValue::HundredTwentyEighth)) {
        fail(format, loc, "has an unknown enum value");
    }
    if (duration.dots() < 0 || duration.dots() > Duration::kMaxDots) {
        fail(format, loc, std::format("has {} dots", duration.dots()));
    }
    const Tuplet& tuplet = duration.tuplet();
    if (tuplet.actual() < 1 || tuplet.actual() > Tuplet::kMaxCount || tuplet.normal() < 1 ||
        tuplet.normal() > Tuplet::kMaxCount) {
        fail(format, loc, "has an out-of-range tuplet");
    }
}

void checkTempo(std::string_view format, const Tempo& tempo, const Location& loc) {
    if (!std::isfinite(tempo.bpm()) || tempo.bpm() < Tempo::kMinBpm ||
        tempo.bpm() > Tempo::kMaxBpm) {
        fail(format, loc,
             std::format("bpm {} is outside {}..{}", tempo.bpm(), Tempo::kMinBpm, Tempo::kMaxBpm));
    }
    checkDuration(format, tempo.beatUnit(), loc);
}

void checkLayouts(std::string_view format, const MeasureLayouts& layouts, std::size_t measureCount,
                  const Location& loc) {
    if (!layouts) {
        return;
    }
    if (layouts->size() != measureCount) {
        fail(format, loc,
             std::format("has {} layouts for {} measures", layouts->size(), measureCount));
    }
    for (std::size_t m = 0; m < layouts->size(); ++m) {
        const MeasureLayout& layout = (*layouts)[m];
        checkEnum(format, layout.breakBefore, Break::Keep, loc);
        if (layout.spacing < MeasureLayout::kMinSpacing ||
            layout.spacing > MeasureLayout::kMaxSpacing) {
            fail(format, Location{.scope = loc.scope, .track = loc.track, .measure = m + 1},
                 std::format("spacing {} is outside {}..{}", layout.spacing,
                             MeasureLayout::kMinSpacing, MeasureLayout::kMaxSpacing));
        }
    }
}

void checkBendCurve(std::string_view format, const BendCurve& curve, const Location& loc) {
    const auto& points = curve.points();
    if (points.size() > BendCurve::kMaxPoints) {
        fail(format, loc, std::format("has {} bend points", points.size()));
    }
    int previous = -1;
    for (const BendPoint& point : points) {
        if (point.position < 0 || point.position > 100 || point.position <= previous) {
            fail(format, loc, "has non-increasing bend positions");
        }
        if (point.cents < -BendCurve::kMaxCents || point.cents > BendCurve::kMaxCents) {
            fail(format, loc, std::format("has bend cents {} out of range", point.cents));
        }
        previous = point.position;
    }
}

void checkNote(std::string_view format, const Note& note, int strings, const Location& loc) {
    if (note.pitch.alter() < Pitch::kMinAlter || note.pitch.alter() > Pitch::kMaxAlter ||
        !isMidi(note.pitch.midiNumber())) {
        fail(format, loc, "has a pitch outside MIDI 0..127");
    }
    if (note.position) {
        if (note.position->string < 1 || note.position->string > strings) {
            fail(format, loc,
                 std::format("uses string {} when the staff allows 1..{}", note.position->string,
                             strings));
        }
        if (note.position->fret < 0 || note.position->fret > Tuning::kMaxFret) {
            fail(format, loc,
                 std::format("uses fret {} outside 0..{}", note.position->fret, Tuning::kMaxFret));
        }
    }
    const NoteEffects& fx = note.effects;
    if (!fx.bend.points().empty()) {
        checkBendCurve(format, fx.bend, loc);
    }
    if (fx.harmonic.fretTenths < 0 || fx.harmonic.fretTenths > Tuning::kMaxFret * 10) {
        fail(format, loc,
             std::format("harmonic fret tenths {} out of range", fx.harmonic.fretTenths));
    }
    if (fx.trill.semitones < -Trill::kMaxSemitones || fx.trill.semitones > Trill::kMaxSemitones) {
        fail(format, loc, std::format("trill semitones {} out of range", fx.trill.semitones));
    }
    if (!validEnum(fx.harmonic.kind, HarmonicKind::Semi) ||
        !validEnum(fx.trill.speed, NoteValue::HundredTwentyEighth) ||
        !validEnum(fx.slideIn, SlideIn::FromAbove) || !validEnum(fx.slideOut, SlideOut::Upwards) ||
        !validEnum(fx.vibrato, Vibrato::Wide) || !validEnum(fx.accent, Accent::Marcato) ||
        !validEnum(fx.ornament, Ornament::InvertedTurn) ||
        !validEnum(fx.fingering, Finger::Little) || !validEnum(fx.pluck, Finger::Little) ||
        !validEnum(fx.dynamic, Dynamic::FFF)) {
        fail(format, loc, "has an unknown enum value");
    }
}

void checkChord(std::string_view format, const ChordSymbol& symbol, const Location& loc) {
    checkUtf8(format, symbol.name, loc);
    if (symbol.diagram) {
        const ChordDiagram& grid = *symbol.diagram;
        if (grid.firstFret < 1 || grid.firstFret > Tuning::kMaxFret) {
            fail(format, loc, std::format("chord firstFret {} out of range", grid.firstFret));
        }
        if (grid.frets.empty() ||
            grid.frets.size() > static_cast<std::size_t>(Tuning::kMaxStrings)) {
            fail(format, loc, std::format("chord diagram has {} strings", grid.frets.size()));
        }
        for (const std::int8_t fret : grid.frets) {
            if (fret < ChordDiagram::kMuted || fret > Tuning::kMaxFret) {
                fail(format, loc, std::format("chord fret {} out of range", fret));
            }
        }
    }
}

void checkBeat(std::string_view format, const Beat& beat, int strings, const Location& loc,
               BeatCache& cache) {
    checkDuration(format, beat.duration, loc);
    if (beat.room < Beat::kMinRoom || beat.room > Beat::kMaxRoom) {
        fail(format, loc, std::format("room {} is out of range", beat.room));
    }
    if (beat.chord && beat.chord.operator->() != cache.chord) {
        checkChord(format, *beat.chord, loc);
        cache.chord = beat.chord.operator->();
    }
    if (beat.text && beat.text.operator->() != cache.text) {
        checkUtf8(format, *beat.text, loc);
        cache.text = beat.text.operator->();
    }
    if (beat.lyrics && beat.lyrics.operator->() != cache.lyrics) {
        for (const Syllable& syllable : *beat.lyrics) {
            checkUtf8(format, syllable.text, loc);
        }
        cache.lyrics = beat.lyrics.operator->();
    }
    if (!beat.graces.empty()) {
        for (const Grace& grace : beat.graces) {
            checkDuration(format, grace.duration, loc);
            for (const Note& note : grace.notes) {
                checkNote(format, note, strings, loc);
            }
        }
    }
    for (const Note& note : beat.notes) {
        checkNote(format, note, strings, loc);
    }
    const BeatEffects& fx = beat.effects;
    if (!fx.whammyBar.points().empty()) {
        checkBendCurve(format, fx.whammyBar, loc);
    }
    if (!validEnum(fx.pickStroke, PickStroke::Up) || !validEnum(fx.strum, Strum::Up) ||
        (fx.tremoloPicking && !validEnum(*fx.tremoloPicking, NoteValue::HundredTwentyEighth)) ||
        !validEnum(fx.bassTechnique, BassTechnique::Pop) ||
        !validEnum(fx.hairpin, Hairpin::Diminuendo) || !validEnum(fx.fermata, Fermata::Long) ||
        !validEnum(fx.ottava, Ottava::QuindicesimaBassa) || !validEnum(fx.pedal, Pedal::Change) ||
        !validEnum(fx.breath, Breath::Caesura)) {
        fail(format, loc, "has an unknown enum value");
    }
}

void checkMixChanges(std::string_view format, const Track& track, const Song& song,
                     const Location& loc) {
    const auto& changes = track.mixChanges();
    if (changes.empty()) {
        return;
    }
    std::size_t cachedMeasure = SIZE_MAX;
    Fraction cachedLength;
    for (std::size_t i = 0; i < changes.size(); ++i) {
        const MixChange& change = changes[i];
        checkEnum(format, change.parameter, MixParameter::Program, loc);
        if (change.measure >= song.measureCount()) {
            fail(format, loc,
                 std::format("mix change measure {} past {}", change.measure + 1,
                             song.measureCount()));
        }
        if (change.measure != cachedMeasure) {
            cachedMeasure = change.measure;
            cachedLength = song.measureHeader(change.measure).timeSignature.measureLength();
        }
        checkOffset(format, change.offset, cachedLength, loc);
        switch (change.parameter) {
        case MixParameter::Volume:
            if (!std::isfinite(change.value) || change.value < 0.0 || change.value > 1.0) {
                fail(format, loc, std::format("mix volume {} outside 0..1", change.value));
            }
            break;
        case MixParameter::Pan:
            if (!std::isfinite(change.value) || change.value < -1.0 || change.value > 1.0) {
                fail(format, loc, std::format("mix pan {} outside -1..1", change.value));
            }
            break;
        case MixParameter::Program:
            if (!std::isfinite(change.value) || change.value < 0.0 ||
                change.value > static_cast<double>(kMidiMax) ||
                change.value != std::floor(change.value) || change.gradual ||
                track.instrument().kind == InstrumentKind::Percussion) {
                fail(format, loc, "invalid program mix change");
            }
            break;
        }
        if (i > 0 && !mixChangeBefore(changes[i - 1], change)) {
            fail(format, loc, "mix changes are out of order or duplicated");
        }
    }
}

void checkHeaders(std::string_view format, const Song& song) {
    int cachedNum = 0;
    int cachedDen = 0;
    Fraction cachedLength;
    for (std::size_t m = 0; m < song.measureCount(); ++m) {
        const MeasureHeader& header = song.measureHeader(m);
        const Location loc{.measure = m + 1};
        const int num = header.timeSignature.numerator();
        const int den = header.timeSignature.denominator();
        if (num < 1 || num > TimeSignature::kMaxNumerator || den < 1 || den > 64 ||
            (den & (den - 1)) != 0) {
            fail(format, loc, std::format("invalid time signature {}/{}", num, den));
        }
        if (header.keySignature.fifths() < -KeySignature::kMaxFifths ||
            header.keySignature.fifths() > KeySignature::kMaxFifths) {
            fail(format, loc, "invalid key signature");
        }
        if (!header.tempoChanges.empty()) {
            if (num != cachedNum || den != cachedDen) {
                cachedNum = num;
                cachedDen = den;
                cachedLength = header.timeSignature.measureLength();
            }
            for (std::size_t i = 0; i < header.tempoChanges.size(); ++i) {
                const TempoChange& change = header.tempoChanges[i];
                checkOffset(format, change.offset, cachedLength, loc);
                checkTempo(format, change.tempo, loc);
                if (i > 0 && !(header.tempoChanges[i - 1].offset < change.offset)) {
                    fail(format, loc, "tempo changes are not strictly ascending");
                }
            }
        }
        if (header.repeatTimes != 0 && header.repeatTimes < 2) {
            fail(format, loc, std::format("invalid repeatTimes {}", header.repeatTimes));
        }
        if (!validEnum(header.tripletFeel, TripletFeel::ScottishSixteenth) ||
            !validEnum(header.jump, JumpTo::SegnoSegno) ||
            !validEnum(header.jumpThen, JumpThen::DoubleCoda)) {
            fail(format, loc, "has an unknown enum value");
        }
        if (!header.section.empty()) {
            checkUtf8(format, header.section, loc);
        }
    }
}

void checkLoops(std::string_view format, const Song& song) {
    const auto& loops = song.loops();
    if (loops.empty()) {
        return;
    }
    const Location loc{.scope = "loop"};
    for (std::size_t i = 0; i < loops.size(); ++i) {
        const NamedLoop& loop = loops[i];
        if (loop.name.empty()) {
            fail(format, loc, "name must not be empty");
        }
        checkUtf8(format, loop.name, loc);
        if (loop.first > loop.last || loop.last >= song.measureCount()) {
            fail(format, loc,
                 std::format("\"{}\" measure range {}..{} out of bounds", loop.name, loop.first,
                             loop.last));
        }
        if (loops.size() <= 8) {
            for (std::size_t j = 0; j < i; ++j) {
                if (loops[j].name == loop.name) {
                    fail(format, loc, std::format("duplicate name \"{}\"", loop.name));
                }
            }
        }
    }
    if (loops.size() > 8) {
        std::unordered_set<std::string_view> names;
        names.reserve(loops.size());
        for (const NamedLoop& loop : loops) {
            if (!names.insert(loop.name).second) {
                fail(format, loc, std::format("duplicate name \"{}\"", loop.name));
            }
        }
    }
}

void checkTracks(std::string_view format, const Song& song) {
    BeatCache beatCache;
    std::array<const Measure*, 8> recentMeasures{};
    std::size_t recentCount = 0;
    std::size_t recentNext = 0;
    int recentStrings = -1;
    bool recentHasTuning = false;

    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        const Track& track = song.track(t);
        const Location trackLoc{.track = t + 1};
        checkUtf8(format, track.name(), trackLoc);
        const Instrument& inst = track.instrument();
        checkUtf8(format, inst.name, trackLoc);
        checkEnum(format, inst.kind, InstrumentKind::Pitched, trackLoc);
        if (!isMidi(inst.midiProgram)) {
            fail(format, trackLoc, std::format("invalid MIDI program {}", inst.midiProgram));
        }
        if (inst.writtenOffset < -kMidiMax || inst.writtenOffset > kMidiMax) {
            fail(format, trackLoc,
                 std::format("writtenOffset {} out of range", inst.writtenOffset));
        }
        const TrackMix& mix = track.mix();
        if (!std::isfinite(mix.volume) || mix.volume < 0.0 || mix.volume > 1.0) {
            fail(format, trackLoc, std::format("volume {} outside 0..1", mix.volume));
        }
        if (!std::isfinite(mix.pan) || mix.pan < -1.0 || mix.pan > 1.0) {
            fail(format, trackLoc, std::format("pan {} outside -1..1", mix.pan));
        }
        checkMixChanges(format, track, song, trackLoc);
        checkLayouts(format, track.measureLayouts(), song.measureCount(), trackLoc);
        if (track.staffCount() == 0) {
            fail(format, trackLoc, "has no staves");
        }
        for (std::size_t s = 0; s < track.staffCount(); ++s) {
            const Staff& staff = track.staff(s);
            const Location staffLoc{.track = t + 1, .staff = s + 1};
            checkEnum(format, staff.clef(), Clef::Percussion, staffLoc);
            if (staff.capo() < 0 || staff.capo() > Tuning::kMaxFret) {
                fail(format, staffLoc, std::format("capo {} out of range", staff.capo()));
            }
            if (staff.measureCount() != song.measureCount()) {
                fail(format, staffLoc,
                     std::format("has {} measures for {}", staff.measureCount(),
                                 song.measureCount()));
            }
            const bool hasTuning = staff.tuning().has_value();
            if (hasTuning && (staff.tuning()->stringCount() < 1 ||
                              staff.tuning()->stringCount() > Tuning::kMaxStrings)) {
                fail(format, staffLoc, "invalid tuning string count");
            }
            const int strings = hasTuning ? staff.tuning()->stringCount() : Tuning::kMaxStrings;
            if (strings != recentStrings || hasTuning != recentHasTuning) {
                recentCount = 0;
                recentNext = 0;
                recentStrings = strings;
                recentHasTuning = hasTuning;
            }
            for (std::size_t m = 0; m < staff.measureCount(); ++m) {
                const Measure& measure = staff.sharedMeasure(m).get();
                if (!measure.clef && !measure.tuning && measure.repeat == MeasureRepeat::None &&
                    measure.voices.empty()) {
                    continue;
                }
                const Measure* const ptr = &measure;
                bool cached = false;
                for (std::size_t r = 0; r < recentCount; ++r) {
                    if (recentMeasures[r] == ptr) {
                        cached = true;
                        break;
                    }
                }
                if (cached) {
                    continue;
                }
                const Location measureLoc{.track = t + 1, .staff = s + 1, .measure = m + 1};
                if (measure.clef) {
                    checkEnum(format, *measure.clef, Clef::Percussion, measureLoc);
                }
                checkEnum(format, measure.repeat, MeasureRepeat::TwoSecond, measureLoc);
                if (measure.tuning) {
                    if (!hasTuning) {
                        fail(format, measureLoc, "sets a tuning on a staff without strings");
                    }
                    if (measure.tuning->stringCount() != strings) {
                        fail(format, measureLoc,
                             std::format("retunes to {} strings when staff has {}",
                                         measure.tuning->stringCount(), strings));
                    }
                }
                for (const Voice& voice : measure.voices) {
                    for (const Beat& beat : voice.beats) {
                        checkBeat(format, beat, strings, measureLoc, beatCache);
                    }
                }
                recentMeasures[recentNext] = ptr;
                recentNext = (recentNext + 1) % recentMeasures.size();
                if (recentCount < recentMeasures.size()) {
                    ++recentCount;
                }
            }
        }
    }
}

} // namespace

void validateImportedSong(const core::Song& song, std::string_view format) {
    for (const Credit credit : enumValues<Credit>()) {
        const std::string& text = creditOf(song.info(), credit);
        if (!text.empty()) {
            checkUtf8(format, text, Location{.scope = nameOf(credit)});
        }
    }
    checkTempo(format, song.startTempo(), Location{.scope = "startTempo"});
    try {
        checkLayoutSettings(song.layoutSettings());
    } catch (const std::invalid_argument& error) {
        fail(format, Location{.scope = "layoutSettings"}, error.what());
    }
    checkLayouts(format, song.measureLayouts(LayoutScope::song()), song.measureCount(),
                 Location{.scope = "song layout"});
    checkLoops(format, song);
    checkHeaders(format, song);
    checkTracks(format, song);
}

} // namespace ghostnote::io::detail
