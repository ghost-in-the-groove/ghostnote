// SPDX-License-Identifier: AGPL-3.0-or-later
// The compact notation of `ghostnote-cli read` (ADR-0231): what it writes for a
// measure, that the write step reads every measure back as it was, on made-up
// measures and on every corpus file, and that what read prints rebuilds the
// measures read in a song with the same tracks.
#include <ghostnote/core/document.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/validation.hpp>
#include <ghostnote/io/open.hpp>
#include <ghostnote/steps/compact_notation.hpp>
#include <ghostnote/steps/edit_steps.hpp>

#include "../io/rich_song.hpp"
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <exception>
#include <filesystem>
#include <format>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

using ghostnote::steps::measureText;
using ghostnote::steps::parseMeasureText;
using ghostnote::steps::readLines;
using ghostnote::steps::ReadRange;
using ghostnote::steps::runStep;
using ghostnote::steps::StaffMeasure;
using ghostnote::steps::StepState;
using ghostnote::steps::StepSyntaxError;
using namespace ghostnote::core;

namespace {

/// A song made by edit steps.
Song songOf(std::initializer_list<std::string_view> steps) {
    Document doc;
    StepState state;
    for (const std::string_view step : steps) {
        runStep(doc, step, state);
    }
    return doc.song();
}

Note fretted(const Song& song, int string, int fret) {
    return song.track(0).staff(0).frettedNoteAt(0, string, fret);
}

Beat beatOf(Duration duration, std::vector<Note> notes) {
    Beat beat;
    beat.duration = duration;
    beat.notes = std::move(notes);
    return beat;
}

constexpr Duration kQuarter{NoteValue::Quarter};
constexpr Duration kEighth{NoteValue::Eighth};

/// The error a step throws when it is malformed; none when it runs or the
/// song rejects it.
std::optional<StepSyntaxError> syntaxErrorOf(const Song& song, std::string_view step) {
    Document doc(song);
    StepState state;
    try {
        runStep(doc, step, state);
    } catch (const StepSyntaxError& error) {
        return error;
    } catch (const std::exception&) {
        return std::nullopt;
    }
    return std::nullopt;
}

/// Every file of the corpus a song opens from.
std::vector<std::filesystem::path> corpusFiles() {
    std::vector<std::filesystem::path> files;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(GHOSTNOTE_CORPUS_DIR)) {
        const auto extension = entry.path().extension().string();
        if (entry.is_regular_file() && extension != ".py" && extension != ".md") {
            files.push_back(entry.path());
        }
    }
    std::ranges::sort(files);
    return files;
}

/// `song` with its measures as a new song has them: no notes, the default
/// header, no mix changes. Tracks, tunings and the song's info stay.
Song emptied(Song song) {
    for (std::size_t m = 0; m < song.measureCount(); ++m) {
        song.measureHeader(m) = MeasureHeader{};
    }
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        song.setMixChanges(t, {});
        Track& track = song.track(t);
        for (std::size_t s = 0; s < track.staffCount(); ++s) {
            for (std::size_t m = 0; m < song.measureCount(); ++m) {
                track.staff(s).measure(m) = Measure{};
            }
        }
    }
    song.setStartTempo(Tempo{});
    return song;
}

} // namespace

TEST_CASE("Compact notation: a measure in the terms of the edit steps", "[cli][read]") {
    Song song = songOf({"add-track electric-guitar", "append-measures 1"});
    Measure measure;
    Voice& voice = measure.voices[0];
    Beat first = beatOf(kQuarter, {fretted(song, 6, 0)});
    first.notes[0].effects.palmMute = true;
    first.chord = SharedOptional<ChordSymbol>(ChordSymbol{.name = "E5", .diagram = std::nullopt});
    voice.beats.push_back(first);
    const Duration triplet(NoteValue::Eighth, 0, Tuplet(3, 2));
    voice.beats.push_back(beatOf(triplet, {fretted(song, 5, 0)}));
    Beat legato = beatOf(triplet, {fretted(song, 5, 2)});
    legato.notes[0].effects.legatoFromPrevious = true;
    voice.beats.push_back(legato);
    voice.beats.push_back(beatOf(triplet, {fretted(song, 4, 0)}));
    Beat bend = beatOf(kQuarter, {fretted(song, 3, 2)});
    bend.notes[0].effects.bend = BendCurve::bend(200);
    bend.notes[0].effects.vibrato = Vibrato::Slight;
    bend.effects.hairpin = Hairpin::Crescendo;
    voice.beats.push_back(bend);
    Beat rest = beatOf(kQuarter, {});
    rest.effects.fermata = Fermata::Normal;
    voice.beats.push_back(rest);
    song.track(0).staff(0).measure(0) = measure;

    const std::string text = measureText(song, {.track = 0, .staff = 0, .measure = 0});
    CHECK(
        text ==
        R"(4 6:0/pm[chord="E5"] 8*3:2 5:0 5:2/h 4:0 4 3:2/b=bend:200/v[cresc] r[fermata=normal])");
    CHECK(parseMeasureText(song, {.track = 0, .staff = 0, .measure = 0}, text) == measure);

    // Part of the palm on the string.
    measure.voices[0].beats[0].notes[0].effects.palmMute = PalmMute::of(70);
    song.track(0).staff(0).measure(0) = measure;
    const std::string part = measureText(song, {.track = 0, .staff = 0, .measure = 0});
    CHECK(part.starts_with("4 6:0/pm=70["));
    CHECK(parseMeasureText(song, {.track = 0, .staff = 0, .measure = 0}, part) == measure);
    CHECK(syntaxErrorOf(song, "write 0 0 4 6:0/pm=0").has_value());
    CHECK(syntaxErrorOf(song, "write 0 0 4 6:0/pm=101").has_value());

    // A chord, a dynamic held to the next one, a note louder than the rest.
    Measure chords;
    Beat strum = beatOf(kEighth, {fretted(song, 6, 3), fretted(song, 5, 2), fretted(song, 4, 0)});
    for (Note& note : strum.notes) {
        note.effects.dynamic = Dynamic::F;
    }
    strum.notes[2].effects.dynamic = Dynamic::FF;
    strum.effects.strum = Strum::Down;
    chords.voices[0].beats = {strum, strum};
    chords.voices[0].beats[1].effects.strum = Strum::None;
    song.track(0).staff(0).measure(0) = chords;
    CHECK(measureText(song, {.track = 0, .staff = 0, .measure = 0}) ==
          "8 f 6:3+5:2+4:0/ff[strum=down] 6:3+5:2+4:0/ff");
}

TEST_CASE("Compact notation: every mark is written and read back", "[cli][read]") {
    Song song = songOf({"add-track electric-guitar", "add-track piano", "add-track drum-kit",
                        "append-measures 2", "key 1 F major"});
    const StaffMeasure guitar{.track = 0, .staff = 0, .measure = 1};
    Measure measure;
    measure.clef = Clef::Treble8vb;
    measure.tuning = SharedOptional<Tuning>(*Tuning::parse("D2 A2 D3 G3 B3 E4"));
    Voice& voice = measure.voices[0];

    Note note;
    note.pitch = *Pitch::parse("D2");
    note.position = FretPosition{.string = 6, .fret = 0};
    NoteEffects& e = note.effects;
    e.tiedFromPrevious = true;
    e.slideIn = SlideIn::FromBelow;
    e.slideOut = SlideOut::Downwards;
    e.vibrato = Vibrato::Wide;
    e.deadNote = true;
    e.ghost = true;
    e.letRing = true;
    e.staccato = true;
    e.staccatissimo = true;
    e.tenuto = true;
    e.accent = Accent::Marcato;
    e.dynamic = Dynamic::PP;
    e.ornament = Ornament::InvertedTurn;
    e.fingering = Finger::Ring;
    e.pluck = Finger::Index;
    e.velocity = {.mode = VelocityMode::Value, .value = 95};
    e.harmonic = Harmonic{.kind = HarmonicKind::Artificial, .fretTenths = 125};
    e.trill = Trill{.semitones = 2, .speed = NoteValue::Sixteenth};
    e.bend = BendCurve({{.position = 0, .cents = 0},
                        {.position = 30, .cents = 150},
                        {.position = 100, .cents = 50}});
    // Spelled as the key does not: Bb is F major's, A# is written out.
    Note spelled;
    spelled.pitch = *Pitch::parse("A#2");
    spelled.position = FretPosition{.string = 6, .fret = 8};
    spelled.effects.velocity = {.mode = VelocityMode::Offset, .value = -20};

    Beat beat = beatOf(Duration(NoteValue::Sixteenth, 1), {note, spelled});
    beat.room = -3;
    beat.effects.whammyBar = BendCurve::bendRelease(-200);
    beat.effects.pickStroke = PickStroke::Up;
    beat.effects.tremoloPicking = NoteValue::ThirtySecond;
    beat.effects.bassTechnique = BassTechnique::Slap;
    beat.effects.hairpin = Hairpin::Diminuendo;
    beat.effects.fermata = Fermata::Long;
    beat.effects.slur = true;
    beat.effects.ottava = Ottava::QuindicesimaBassa;
    beat.effects.pedal = Pedal::Change;
    beat.effects.breath = Breath::Caesura;
    beat.effects.strum = Strum::Up;
    beat.effects.strumStyle = StrumStyle::Arpeggio;
    beat.effects.strumTiming = {.ticks = 90, .before = 25};
    beat.effects.pickScrape = PickScrape::Down;
    beat.effects.barVibrato = Vibrato::Wide;
    beat.effects.golpe = true;
    beat.effects.fade = Fade::Swell;
    beat.effects.stress = Stress::Fortepiano;
    beat.chord = SharedOptional<ChordSymbol>(
        ChordSymbol{.name = "C/G \"open\"",
                    .diagram = ChordDiagram{.firstFret = 3, .frets = {0, 1, 0, 2, 3, -1}}});
    beat.text = SharedOptional<std::string>(std::string("let, ring [here]"));
    beat.lyrics = SharedOptional<std::vector<Syllable>>(
        std::vector<Syllable>{{.text = "Hel", .hyphen = true, .extend = false},
                              {},
                              {.text = "Oh", .hyphen = false, .extend = true}});
    Note grace = song.track(0).staff(0).frettedNote(5, 2);
    grace.effects.legatoFromPrevious = true;
    beat.graces = {
        Grace{.duration = kEighth, .notes = {grace}, .onBeat = false},
        Grace{.duration = Duration(NoteValue::ThirtySecond), .notes = {grace}, .onBeat = true}};
    voice.beats = {beat, beatOf(Duration(NoteValue::Whole, 0, Tuplet(5, 4)), {})};
    measure.voices[2].beats = {beatOf(Duration(NoteValue::DoubleWhole), {})};
    song.track(0).staff(0).measure(1) = measure;

    const std::string text = measureText(song, guitar);
    INFO(text);
    CHECK(text.starts_with("clef=treble-8vb tuning=D2,A2,D3,G3,B3,E4 16. pp {8,5:2/h/mf}"));
    CHECK(text.find("6:8=A#2/vel=-20") != std::string::npos);
    CHECK(text.find(" | | breve r") != std::string::npos);
    CHECK(parseMeasureText(song, guitar, text) == measure);

    // A simile measure, a piano's second staff, drums by their keys.
    Measure simile;
    simile.repeat = MeasureRepeat::TwoFirst;
    song.track(1).staff(1).measure(0) = simile;
    CHECK(measureText(song, {.track = 1, .staff = 1, .measure = 0}) == "simile=two-first");
    Measure piano;
    piano.voices[0].beats = {beatOf(
        kQuarter, {Note{.pitch = *Pitch::parse("Bb3"), .position = std::nullopt, .effects = {}},
                   Note{.pitch = *Pitch::parse("D4"), .position = std::nullopt, .effects = {}}})};
    song.track(1).staff(1).measure(1) = piano;
    CHECK(measureText(song, {.track = 1, .staff = 1, .measure = 1}) == "4 Bb3+D4");
    Measure drums;
    drums.voices[0].beats = {beatOf(
        kEighth, {Note{.pitch = Pitch::fromMidi(36), .position = std::nullopt, .effects = {}},
                  Note{.pitch = Pitch::fromMidi(42), .position = std::nullopt, .effects = {}}})};
    song.track(2).staff(0).measure(0) = drums;
    CHECK(measureText(song, {.track = 2, .staff = 0, .measure = 0}) == "8 d36+d42");
    auto& played = song.track(2).staff(0).measure(0).voices[0].beats[0];
    played.effects.buzzRoll = true;
    played.notes[1].effects.sticking = Sticking::Left;
    const StaffMeasure kit{.track = 2, .staff = 0, .measure = 0};
    CHECK(measureText(song, kit).find("hand=left") != std::string::npos);
    CHECK(parseMeasureText(song, kit, measureText(song, kit)) == song.track(2).staff(0).measure(0));
    played.effects.buzzRoll = false;
    played.notes[1].effects.sticking = Sticking::None;
    auto& hat = song.track(2).staff(0).measure(0).voices[0].beats[0].notes[1];
    hat.pitch = Pitch::fromMidi(46);
    hat.drumArticulation = 92;
    CHECK(measureText(song, {.track = 2, .staff = 0, .measure = 0}) == "8 d36+d46/hit=92");
    setHatPedal(hat, {20});
    CHECK(measureText(song, kit) == "8 d36+d46/hat=20");
    CHECK(parseMeasureText(song, kit, "8 d36+d42/hat=60").voices[0].beats[0].notes[1] == [] {
        Note half = drumNote(42);
        setHatPedal(half, {60});
        return half;
    }());
    CHECK(parseMeasureText(song, kit, "8 d36+d42/hat=60:127").voices[0].beats[0].notes[1] == [] {
        Note closing = drumNote(42);
        setHatPedal(closing, {.value = 60, .to = 127});
        return closing;
    }());
    setHatPedal(hat, {.value = 20, .to = 90});
    CHECK(measureText(song, kit) == "8 d36+d46/hat=20:90");
    setHatPedal(hat, {20});
    CHECK_THROWS(parseMeasureText(song, kit, "8 d36/hat=60"));
    CHECK_THROWS(parseMeasureText(song, kit, "8 d42/hat=20:128"));
    CHECK_THROWS(parseMeasureText(song, kit, "8 d42/hat=128"));
    for (const StaffMeasure at : {StaffMeasure{.track = 1, .staff = 1, .measure = 0},
                                  StaffMeasure{.track = 1, .staff = 1, .measure = 1},
                                  StaffMeasure{.track = 2, .staff = 0, .measure = 0}}) {
        CHECK(parseMeasureText(song, at, measureText(song, at)) ==
              song.track(at.track).staff(at.staff).measure(at.measure));
    }
}

TEST_CASE("Compact notation: d5 is the note D5 off the drum kit", "[cli][read]") {
    const Song song = songOf({"add-track violin", "append-measures 1"});
    const Measure measure =
        parseMeasureText(song, {.track = 0, .staff = 0, .measure = 0}, "4 c5 d5 d4 r");
    const std::vector<Beat>& beats = measure.voices[0].beats;
    REQUIRE(beats.size() == 4);
    CHECK(beats[1].notes.at(0).pitch == Pitch::parse("D5"));
    CHECK(beats[2].notes.at(0).pitch == Pitch::parse("D4"));
}

TEST_CASE("Compact notation: the write step puts the measure in as one undo step", "[cli][read]") {
    Document doc;
    StepState state;
    for (const std::string_view step :
         {"add-track electric-guitar", "add-track piano", "append-measures 2",
          "write 0 1 8 6:0/pm 6:3 4 5:2+4:2[strum=down] 2 r", "write 1.1 0 1 C3"}) {
        runStep(doc, step, state);
    }
    const Song& song = doc.song();
    const Voice& voice = song.track(0).staff(0).measure(1).voices[0];
    REQUIRE(voice.beats.size() == 4);
    CHECK(voice.beats[0].notes[0].effects.palmMute);
    CHECK(voice.beats[1].notes[0].pitch == *Pitch::parse("G2"));
    CHECK(voice.beats[2].notes.size() == 2);
    CHECK(voice.beats[2].effects.strum == Strum::Down);
    CHECK(voice.beats[3].isRest());
    CHECK(voice.beats[3].duration == Duration(NoteValue::Half));
    CHECK(song.track(1).staff(1).measure(0).voices[0].beats[0].notes[0].pitch ==
          *Pitch::parse("C3"));
    CHECK(doc.undoName() == "Write measure");

    // Writing what is there changes nothing; nothing written empties it.
    const std::size_t steps = doc.undoCount();
    runStep(doc, "write 0 1 8 6:0/pm 6:3 4 5:2+4:2[strum=down] 2 r", state);
    CHECK(doc.undoCount() == steps);
    runStep(doc, "write 0 1", state);
    CHECK(doc.song().track(0).staff(0).measure(1).isEmpty());
    doc.undo();
    CHECK(doc.song().track(0).staff(0).measure(1).voices[0].beats.size() == 4);
}

TEST_CASE("Compact notation: writing a tuning preserves the pitches that follow",
          "[cli][read][integrity]") {
    const Song standard =
        songOf({"add-track electric-guitar", "append-measures 5", "note 0 2 6 0 1",
                "tuning 0 guitar-half-step-down from 3 frets", "note 0 4 6 0 1"});
    Document doc(standard);
    StepState state;
    const auto staff = [&]() -> const Staff& {
        return doc.song().track(0).staff(0);
    };
    const auto note = [&]() -> const Note& {
        return staff().measure(2).voices[0].beats[0].notes[0];
    };
    runStep(doc, "write 0 1 tuning=D2,A2,D3,G3,B3,E4 1 6:0", state);
    CHECK(note().pitch == Pitch::fromMidi(40));
    CHECK(note().position == FretPosition{.string = 6, .fret = 2});
    CHECK(staff().sharedMeasure(4).shares(standard.track(0).staff(0).sharedMeasure(4)));
    CHECK(validate(doc.song()).empty());
    const Song dropD = doc.song();
    doc.undo();
    CHECK(doc.song() == standard);
    doc.redo();
    CHECK(doc.song() == dropD);
    runStep(doc, "write 0 1", state);
    CHECK(doc.song() == standard);
}

TEST_CASE("Compact notation: invalid or unplayable tuning changes are atomic",
          "[cli][read][integrity]") {
    const Song song = songOf(
        {"add-track electric-guitar", "add-track piano", "append-measures 3", "note 0 2 6 0 1"});
    Document doc(song);
    StepState state;
    for (const std::string_view step :
         {"write 0 1 tuning=E2,A2", "write 1 1 tuning=D2,A2,D3,G3,B3,E4",
          "write 0 1 tuning=F2,A2,D3,G3,B3,E4"}) {
        CAPTURE(step);
        CHECK_THROWS(runStep(doc, step, state));
        CHECK(doc.song() == song);
        CHECK_FALSE(doc.canUndo());
    }

    runStep(doc, "write 0 0 tuning=D2,A2,D3,G3,B3,E4 1 6:0", state);
    const Staff& staff = doc.song().track(0).staff(0);
    CHECK(staff.tuning() == Tuning::preset("guitar-drop-d"));
    CHECK_FALSE(staff.measure(0).tuning);
    CHECK(validate(doc.song()).empty());
    doc.undo();
    CHECK(doc.song() == song);
}

TEST_CASE("Compact notation: a malformed measure names the word and what it takes", "[cli][read]") {
    const Song song = songOf({"add-track electric-guitar", "append-measures 1"});
    struct Wrong {
        std::string_view step;
        std::string_view message;
    };
    for (const auto& [step, message] : std::initializer_list<Wrong>{
             {"write 0 0 6:0", "write: a duration before the first beat: 6:0"},
             {"write 0 0 4 r r r r 8", "write: a duration with no beat after it: 8"},
             {"write 0 0 4 r r r 4 | 4 r", "write: a duration with no beat after it: 4"},
             {"write 0 0 4 9:0", "write: string 9: the staff has 6 strings"},
             {"write 0 0 4 6:0/zz", "write: not a note's mark: zz"},
             {"write 0 0 4 6:0[zz]", "write: not a beat's mark: zz"},
             {"write 0 0 4 H4", "write: not a note: H4"},
             {"write 0 0 4 6:0[chord=\"E5]", "write: a quote not closed: 6:0[chord=\"E5]"},
             {"write 0.3 0 4 r", "write: track 0 has no staff 3"},
             {"write 0 0 4 r | | | | 4 r", "write: at most 4 voices"},
             {"write 0 0 clef=sideways", "write: not a clef: sideways"},
             {"write 0 0 4 1:6/hm=natural",
              "write: fret 6 has no natural harmonic: hm=natural:12 says where it is touched"},
             {"write 0 0 4 6:0/vel=0", "write: a velocity is 1 to 127 or +n/-n, not 0"},
             {"write 0 0 4 6:0/vel=128", "write: a velocity is 1 to 127 or +n/-n, not 128"},
             {"write 0 0 4 6:0/vel=+128", "write: a velocity offset is -127 to +127, not +128"},
             {"write 0 0 4 6:0/vel=-128", "write: a velocity offset is -127 to +127, not -128"},
             {"write 0 0 4 6:0/vel=+", "write: a velocity offset is -127 to +127, not +"},
             {"write 0 0 4 6:0/vel=+-5", "write: a velocity offset is -127 to +127, not +-5"},
             {"write 0 0 4 6:0/vel=fast", "write: a velocity is 1 to 127 or +n/-n, not fast"},
             {"write 0 0 4 6:0/vel=", "write: not a note's mark: vel="},
             {"write 0 0 4 6:0/vel", "write: not a note's mark: vel"},
             {"write 0 0 4 6:0/off=7681", "write: a start offset is -7680 to +7680, not 7681"},
             {"write 0 0 4 6:0/off=-7681", "write: a start offset is -7680 to +7680, not -7681"},
             {"write 0 0 4 6:0/off=+", "write: a start offset is -7680 to +7680, not +"},
             {"write 0 0 4 6:0/off=+-5", "write: a start offset is -7680 to +7680, not +-5"},
             {"write 0 0 4 6:0/off=fast", "write: a start offset is -7680 to +7680, not fast"},
             {"write 0 0 4 6:0/off=", "write: not a note's mark: off="},
             {"write 0 0 4 6:0/off", "write: not a note's mark: off"},
             {"write 0 0 4 6:0/plen=0", "write: a played length is 1 to 61440, not 0"},
             {"write 0 0 4 6:0/plen=61441", "write: a played length is 1 to 61440, not 61441"},
             {"write 0 0 4 6:0/plen=-1", "write: a played length is 1 to 61440, not -1"},
             {"write 0 0 4 6:0/plen=+480", "write: not a note's mark: plen="},
             {"write 0 0 4 6:0/plen=fast", "write: a played length is 1 to 61440, not fast"},
             {"write 0 0 4 6:0/plen=", "write: not a note's mark: plen="},
             {"write 0 0 4 6:0/plen", "write: not a note's mark: plen"},
         }) {
        INFO(step);
        const auto error = syntaxErrorOf(song, step);
        REQUIRE(error.has_value());
        CHECK(std::string_view(error->what()) == message);
        CHECK(error->hint().starts_with("write <track>[.<staff>] <m> [<measure>]"));
    }
    const auto mark = syntaxErrorOf(song, "write 0 0 4 6:0/zz");
    REQUIRE(mark.has_value());
    CHECK(std::ranges::find(mark->valid(), "pm") != mark->valid().end());
    CHECK(std::ranges::find(mark->valid(), "vel") != mark->valid().end());
    CHECK(std::ranges::find(mark->valid(), "off") != mark->valid().end());
    CHECK(std::ranges::find(mark->valid(), "plen") != mark->valid().end());
}

TEST_CASE("Compact notation: a harmonic without its fret is the harmonic step's", "[cli][read]") {
    const StaffMeasure at{.track = 0, .staff = 0, .measure = 0};
    const auto first = [](const Measure& measure) {
        return measure.voices[0].beats.at(0).notes.at(0);
    };
    for (const std::string_view kind : {"natural", "artificial", "pinch", "tapped", "semi"}) {
        INFO(kind);
        const std::string step = std::format("harmonic {}", kind);
        const Song song =
            songOf({"add-track electric-guitar", "append-measures 1", "fret 7", step});
        const Note stepped = first(song.track(0).staff(0).measure(0));
        REQUIRE(stepped.effects.harmonic.kind != HarmonicKind::None);
        const Measure written = parseMeasureText(song, at, std::format("4 1:7/hm={} r r r", kind));
        CHECK(first(written).effects.harmonic == stepped.effects.harmonic);
    }

    // A file's harmonic that says no fret is read back as it was.
    Song song = songOf({"add-track electric-guitar", "append-measures 1"});
    Note untouched = fretted(song, 1, 7);
    untouched.effects.harmonic = Harmonic{.kind = HarmonicKind::Natural, .fretTenths = 0};
    song.track(0).staff(0).measure(0).voices[0].beats = {beatOf(kQuarter, {untouched})};
    const std::string text = measureText(song, at);
    CHECK(text == "4 1:7/hm=natural:0");
    CHECK(parseMeasureText(song, at, text) == song.track(0).staff(0).measure(0));
}

TEST_CASE("Compact notation: per-note velocity values and offsets round-trip", "[cli][read]") {
    Song song = songOf({"add-track electric-guitar", "append-measures 1"});
    const StaffMeasure guitar{.track = 0, .staff = 0, .measure = 0};

    Note plain = song.track(0).staff(0).frettedNote(6, 0);
    Note minValue = song.track(0).staff(0).frettedNote(6, 1);
    minValue.effects.velocity = {.mode = VelocityMode::Value, .value = 1};
    Note maxValue = song.track(0).staff(0).frettedNote(6, 2);
    maxValue.effects.velocity = {.mode = VelocityMode::Value, .value = 127};
    Note plusOffset = song.track(0).staff(0).frettedNote(6, 3);
    plusOffset.effects.velocity = {.mode = VelocityMode::Offset, .value = 15};
    Note chordPartner = song.track(0).staff(0).frettedNote(5, 2);
    chordPartner.effects.velocity = {.mode = VelocityMode::Offset, .value = -10};
    Note zeroOffset = song.track(0).staff(0).frettedNote(6, 4);
    zeroOffset.effects.velocity = {.mode = VelocityMode::Offset, .value = 0};
    Note minOffset = song.track(0).staff(0).frettedNote(6, 5);
    minOffset.effects.velocity = {.mode = VelocityMode::Offset, .value = -127};
    Note grace = song.track(0).staff(0).frettedNote(5, 2);
    grace.effects.velocity = {.mode = VelocityMode::Value, .value = 110};

    Beat fourthBeat = beatOf(kEighth, {zeroOffset});
    fourthBeat.graces = {Grace{.duration = kEighth, .notes = {grace}, .onBeat = false}};

    Measure measure;
    measure.voices[0].beats = {
        beatOf(kQuarter, {plain}),
        beatOf(kQuarter, {minValue, maxValue}),
        beatOf(kQuarter, {plusOffset, chordPartner}),
        fourthBeat,
        beatOf(kEighth, {minOffset}),
    };
    song.track(0).staff(0).measure(0) = measure;

    const std::string text = measureText(song, guitar);
    CHECK(text == "4 6:0 6:1/vel=1+6:2/vel=127 6:3/vel=+15+5:2/vel=-10 "
                  "8 {8,5:2/vel=110}6:4/vel=+0 6:5/vel=-127");
    CHECK(parseMeasureText(song, guitar, text) == measure);
    CHECK(parseMeasureText(song, guitar, "4 6:4/vel=-0 2. r")
              .voices[0]
              .beats[0]
              .notes[0]
              .effects.velocity == NoteVelocity{.mode = VelocityMode::Offset, .value = 0});
    CHECK_FALSE(ghostnote::steps::hasMark(measure.voices[0].beats[0], "vel"));
    CHECK(ghostnote::steps::hasMark(measure.voices[0].beats[1], "vel"));
    CHECK(ghostnote::steps::hasMark(measure.voices[0].beats[2], "vel"));
}

TEST_CASE("Compact notation: a trill to a lower note round-trips", "[cli][read]") {
    Song song = songOf({"add-track electric-guitar", "append-measures 1"});
    const StaffMeasure guitar{.track = 0, .staff = 0, .measure = 0};

    Note below = song.track(0).staff(0).frettedNote(5, 2);
    below.effects.trill = Trill{.semitones = -2, .speed = NoteValue::ThirtySecond};
    Note lowest = song.track(0).staff(0).frettedNote(4, 2);
    lowest.effects.trill = Trill{.semitones = -Trill::kMaxSemitones, .speed = NoteValue::Sixteenth};
    Measure measure;
    measure.voices[0].beats = {beatOf(Duration(NoteValue::Half), {below}),
                               beatOf(Duration(NoteValue::Half), {lowest})};
    song.track(0).staff(0).measure(0) = measure;

    const std::string text = measureText(song, guitar);
    CHECK(text == "2 5:2/tr=-2 4:2/tr=-12:16");
    CHECK(parseMeasureText(song, guitar, text) == measure);
    // No trill, or one past an octave either way, is no trill to write.
    for (const std::string_view wrong : {"2 5:2/tr=0 r", "2 5:2/tr=13 r", "2 5:2/tr=-13 r"}) {
        CHECK_THROWS_AS(parseMeasureText(song, guitar, wrong), StepSyntaxError);
    }
}

TEST_CASE("Compact notation: per-note played timing offsets and lengths round-trip",
          "[cli][read]") {
    using ghostnote::core::NoteTiming;
    Song song = songOf({"add-track electric-guitar", "append-measures 1"});
    const StaffMeasure guitar{.track = 0, .staff = 0, .measure = 0};

    Note plain = song.track(0).staff(0).frettedNote(6, 0);
    Note plusOff = song.track(0).staff(0).frettedNote(6, 1);
    plusOff.effects.timing = {.startOffset = 120, .playedLength = 0};
    Note lenOnly = song.track(0).staff(0).frettedNote(5, 2);
    lenOnly.effects.timing = {.startOffset = 0, .playedLength = 480};
    Note both = song.track(0).staff(0).frettedNote(6, 3);
    both.effects.timing = {.startOffset = -7680, .playedLength = 61440};
    Note grace = song.track(0).staff(0).frettedNote(5, 2);
    grace.effects.timing = {.startOffset = 7680, .playedLength = 1};

    Beat graced = beatOf(kQuarter, {both});
    graced.graces = {Grace{.duration = kEighth, .notes = {grace}, .onBeat = false}};

    Measure measure;
    measure.voices[0].beats = {
        beatOf(kQuarter, {plain}),
        beatOf(kQuarter, {plusOff, lenOnly}),
        graced,
    };
    song.track(0).staff(0).measure(0) = measure;

    const std::string text = measureText(song, guitar);
    CHECK(text ==
          "4 6:0 6:1/off=+120+5:2/plen=480 {8,5:2/off=+7680/plen=1}6:3/off=-7680/plen=61440");
    CHECK(parseMeasureText(song, guitar, text) == measure);
    CHECK(parseMeasureText(song, guitar, "4 6:0/off=0 2. r")
              .voices[0]
              .beats[0]
              .notes[0]
              .effects.timing == NoteTiming{});
    CHECK_FALSE(ghostnote::steps::hasMark(measure.voices[0].beats[0], "off"));
    CHECK_FALSE(ghostnote::steps::hasMark(measure.voices[0].beats[0], "plen"));
    CHECK(ghostnote::steps::hasMark(measure.voices[0].beats[1], "off"));
    CHECK(ghostnote::steps::hasMark(measure.voices[0].beats[1], "plen"));
}

namespace {

// Writes each staff's measures of `song` and reads them back.
void checkReadBack(const Song& song) {
    std::size_t measures = 0;
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        for (std::size_t s = 0; s < song.track(t).staffCount(); ++s) {
            for (std::size_t m = 0; m < song.measureCount(); ++m) {
                const StaffMeasure at{.track = t, .staff = s, .measure = m};
                const std::string text = measureText(song, at);
                INFO(std::format("track {} staff {} measure {}: {}", t, s, m, text));
                CHECK(parseMeasureText(song, at, text) == song.track(t).staff(s).measure(m));
                ++measures;
            }
        }
    }
    CHECK(measures > 0);
}

} // namespace

TEST_CASE("Compact notation: every corpus measure is read back as it was", "[cli][read]") {
    {
        // And every part of the model, which the corpus does not all use.
        INFO("the rich song");
        checkReadBack(ghostnote::testing::richSong());
    }
    for (const auto& path : corpusFiles()) {
        INFO(path.filename().string());
        const auto opened = ghostnote::io::openFile(path);
        REQUIRE(opened.has_value());
        checkReadBack(opened->song);
    }
}

TEST_CASE("Compact notation: what read prints rebuilds the measures read", "[cli][read]") {
    for (const auto& path : corpusFiles()) {
        INFO(path.filename().string());
        const auto opened = ghostnote::io::openFile(path);
        REQUIRE(opened.has_value());
        const Song& song = opened->song;
        if (song.measureCount() == 0) {
            continue;
        }
        const std::vector<std::string> lines =
            readLines(song, ReadRange{.first = 0, .last = song.measureCount() - 1, .tracks = {}});
        Document doc(emptied(song));
        StepState state;
        for (const std::string& line : lines) {
            INFO(line);
            runStep(doc, line, state);
        }
        const Song& rebuilt = doc.song();
        CHECK(rebuilt.startTempo().bpm() == std::round(song.startTempo().bpm()));
        for (std::size_t m = 0; m < song.measureCount(); ++m) {
            INFO(std::format("measure {}", m));
            CHECK(rebuilt.measureHeader(m) == song.measureHeader(m));
        }
        for (std::size_t t = 0; t < song.trackCount(); ++t) {
            INFO(std::format("track {}", t));
            CHECK(rebuilt.track(t).mixChanges() == song.track(t).mixChanges());
            for (std::size_t s = 0; s < song.track(t).staffCount(); ++s) {
                for (std::size_t m = 0; m < song.measureCount(); ++m) {
                    CHECK(rebuilt.track(t).staff(s).measure(m) ==
                          song.track(t).staff(s).measure(m));
                }
            }
        }
    }
}

TEST_CASE("Compact notation: read prints the header where it changes, then the staves",
          "[cli][read]") {
    const Song song =
        songOf({"add-track electric-guitar", "add-track piano", "append-measures 3",
                "tuning 0 guitar-drop-d capo 2", "tempo 90", "section 0 Intro", "repeat 0 start",
                "time 1 3/4", "key 2 G major", "repeat 2 end 3", "ending 2 1 2", "sign 2 segno",
                "jump 2 da-capo al-fine", "mix-change 1 2 volume 0.5 at 1/4 gradual",
                "tempo-from 2 100 at 1/2", "write 0 0 1 6:0"});
    CHECK(readLines(song, ReadRange{.first = 0, .last = 2, .tracks = {}}) ==
          std::vector<std::string>{
              "tuning 0 D2 A2 D3 G3 B3 E4 capo 2",
              "tempo 90",
              "section 0 Intro",
              "repeat 0 start",
              "write 0 0 1 6:0",
              "write 1 0",
              "write 1.1 0",
              "time 1 3/4",
              "write 0 1",
              "write 1 1",
              "write 1.1 1",
              "key 2 G major",
              "tempo-from 2 100 at 1/2",
              "repeat 2 end 3",
              "ending 2 1 2",
              "sign 2 segno",
              "jump 2 da-capo al-fine",
              "mix-change 1 2 volume 0.5 at 1/4 gradual",
              "write 0 2",
              "write 1 2",
              "write 1.1 2",
          });
    // A range starts with the time and key in force, unless they are 4/4 and
    // C major; a track chosen alone.
    CHECK(readLines(song, ReadRange{.first = 1, .last = 1, .tracks = {1}}) ==
          std::vector<std::string>{"time 1 3/4", "write 1 1", "write 1.1 1"});
    CHECK(readLines(song, ReadRange{.first = 2, .last = 2, .tracks = {0}}).front() ==
          "tuning 0 D2 A2 D3 G3 B3 E4 capo 2");
}
TEST_CASE("Compact notation: only unambiguous drum source slots can be implicit",
          "[cli][percussion]") {
    auto song = songOf({"add-track drum-kit", "append-measures 1"});
    auto& track = song.track(0);
    DrumKit map;
    map.sources = {{.midi = 42, .id = 42}, {.midi = 38, .id = 38}, {.midi = 38, .id = 38}};
    SharedOptional<DrumKit> kit(std::move(map));
    track.swapDrumKit(kit);
    const StaffMeasure at{.track = 0, .staff = 0, .measure = 0};
    for (const auto text : {"8 d42+d38/src=2", "8 d42/src=0+d38/src=3"}) {
        auto measure = parseMeasureText(song, at, text);
        REQUIRE(measure.voices[0].beats[0].notes.size() == 2);
        track.staff(0).measure(0) = std::move(measure);
        CHECK(measureText(song, at) == text);
    }
    CHECK_THROWS_AS(parseMeasureText(song, at, "8 d42/src=4"), StepSyntaxError);
}
