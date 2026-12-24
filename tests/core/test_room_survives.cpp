// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/clipboard.hpp>
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/document.hpp>
#include <ghostnote/core/entry.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/measure_layout.hpp>
#include <ghostnote/core/retune.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tempo_edit.hpp>
#include <ghostnote/core/transpose.hpp>
#include <ghostnote/core/validation.hpp>

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <format>
#include <functional>
#include <memory>
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Room (ADR-0152) lives in the beat, so it follows the music by construction:
// these tests make sure no edit rebuilds a beat and forgets it.

using namespace ghostnote::core;

namespace {

const Duration kQuarter(NoteValue::Quarter);
const Duration kHalf(NoteValue::Half);
const Duration kEighth(NoteValue::Eighth);

constexpr std::size_t kMeasures = 6;

// The room of beat `beat` of voice `voice`: never 0 and different for every
// beat of a measure, so where each beat went can be told by its room.
std::int8_t roomOf(std::size_t voice, std::size_t beat) {
    const int quarters = voice == 0 ? 1 + static_cast<int>(beat) : -1 - static_cast<int>(beat);
    return static_cast<std::int8_t>(quarters);
}

// Every beat of `measure` gets roomOf() its place.
void giveRoom(Measure& measure) {
    for (std::size_t v = 0; v < Measure::kMaxVoices; ++v) {
        std::vector<Beat>& beats = measure.voices[v].beats;
        for (std::size_t b = 0; b < beats.size(); ++b) {
            beats[b].room = roomOf(v, b);
        }
    }
}

// A guitar, a piano and a drum kit in 4/4, every beat with room: the guitar
// and the piano play three quarters and a quarter rest in their first voice
// and a half note and a half rest in the second; the drums hold four quarter
// rests.
Song roomySong() {
    Song song;
    song.appendMeasures(kMeasures);
    song.addTrack(Track::fromPreset(*findInstrumentPreset("electric-guitar")));
    song.addTrack(Track::fromPreset(*findInstrumentPreset("piano")));
    song.addTrack(Track::fromPreset(*findInstrumentPreset("drum-kit")));
    for (std::size_t m = 0; m < kMeasures; ++m) {
        Staff& guitar = song.track(0).staff(0);
        Measure& riff = guitar.measure(m);
        riff.voices[0].beats = {Beat{.duration = kQuarter, .notes = {guitar.frettedNote(6, 3)}},
                                Beat{.duration = kQuarter,
                                     .notes = {guitar.frettedNote(5, 2), guitar.frettedNote(4, 2)}},
                                Beat{.duration = kQuarter, .notes = {guitar.frettedNote(3, 0)}},
                                Beat{.duration = kQuarter}};
        riff.voices[1].beats = {Beat{.duration = kHalf, .notes = {guitar.frettedNote(1, 5)}},
                                Beat{.duration = kHalf}};
        giveRoom(riff);
        for (std::size_t s = 0; s < song.track(1).staffCount(); ++s) {
            const int octave = s == 0 ? 4 : 2;
            Measure& hands = song.track(1).staff(s).measure(m);
            hands.voices[0].beats = {
                Beat{.duration = kQuarter, .notes = {Note{.pitch = Pitch(Step::C, 0, octave)}}},
                Beat{.duration = kQuarter, .notes = {Note{.pitch = Pitch(Step::E, 0, octave)}}},
                Beat{.duration = kQuarter, .notes = {Note{.pitch = Pitch(Step::G, 0, octave)}}},
                Beat{.duration = kQuarter}};
            hands.voices[1].beats = {
                Beat{.duration = kHalf, .notes = {Note{.pitch = Pitch(Step::C, 0, octave - 1)}}},
                Beat{.duration = kHalf}};
            giveRoom(hands);
        }
        Measure& groove = song.track(2).staff(0).measure(m);
        groove.voices[0].beats.assign(4, Beat{.duration = kQuarter});
        giveRoom(groove);
    }
    return song;
}

// The rooms of `beats` that are not 0, in order.
std::vector<int> roomsOf(std::span<const Beat> beats) {
    std::vector<int> rooms;
    for (const Beat& beat : beats) {
        if (beat.room != 0) {
            rooms.push_back(beat.room);
        }
    }
    return rooms;
}

// What an edit may do to the room of the caret's beat.
enum class Kind : std::uint8_t {
    Keeps,   ///< every beat keeps its room
    Removes, ///< the caret's beat may go, and its room with it
};

// The first voice of `after` whose rooms are not those of `before`, or empty.
// Measures and tracks are matched by index; in the caret's voice the caret's
// beat may be gone when `kind` allows it. Beats added by the edit have none.
std::string lostRoom(const Song& before, const Song& after, const Caret& caret, Kind kind) {
    if (before.trackCount() != after.trackCount() ||
        before.measureCount() != after.measureCount()) {
        return "the song changed shape";
    }
    for (std::size_t t = 0; t < before.trackCount(); ++t) {
        for (std::size_t s = 0; s < before.track(t).staffCount(); ++s) {
            for (std::size_t m = 0; m < before.measureCount(); ++m) {
                const Measure& was = before.track(t).staff(s).measure(m);
                const Measure& is = after.track(t).staff(s).measure(m);
                for (std::size_t v = 0; v < Measure::kMaxVoices; ++v) {
                    std::vector<int> expected = roomsOf(was.voices[v].beats);
                    const bool atCaret = t == caret.track && s == caret.staff &&
                                         m == caret.measure && v == caret.voice;
                    if (atCaret && kind == Kind::Removes &&
                        caret.beat < was.voices[v].beats.size() &&
                        is.voices[v].beats.size() + 1 == was.voices[v].beats.size()) {
                        std::erase(expected, was.voices[v].beats[caret.beat].room);
                    }
                    if (roomsOf(is.voices[v].beats) != expected) {
                        return std::format("track {} staff {} measure {} voice {}", t, s, m, v);
                    }
                }
            }
        }
    }
    return {};
}

// Every room of `before` where it was in `after`, beat by beat.
bool sameRooms(const Song& before, const Song& after) {
    const Caret nowhere{.track = before.trackCount()};
    return lostRoom(before, after, nowhere, Kind::Keeps).empty();
}

// An edit of entry.hpp at a caret, with what it may do to room.
struct Edit {
    std::string_view name;
    Kind kind;
    std::function<Entry(const Song&, const Caret&, std::mt19937&)> make;
};

// A choice of `count` things from the generator's own output, the same on
// every standard library (distributions are not).
std::size_t pick(std::mt19937& rng, std::size_t count) {
    return static_cast<std::size_t>(rng() % count);
}

std::vector<Edit> edits() {
    using R = std::mt19937;
    // The edits that need nothing at random, named here: a short lambda inside
    // the list below is laid out differently by clang-format on Windows.
    const auto deleteNote = [](const Song& song, const Caret& c, R&) {
        return deleteAtCaret(song, c);
    };
    const auto removeBeat = [](const Song& song, const Caret& c, R&) {
        return deleteBeat(song, c);
    };
    const auto removeGraces = [](const Song& song, const Caret& c, R&) {
        // Few beats have any: the first of the caret's voice that does.
        Caret at = c;
        for (std::size_t measure = 0; measure < song.measureCount(); ++measure) {
            const std::vector<Beat>& beats =
                song.track(c.track).staff(c.staff).measure(measure).voices[c.voice].beats;
            const auto led =
                std::ranges::find_if(beats, [](const Beat& beat) { return !beat.graces.empty(); });
            if (led != beats.end()) {
                at.measure = measure;
                at.beat = static_cast<std::size_t>(led - beats.begin());
                return removeGraceNotes(song, at);
            }
        }
        return removeGraceNotes(song, c);
    };
    const auto duration = [](R& rng) {
        constexpr std::array<NoteValue, 4> kValues{NoteValue::Half, NoteValue::Quarter,
                                                   NoteValue::Eighth, NoteValue::Sixteenth};
        const NoteValue value = kValues[pick(rng, kValues.size())];
        switch (pick(rng, 5)) {
        case 0:
            return Duration(value, 1); // dotted
        case 1:
            return Duration(value, 0, Tuplet(3, 2));
        default:
            return Duration(value);
        }
    };
    const auto effect = [](R& rng) {
        return static_cast<NoteEffect>(pick(rng, 14));
    };
    return {
        {"enterFret", Kind::Keeps,
         [=](const Song& song, const Caret& c, R& rng) {
             return enterFret(song, c, static_cast<int>(pick(rng, 13)), duration(rng));
         }},
        {"enterPitch", Kind::Keeps,
         [=](const Song& song, const Caret& c, R& rng) {
             const auto step = static_cast<Step>(pick(rng, 7));
             const PitchMode mode = pick(rng, 2) == 0 ? PitchMode::Replace : PitchMode::AddToChord;
             return enterPitch(song, c, step, duration(rng), mode);
         }},
        {"shiftPitch", Kind::Keeps,
         [](const Song& song, const Caret& c, R& rng) {
             constexpr std::array<int, 4> kSteps{-2, -1, 1, 2};
             return shiftPitch(song, c, kSteps[pick(rng, kSteps.size())]);
         }},
        {"setBeatDuration", Kind::Keeps,
         [=](const Song& song, const Caret& c, R& rng) {
             return setBeatDuration(song, c, duration(rng));
         }},
        {"deleteAtCaret", Kind::Removes, deleteNote},
        {"deleteBeat", Kind::Removes, removeBeat},
        {"insertRest", Kind::Keeps,
         [=](const Song& song, const Caret& c, R& rng) {
             return insertRest(song, c, duration(rng));
         }},
        {"toggleDrum", Kind::Keeps,
         [=](const Song& song, const Caret& c, R& rng) {
             return toggleDrum(song, c, duration(rng));
         }},
        {"toggleEffect", Kind::Keeps,
         [=](const Song& song, const Caret& c, R& rng) {
             return toggleEffect(song, c, effect(rng));
         }},
        {"setBend", Kind::Keeps,
         [](const Song& song, const Caret& c, R& rng) {
             return setBend(song, c, pick(rng, 3) == 0 ? BendCurve{} : BendCurve::bendRelease(100));
         }},
        {"setSlides", Kind::Keeps,
         [](const Song& song, const Caret& c, R& rng) {
             return setSlides(song, c, static_cast<SlideIn>(pick(rng, 3)),
                              static_cast<SlideOut>(pick(rng, 5)));
         }},
        {"setSlideIn", Kind::Keeps,
         [](const Song& song, const Caret& c, R& rng) {
             return setSlideIn(song, c, static_cast<SlideIn>(pick(rng, 3)));
         }},
        {"setSlideOut", Kind::Keeps,
         [](const Song& song, const Caret& c, R& rng) {
             return setSlideOut(song, c, static_cast<SlideOut>(pick(rng, 5)));
         }},
        {"setVibrato", Kind::Keeps,
         [](const Song& song, const Caret& c, R& rng) {
             return setVibrato(song, c, static_cast<Vibrato>(pick(rng, 3)));
         }},
        {"setAccent", Kind::Keeps,
         [](const Song& song, const Caret& c, R& rng) {
             return setAccent(song, c, static_cast<Accent>(pick(rng, 3)));
         }},
        {"setTrill", Kind::Keeps,
         [](const Song& song, const Caret& c, R& rng) {
             return setTrill(song, c, Trill{.semitones = static_cast<std::int8_t>(pick(rng, 3))});
         }},
        {"setTrillToNextStep", Kind::Keeps,
         [](const Song& song, const Caret& c, R&) {
             return setTrillToNextStep(song, c, NoteValue::ThirtySecond);
         }},
        {"setOrnament", Kind::Keeps,
         [](const Song& song, const Caret& c, R& rng) {
             return setOrnament(song, c, static_cast<Ornament>(pick(rng, 5)));
         }},
        {"setFingering", Kind::Keeps,
         [](const Song& song, const Caret& c, R& rng) {
             const std::array<Finger, 1> fingers{static_cast<Finger>(pick(rng, 6))};
             return setFingering(song, c, fingers);
         }},
        {"setPluck", Kind::Keeps,
         [](const Song& song, const Caret& c, R& rng) {
             return setPluck(song, c, static_cast<Finger>(pick(rng, 6)));
         }},
        {"setHarmonic", Kind::Keeps,
         [](const Song& song, const Caret& c, R& rng) {
             return setHarmonic(song, c, static_cast<HarmonicKind>(pick(rng, 6)));
         }},
        {"setBeatEffects", Kind::Keeps,
         [](const Song& song, const Caret& c, R& rng) {
             BeatEffects effects;
             effects.pickStroke = static_cast<PickStroke>(pick(rng, 3));
             effects.fermata = static_cast<Fermata>(pick(rng, 4));
             effects.slur = pick(rng, 2) == 0;
             return setBeatEffects(song, c, effects);
         }},
        {"setBeatEffect", Kind::Keeps,
         [](const Song& song, const Caret& c, R& rng) {
             return setBeatEffect(song, c, &BeatEffects::fermata,
                                  static_cast<Fermata>(pick(rng, 4)));
         }},
        {"addGraceNote", Kind::Keeps,
         [](const Song& song, const Caret& c, R& rng) {
             return addGraceNote(song, c, static_cast<int>(pick(rng, 5)) - 2, kEighth,
                                 pick(rng, 2) == 0);
         }},
        {"removeGraceNotes", Kind::Keeps, removeGraces},
        {"setDynamic", Kind::Keeps,
         [](const Song& song, const Caret& c, R& rng) {
             return setDynamic(song, c, static_cast<Dynamic>(pick(rng, 8)));
         }},
        {"setNoteVelocity", Kind::Keeps,
         [](const Song& song, const Caret& c, R& rng) {
             const std::size_t kind = pick(rng, 3);
             NoteVelocity velocity;
             if (kind == 1) {
                 velocity = {.mode = VelocityMode::Offset,
                             .value =
                                 static_cast<std::int8_t>(static_cast<int>(pick(rng, 41)) - 20)};
             } else if (kind == 2) {
                 velocity = {.mode = VelocityMode::Value,
                             .value = static_cast<std::int8_t>(1 + pick(rng, 127))};
             }
             return setNoteVelocity(song, c, velocity);
         }},
        {"setNoteTiming", Kind::Keeps,
         [](const Song& song, const Caret& c, R& rng) {
             NoteTiming timing;
             timing.startOffset = static_cast<std::int16_t>(static_cast<int>(pick(rng, 481)) - 240);
             timing.playedLength = static_cast<std::uint16_t>(pick(rng, 960));
             return setNoteTiming(song, c, timing);
         }},
        {"setChordSymbol", Kind::Keeps,
         [](const Song& song, const Caret& c, R& rng) {
             constexpr std::array<std::string_view, 3> kNames{"Am7", "G", ""};
             return setChordSymbol(song, c, kNames[pick(rng, kNames.size())]);
         }},
        {"setBeatText", Kind::Keeps,
         [](const Song& song, const Caret& c, R& rng) {
             return setBeatText(song, c, pick(rng, 2) == 0 ? "let ring" : "");
         }},
        {"setClef", Kind::Keeps,
         [](const Song& song, const Caret& c, R& rng) {
             return setClef(song, c, pick(rng, 2) == 0 ? Clef::Treble : Clef::Bass);
         }},
        {"setVerse", Kind::Keeps,
         [](const Song& song, const Caret& c, R& rng) {
             constexpr std::array<std::string_view, 3> kVerses{"la la la", "one two-o", ""};
             return setVerse(song, c, pick(rng, 2), pick(rng, kMeasures),
                             kVerses[pick(rng, kVerses.size())])
                 .entry;
         }},
    };
}

// A caret anywhere in the song, the free slot included.
Caret anyCaret(const Song& song, std::mt19937& rng) {
    Caret caret;
    caret.track = pick(rng, song.trackCount());
    caret.staff = pick(rng, song.track(caret.track).staffCount());
    caret.measure = pick(rng, song.measureCount());
    caret.voice = pick(rng, 2);
    const Measure& measure = song.track(caret.track).staff(caret.staff).measure(caret.measure);
    caret.beat = pick(rng, measure.voices[caret.voice].beats.size() + 1);
    caret.string = static_cast<int>(pick(rng, 8)) + 1;
    return clampCaret(song, caret);
}

void execute(Document& doc, std::unique_ptr<Command> command) {
    REQUIRE(command);
    doc.execute(std::move(command));
}

} // namespace

TEST_CASE("Room survives every edit of keyboard entry", "[core][room]") {
    const std::vector<Edit> all = edits();
    std::vector<std::size_t> tried(all.size());
    std::vector<std::size_t> threw(all.size());
    std::vector<std::size_t> made(all.size());
    for (const std::uint32_t seed : {1U, 2U, 3U}) {
        std::mt19937 rng(seed);
        Document doc(roomySong());
        for (int step = 0; step < 1000; ++step) {
            const Caret caret = anyCaret(doc.song(), rng);
            const std::size_t which = pick(rng, all.size());
            const Edit& edit = all[which];
            Entry entry;
            ++tried[which];
            try {
                entry = edit.make(doc.song(), caret, rng);
            } catch (const std::exception&) {
                ++threw[which];
                continue; // an edit the caret's staff does not take
            }
            if (!entry.command) {
                continue;
            }
            const Song before = doc.song();
            doc.execute(std::move(entry.command));
            ++made[which];
            INFO(std::format("seed {} step {}: {} at track {} staff {} measure {} voice {} beat {}",
                             seed, step, edit.name, caret.track, caret.staff, caret.measure,
                             caret.voice, caret.beat));
            CHECK(lostRoom(before, doc.song(), caret, edit.kind).empty());
            if (pick(rng, 6) == 0) {
                const Song after = doc.song();
                doc.undo();
                CHECK(sameRooms(before, doc.song()));
                doc.redo();
                CHECK(sameRooms(after, doc.song()));
            }
        }
    }
    // Every edit ran, so none was left out by the staves it needs.
    for (std::size_t e = 0; e < all.size(); ++e) {
        INFO(std::format("{}: {} tried, {} threw", all[e].name, tried[e], threw[e]));
        CHECK(made[e] > 0);
    }
}

TEST_CASE("Room survives the edits of measures, tracks and headers", "[core][room]") {
    Document doc(roomySong());
    const Song song = doc.song();

    const std::array<std::pair<std::size_t, Break>, 2> breaks{
        {{1, Break::System}, {3, Break::Page}}};
    std::vector<std::unique_ptr<Command>> headers;
    headers.push_back(changeTimeSignature(song, 2, TimeSignature(3, 4)));
    headers.push_back(changeKeySignature(song, 1, KeySignature(-3, KeyMode::Minor)));
    headers.push_back(changeTripletFeel(song, 1, TripletFeel::Eighth));
    headers.push_back(planAddTempoPoint(song, {.at = {.measure = 3}, .bpm = 92.0}).command);
    headers.push_back(changeSection(song, 0, "Verse"));
    headers.push_back(changeBarline(song, 4, true));
    headers.push_back(changeBreaks(song, LayoutScope::song(), breaks));
    headers.push_back(changeBreaks(song, LayoutScope::ofTrack(1), breaks));
    for (std::unique_ptr<Command>& command : headers) {
        execute(doc, std::move(command));
        CHECK(sameRooms(song, doc.song()));
    }

    SECTION("transposing and retuning move notes, not beats") {
        const Song before = doc.song();
        execute(doc, makeTranspose(doc.song(), Transposition{.semitones = 3}));
        CHECK(sameRooms(before, doc.song()));
        execute(doc, makeRetune(doc.song(),
                                Retuning{.tuning = Tuning::preset("guitar-drop-d").value()}));
        CHECK(sameRooms(before, doc.song()));
        execute(doc, makeRetune(doc.song(), Retuning{.tuning = Tuning::standardGuitar(),
                                                     .capo = 2,
                                                     .keep = Retune::Frets}));
        CHECK(sameRooms(before, doc.song()));
    }

    SECTION("inserted and removed measures and tracks leave the others theirs") {
        const Song before = doc.song();
        execute(doc, std::make_unique<InsertMeasures>(2, 3));
        for (std::size_t t = 0; t < before.trackCount(); ++t) {
            for (std::size_t m = 0; m < before.measureCount(); ++m) {
                const std::size_t now = m < 2 ? m : m + 3;
                CHECK(roomsOf(doc.song().track(t).staff(0).measure(now).voices[0].beats) ==
                      roomsOf(before.track(t).staff(0).measure(m).voices[0].beats));
            }
            CHECK(roomsOf(doc.song().track(t).staff(0).measure(2).voices[0].beats).empty());
        }
        execute(doc, std::make_unique<RemoveMeasures>(2, 3));
        CHECK(sameRooms(before, doc.song()));
        execute(doc, std::make_unique<RemoveTrack>(0));
        execute(doc, std::make_unique<InsertTrack>(1, before.track(0)));
        CHECK(roomsOf(doc.song().track(1).staff(0).measure(4).voices[1].beats) ==
              roomsOf(before.track(0).staff(0).measure(4).voices[1].beats));
        CHECK(roomsOf(doc.song().track(0).staff(1).measure(4).voices[0].beats) ==
              roomsOf(before.track(1).staff(1).measure(4).voices[0].beats));
        doc.undo();
        doc.undo();
        CHECK(sameRooms(before, doc.song()));
    }
}

TEST_CASE("Pasted beats keep their room, pasted-over measures their layouts", "[core][room]") {
    Document doc(roomySong());
    const std::array<std::pair<std::size_t, Break>, 2> breaks{
        {{4, Break::System}, {5, Break::Page}}};
    execute(doc, changeBreaks(doc.song(), LayoutScope::song(), breaks));
    execute(doc, changeBreaks(doc.song(), LayoutScope::ofTrack(0), breaks));
    // Measure 1 of the guitar with other rooms, to tell the copy apart.
    Measure marked = doc.song().track(0).staff(0).measure(1);
    for (Beat& beat : marked.voices[0].beats) {
        beat.room = static_cast<std::int8_t>(beat.room + 20);
    }
    execute(doc, std::make_unique<ReplaceMeasure>(0, 0, 1, marked));
    const Song before = doc.song();
    const MeasureClip clip = copyMeasures(before, 0, 2, 0, 1);

    const auto roomsAt = [](const Song& song, std::size_t m, std::size_t v) {
        return roomsOf(song.track(0).staff(0).measure(m).voices[v].beats);
    };
    const auto breakAt = [](const Song& song, LayoutScope scope, std::size_t m) {
        return song.measureLayout(scope, m).breakBefore;
    };

    SECTION("over the last measures, appending one") {
        execute(doc, makePaste(doc.song(), clip, 5, 0, PasteMode::Replace));
        REQUIRE(doc.song().measureCount() == kMeasures + 1);
        for (std::size_t v = 0; v < 2; ++v) {
            CHECK(roomsAt(doc.song(), 5, v) == roomsAt(before, 0, v));
            CHECK(roomsAt(doc.song(), 6, v) == roomsAt(before, 1, v));
        }
        CHECK(roomsAt(doc.song(), 4, 0) == roomsAt(before, 4, 0));
        for (const LayoutScope scope : {LayoutScope::song(), LayoutScope::ofTrack(0)}) {
            CHECK(breakAt(doc.song(), scope, 4) == Break::System);
            CHECK(breakAt(doc.song(), scope, 5) == Break::Page);   // pasted over
            CHECK(doc.song().measureLayout(scope, 6).isDefault()); // new
        }
    }

    SECTION("into new measures") {
        execute(doc, makePaste(doc.song(), clip, 4, 0, PasteMode::Insert));
        REQUIRE(doc.song().measureCount() == kMeasures + 2);
        for (std::size_t v = 0; v < 2; ++v) {
            CHECK(roomsAt(doc.song(), 4, v) == roomsAt(before, 0, v));
            CHECK(roomsAt(doc.song(), 5, v) == roomsAt(before, 1, v));
            CHECK(roomsAt(doc.song(), 6, v) == roomsAt(before, 4, v));
        }
        for (const LayoutScope scope : {LayoutScope::song(), LayoutScope::ofTrack(0)}) {
            CHECK(doc.song().measureLayout(scope, 4).isDefault());
            CHECK(doc.song().measureLayout(scope, 5).isDefault());
            CHECK(breakAt(doc.song(), scope, 6) == Break::System);
            CHECK(breakAt(doc.song(), scope, 7) == Break::Page);
        }
    }
}

TEST_CASE("A written-out measure repeat plays the room of its measure", "[core][room]") {
    Document doc(roomySong());
    const Song before = doc.song();
    const Caret caret{.measure = 3};
    execute(doc, setMeasureRepeat(doc.song(), caret, 1).command);
    CHECK(roomsOf(doc.song().track(0).staff(0).measure(3).voices[0].beats).empty());
    execute(doc, setMeasureRepeat(doc.song(), caret, 0).command);
    for (std::size_t v = 0; v < 2; ++v) {
        CHECK(roomsOf(doc.song().track(0).staff(0).measure(3).voices[v].beats) ==
              roomsOf(before.track(0).staff(0).measure(2).voices[v].beats));
    }
}

TEST_CASE("A split beat keeps its room on its first part", "[core][room]") {
    Voice voice;
    voice.beats = {Beat{.duration = Duration(NoteValue::Whole),
                        .room = 6,
                        .notes = {Note{.pitch = Pitch(Step::A, 0, 4)}}},
                   Beat{.duration = kQuarter, .room = -2}};
    const auto split = splitBeatAt(voice, Fraction(3, 8));
    REQUIRE(split);
    REQUIRE(voice.beats.size() >= 3);
    CHECK(voice.beats.front().room == 6);
    CHECK(voice.beats.back().room == -2);
    for (std::size_t b = 1; b + 1 < voice.beats.size(); ++b) {
        CHECK(voice.beats[b].room == 0);
    }
}
