// SPDX-License-Identifier: AGPL-3.0-or-later
#include "song_invariants.hpp"

#include <ghostnote/core/midi.hpp>
#include <ghostnote/core/names.hpp>
#include <ghostnote/io/open.hpp>

#include "utf8.hpp"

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

namespace ghostnote::io::detail {

namespace {

using namespace core;

[[noreturn]] void fail(std::string_view format, std::string_view message) {
    throw FormatError{std::format("{}: invalid song invariant: {}", format, message)};
}

template <typename Enum>
    requires std::is_enum_v<Enum>
void checkEnum(std::string_view format, Enum value, Enum last, std::string_view where) {
    if (static_cast<std::size_t>(std::to_underlying(value)) >
        static_cast<std::size_t>(std::to_underlying(last))) {
        fail(format, std::format("{} has an unknown enum value", where));
    }
}

void checkUtf8(std::string_view format, std::string_view text, std::string_view where) {
    if (!isValidUtf8(text)) {
        fail(format, std::format("{} is not valid UTF-8", where));
    }
}

void checkOffset(std::string_view format, const Fraction& offset, const Fraction& limit,
                 std::string_view where) {
    if (offset < Fraction(0) || offset >= limit) {
        fail(format, std::format("{} offset {} is outside [0, {})", where, offset.toString(),
                                 limit.toString()));
    }
    if (offset.denominator() > kMaxOffsetDenominator) {
        fail(format, std::format("{} offset denominator {} exceeds {}", where, offset.denominator(),
                                 kMaxOffsetDenominator));
    }
}

void checkDuration(std::string_view format, const Duration& duration, std::string_view where) {
    checkEnum(format, duration.value(), NoteValue::HundredTwentyEighth, where);
    if (duration.dots() < 0 || duration.dots() > Duration::kMaxDots) {
        fail(format, std::format("{} has {} dots", where, duration.dots()));
    }
    const Tuplet& tuplet = duration.tuplet();
    if (tuplet.actual() < 1 || tuplet.actual() > Tuplet::kMaxCount || tuplet.normal() < 1 ||
        tuplet.normal() > Tuplet::kMaxCount) {
        fail(format, std::format("{} has an out-of-range tuplet", where));
    }
}

void checkTempo(std::string_view format, const Tempo& tempo, std::string_view where) {
    if (!std::isfinite(tempo.bpm()) || tempo.bpm() < Tempo::kMinBpm ||
        tempo.bpm() > Tempo::kMaxBpm) {
        fail(format, std::format("{} bpm {} is outside {}..{}", where, tempo.bpm(), Tempo::kMinBpm,
                                 Tempo::kMaxBpm));
    }
    checkDuration(format, tempo.beatUnit(), where);
}

void checkLayouts(std::string_view format, const MeasureLayouts& layouts, std::size_t measureCount,
                  std::string_view where) {
    if (!layouts) {
        return;
    }
    if (layouts->size() != measureCount) {
        fail(format, std::format("{} has {} layouts for {} measures", where, layouts->size(),
                                 measureCount));
    }
    for (std::size_t m = 0; m < layouts->size(); ++m) {
        const MeasureLayout& layout = (*layouts)[m];
        checkEnum(format, layout.breakBefore, Break::Keep, where);
        if (layout.spacing < MeasureLayout::kMinSpacing ||
            layout.spacing > MeasureLayout::kMaxSpacing) {
            fail(format, std::format("{} measure {} spacing {} is outside {}..{}", where, m + 1,
                                     layout.spacing, MeasureLayout::kMinSpacing,
                                     MeasureLayout::kMaxSpacing));
        }
    }
}

void checkBendCurve(std::string_view format, const BendCurve& curve, std::string_view where) {
    const auto& points = curve.points();
    if (points.size() > BendCurve::kMaxPoints) {
        fail(format, std::format("{} has {} bend points", where, points.size()));
    }
    int previous = -1;
    for (const BendPoint& point : points) {
        if (point.position < 0 || point.position > 100 || point.position <= previous) {
            fail(format, std::format("{} has non-increasing bend positions", where));
        }
        if (point.cents < -BendCurve::kMaxCents || point.cents > BendCurve::kMaxCents) {
            fail(format, std::format("{} has bend cents {} out of range", where, point.cents));
        }
        previous = point.position;
    }
}

void checkNote(std::string_view format, const Note& note, int strings, std::string_view where) {
    if (note.pitch.alter() < Pitch::kMinAlter || note.pitch.alter() > Pitch::kMaxAlter ||
        !isMidi(note.pitch.midiNumber())) {
        fail(format, std::format("{} has a pitch outside MIDI 0..127", where));
    }
    if (note.position) {
        if (note.position->string < 1 || note.position->string > strings) {
            fail(format, std::format("{} uses string {} when the staff allows 1..{}", where,
                                     note.position->string, strings));
        }
        if (note.position->fret < 0 || note.position->fret > Tuning::kMaxFret) {
            fail(format, std::format("{} uses fret {} outside 0..{}", where, note.position->fret,
                                     Tuning::kMaxFret));
        }
    }
    const NoteEffects& fx = note.effects;
    checkBendCurve(format, fx.bend, where);
    checkEnum(format, fx.harmonic.kind, HarmonicKind::Semi, where);
    if (fx.harmonic.fretTenths < 0 || fx.harmonic.fretTenths > Tuning::kMaxFret * 10) {
        fail(format,
             std::format("{} harmonic fret tenths {} out of range", where, fx.harmonic.fretTenths));
    }
    if (fx.trill.semitones < -Trill::kMaxSemitones || fx.trill.semitones > Trill::kMaxSemitones) {
        fail(format, std::format("{} trill semitones {} out of range", where, fx.trill.semitones));
    }
    checkEnum(format, fx.trill.speed, NoteValue::HundredTwentyEighth, where);
    checkEnum(format, fx.slideIn, SlideIn::FromAbove, where);
    checkEnum(format, fx.slideOut, SlideOut::Upwards, where);
    checkEnum(format, fx.vibrato, Vibrato::Wide, where);
    checkEnum(format, fx.accent, Accent::Marcato, where);
    checkEnum(format, fx.ornament, Ornament::InvertedTurn, where);
    checkEnum(format, fx.fingering, Finger::Little, where);
    checkEnum(format, fx.pluck, Finger::Little, where);
    checkEnum(format, fx.dynamic, Dynamic::FFF, where);
}

void checkBeat(std::string_view format, const Beat& beat, int strings, std::string_view where) {
    checkDuration(format, beat.duration, where);
    if (beat.room < Beat::kMinRoom || beat.room > Beat::kMaxRoom) {
        fail(format, std::format("{} room {} is out of range", where, beat.room));
    }
    if (beat.chord) {
        checkUtf8(format, beat.chord->name, where);
        if (beat.chord->diagram) {
            const ChordDiagram& grid = *beat.chord->diagram;
            if (grid.firstFret < 1 || grid.firstFret > Tuning::kMaxFret) {
                fail(format,
                     std::format("{} chord firstFret {} out of range", where, grid.firstFret));
            }
            if (grid.frets.empty() ||
                grid.frets.size() > static_cast<std::size_t>(Tuning::kMaxStrings)) {
                fail(format,
                     std::format("{} chord diagram has {} strings", where, grid.frets.size()));
            }
            for (const std::int8_t fret : grid.frets) {
                if (fret < ChordDiagram::kMuted || fret > Tuning::kMaxFret) {
                    fail(format, std::format("{} chord fret {} out of range", where, fret));
                }
            }
        }
    }
    if (beat.text) {
        checkUtf8(format, *beat.text, where);
    }
    if (beat.lyrics) {
        for (const Syllable& syllable : *beat.lyrics) {
            checkUtf8(format, syllable.text, where);
        }
    }
    for (const Grace& grace : beat.graces) {
        checkDuration(format, grace.duration, where);
        for (const Note& note : grace.notes) {
            checkNote(format, note, strings, where);
        }
    }
    for (const Note& note : beat.notes) {
        checkNote(format, note, strings, where);
    }
    const BeatEffects& fx = beat.effects;
    checkBendCurve(format, fx.whammyBar, where);
    checkEnum(format, fx.pickStroke, PickStroke::Up, where);
    checkEnum(format, fx.strum, Strum::Up, where);
    if (fx.tremoloPicking) {
        checkEnum(format, *fx.tremoloPicking, NoteValue::HundredTwentyEighth, where);
    }
    checkEnum(format, fx.bassTechnique, BassTechnique::Pop, where);
    checkEnum(format, fx.hairpin, Hairpin::Diminuendo, where);
    checkEnum(format, fx.fermata, Fermata::Long, where);
    checkEnum(format, fx.ottava, Ottava::QuindicesimaBassa, where);
    checkEnum(format, fx.pedal, Pedal::Change, where);
    checkEnum(format, fx.breath, Breath::Caesura, where);
}

void checkMixChanges(std::string_view format, const Track& track, const Song& song,
                     std::string_view where) {
    const auto& changes = track.mixChanges();
    for (std::size_t i = 0; i < changes.size(); ++i) {
        const MixChange& change = changes[i];
        checkEnum(format, change.parameter, MixParameter::Program, where);
        if (change.measure >= song.measureCount()) {
            fail(format, std::format("{} mix change measure {} past {}", where, change.measure + 1,
                                     song.measureCount()));
        }
        const Fraction length = song.measureHeader(change.measure).timeSignature.measureLength();
        checkOffset(format, change.offset, length, where);
        switch (change.parameter) {
        case MixParameter::Volume:
            if (!std::isfinite(change.value) || change.value < 0.0 || change.value > 1.0) {
                fail(format, std::format("{} mix volume {} outside 0..1", where, change.value));
            }
            break;
        case MixParameter::Pan:
            if (!std::isfinite(change.value) || change.value < -1.0 || change.value > 1.0) {
                fail(format, std::format("{} mix pan {} outside -1..1", where, change.value));
            }
            break;
        case MixParameter::Program:
            if (!std::isfinite(change.value) || change.value < 0.0 ||
                change.value > static_cast<double>(kMidiMax) ||
                change.value != std::floor(change.value) || change.gradual ||
                track.instrument().kind == InstrumentKind::Percussion) {
                fail(format, std::format("{} invalid program mix change", where));
            }
            break;
        }
        if (i > 0 && !mixChangeBefore(changes[i - 1], change)) {
            fail(format, std::format("{} mix changes are out of order or duplicated", where));
        }
    }
}

void checkHeaders(std::string_view format, const Song& song) {
    for (std::size_t m = 0; m < song.measureCount(); ++m) {
        const MeasureHeader& header = song.measureHeader(m);
        const std::string where = std::format("measure {}", m + 1);
        const int num = header.timeSignature.numerator();
        const int den = header.timeSignature.denominator();
        if (num < 1 || num > TimeSignature::kMaxNumerator || den < 1 || den > 64 ||
            (den & (den - 1)) != 0) {
            fail(format, std::format("{} invalid time signature {}/{}", where, num, den));
        }
        if (header.keySignature.fifths() < -KeySignature::kMaxFifths ||
            header.keySignature.fifths() > KeySignature::kMaxFifths) {
            fail(format, std::format("{} invalid key signature", where));
        }
        const Fraction measureLength = header.timeSignature.measureLength();
        for (std::size_t i = 0; i < header.tempoChanges.size(); ++i) {
            const TempoChange& change = header.tempoChanges[i];
            checkOffset(format, change.offset, measureLength, where);
            checkTempo(format, change.tempo, where);
            if (i > 0 && !(header.tempoChanges[i - 1].offset < change.offset)) {
                fail(format, std::format("{} tempo changes are not strictly ascending", where));
            }
        }
        if (header.repeatTimes != 0 && header.repeatTimes < 2) {
            fail(format, std::format("{} invalid repeatTimes {}", where, header.repeatTimes));
        }
        checkEnum(format, header.tripletFeel, TripletFeel::ScottishSixteenth, where);
        checkEnum(format, header.jump, JumpTo::SegnoSegno, where);
        checkEnum(format, header.jumpThen, JumpThen::DoubleCoda, where);
        checkUtf8(format, header.section, where);
    }
}

void checkLoops(std::string_view format, const Song& song) {
    const auto& loops = song.loops();
    if (loops.empty()) {
        return;
    }
    std::unordered_set<std::string_view> names;
    names.reserve(loops.size());
    for (const NamedLoop& loop : loops) {
        if (loop.name.empty()) {
            fail(format, "loop name must not be empty");
        }
        checkUtf8(format, loop.name, "loop.name");
        if (loop.first > loop.last || loop.last >= song.measureCount()) {
            fail(format, std::format("loop \"{}\" measure range {}..{} out of bounds", loop.name,
                                     loop.first, loop.last));
        }
        if (!names.insert(loop.name).second) {
            fail(format, std::format("duplicate loop name \"{}\"", loop.name));
        }
    }
}

void checkTracks(std::string_view format, const Song& song) {
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        const Track& track = song.track(t);
        const std::string trackWhere = std::format("track {}", t + 1);
        checkUtf8(format, track.name(), trackWhere);
        const Instrument& inst = track.instrument();
        checkUtf8(format, inst.name, trackWhere);
        checkEnum(format, inst.kind, InstrumentKind::Pitched, trackWhere);
        if (!isMidi(inst.midiProgram)) {
            fail(format, std::format("{} invalid MIDI program {}", trackWhere, inst.midiProgram));
        }
        if (inst.writtenOffset < -kMidiMax || inst.writtenOffset > kMidiMax) {
            fail(format,
                 std::format("{} writtenOffset {} out of range", trackWhere, inst.writtenOffset));
        }
        const TrackMix& mix = track.mix();
        if (!std::isfinite(mix.volume) || mix.volume < 0.0 || mix.volume > 1.0) {
            fail(format, std::format("{} volume {} outside 0..1", trackWhere, mix.volume));
        }
        if (!std::isfinite(mix.pan) || mix.pan < -1.0 || mix.pan > 1.0) {
            fail(format, std::format("{} pan {} outside -1..1", trackWhere, mix.pan));
        }
        checkMixChanges(format, track, song, trackWhere);
        checkLayouts(format, track.measureLayouts(), song.measureCount(), trackWhere);
        if (track.staffCount() == 0) {
            fail(format, std::format("{} has no staves", trackWhere));
        }
        for (std::size_t s = 0; s < track.staffCount(); ++s) {
            const Staff& staff = track.staff(s);
            const std::string staffWhere = std::format("{} staff {}", trackWhere, s + 1);
            checkEnum(format, staff.clef(), Clef::Percussion, staffWhere);
            if (staff.capo() < 0 || staff.capo() > Tuning::kMaxFret) {
                fail(format, std::format("{} capo {} out of range", staffWhere, staff.capo()));
            }
            if (staff.measureCount() != song.measureCount()) {
                fail(format, std::format("{} has {} measures for {}", staffWhere,
                                         staff.measureCount(), song.measureCount()));
            }
            if (staff.tuning() && (staff.tuning()->stringCount() < 1 ||
                                   staff.tuning()->stringCount() > Tuning::kMaxStrings)) {
                fail(format, std::format("{} invalid tuning string count", staffWhere));
            }
            const int strings =
                staff.tuning() ? staff.tuning()->stringCount() : Tuning::kMaxStrings;
            for (std::size_t m = 0; m < staff.measureCount(); ++m) {
                const Measure& measure = staff.measure(m);
                const std::string measureWhere = std::format("{} measure {}", staffWhere, m + 1);
                if (measure.clef) {
                    checkEnum(format, *measure.clef, Clef::Percussion, measureWhere);
                }
                checkEnum(format, measure.repeat, MeasureRepeat::TwoSecond, measureWhere);
                if (measure.tuning) {
                    if (!staff.tuning()) {
                        fail(format, std::format("{} sets a tuning on a staff without strings",
                                                 measureWhere));
                    }
                    if (measure.tuning->stringCount() != staff.tuning()->stringCount()) {
                        fail(format, std::format("{} retunes to {} strings when staff has {}",
                                                 measureWhere, measure.tuning->stringCount(),
                                                 staff.tuning()->stringCount()));
                    }
                }
                for (const Voice& voice : measure.voices) {
                    for (const Beat& beat : voice.beats) {
                        checkBeat(format, beat, strings, measureWhere);
                    }
                }
            }
        }
    }
}

} // namespace

void validateImportedSong(const core::Song& song, std::string_view format) {
    for (const Credit credit : enumValues<Credit>()) {
        checkUtf8(format, creditOf(song.info(), credit), nameOf(credit));
    }
    checkTempo(format, song.startTempo(), "startTempo");
    try {
        checkLayoutSettings(song.layoutSettings());
    } catch (const std::invalid_argument& error) {
        fail(format, error.what());
    }
    checkLayouts(format, song.measureLayouts(LayoutScope::song()), song.measureCount(),
                 "song layout");
    checkLoops(format, song);
    checkHeaders(format, song);
    checkTracks(format, song);
}

} // namespace ghostnote::io::detail
