// SPDX-License-Identifier: AGPL-3.0-or-later
// The sequencer: a song as it is played, in seconds (ADR-0017).
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/song.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using Catch::Matchers::WithinAbs;
using ghostnote::audio::EventKind;
using ghostnote::audio::NoteEvent;
using ghostnote::audio::PlayedMeasure;
using ghostnote::audio::PlayedNote;
using ghostnote::audio::Sequence;
using ghostnote::audio::Touch;
using ghostnote::core::Accent;
using ghostnote::core::Beat;
using ghostnote::core::BendCurve;
using ghostnote::core::Duration;
using ghostnote::core::Dynamic;
using ghostnote::core::Fermata;
using ghostnote::core::Fraction;
using ghostnote::core::HarmonicKind;
using ghostnote::core::Instrument;
using ghostnote::core::InstrumentKind;
using ghostnote::core::Note;
using ghostnote::core::NoteValue;
using ghostnote::core::NoteVelocity;
using ghostnote::core::Ornament;
using ghostnote::core::Pedal;
using ghostnote::core::Pitch;
using ghostnote::core::SlideIn;
using ghostnote::core::SlideOut;
using ghostnote::core::Song;
using ghostnote::core::Staff;
using ghostnote::core::Tempo;
using ghostnote::core::TempoChange;
using ghostnote::core::TimeSignature;
using ghostnote::core::Track;
using ghostnote::core::TrackMix;
using ghostnote::core::Trill;
using ghostnote::core::TripletFeel;
using ghostnote::core::Tuning;
using ghostnote::core::VelocityMode;
using ghostnote::core::Vibrato;

namespace {

constexpr double kEpsilon = 1e-9;

// `measures` measures of 4/4 at quarter = 120 (two seconds each) on a piano.
Song pianoSong(std::size_t measures) {
    Song song;
    song.addTrack(
        Track("Piano", Instrument{.name = "Piano", .kind = InstrumentKind::Keyboard}, {Staff{}}));
    song.appendMeasures(measures);
    return song;
}

Note note(int key, bool tied = false) {
    Note result{.pitch = Pitch::fromMidi(key)};
    result.effects.tiedFromPrevious = tied;
    return result;
}

Beat beat(NoteValue value, std::vector<Note> notes = {}) {
    return Beat{.duration = Duration(value), .notes = std::move(notes)};
}

std::vector<Beat>& voice(Song& song, std::size_t measure, std::size_t v = 0) {
    return song.track(0).staff(0).measure(measure).voices.at(v).beats;
}

// `measures` measures of 4/4 at quarter = 120 on a guitar in standard tuning.
Song guitarSong(std::size_t measures) {
    Song song;
    song.addTrack(Track("Guitar", Instrument{.name = "Guitar", .kind = InstrumentKind::Fretted},
                        {Staff(ghostnote::core::Clef::Treble8vb, Tuning::preset("guitar"))}));
    song.appendMeasures(measures);
    return song;
}

Note fretted(const Song& song, int string, int fret) {
    return song.track(0).staff(0).frettedNote(string, fret);
}

std::vector<int> velocities(const Sequence& sequence) {
    std::vector<int> result;
    for (const PlayedNote& note : sequence.notes()) {
        result.push_back(note.velocity);
    }
    return result;
}

std::vector<int> keys(const Sequence& sequence) {
    std::vector<int> result;
    for (const PlayedNote& note : sequence.notes()) {
        result.push_back(note.key);
    }
    return result;
}

std::vector<Touch> touches(const Sequence& sequence) {
    std::vector<Touch> result;
    for (const PlayedNote& note : sequence.notes()) {
        result.push_back(note.touch);
    }
    return result;
}

// An event as `kind time key value`: velocity for notes, cents and glide in
// milliseconds for pitch changes, so a whole list compares at once.
struct Event {
    EventKind kind = EventKind::NoteOn;
    double time = 0.0;
    int key = 0;
    int cents = 0;
    double glide = 0.0;
    friend bool operator==(const Event& a, const Event& b) {
        return a.kind == b.kind && std::abs(a.time - b.time) < 1e-6 && a.key == b.key &&
               a.cents == b.cents && std::abs(a.glide - b.glide) < 1e-6;
    }
};

} // namespace

// Failed comparisons print the events as `kind time key cents glide`.
template <>
struct Catch::StringMaker<Event> {
    static std::string convert(const Event& event) {
        constexpr std::array<const char*, 3> kKinds{"off", "on", "pitch"};
        return std::format("{} {:.4f} {} {} {:.4f}",
                           kKinds.at(static_cast<std::size_t>(event.kind)), event.time, event.key,
                           event.cents, event.glide);
    }
};

namespace {

Event on(double time, int key) {
    return {.kind = EventKind::NoteOn, .time = time, .key = key};
}

Event off(double time, int key) {
    return {.kind = EventKind::NoteOff, .time = time, .key = key};
}

Event pitch(double time, int key, int cents, double glide = 0.0) {
    return {.kind = EventKind::Pitch, .time = time, .key = key, .cents = cents, .glide = glide};
}

// A note joined to the voice struck as `key`, `cents` above it (ADR-0070).
Event joined(double time, int key, int cents) {
    return {.kind = EventKind::Legato, .time = time, .key = key, .cents = cents};
}

std::vector<Event> eventsOf(const Sequence& sequence) {
    std::vector<Event> result;
    for (const NoteEvent& event : sequence.events()) {
        result.push_back({.kind = event.kind,
                          .time = event.time,
                          .key = event.note.key,
                          .cents = event.cents,
                          .glide = static_cast<double>(event.glide)});
    }
    return result;
}

std::vector<std::size_t> writtenOrder(const Sequence& sequence) {
    std::vector<std::size_t> order;
    for (const PlayedMeasure& measure : sequence.measures()) {
        order.push_back(measure.measure);
    }
    return order;
}

} // namespace

TEST_CASE("Sequence: measures and notes in seconds from the tempo", "[audio][sequence]") {
    Song song = pianoSong(2);
    voice(song, 0) = {beat(NoteValue::Quarter, {note(60)}), beat(NoteValue::Quarter),
                      beat(NoteValue::Half, {note(64), note(67)})};
    voice(song, 1) = {beat(NoteValue::Whole, {note(72)})};
    const Sequence sequence(song);

    CHECK(writtenOrder(sequence) == std::vector<std::size_t>{0, 1});
    CHECK_THAT(sequence.measures()[1].start, WithinAbs(2.0, kEpsilon));
    CHECK_THAT(sequence.measures()[1].end, WithinAbs(4.0, kEpsilon));
    CHECK_THAT(sequence.duration(), WithinAbs(4.0, kEpsilon));

    const auto& notes = sequence.notes();
    REQUIRE(notes.size() == 4);
    CHECK(notes[0].key == 60);
    CHECK_THAT(notes[0].start, WithinAbs(0.0, kEpsilon));
    CHECK_THAT(notes[0].end, WithinAbs(0.5, kEpsilon));
    CHECK(notes[1].key == 64);
    CHECK(notes[2].key == 67);
    CHECK_THAT(notes[2].start, WithinAbs(1.0, kEpsilon));
    CHECK_THAT(notes[2].end, WithinAbs(2.0, kEpsilon));
    CHECK(notes[3].key == 72);
    CHECK(notes[3].pass == 1);
    CHECK_THAT(notes[3].end, WithinAbs(4.0, kEpsilon));
}

TEST_CASE("Sequence: the same when only the mix or the title changes", "[audio][sequence]") {
    Song song = pianoSong(2);
    voice(song, 0) = {beat(NoteValue::Whole, {note(60)})};
    const Sequence before(song);

    Song mixed = song;
    mixed.track(0).setMix(TrackMix{.volume = 0.3, .pan = -1.0, .mute = true});
    mixed.info().title = "Another title";
    CHECK(Sequence(mixed) == before);

    Song edited = song;
    voice(edited, 1) = {beat(NoteValue::Whole, {note(62)})};
    CHECK_FALSE(Sequence(edited) == before);
}

TEST_CASE("Sequence: repeats play their measures again", "[audio][sequence]") {
    // |: 0 :| 1
    Song song = pianoSong(2);
    song.measureHeader(0).repeatStart = true;
    song.measureHeader(0).repeatTimes = 2;
    voice(song, 0) = {beat(NoteValue::Whole, {note(60)})};
    voice(song, 1) = {beat(NoteValue::Whole, {note(62)})};
    const Sequence sequence(song);

    CHECK(writtenOrder(sequence) == std::vector<std::size_t>{0, 0, 1});
    CHECK_THAT(sequence.duration(), WithinAbs(6.0, kEpsilon));
    const auto& notes = sequence.notes();
    REQUIRE(notes.size() == 3);
    CHECK(notes[0].key == 60);
    CHECK(notes[0].pass == 0);
    CHECK(notes[1].key == 60);
    CHECK(notes[1].pass == 1);
    CHECK_THAT(notes[1].start, WithinAbs(2.0, kEpsilon));
    CHECK(notes[2].key == 62);
    CHECK_THAT(notes[2].start, WithinAbs(4.0, kEpsilon));
}

TEST_CASE("Sequence: every played note knows where it is written", "[audio][sequence]") {
    // ADR-0211: "pass measure.beat[ grace g].note[ string s]" for each played
    // note, in the order they are played.
    const auto places = [](const Sequence& sequence) {
        std::vector<std::string> result;
        for (const PlayedNote& played : sequence.notes()) {
            result.push_back(std::format(
                "{} {}.{}{}.{}{}", played.pass, played.measure, played.beat,
                played.grace != 0 ? std::format(" grace {}", played.grace - 1) : std::string(),
                played.note,
                played.string != 0 ? std::format(" string {}", static_cast<int>(played.string))
                                   : std::string()));
        }
        return result;
    };
    // The link costs a played note no room: it stays 64 bytes.
    STATIC_REQUIRE(sizeof(PlayedNote) == 64);

    // Plain notes: a chord's notes by their place in the beat, not their pitch.
    Song song = pianoSong(2);
    voice(song, 0) = {beat(NoteValue::Quarter, {note(60)}), beat(NoteValue::Quarter),
                      beat(NoteValue::Half, {note(67), note(64)})};
    voice(song, 1) = {beat(NoteValue::Half, {note(62)}), beat(NoteValue::Half, {note(62)})};
    CHECK(places(Sequence(song)) ==
          std::vector<std::string>{"0 0.0.0", "0 0.2.1", "0 0.2.0", "1 1.0.0", "1 1.1.0"});

    // A tied chain plays as one note, its first; repeats play the same notes
    // again in another pass.
    voice(song, 0) = {beat(NoteValue::Half), beat(NoteValue::Half, {note(60)})};
    voice(song, 1) = {beat(NoteValue::Half, {note(60, true)}), beat(NoteValue::Half, {note(62)})};
    CHECK(places(Sequence(song)) == std::vector<std::string>{"0 0.1.0", "1 1.1.0"});
    song.measureHeader(0).repeatStart = true;
    song.measureHeader(1).repeatTimes = 2;
    CHECK(places(Sequence(song)) ==
          std::vector<std::string>{"0 0.1.0", "1 1.1.0", "2 0.1.0", "3 1.1.0"});

    // A measure repeat plays the notes written in the measure it repeats.
    Song simile = pianoSong(2);
    voice(simile, 0) = {beat(NoteValue::Whole, {note(60)})};
    simile.track(0).staff(0).measure(1).repeat = ghostnote::core::MeasureRepeat::One;
    const Sequence repeated(simile);
    REQUIRE(writtenOrder(repeated) == std::vector<std::size_t>{0, 1});
    CHECK(places(repeated) == std::vector<std::string>{"0 0.0.0", "1 0.0.0"});

    // Every attack of a trill (and of tremolo picking or an ornament) points
    // at its one written note; a grace note at its place in the beat's graces.
    Song ornamented = pianoSong(1);
    Note trilled = note(64);
    trilled.effects.trill = Trill{.semitones = 1, .speed = NoteValue::Eighth};
    Beat graced = beat(NoteValue::Quarter, {note(60)});
    graced.graces = {
        ghostnote::core::Grace{.duration = Duration(NoteValue::Sixteenth), .notes = {note(67)}},
        ghostnote::core::Grace{.duration = Duration(NoteValue::Sixteenth),
                               .notes = {note(65), note(69)}}};
    voice(ornamented, 0) = {beat(NoteValue::Half, {trilled}), beat(NoteValue::Quarter, {note(72)}),
                            graced};
    const Sequence trill(ornamented);
    CHECK(keys(trill) == std::vector<int>{64, 65, 64, 65, 72, 67, 65, 69, 60});
    CHECK(places(trill) == std::vector<std::string>{"0 0.0.0", "0 0.0.0", "0 0.0.0", "0 0.0.0",
                                                    "0 0.1.0", "0 0.2 grace 0.0", "0 0.2 grace 1.0",
                                                    "0 0.2 grace 1.1", "0 0.2.0"});

    // On a fretted staff, each note's string; a strum strikes the notes of
    // its beat in its own order, each still at its own place.
    Song guitar = guitarSong(1);
    voice(guitar, 0) = {beat(
        NoteValue::Whole, {fretted(guitar, 4, 2), fretted(guitar, 6, 0), fretted(guitar, 5, 2)})};
    voice(guitar, 0)[0].effects.strum = ghostnote::core::Strum::Down;
    CHECK(places(Sequence(guitar)) ==
          std::vector<std::string>{"0 0.0.1 string 6", "0 0.0.2 string 5", "0 0.0.0 string 4"});
}

TEST_CASE("Sequence: the played measure at a time", "[audio][sequence]") {
    // |: 0 :| 1, two seconds each: played 0 (0-2 s), 0 (2-4 s), 1 (4-6 s).
    Song song = pianoSong(2);
    song.measureHeader(0).repeatStart = true;
    song.measureHeader(0).repeatTimes = 2;
    const Sequence sequence(song);
    CHECK(sequence.playedMeasureAt(-1.0) == 0);
    CHECK(sequence.playedMeasureAt(0.0) == 0);
    CHECK(sequence.playedMeasureAt(1.999) == 0);
    CHECK(sequence.playedMeasureAt(2.0) == 1);
    CHECK(sequence.playedMeasureAt(5.5) == 2);
    CHECK(sequence.playedMeasureAt(6.0) == 2); // the end belongs to the last measure
    CHECK(sequence.playedMeasureAt(60.0) == 3);
    CHECK(Sequence(pianoSong(0)).playedMeasureAt(0.0) == 0);
}

TEST_CASE("Sequence: a time in a measure the first time it is played", "[audio][sequence]") {
    // |: 0 :| 1, two seconds each: played 0 (0-2 s), 0 (2-4 s), 1 (4-6 s).
    Song song = pianoSong(2);
    song.measureHeader(0).repeatStart = true;
    song.measureHeader(0).repeatTimes = 2;
    const Sequence sequence(song);
    REQUIRE(sequence.secondsAt(0, 0.0).has_value());
    CHECK_THAT(*sequence.secondsAt(0, 0.0), WithinAbs(0.0, kEpsilon));
    CHECK_THAT(*sequence.secondsAt(0, 0.5), WithinAbs(1.0, kEpsilon));
    CHECK_THAT(*sequence.secondsAt(1, 0.25), WithinAbs(4.5, kEpsilon));
    CHECK_THAT(*sequence.secondsAt(1, 2.0), WithinAbs(6.0, kEpsilon)); // clamped to the measure
    CHECK_FALSE(sequence.secondsAt(2, 0.0).has_value());               // never played
}

TEST_CASE("Sequence: a passage plays from the first time its first measure does",
          "[audio][sequence]") {
    // |: 0 :| 1 2, two seconds each: played 0 (0-2 s), 0 (2-4 s), 1 (4-6 s), 2 (6-8 s).
    Song song = pianoSong(3);
    song.measureHeader(0).repeatStart = true;
    song.measureHeader(0).repeatTimes = 2;
    const Sequence sequence(song);
    const auto passage = [&sequence](std::size_t first, std::size_t last) {
        const auto span = sequence.passage(first, last);
        REQUIRE(span.has_value());
        return *span;
    };
    CHECK_THAT(passage(0, 0).first, WithinAbs(0.0, kEpsilon));
    CHECK_THAT(passage(0, 0).second, WithinAbs(2.0, kEpsilon)); // the first time through
    CHECK_THAT(passage(0, 1).second, WithinAbs(6.0, kEpsilon)); // the repeat inside it
    CHECK_THAT(passage(1, 2).first, WithinAbs(4.0, kEpsilon));
    CHECK_THAT(passage(1, 2).second, WithinAbs(8.0, kEpsilon));
    CHECK_FALSE(sequence.passage(3, 3).has_value()); // never played
    CHECK_FALSE(sequence.passage(2, 1).has_value()); // 1 never plays after 2
}

TEST_CASE("Sequence: where playback leaves the order of the page", "[audio][sequence]") {
    // |: 0 | 1 (1.) :| 2 (2.) | 3: played 0 1 0 2 3.
    Song song = pianoSong(4);
    song.measureHeader(0).repeatStart = true;
    song.measureHeader(1).alternateEndings = 0b01;
    song.measureHeader(1).repeatTimes = 2;
    song.measureHeader(2).alternateEndings = 0b10;
    const Sequence sequence(song);
    REQUIRE(writtenOrder(sequence) == std::vector<std::size_t>{0, 1, 0, 2, 3});
    CHECK_FALSE(sequence.jumpAfter(0).has_value());                // 1 follows 0
    CHECK(sequence.jumpAfter(1) == std::optional<std::size_t>{0}); // back to the start
    CHECK(sequence.jumpAfter(2) == std::optional<std::size_t>{2}); // over the first ending
    CHECK_FALSE(sequence.jumpAfter(3).has_value());
    CHECK_FALSE(sequence.jumpAfter(4).has_value()); // the last
    CHECK_FALSE(sequence.jumpAfter(5).has_value()); // past the end
    CHECK_FALSE(Sequence(Song{}).jumpAfter(0).has_value());
}

TEST_CASE("Sequence: every measure keeps the tempo written there", "[audio][sequence]") {
    // |: 0 | 1 (quarter = 60) :|: back at the start, quarter = 120 again.
    Song song = pianoSong(2);
    song.measureHeader(0).repeatStart = true;
    song.measureHeader(1).repeatTimes = 2;
    song.measureHeader(1).tempoChanges.push_back(TempoChange{.tempo = Tempo(60.0)});
    voice(song, 1) = {beat(NoteValue::Half), beat(NoteValue::Half, {note(65)})};
    const Sequence sequence(song);

    CHECK(writtenOrder(sequence) == std::vector<std::size_t>{0, 1, 0, 1});
    std::vector<double> starts;
    for (const PlayedMeasure& measure : sequence.measures()) {
        starts.push_back(measure.start);
    }
    REQUIRE(starts.size() == 4);
    CHECK_THAT(starts[1], WithinAbs(2.0, kEpsilon));
    CHECK_THAT(starts[2], WithinAbs(6.0, kEpsilon));
    CHECK_THAT(starts[3], WithinAbs(8.0, kEpsilon));
    CHECK_THAT(sequence.duration(), WithinAbs(12.0, kEpsilon));
    const auto& notes = sequence.notes();
    REQUIRE(notes.size() == 2);
    CHECK_THAT(notes[0].start, WithinAbs(4.0, kEpsilon));
    CHECK_THAT(notes[0].end, WithinAbs(6.0, kEpsilon));
    CHECK_THAT(notes[1].start, WithinAbs(10.0, kEpsilon));

    SECTION("a tempo change inside a measure") {
        Song inside = pianoSong(1);
        inside.measureHeader(0).tempoChanges.push_back(
            TempoChange{.offset = Fraction(1, 2), .tempo = Tempo(60.0)});
        voice(inside, 0) = {beat(NoteValue::Whole, {note(60)})};
        const Sequence played(inside);
        CHECK_THAT(played.duration(), WithinAbs(3.0, kEpsilon)); // 1 s, then 2 s
        REQUIRE(played.notes().size() == 1);
        CHECK_THAT(played.notes()[0].end, WithinAbs(3.0, kEpsilon));
    }
}

TEST_CASE("Sequence: a gradual tempo change speeds the notes up on the way", "[audio][sequence]") {
    // ADR-0082: quarter = 60 to 120 over the second measure; its quarter
    // notes start at 4 ln(1 + x/4) seconds into it, x the quarters before.
    Song song = pianoSong(3);
    song.setStartTempo(Tempo(60.0));
    song.measureHeader(1).tempoChanges.push_back(
        TempoChange{.tempo = Tempo(60.0), .gradual = true});
    song.measureHeader(2).tempoChanges.push_back(TempoChange{.tempo = Tempo(120.0)});
    voice(song, 1) = {beat(NoteValue::Quarter, {note(60)}), beat(NoteValue::Quarter, {note(62)}),
                      beat(NoteValue::Quarter, {note(64)}), beat(NoteValue::Quarter, {note(65)})};
    const Sequence sequence(song);
    const auto& notes = sequence.notes();
    REQUIRE(notes.size() == 4);
    for (std::size_t i = 0; i < 4; ++i) {
        const double x = static_cast<double>(i);
        CHECK_THAT(notes[i].start, WithinAbs(4.0 + 4.0 * std::log(1.0 + x / 4.0), kEpsilon));
    }
    CHECK_THAT(notes[3].end, WithinAbs(4.0 + 4.0 * std::log(2.0), kEpsilon));
    REQUIRE(sequence.measures().size() == 3);
    CHECK_THAT(sequence.measures()[2].start, WithinAbs(4.0 + 4.0 * std::log(2.0), kEpsilon));
    CHECK_THAT(sequence.duration(), WithinAbs(6.0 + 4.0 * std::log(2.0), kEpsilon));
    // Played at half speed, every time doubles.
    const Sequence slow(song, {.speed = 0.5});
    CHECK_THAT(slow.duration(), WithinAbs(2.0 * sequence.duration(), kEpsilon));
}

TEST_CASE("Sequence: a fermata holds its beat and what sounds under it", "[audio][sequence]") {
    // ADR-0085: at quarter = 60, a half note under a fermata lasts 4 s instead
    // of 2; the music after it comes 2 s later, also on the next pass of a
    // repeat, and the metronome slows with it; a count-in does not.
    Song song = pianoSong(2);
    song.setStartTempo(Tempo(60.0));
    song.measureHeader(0).repeatStart = true;
    song.measureHeader(0).repeatTimes = 2;
    Beat held = beat(NoteValue::Half, {note(64)});
    held.effects.fermata = Fermata::Normal;
    voice(song, 0) = {beat(NoteValue::Quarter, {note(60)}), beat(NoteValue::Quarter, {note(62)}),
                      held};
    voice(song, 1) = {beat(NoteValue::Whole, {note(65)})};
    const Sequence sequence(song, {.metronome = true});
    const auto& notes = sequence.notes();
    REQUIRE(notes.size() == 7);
    CHECK_THAT(notes[2].start, WithinAbs(2.0, kEpsilon));
    CHECK_THAT(notes[2].end, WithinAbs(6.0, kEpsilon));
    CHECK_THAT(notes[3].start, WithinAbs(6.0, kEpsilon)); // the second pass
    CHECK_THAT(notes[5].end, WithinAbs(12.0, kEpsilon));
    CHECK_THAT(notes[6].start, WithinAbs(12.0, kEpsilon));
    CHECK_THAT(sequence.duration(), WithinAbs(16.0, kEpsilon));
    CHECK_THAT(sequence.countInAt(3.0).interval, WithinAbs(1.0, kEpsilon));
    // Clicks on the four beats: the last two 2 s apart.
    std::vector<double> clicks;
    for (const NoteEvent& event : sequence.events()) {
        if (event.kind == EventKind::NoteOn && event.track == sequence.metronomeTrack() &&
            event.time < 6.0) {
            clicks.push_back(event.time);
        }
    }
    REQUIRE(clicks.size() == 4);
    CHECK_THAT(clicks[2], WithinAbs(2.0, kEpsilon));
    CHECK_THAT(clicks[3], WithinAbs(4.0, kEpsilon));
}

TEST_CASE("Sequence: tied notes sound for their whole written length", "[audio][sequence]") {
    Song song = pianoSong(2);
    song.measureHeader(1).tempoChanges.push_back(TempoChange{.tempo = Tempo(60.0)});
    voice(song, 0) = {beat(NoteValue::Half), beat(NoteValue::Half, {note(60)})};
    voice(song, 1) = {beat(NoteValue::Quarter, {note(60, true)})};
    const Sequence sequence(song);
    REQUIRE(sequence.notes().size() == 1);
    const PlayedNote& tied = sequence.notes()[0];
    CHECK_THAT(tied.start, WithinAbs(1.0, kEpsilon));
    CHECK_THAT(tied.end, WithinAbs(3.0, kEpsilon)); // 1 s at 120, then 1 s at 60
}

TEST_CASE("Sequence: a stored tie leaves the gap before the next measure silent",
          "[audio][sequence][integrity]") {
    Song song = pianoSong(2);
    voice(song, 0) = {beat(NoteValue::Quarter, {note(60)})};
    voice(song, 1) = {beat(NoteValue::Quarter, {note(60, true)})};
    const Sequence sequence(song);
    const auto& events = sequence.events();
    REQUIRE(events.size() == 4);
    CHECK(events[1].kind == EventKind::NoteOff);
    CHECK_THAT(events[1].time, WithinAbs(0.5, kEpsilon));
    CHECK(events[2].kind == EventKind::NoteOn);
    CHECK_THAT(events[2].time, WithinAbs(2.0, kEpsilon));
}

TEST_CASE("Sequence: note events for a synthesizer", "[audio][sequence]") {
    // Two voices strike the same key while it sounds: it is struck again and
    // released when the last of its notes ends.
    Song song = pianoSong(1);
    voice(song, 0, 0) = {beat(NoteValue::Whole, {note(60)})};
    voice(song, 0, 1) = {beat(NoteValue::Quarter), beat(NoteValue::Quarter, {note(60)}),
                         beat(NoteValue::Quarter, {note(64)})};
    const Sequence sequence(song);
    const auto& events = sequence.events();
    REQUIRE(events.size() == 6);
    const auto is = [](const NoteEvent& event, double time, EventKind kind, int key) {
        return event.time > time - kEpsilon && event.time < time + kEpsilon && event.kind == kind &&
               event.note.key == key && event.track == 0;
    };
    CHECK(is(events[0], 0.0, EventKind::NoteOn, 60));
    CHECK(is(events[1], 0.5, EventKind::NoteOff, 60)); // struck again
    CHECK(is(events[2], 0.5, EventKind::NoteOn, 60));
    CHECK(is(events[3], 1.0, EventKind::NoteOn, 64));
    CHECK(is(events[4], 1.5, EventKind::NoteOff, 64));
    CHECK(is(events[5], 2.0, EventKind::NoteOff, 60)); // the whole note ends
    CHECK(events[0].note.velocity == sequence.notes()[0].velocity);

    // One track: its own events are the same, in the same order.
    CHECK(sequence.eventCount() == events.size());
    CHECK(std::ranges::equal(sequence.trackEvents(0), events));
    CHECK(sequence.trackEvents(1).empty());
}

TEST_CASE("Sequence: an empty song plays nothing", "[audio][sequence]") {
    const Sequence sequence{Song{}};
    CHECK(sequence.measures().empty());
    CHECK(sequence.notes().empty());
    CHECK(sequence.events().empty());
    CHECK(sequence.duration() == 0.0);
}

TEST_CASE("Sequence: a note tied across an end repeat sounds into the measure played next",
          "[audio][sequence]") {
    // |: 0 | 1 :| 2, a note in measure 1 tied into measure 2.
    Song song = pianoSong(3);
    song.measureHeader(0).repeatStart = true;
    song.measureHeader(1).repeatTimes = 2;
    voice(song, 1) = {beat(NoteValue::Half), beat(NoteValue::Half, {note(67)})};
    voice(song, 2) = {beat(NoteValue::Quarter, {note(67, true)})};
    const Sequence sequence(song);
    CHECK(writtenOrder(sequence) == std::vector<std::size_t>{0, 1, 0, 1, 2});
    const auto& notes = sequence.notes();
    REQUIRE(notes.size() == 2);
    CHECK_THAT(notes[0].start, WithinAbs(3.0, kEpsilon));
    CHECK_THAT(notes[0].end, WithinAbs(4.5, kEpsilon)); // over the start of measure 0
    CHECK_THAT(notes[1].start, WithinAbs(7.0, kEpsilon));
    CHECK_THAT(notes[1].end, WithinAbs(8.5, kEpsilon)); // into measure 2
}

TEST_CASE("Sequence: a key struck by two voices at once is struck once", "[audio][sequence]") {
    Song song = pianoSong(1);
    voice(song, 0, 0) = {beat(NoteValue::Whole, {note(60)})};
    voice(song, 0, 1) = {beat(NoteValue::Quarter, {note(60)})};
    const Sequence sequence(song);
    REQUIRE(sequence.events().size() == 2);
    CHECK(sequence.events()[0].kind == EventKind::NoteOn);
    CHECK(sequence.events()[1].kind == EventKind::NoteOff);
    CHECK_THAT(sequence.events()[1].time, WithinAbs(2.0, kEpsilon));
}

// Articulations (ADR-0022).
TEST_CASE("Sequence: accents, marcato and ghost notes play louder or softer by dynamics",
          "[audio][sequence][articulation]") {
    Song song = pianoSong(2);
    const auto with = [](int key, Accent accent, bool ghost, Dynamic dynamic = Dynamic::MF) {
        Note result = note(key);
        result.effects.accent = accent;
        result.effects.ghost = ghost;
        result.effects.dynamic = dynamic;
        return result;
    };
    voice(song, 0) = {beat(NoteValue::Quarter, {with(60, Accent::Accent, false)}),
                      beat(NoteValue::Quarter, {with(62, Accent::Marcato, false)}),
                      beat(NoteValue::Quarter, {with(64, Accent::None, true)}),
                      beat(NoteValue::Quarter, {with(65, Accent::Marcato, false, Dynamic::FFF)})};
    voice(song, 1) = {beat(NoteValue::Half, {with(67, Accent::Accent, true)}),
                      beat(NoteValue::Half, {with(69, Accent::None, true, Dynamic::PPP)})};
    const Sequence sequence(song);
    // mf is 80; one dynamic is 16; the velocity stays within 1..127.
    CHECK(velocities(sequence) == std::vector<int>{96, 112, 48, 127, 64, 1});
    CHECK(sequence.events().front().note.velocity == 96);
}

TEST_CASE("Sequence: staccato notes sound half their written length",
          "[audio][sequence][articulation]") {
    Song song = pianoSong(1);
    Note shortened = note(60);
    shortened.effects.staccato = true;
    voice(song, 0) = {beat(NoteValue::Half, {shortened}), beat(NoteValue::Half, {note(62)})};
    const Sequence sequence(song);
    REQUIRE(sequence.notes().size() == 2);
    CHECK_THAT(sequence.notes()[0].end, WithinAbs(0.5, kEpsilon));
    CHECK_THAT(sequence.notes()[1].start, WithinAbs(1.0, kEpsilon));
    CHECK_THAT(sequence.notes()[1].end, WithinAbs(2.0, kEpsilon));
}

TEST_CASE("Sequence: a triplet feel plays pairs of eighths long and short",
          "[audio][sequence][feel]") {
    // ADR-0104: at quarter = 120, the first eighth of each quarter lasts a
    // third of a second and the second a sixth; the quarter and the next
    // measure play straight.
    Song song = pianoSong(2);
    song.measureHeader(0).tripletFeel = TripletFeel::Eighth;
    const Beat eighth = beat(NoteValue::Eighth, {note(60)});
    voice(song, 0) = {eighth, eighth, eighth, eighth, beat(NoteValue::Half, {note(64)})};
    voice(song, 1) = {eighth, eighth};
    const Sequence sequence(song);
    const auto& notes = sequence.notes();
    REQUIRE(notes.size() == 7);
    const std::array starts{0.0, 1.0 / 3.0, 0.5, 0.5 + 1.0 / 3.0, 1.0, 2.0, 2.25};
    const std::array ends{1.0 / 3.0, 0.5, 0.5 + 1.0 / 3.0, 1.0, 2.0, 2.25, 2.5};
    for (std::size_t i = 0; i < notes.size(); ++i) {
        CAPTURE(i);
        CHECK_THAT(notes[i].start, WithinAbs(starts[i], kEpsilon));
        CHECK_THAT(notes[i].end, WithinAbs(ends[i], kEpsilon));
    }
    CHECK_THAT(sequence.duration(), WithinAbs(4.0, kEpsilon));
}

TEST_CASE("Sequence: portato notes sound three quarters of their length, tenuto ones all of it",
          "[audio][sequence][articulation]") {
    // ADR-0088: a tenuto with a staccato is portato, detached but not short.
    Song song = pianoSong(1);
    Note portato = note(60);
    portato.effects.staccato = true;
    portato.effects.tenuto = true;
    Note held = note(62);
    held.effects.tenuto = true;
    voice(song, 0) = {beat(NoteValue::Half, {portato}), beat(NoteValue::Quarter, {held}),
                      beat(NoteValue::Quarter, {note(64)})};
    const Sequence sequence(song);
    REQUIRE(sequence.notes().size() == 3);
    CHECK_THAT(sequence.notes()[0].end, WithinAbs(0.75, kEpsilon));
    CHECK_THAT(sequence.notes()[1].start, WithinAbs(1.0, kEpsilon));
    CHECK_THAT(sequence.notes()[1].end, WithinAbs(1.5, kEpsilon));
}

TEST_CASE("Sequence: a breath mark or a caesura takes a little off the end of its beat",
          "[audio][sequence][articulation]") {
    // ADR-0095: a sixteenth for a breath mark, an eighth for a caesura, never
    // more than half the note; at 120 BPM a whole note lasts 2 s.
    Song song = pianoSong(1);
    voice(song, 0) = {beat(NoteValue::Quarter, {note(60)}), beat(NoteValue::Eighth, {note(62)}),
                      beat(NoteValue::Eighth, {note(64)}), beat(NoteValue::Half, {note(65)})};
    auto& beats = voice(song, 0);
    beats[0].effects.breath = ghostnote::core::Breath::Comma;
    beats[1].effects.breath = ghostnote::core::Breath::Caesura;
    beats[3].effects.breath = ghostnote::core::Breath::Caesura;
    const Sequence sequence(song);
    REQUIRE(sequence.notes().size() == 4);
    const auto length = [&](std::size_t i) {
        return sequence.notes()[i].end - sequence.notes()[i].start;
    };
    CHECK_THAT(length(0), WithinAbs(0.375, kEpsilon));               // 3/16
    CHECK_THAT(length(1), WithinAbs(0.125, kEpsilon));               // half of an eighth
    CHECK_THAT(length(2), WithinAbs(0.25, kEpsilon));                // untouched
    CHECK_THAT(length(3), WithinAbs(0.75, kEpsilon));                // 3/8
    CHECK_THAT(sequence.notes()[1].start, WithinAbs(0.5, kEpsilon)); // starts on time
}

TEST_CASE("Sequence: staccatissimo notes sound a quarter of their length",
          "[audio][sequence][articulation]") {
    // ADR-0094: shorter than a staccato, with a tenuto too.
    Song song = pianoSong(1);
    Note short1 = note(60);
    short1.effects.staccatissimo = true;
    Note short2 = note(62);
    short2.effects.staccatissimo = true;
    short2.effects.tenuto = true;
    Note dotted = note(64);
    dotted.effects.staccato = true;
    voice(song, 0) = {beat(NoteValue::Half, {short1}), beat(NoteValue::Quarter, {short2}),
                      beat(NoteValue::Quarter, {dotted})};
    const Sequence sequence(song);
    REQUIRE(sequence.notes().size() == 3);
    CHECK_THAT(sequence.notes()[0].end, WithinAbs(0.25, kEpsilon));
    CHECK_THAT(sequence.notes()[1].end - sequence.notes()[1].start, WithinAbs(0.125, kEpsilon));
    CHECK_THAT(sequence.notes()[2].end - sequence.notes()[2].start, WithinAbs(0.25, kEpsilon));
}

TEST_CASE("Sequence: a trill alternates with its other note at its speed",
          "[audio][sequence][articulation]") {
    // ADR-0090: from the note itself, in sixteenths over a half note (1 s at
    // 120 BPM); the next note is untouched.
    Song song = pianoSong(1);
    Note trilled = note(64);
    trilled.effects.trill = Trill{.semitones = 1, .speed = NoteValue::Sixteenth};
    voice(song, 0) = {beat(NoteValue::Half, {trilled}), beat(NoteValue::Half, {note(60)})};
    const Sequence sequence(song);
    REQUIRE(sequence.notes().size() == 9);
    for (std::size_t i = 0; i < 8; ++i) {
        CAPTURE(i);
        CHECK(sequence.notes()[i].key == (i % 2 == 0 ? 64 : 65));
        CHECK_THAT(sequence.notes()[i].start, WithinAbs(0.125 * static_cast<double>(i), kEpsilon));
        CHECK_THAT(sequence.notes()[i].end,
                   WithinAbs(0.125 * static_cast<double>(i + 1), kEpsilon));
    }
    CHECK(sequence.notes()[8].key == 60);
    CHECK_THAT(sequence.notes()[8].start, WithinAbs(1.0, kEpsilon));

    // Down to the note below, and at most one alternation for a short note.
    trilled.effects.trill = Trill{.semitones = -2, .speed = NoteValue::ThirtySecond};
    voice(song, 0) = {beat(NoteValue::Quarter, {trilled}), beat(NoteValue::SixtyFourth, {trilled})};
    const Sequence down(song);
    REQUIRE(down.notes().size() >= 9);
    CHECK(down.notes()[0].key == 64);
    CHECK(down.notes()[1].key == 62);
    CHECK(down.notes()[7].key == 62);
    CHECK(down.notes()[8].key == 64); // the sixty-fourth: too short to alternate
    CHECK(down.notes().size() == 9);
}

TEST_CASE("Sequence: mordents and turns start their notes with quick notes of the key",
          "[audio][sequence][articulation]") {
    // ADR-0091: at 120 BPM a thirty-second lasts 1/16 s. In C major E dips to
    // D for a mordent, goes up to F for an upper mordent; a turn on E plays F,
    // E, D, then E for the rest of the half note.
    Song song = pianoSong(1);
    const auto ornamented = [](int key, Ornament ornament) {
        Note result = note(key);
        result.effects.ornament = ornament;
        return result;
    };
    voice(song, 0) = {beat(NoteValue::Half, {ornamented(64, Ornament::Turn)}),
                      beat(NoteValue::Quarter, {ornamented(64, Ornament::Mordent)}),
                      beat(NoteValue::Quarter, {ornamented(64, Ornament::UpperMordent)})};
    const Sequence sequence(song);
    std::vector<int> keys;
    for (const auto& played : sequence.notes()) {
        keys.push_back(played.key);
    }
    CHECK(keys == std::vector<int>{65, 64, 62, 64, 64, 62, 64, 64, 65, 64});
    constexpr double kQuick = 1.0 / 16.0;
    for (std::size_t i = 0; i < 3; ++i) {
        CAPTURE(i);
        CHECK_THAT(sequence.notes()[i].start, WithinAbs(kQuick * static_cast<double>(i), kEpsilon));
        CHECK_THAT(sequence.notes()[i].end,
                   WithinAbs(kQuick * static_cast<double>(i + 1), kEpsilon));
    }
    CHECK_THAT(sequence.notes()[3].start, WithinAbs(3 * kQuick, kEpsilon));
    CHECK_THAT(sequence.notes()[3].end, WithinAbs(1.0, kEpsilon));
    CHECK_THAT(sequence.notes()[4].start, WithinAbs(1.0, kEpsilon));
    CHECK_THAT(sequence.notes()[6].start, WithinAbs(1.0 + 2 * kQuick, kEpsilon));

    // A sixteenth shares itself out: an inverted turn in four equal notes.
    voice(song, 0) = {beat(NoteValue::Sixteenth, {ornamented(64, Ornament::InvertedTurn)})};
    const Sequence shortNote(song);
    REQUIRE(shortNote.notes().size() == 4);
    CHECK(shortNote.notes()[0].key == 62);
    CHECK(shortNote.notes()[2].key == 65);
    CHECK_THAT(shortNote.notes()[3].start, WithinAbs(3 * 0.125 / 4, kEpsilon));
    CHECK_THAT(shortNote.notes()[3].end, WithinAbs(0.125, kEpsilon));
}

TEST_CASE("Sequence: let ring holds a note until its string is struck again",
          "[audio][sequence][articulation]") {
    Song song = guitarSong(2);
    const auto ringing = [&](int string, int fret) {
        Note result = fretted(song, string, fret);
        result.effects.letRing = true;
        return result;
    };
    voice(song, 0) = {beat(NoteValue::Quarter, {ringing(1, 0)}),
                      beat(NoteValue::Quarter, {ringing(2, 1)}),
                      beat(NoteValue::Quarter, {fretted(song, 3, 2)}),
                      beat(NoteValue::Quarter, {fretted(song, 1, 3)})};
    voice(song, 1) = {beat(NoteValue::Half, {fretted(song, 2, 0), ringing(4, 2)}),
                      beat(NoteValue::Half)};
    const Sequence sequence(song);
    REQUIRE(sequence.notes().size() == 6);
    const auto endOf = [&](int key) {
        const auto found = std::ranges::find(sequence.notes(), key, &PlayedNote::key);
        REQUIRE(found != sequence.notes().end());
        return found->end;
    };
    CHECK_THAT(endOf(64), WithinAbs(1.5, kEpsilon)); // string 1 struck again at 1.5
    CHECK_THAT(endOf(60), WithinAbs(2.0, kEpsilon)); // string 2 struck again at 2.0
    CHECK_THAT(endOf(57), WithinAbs(1.5, kEpsilon)); // no let ring: as written
    CHECK_THAT(endOf(52), WithinAbs(4.0, kEpsilon)); // never struck again: to the end
}

TEST_CASE("Sequence: the sustain pedal holds the notes of its track until it comes up",
          "[audio][sequence][articulation]") {
    // ADR-0092: two seconds a measure. The right hand's pedal goes down on C4,
    // changes on E4 at 1 s and comes up at 3 s. The left hand's A3, held over
    // the change, rings on to 3 s with E4; C4 and D4 stop at the change. F4,
    // struck as the pedal comes up, and the strings' B4 sound as written.
    Song song;
    song.addTrack(Track("Piano", Instrument{.name = "Piano", .kind = InstrumentKind::Keyboard},
                        {Staff{}, Staff{}}));
    song.addTrack(Track("Strings", Instrument{.name = "Strings", .kind = InstrumentKind::Pitched},
                        {Staff{}}));
    song.appendMeasures(2);
    const auto pedalled = [](NoteValue value, std::vector<Note> notes, Pedal pedal) {
        Beat result = beat(value, std::move(notes));
        result.effects.pedal = pedal;
        return result;
    };
    Track& piano = song.track(0);
    piano.staff(0).measure(0).voices[0].beats = {
        pedalled(NoteValue::Quarter, {note(60)}, Pedal::Down),
        pedalled(NoteValue::Quarter, {note(62)}, Pedal::Down),
        pedalled(NoteValue::Half, {note(64)}, Pedal::Change)};
    piano.staff(1).measure(0).voices[0].beats = {
        beat(NoteValue::Quarter), beat(NoteValue::Half, {note(57)}), beat(NoteValue::Quarter)};
    piano.staff(0).measure(1).voices[0].beats = {pedalled(NoteValue::Half, {}, Pedal::Down),
                                                 beat(NoteValue::Half, {note(65)})};
    song.track(1).staff(0).measure(0).voices[0].beats = {
        beat(NoteValue::Quarter, {note(71)}), beat(NoteValue::Quarter), beat(NoteValue::Half)};
    const Sequence sequence(song);
    REQUIRE(sequence.notes().size() == 6);
    const auto endOf = [&](int key) {
        const auto found = std::ranges::find(sequence.notes(), key, &PlayedNote::key);
        REQUIRE(found != sequence.notes().end());
        return found->end;
    };
    CHECK_THAT(endOf(60), WithinAbs(1.0, kEpsilon));
    CHECK_THAT(endOf(62), WithinAbs(1.0, kEpsilon));
    CHECK_THAT(endOf(64), WithinAbs(3.0, kEpsilon));
    CHECK_THAT(endOf(57), WithinAbs(3.0, kEpsilon));
    CHECK_THAT(endOf(65), WithinAbs(4.0, kEpsilon));
    CHECK_THAT(endOf(71), WithinAbs(0.5, kEpsilon));
    // Which notes were struck with it down (ADR-0516), as every sound is told.
    const auto struckUnderIt = [](const Sequence& played, std::size_t track) {
        std::vector<int> keys;
        for (const NoteEvent& event : played.trackEvents(track)) {
            if (event.kind == EventKind::NoteOn && event.note.sustained) {
                keys.push_back(event.note.key);
            }
        }
        std::ranges::sort(keys);
        return keys;
    };
    CHECK(struckUnderIt(sequence, 0) == std::vector<int>{57, 60, 62, 64});
    CHECK(struckUnderIt(sequence, 1).empty());
    // F4 played a little early, 10 ms, is still struck as the pedal comes up.
    Song early = song;
    early.track(0).staff(0).measure(1).voices[0].beats[1].notes[0].effects.timing = {.startOffset =
                                                                                         -10};
    CHECK(struckUnderIt(Sequence(early), 0) == std::vector<int>{57, 60, 62, 64});

    // |: 0 :| 1: the pedal comes up where the repeat goes back and goes down
    // again with the measure; the second time it goes on into measure 1.
    song.measureHeader(0).repeatStart = true;
    song.measureHeader(0).repeatTimes = 2;
    const Sequence repeated(song);
    REQUIRE(repeated.notes().size() == 11);
    std::vector<double> ends;
    for (const PlayedNote& played : repeated.notes()) {
        if (played.key == 64) {
            ends.push_back(played.end);
        }
    }
    REQUIRE(ends.size() == 2);
    CHECK_THAT(ends[0], WithinAbs(2.0, kEpsilon));
    CHECK_THAT(ends[1], WithinAbs(5.0, kEpsilon));
}

TEST_CASE("Sequence: palm mutes, dead notes and harmonics strike the string their own way",
          "[audio][sequence][articulation]") {
    Song song = guitarSong(1);
    const auto played = [&](bool palmMute, bool dead, HarmonicKind harmonic) {
        Note result = fretted(song, 6, 12);
        result.effects.palmMute = palmMute;
        result.effects.deadNote = dead;
        result.effects.harmonic = {.kind = harmonic, .fretTenths = 120};
        return result;
    };
    voice(song, 0) = {
        beat(NoteValue::Eighth, {played(true, false, HarmonicKind::None)}),
        beat(NoteValue::Eighth, {played(false, true, HarmonicKind::None)}),
        beat(NoteValue::Eighth, {played(false, false, HarmonicKind::Natural)}),
        beat(NoteValue::Eighth, {played(true, true, HarmonicKind::Natural)}),
        beat(NoteValue::Eighth, {played(true, false, HarmonicKind::Natural)}),
        beat(NoteValue::Eighth, {played(false, false, HarmonicKind::None)}),
    };
    const Sequence sequence(song);
    // A dead note is dead whatever else it is; a harmonic beats a palm mute.
    CHECK(touches(sequence) == std::vector<Touch>{Touch::PalmMute, Touch::Dead, Touch::Harmonic,
                                                  Touch::Dead, Touch::Harmonic, Touch::Normal});
    std::vector<Touch> struck;
    for (const NoteEvent& event : sequence.events()) {
        if (event.kind == EventKind::NoteOn) {
            struck.push_back(event.note.touch);
        }
    }
    CHECK(struck == touches(sequence));
    CHECK(sizeof(NoteEvent) == 32); // the touch fits in padding
}

TEST_CASE("Sequence: the performance says how each note is touched, for the MIDI export",
          "[audio][sequence][articulation]") {
    using ghostnote::core::BassTechnique;
    using ghostnote::core::Technique;
    Song song = guitarSong(1);
    const auto played = [&](bool palmMute, bool dead, HarmonicKind harmonic) {
        Note result = fretted(song, 6, 12);
        result.effects.palmMute = palmMute;
        result.effects.deadNote = dead;
        result.effects.harmonic = {.kind = harmonic, .fretTenths = 120};
        return result;
    };
    const auto bass = [&](BassTechnique technique) {
        Beat result = beat(NoteValue::Eighth, {played(false, false, HarmonicKind::None)});
        result.effects.bassTechnique = technique;
        return result;
    };
    voice(song, 0) = {
        beat(NoteValue::Eighth, {played(true, false, HarmonicKind::None)}),
        beat(NoteValue::Eighth, {played(false, true, HarmonicKind::None)}),
        beat(NoteValue::Eighth, {played(false, false, HarmonicKind::Natural)}),
        beat(NoteValue::Eighth, {played(true, true, HarmonicKind::Natural)}),
        beat(NoteValue::Eighth, {played(true, false, HarmonicKind::Natural)}),
        beat(NoteValue::Eighth, {played(false, false, HarmonicKind::None)}),
        bass(BassTechnique::Tap),
        bass(BassTechnique::Slap),
    };
    voice(song, 0).push_back(bass(BassTechnique::Pop));
    voice(song, 0).push_back(bass(BassTechnique::LeftTap));
    const Sequence sequence(song);
    std::vector<Technique> techniques;
    for (const ghostnote::core::PerformedNote& note : sequence.performance()) {
        techniques.push_back(note.touch());
    }
    CHECK(techniques ==
          std::vector<Technique>{Technique::PalmMute, Technique::Dead, Technique::Harmonic,
                                 Technique::Dead, Technique::Harmonic, Technique::Plain,
                                 Technique::Tap, Technique::Slap, Technique::Pop, Technique::Tap});
    // The sounds are told the same as the export: a note tapped with the left
    // hand is a tap in both.
    std::vector<Technique> struck;
    for (const ghostnote::audio::NoteEvent& event : sequence.events()) {
        if (event.kind == ghostnote::audio::EventKind::NoteOn) {
            struck.push_back(ghostnote::audio::techniqueOf(event.note));
        }
    }
    CHECK(struck == techniques);
    const auto notes = sequence.notes();
    REQUIRE(notes.size() == 10);
    for (std::size_t i = 0; i < 6; ++i) {
        const Touch touch = notes[i].touch;
        CHECK(techniques[i] == (touch == Touch::PalmMute   ? Technique::PalmMute
                                : touch == Touch::Dead     ? Technique::Dead
                                : touch == Touch::Harmonic ? Technique::Harmonic
                                                           : Technique::Plain));
    }
    for (std::size_t i = 6; i < notes.size(); ++i) {
        CHECK(notes[i].touch == Touch::Normal);
    }
    STATIC_REQUIRE(sizeof(PlayedNote) == 64);
    STATIC_REQUIRE(sizeof(ghostnote::core::PerformedNote) == 24);
}

TEST_CASE("Sequence: a harmonic sounds the partial of its node",
          "[audio][sequence][articulation]") {
    Song song = guitarSong(1);
    const auto harmonic = [&](int string, int fret, HarmonicKind kind, int tenths) {
        Note result = fretted(song, string, fret);
        result.effects.harmonic = {.kind = kind, .fretTenths = static_cast<std::int16_t>(tenths)};
        return result;
    };
    voice(song, 0) = {
        beat(NoteValue::Eighth, {harmonic(6, 7, HarmonicKind::Natural, 70)}),   // E2 + 19
        beat(NoteValue::Eighth, {harmonic(6, 12, HarmonicKind::Natural, 120)}), // E2 + 12
        beat(NoteValue::Eighth, {harmonic(6, 5, HarmonicKind::Natural, 50)}),   // E2 + 24
        beat(NoteValue::Eighth, {harmonic(6, 1, HarmonicKind::Natural, 10)}),   // no node
        beat(NoteValue::Eighth, {harmonic(3, 2, HarmonicKind::Artificial, 120)}),
        beat(NoteValue::Eighth, {harmonic(3, 2, HarmonicKind::Pinch, 70)}),
        beat(NoteValue::Eighth, {harmonic(3, 2, HarmonicKind::Tapped, 120)}),
        beat(NoteValue::Eighth, {harmonic(3, 2, HarmonicKind::Semi, 120)}),
    };
    const Sequence sequence(song);
    CHECK(keys(sequence) == std::vector<int>{59, 52, 64, 41, 69, 76, 69, 57});
}

TEST_CASE("Sequence: drum notes take accents and ghosting, but no touch or partial",
          "[audio][sequence][articulation]") {
    Song song;
    song.addTrack(Track("Drums", Instrument{.kind = InstrumentKind::Percussion}, {Staff{}}));
    song.appendMeasures(1);
    Note snare = note(38);
    snare.effects.ghost = true;
    snare.effects.deadNote = true;
    snare.effects.harmonic = {.kind = HarmonicKind::Artificial, .fretTenths = 120};
    voice(song, 0) = {beat(NoteValue::Whole, {snare})};
    const Sequence sequence(song);
    REQUIRE(sequence.notes().size() == 1);
    CHECK(sequence.notes()[0].key == 38);
    CHECK(sequence.notes()[0].velocity == 48);
    CHECK(sequence.notes()[0].touch == Touch::Normal);
}

// Pitch articulations (ADR-0023).
TEST_CASE("Sequence: hammer-ons and pull-offs sound on the voice of the note before them",
          "[audio][sequence][pitch]") {
    Song song = guitarSong(2);
    const auto legato = [&](int string, int fret) {
        Note result = fretted(song, string, fret);
        result.effects.legatoFromPrevious = true;
        return result;
    };
    voice(song, 0) = {beat(NoteValue::Quarter, {fretted(song, 3, 2)}), // A3
                      beat(NoteValue::Quarter, {legato(3, 4)}),        // hammer-on to B3
                      beat(NoteValue::Quarter, {legato(3, 2)}),        // pull-off to A3
                      beat(NoteValue::Quarter, {fretted(song, 3, 2)})};
    // After a rest, or on a string that has not sounded, legato strikes.
    voice(song, 1) = {beat(NoteValue::Quarter), beat(NoteValue::Quarter, {legato(3, 4)}),
                      beat(NoteValue::Quarter, {legato(2, 1)}), beat(NoteValue::Quarter)};
    const Sequence sequence(song);
    std::vector<bool> struck;
    for (const PlayedNote& note : sequence.notes()) {
        struck.push_back(note.struck);
    }
    CHECK(struck == std::vector<bool>{true, false, false, true, true, true});
    // The joined notes are Legato events on the first note's key, at the
    // offset of their own pitch, with their own velocity.
    CHECK(eventsOf(sequence) == std::vector<Event>{on(0.0, 57), joined(0.5, 57, 200),
                                                   joined(1.0, 57, 0), off(1.5, 57), on(1.5, 57),
                                                   off(2.0, 57), on(2.5, 59), off(3.0, 59),
                                                   on(3.0, 60), off(3.5, 60)});
    for (const NoteEvent& event : sequence.events()) {
        if (event.kind == EventKind::Legato) {
            const auto note = std::ranges::find(sequence.notes(), event.time, &PlayedNote::start);
            REQUIRE(note != sequence.notes().end());
            CHECK(event.note.velocity == note->velocity);
        }
    }
}

TEST_CASE("Sequence: a bend follows its curve over the note", "[audio][sequence][pitch]") {
    Song song = guitarSong(1);
    const auto bent = [&](BendCurve curve) {
        Note result = fretted(song, 3, 2); // A3
        result.effects.bend = std::move(curve);
        return result;
    };
    voice(song, 0) = {beat(NoteValue::Half, {bent(BendCurve({{.position = 0, .cents = 0},
                                                             {.position = 50, .cents = 200},
                                                             {.position = 100, .cents = 200}}))}),
                      beat(NoteValue::Quarter, {bent(BendCurve::preBendRelease(100))}),
                      beat(NoteValue::Quarter, {fretted(song, 3, 2)})};
    // The whammy bar dips every note of its beat.
    voice(song, 0)[2].effects.whammyBar = BendCurve({{.position = 0, .cents = 0},
                                                     {.position = 50, .cents = -200},
                                                     {.position = 100, .cents = 0}});
    const Sequence sequence(song);
    // Up a whole tone over half the note and held; bent a semitone before the
    // attack, held half the note and released.
    std::vector<Event> events = eventsOf(sequence);
    const auto dip = std::ranges::find(events, on(1.5, 57));
    REQUIRE(dip != events.end());
    CHECK(std::vector<Event>(events.begin(), dip) ==
          std::vector<Event>{on(0.0, 57), pitch(0.0, 57, 200, 0.5), off(1.0, 57), on(1.0, 57),
                             pitch(1.0, 57, 100), pitch(1.25, 57, 0, 0.25), off(1.5, 57)});
    // Dipped and back, as a hand does it: from rest it sets off a little late.
    CHECK((dip + 1)->time > 1.52);
    const auto low = std::ranges::min_element(events, {}, &Event::cents);
    CHECK(low->cents == -200);
    CHECK(std::abs(low->time + low->glide - 1.75) < 1e-6);
    const Event& back = events[events.size() - 2];
    CHECK(back.cents == 0);
    CHECK(std::abs(back.time + back.glide - 2.0) < 1e-6);
    CHECK(events.back() == off(2.0, 57));
    // The sampler is told which pitches are the bar's.
    for (const NoteEvent& event : sequence.events()) {
        CHECK(event.note.barred == (event.kind == EventKind::Pitch && event.time > 1.5));
    }
}

TEST_CASE("Sequence: the whammy bar takes each string of a chord as far as it gives, where the "
          "guitarist chooses",
          "[audio][sequence][pitch]") {
    Song song = guitarSong(1);
    voice(song, 0) = {beat(NoteValue::Whole, {fretted(song, 1, 0), fretted(song, 6, 0)})};
    voice(song, 0)[0].effects.whammyBar =
        BendCurve({{.position = 0, .cents = 0}, {.position = 100, .cents = -500}});
    const auto lowest = [&](int key) {
        int cents = 0;
        for (const Event& event : eventsOf(Sequence(song))) {
            cents = event.key == key ? std::min(cents, event.cents) : cents;
        }
        return cents;
    };
    CHECK(lowest(64) == -500);
    CHECK(lowest(40) == -500);
    song.track(0).setSmartArticulations(true);
    CHECK(lowest(64) > -160);
    CHECK(lowest(64) < -120);
    CHECK(lowest(40) == -500);
}

TEST_CASE("Sequence: slides glide into, between and off notes", "[audio][sequence][pitch]") {
    Song song = guitarSong(2);
    const auto sliding = [&](int fret, SlideIn in, SlideOut out) {
        Note result = fretted(song, 3, fret);
        result.effects.slideIn = in;
        result.effects.slideOut = out;
        return result;
    };
    voice(song, 0) = {beat(NoteValue::Quarter, {sliding(2, SlideIn::FromBelow, SlideOut::None)}),
                      beat(NoteValue::Quarter, {sliding(2, SlideIn::None, SlideOut::Shift)}),
                      beat(NoteValue::Quarter, {sliding(6, SlideIn::None, SlideOut::Downwards)}),
                      beat(NoteValue::Quarter)};
    voice(song, 1) = {beat(NoteValue::Quarter, {sliding(2, SlideIn::None, SlideOut::Legato)}),
                      beat(NoteValue::Quarter, {sliding(6, SlideIn::None, SlideOut::None)}),
                      beat(NoteValue::Half)};
    const Sequence sequence(song);
    // Into a note from five frets below in 0.1 s; a shift slide over the last
    // 0.2 s to the next note, which is struck; off the string downwards; a
    // legato slide to a note that is not struck again.
    CHECK(eventsOf(sequence) ==
          std::vector<Event>{on(0.0, 57), pitch(0.0, 57, -500), pitch(0.0, 57, 0, 0.1),
                             off(0.5, 57), on(0.5, 57), pitch(0.8, 57, 400, 0.2), off(1.0, 57),
                             on(1.0, 61), pitch(1.3, 61, -500, 0.2), off(1.5, 61), on(2.0, 57),
                             pitch(2.3, 57, 400, 0.2), joined(2.5, 57, 400), off(3.0, 57)});
}

TEST_CASE("Sequence: a tied note ends as its last part says", "[audio][sequence][pitch]") {
    // The slide and the breath are written where the note ends; on the note
    // struck they are played the same.
    const auto played = [](std::size_t marked) {
        Song song = guitarSong(2);
        Note struck = fretted(song, 3, 2);
        Note tied = struck;
        tied.effects.tiedFromPrevious = true;
        voice(song, 0) = {beat(NoteValue::Half), beat(NoteValue::Half, {struck})};
        voice(song, 1) = {beat(NoteValue::Half, {tied}),
                          beat(NoteValue::Half, {fretted(song, 3, 6)})};
        if (marked < 2) {
            Beat& end = marked == 0 ? voice(song, 0)[1] : voice(song, 1)[0];
            end.notes[0].effects.slideOut = SlideOut::Shift;
            end.effects.breath = ghostnote::core::Breath::Comma;
        }
        return eventsOf(Sequence(song));
    };
    // Struck at 1 s and held 2 s less a sixteenth, sliding over the last 0.2 s.
    CHECK(played(1) == std::vector<Event>{on(1.0, 57), pitch(2.675, 57, 400, 0.2), off(2.875, 57),
                                          on(3.0, 61), off(4.0, 61)});
    CHECK(played(0) == played(1));
    CHECK(played(2) == std::vector<Event>{on(1.0, 57), off(3.0, 57), on(3.0, 61), off(4.0, 61)});
}

TEST_CASE("Sequence: vibrato comes in late and swings the pitch either side of the note",
          "[audio][sequence][pitch]") {
    Song song = guitarSong(1);
    const auto shaking = [&](Vibrato vibrato) {
        Note result = fretted(song, 3, 2);
        result.effects.vibrato = vibrato;
        return result;
    };
    voice(song, 0) = {beat(NoteValue::Half, {shaking(Vibrato::Slight)}),
                      beat(NoteValue::Half, {shaking(Vibrato::Wide)})};
    const Sequence sequence(song);
    std::vector<NoteEvent> slight;
    std::vector<NoteEvent> wide;
    for (const NoteEvent& event : sequence.events()) {
        if (event.kind == EventKind::Pitch) {
            CHECK(event.glide <= 1.0f / 22.0f + 1e-6f); // a quarter of a 5.5 Hz cycle
            (event.time < 1.0 ? slight : wide).push_back(event);
        }
    }
    REQUIRE(slight.size() >= 8);
    REQUIRE(wide.size() >= 8);
    // A fifth of a second into each note, hardly moving at first (ADR-0498).
    CHECK_THAT(slight.front().time, WithinAbs(0.2, kEpsilon));
    CHECK_THAT(wide.front().time, WithinAbs(1.2, kEpsilon));
    CHECK(wide.front().cents > 0);
    CHECK(wide.front().cents < 10);
    const auto widthOf = [](const std::vector<NoteEvent>& events) {
        const auto [low, high] = std::ranges::minmax(events, {}, &NoteEvent::cents);
        return std::pair<int, int>(low.cents, high.cents);
    };
    CHECK(widthOf(slight) == std::pair{-20, 20});
    CHECK(widthOf(wide) == std::pair{-50, 50});
}

namespace {

// A click of the metronome: when it is struck and on which block.
struct Click {
    double time = 0.0;
    int key = 0;
    friend bool operator==(const Click& a, const Click& b) {
        return std::abs(a.time - b.time) < 1e-6 && a.key == b.key;
    }
};

std::vector<Click> clicksOf(const Sequence& sequence) {
    std::vector<Click> result;
    for (const NoteEvent& event : sequence.events()) {
        if (event.track == sequence.metronomeTrack() && event.kind == EventKind::NoteOn) {
            result.push_back({.time = event.time, .key = event.note.key});
        }
    }
    return result;
}

constexpr int kHigh = ghostnote::audio::kMetronomeAccentKey;
constexpr int kLow = ghostnote::audio::kMetronomeKey;

} // namespace

TEST_CASE("Sequence: a slower or faster speed scales every tempo", "[audio][sequence][practice]") {
    Song song = pianoSong(2);
    voice(song, 0) = {beat(NoteValue::Half, {note(60)}), beat(NoteValue::Half, {note(62)})};
    voice(song, 1) = {beat(NoteValue::Whole, {note(64)})};
    const Sequence half(song, {.speed = 0.5});

    CHECK(half.speed() == 0.5);
    CHECK_THAT(half.measures()[1].start, WithinAbs(4.0, kEpsilon));
    CHECK_THAT(half.duration(), WithinAbs(8.0, kEpsilon));
    CHECK(eventsOf(half) == std::vector<Event>{on(0.0, 60), off(2.0, 60), on(2.0, 62), off(4.0, 62),
                                               on(4.0, 64), off(8.0, 64)});
    CHECK_THAT(Sequence(song, {.speed = 2.0}).duration(), WithinAbs(2.0, kEpsilon));
    CHECK(Sequence(song).speed() == 1.0);

    SECTION("from a quarter of the tempo to twice it") {
        CHECK(Sequence(song, {.speed = 0.1}).speed() == ghostnote::audio::kMinSpeed);
        CHECK_THAT(Sequence(song, {.speed = 0.1}).duration(), WithinAbs(16.0, kEpsilon));
        CHECK(Sequence(song, {.speed = 5.0}).speed() == ghostnote::audio::kMaxSpeed);
        CHECK(Sequence(song, {.speed = std::nan("")}).speed() == 1.0);
    }
    SECTION("effects timed in seconds keep their pace") {
        // A vibrato cycle lasts 1 / 5.5 s at any speed.
        Song guitar = guitarSong(1);
        Note shaking = fretted(guitar, 3, 2);
        shaking.effects.vibrato = Vibrato::Wide;
        voice(guitar, 0) = {beat(NoteValue::Whole, {shaking})};
        const Sequence slow(guitar, {.speed = 0.5});
        const std::vector<NoteEvent> events = slow.events();
        const auto first = std::ranges::find(events, EventKind::Pitch, &NoteEvent::kind);
        REQUIRE(first != events.end());
        CHECK_THAT(first->time, WithinAbs(0.2, kEpsilon));
        CHECK_THAT(first->glide, WithinAbs(1.0 / 22.0, 1e-6));
        CHECK(std::ranges::max(events, {}, &NoteEvent::cents).cents == 50);
    }
}

TEST_CASE("Sequence: the metronome clicks every beat, higher on the first of a measure",
          "[audio][sequence][practice]") {
    // 4/4, then 3/4, at quarter = 120.
    Song song = pianoSong(2);
    song.measureHeader(1).timeSignature = TimeSignature(3, 4);
    voice(song, 0) = {beat(NoteValue::Whole, {note(60)})};
    const Sequence plain(song);
    const Sequence clicking(song, {.metronome = true});

    CHECK(clicking.metronomeTrack() == 1);
    CHECK(clicksOf(plain).empty());
    CHECK(clicksOf(clicking) == std::vector<Click>{{0.0, kHigh},
                                                   {0.5, kLow},
                                                   {1.0, kLow},
                                                   {1.5, kLow},
                                                   {2.0, kHigh},
                                                   {2.5, kLow},
                                                   {3.0, kLow}});
    CHECK_THAT(clicking.duration(), WithinAbs(3.5, kEpsilon));
    // The song plays as before, and every click is released before the next.
    CHECK(clicking.notes() == plain.notes());
    std::vector<NoteEvent> songEvents;
    std::vector<Click> releases;
    for (const NoteEvent& event : clicking.events()) {
        if (event.track != clicking.metronomeTrack()) {
            songEvents.push_back(event);
        } else if (event.kind == EventKind::NoteOff) {
            releases.push_back({.time = event.time, .key = event.note.key});
        }
    }
    CHECK(songEvents == plain.events());
    REQUIRE(releases.size() == 7);
    CHECK(releases[0].key == kHigh);
    CHECK(releases[0].time > 0.0);
    CHECK(releases[0].time <= 0.5);
    CHECK(releases[6].time > 3.0);

    SECTION("a compound meter clicks its dotted beats") {
        Song compound = pianoSong(1);
        compound.measureHeader(0).timeSignature = TimeSignature(6, 8);
        CHECK(clicksOf(Sequence(compound, {.metronome = true})) ==
              std::vector<Click>{{0.0, kHigh}, {0.75, kLow}});
    }
    SECTION("clicks follow tempo changes inside a measure") {
        Song changing = pianoSong(1);
        changing.measureHeader(0).tempoChanges.push_back(
            TempoChange{.offset = Fraction(1, 2), .tempo = Tempo(60.0)});
        CHECK(clicksOf(Sequence(changing, {.metronome = true})) ==
              std::vector<Click>{{0.0, kHigh}, {0.5, kLow}, {1.0, kLow}, {2.0, kLow}});
    }
    SECTION("every played measure clicks, at the speed asked for") {
        Song repeated = pianoSong(1);
        repeated.measureHeader(0).repeatStart = true;
        repeated.measureHeader(0).repeatTimes = 2;
        const std::vector<Click> clicks =
            clicksOf(Sequence(repeated, {.speed = 0.5, .metronome = true}));
        REQUIRE(clicks.size() == 8);
        CHECK(clicks[1] == Click{1.0, kLow});
        CHECK(clicks[4] == Click{4.0, kHigh});
    }
}

TEST_CASE("Sequence: a count-in is a measure of beats at the tempo where playback starts",
          "[audio][sequence][practice]") {
    // 4/4 (0 to 2 s), 6/8 (2 to 3.5 s), then 4/4 slowing to quarter = 60
    // halfway (3.5 to 4.5 s, then to 6.5 s).
    Song song = pianoSong(3);
    song.measureHeader(1).timeSignature = TimeSignature(6, 8);
    song.measureHeader(2).tempoChanges.push_back(
        TempoChange{.offset = Fraction(1, 2), .tempo = Tempo(60.0)});
    const Sequence sequence(song);
    const auto countIn = [](const Sequence& played, double seconds) {
        const ghostnote::audio::CountIn result = played.countInAt(seconds);
        return std::pair(result.clicks, result.interval);
    };
    using Expected = std::pair<int, double>;

    CHECK(countIn(sequence, 0.0) == Expected{4, 0.5});
    CHECK(countIn(sequence, 1.9) == Expected{4, 0.5});
    CHECK(countIn(sequence, 2.5) == Expected{2, 0.75}); // dotted quarters
    CHECK(countIn(sequence, 4.0) == Expected{4, 0.5});
    CHECK(countIn(sequence, 5.0) == Expected{4, 1.0}); // after the tempo change
    CHECK(countIn(sequence, -1.0) == Expected{4, 0.5});
    CHECK(countIn(sequence, 99.0) == Expected{4, 1.0});
    CHECK(countIn(Sequence(song, {.speed = 0.5}), 0.0) == Expected{4, 1.0});
    CHECK(countIn(Sequence(Song{}), 0.0) == Expected{0, 0.0});

    // Two measures of it click twice as long, each with its accent.
    const ghostnote::audio::CountIn two = sequence.countInAt(2.5, 2);
    CHECK(two.clicks == 4);
    CHECK(two.interval == 0.75);
    CHECK(two.perMeasure == 2);
    CHECK(sequence.countInAt(2.5, 0).clicks == 0);
}

TEST_CASE("Sequence: playback keeps its place in the music when the timing changes",
          "[audio][sequence][practice]") {
    // Two seconds per measure at full speed, four at half speed.
    Song song = pianoSong(3);
    const Sequence full(song);
    const Sequence half(song, {.speed = 0.5});

    SECTION("another speed: the same point of the same measure") {
        CHECK_THAT(ghostnote::audio::carriedPosition(full, 3.0, half), WithinAbs(6.0, kEpsilon));
        CHECK_THAT(ghostnote::audio::carriedPosition(half, 6.0, full), WithinAbs(3.0, kEpsilon));
        CHECK_THAT(ghostnote::audio::carriedPosition(full, 0.0, half), WithinAbs(0.0, kEpsilon));
        CHECK_THAT(ghostnote::audio::carriedPosition(full, 4.0, half), WithinAbs(8.0, kEpsilon));
    }
    SECTION("the same timing: exactly the same time") {
        Song edited = song;
        voice(edited, 1) = {beat(NoteValue::Whole, {note(64)})};
        CHECK(ghostnote::audio::carriedPosition(full, 2.7, Sequence(edited)) == 2.7);
    }
    SECTION("a tempo edit: the same point of the same measure") {
        Song faster = song;
        faster.measureHeader(1).tempoChanges.push_back(TempoChange{.tempo = Tempo(240.0)});
        const Sequence edited(faster);
        CHECK_THAT(ghostnote::audio::carriedPosition(full, 3.0, edited), WithinAbs(2.5, kEpsilon));
    }
    SECTION("at or past the end: the end") {
        CHECK_THAT(ghostnote::audio::carriedPosition(full, 6.0, half), WithinAbs(12.0, kEpsilon));
        CHECK_THAT(ghostnote::audio::carriedPosition(full, 99.0, half), WithinAbs(12.0, kEpsilon));
    }
    SECTION("other measures: the same time, inside the new song") {
        Song longer = song;
        longer.appendMeasures(1);
        CHECK_THAT(ghostnote::audio::carriedPosition(full, 3.0, Sequence(longer)),
                   WithinAbs(3.0, kEpsilon));
        Song shorter = pianoSong(1);
        CHECK_THAT(ghostnote::audio::carriedPosition(full, 5.0, Sequence(shorter)),
                   WithinAbs(2.0, kEpsilon));
    }
}

TEST_CASE("Sequence: a speed change keeps position after the last barline",
          "[audio][sequence][practice]") {
    Song song = pianoSong(1);
    Note ringing = note(60);
    ringing.effects.timing.playedLength = 3 * ghostnote::core::NoteTiming::kTicksPerWhole / 2;
    voice(song, 0) = {beat(NoteValue::Whole, {ringing})};

    const Sequence full(song);
    const Sequence half(song, {.speed = 0.5});
    REQUIRE_THAT(full.measures().back().end, WithinAbs(2.0, kEpsilon));
    REQUIRE_THAT(full.duration(), WithinAbs(3.0, kEpsilon));
    REQUIRE_THAT(half.duration(), WithinAbs(6.0, kEpsilon));

    CHECK_THAT(ghostnote::audio::carriedPosition(full, 2.5, half), WithinAbs(5.0, kEpsilon));
    CHECK_THAT(ghostnote::audio::carriedPosition(half, 5.0, full), WithinAbs(2.5, kEpsilon));
    CHECK_THAT(ghostnote::audio::carriedPosition(full, 2.5, full), WithinAbs(2.5, kEpsilon));
    CHECK_THAT(ghostnote::audio::carriedPosition(full, 2.5, Sequence(pianoSong(1))),
               WithinAbs(2.0, kEpsilon));
}

namespace {

// Each note as (key, start), in the order notes() lists them.
std::vector<std::pair<int, double>> attacks(const Sequence& sequence) {
    std::vector<std::pair<int, double>> result;
    for (const PlayedNote& played : sequence.notes()) {
        result.emplace_back(played.key, std::round(played.start * 1e6) / 1e6);
    }
    return result;
}

} // namespace

// Strums and tremolo picking (ADR-0025).
TEST_CASE("Sequence: a strum strikes a chord string by string", "[audio][sequence][articulation]") {
    Song song = guitarSong(1);
    const auto chord = [&] { // E2, B2 and E3 on strings 6, 5 and 4
        return std::vector<Note>{fretted(song, 6, 0), fretted(song, 4, 2), fretted(song, 5, 2)};
    };
    voice(song, 0) = {beat(NoteValue::Quarter, chord()), beat(NoteValue::Quarter, chord()),
                      beat(NoteValue::Half, chord())};
    voice(song, 0)[0].effects.strum = ghostnote::core::Strum::Down;
    voice(song, 0)[1].effects.strum = ghostnote::core::Strum::Up;
    const Sequence sequence(song);

    // Down from the lowest string, up from the highest, 10 ms apart; listed
    // by start. A chord without a strum is struck at once.
    using Attack = std::pair<int, double>;
    CHECK(attacks(sequence) == std::vector<Attack>{{40, 0.0},
                                                   {47, 0.01},
                                                   {52, 0.02},
                                                   {52, 0.5},
                                                   {47, 0.51},
                                                   {40, 0.52},
                                                   {40, 1.0},
                                                   {47, 1.0},
                                                   {52, 1.0}});
    for (std::size_t i = 0; i < 6; ++i) {
        CHECK_THAT(sequence.notes()[i].end, WithinAbs(i < 3 ? 0.5 : 1.0, kEpsilon)); // ends kept
    }

    SECTION("within half of a short chord") {
        Song fast = guitarSong(1);
        std::vector<Note> six;
        for (int string = 6; string >= 1; --string) {
            six.push_back(fretted(fast, string, 0));
        }
        voice(fast, 0) = {beat(NoteValue::ThirtySecond, six)}; // 1/16 s
        voice(fast, 0)[0].effects.strum = ghostnote::core::Strum::Down;
        std::vector<double> starts;
        const Sequence strummed(fast);
        for (const PlayedNote& played : strummed.notes()) {
            starts.push_back(played.start);
        }
        REQUIRE(starts.size() == 6);
        CHECK_THAT(starts[3], WithinAbs(0.03, kEpsilon));
        CHECK_THAT(starts[5], WithinAbs(1.0 / 32.0, kEpsilon)); // half of the note
    }
}

TEST_CASE("Sequence: tremolo picking strikes a note again and again at its speed",
          "[audio][sequence][articulation]") {
    Song song = guitarSong(1);
    voice(song, 0) = {beat(NoteValue::Half, {fretted(song, 3, 2)}),
                      beat(NoteValue::Half, {fretted(song, 3, 4)})};
    voice(song, 0)[0].effects.tremoloPicking = NoteValue::Sixteenth;
    const Sequence sequence(song);

    std::vector<Event> expected;
    for (int i = 0; i < 8; ++i) { // sixteenths over the half note
        if (i > 0) {
            expected.push_back(off(0.125 * i, 57));
        }
        expected.push_back(on(0.125 * i, 57));
    }
    expected.push_back(off(1.0, 57));
    expected.push_back(on(1.0, 59));
    expected.push_back(off(2.0, 59));
    CHECK(eventsOf(sequence) == expected);
    REQUIRE(sequence.notes().size() == 9);
    CHECK_THAT(sequence.notes()[7].start, WithinAbs(0.875, kEpsilon));
    CHECK_THAT(sequence.notes()[7].end, WithinAbs(1.0, kEpsilon));

    SECTION("the pitch moves over the whole note, each attack taking its part") {
        // At 100 BPM the half note lasts 1.2 s, struck every 0.15 s. A slide
        // off its end spans the last 0.2 s: the end of the seventh attack and
        // all of the eighth, which starts where the seventh got to.
        song.measureHeader(0).tempoChanges.push_back(TempoChange{.tempo = Tempo(100.0)});
        voice(song, 0)[0].notes[0].effects.slideOut = SlideOut::Downwards;
        std::vector<Event> pitches;
        for (const Event& event : eventsOf(Sequence(song))) {
            if (event.kind == EventKind::Pitch) {
                pitches.push_back(event);
            }
        }
        CHECK(pitches == std::vector<Event>{pitch(1.0, 57, -125, 0.05), pitch(1.05, 57, -125),
                                            pitch(1.05, 57, -500, 0.15)});
    }
    SECTION("a hammer-on into the note joins its first attack only") {
        voice(song, 0)[0].notes[0].effects.legatoFromPrevious = true;
        voice(song, 0).insert(voice(song, 0).begin(),
                              beat(NoteValue::Quarter, {fretted(song, 3, 0)}));
        voice(song, 0).back() = beat(NoteValue::Quarter);
        std::vector<bool> struck;
        const Sequence picked(song);
        for (const PlayedNote& played : picked.notes()) {
            struck.push_back(played.struck);
        }
        CHECK(struck == std::vector<bool>{true, false, true, true, true, true, true, true, true});
    }
    SECTION("a drum roll") {
        Song drums;
        drums.addTrack(Track("Drums", Instrument{.kind = InstrumentKind::Percussion}, {Staff{}}));
        drums.appendMeasures(1);
        voice(drums, 0) = {beat(NoteValue::Quarter, {note(38)}), beat(NoteValue::Quarter),
                           beat(NoteValue::Half)};
        voice(drums, 0)[0].effects.tremoloPicking = NoteValue::ThirtySecond;
        CHECK(Sequence(drums).notes().size() == 8);
    }
}

// ADR-0191: a track's mix changes are played every time their measure is.
TEST_CASE("Sequence: mix changes become points in time, every time their measure plays",
          "[audio][sequence][mix]") {
    using ghostnote::audio::MixPoint;
    using ghostnote::audio::mixValueAt;
    using ghostnote::core::MixParameter;
    Song s;
    s.addTrack(Track("Organ", Instrument{.kind = InstrumentKind::Keyboard}, {Staff{}}));
    s.addTrack(Track("Bass", Instrument{.kind = InstrumentKind::Fretted}, {Staff{}}));
    s.appendMeasures(4); // 4/4 at quarter = 120: two seconds each
    s.measureHeader(1).repeatStart = true;
    s.measureHeader(2).repeatTimes = 2; // played 0 1 2 1 2 3
    s.setMixChanges(1, {{.measure = 1, .parameter = MixParameter::Pan, .value = -1.0},
                        {.measure = 2,
                         .offset = Fraction(1, 2),
                         .parameter = MixParameter::Volume,
                         .value = 0.2,
                         .gradual = true},
                        {.measure = 3, .parameter = MixParameter::Volume, .value = 1.0}});
    const Sequence sequence(s);
    CHECK(sequence.mixPoints(0, MixParameter::Volume).empty());
    CHECK(sequence.mixPoints(2, MixParameter::Volume).empty()); // no such track
    const auto volume = sequence.mixPoints(1, MixParameter::Volume);
    const auto pan = sequence.mixPoints(1, MixParameter::Pan);
    CHECK(std::vector<MixPoint>(volume.begin(), volume.end()) ==
          std::vector<MixPoint>{{.time = 5.0, .value = 0.2, .gradual = true},
                                {.time = 9.0, .value = 0.2, .gradual = true},
                                {.time = 10.0, .value = 1.0}});
    CHECK(std::vector<MixPoint>(pan.begin(), pan.end()) ==
          std::vector<MixPoint>{{.time = 2.0, .value = -1.0}, {.time = 6.0, .value = -1.0}});

    // The fader until the first change, then each change, a gradual one
    // moving in a straight line to the next.
    CHECK(mixValueAt(volume, 4.99, 0.8) == 0.8);
    CHECK(mixValueAt(volume, 5.0, 0.8) == 0.2);
    CHECK(mixValueAt(volume, 7.0, 0.8) == 0.2);
    CHECK_THAT(mixValueAt(volume, 9.5, 0.8), WithinAbs(0.6, 1e-12));
    CHECK(mixValueAt(volume, 12.0, 0.8) == 1.0);
    CHECK(mixValueAt({}, 3.0, 0.5) == 0.5);
    const std::vector<MixPoint> last{{.time = 1.0, .value = 0.3, .gradual = true}};
    CHECK(mixValueAt(last, 5.0, 0.8) == 0.3); // nothing after a gradual one: it holds

    // Mix changes play: a sequence with them differs from one without.
    Song flat = s;
    flat.setMixChanges(1, {});
    CHECK(Sequence(flat) != sequence);

    // A program change (ADR-0208) is a point of its own parameter.
    s.setMixChanges(0, {{.measure = 2,
                         .offset = Fraction(1, 4),
                         .parameter = MixParameter::Program,
                         .value = 19}});
    const Sequence programs(s);
    const auto program = programs.mixPoints(0, MixParameter::Program);
    CHECK(std::vector<MixPoint>(program.begin(), program.end()) ==
          std::vector<MixPoint>{{.time = 4.5, .value = 19.0}, {.time = 8.5, .value = 19.0}});
    CHECK(programs.mixPoints(0, MixParameter::Volume).empty());
    CHECK(programs.mixPoints(1, MixParameter::Program).empty());
}

TEST_CASE("Sequence: a roll grows under its hairpin", "[audio][sequence][velocity]") {
    // A whole note of quarters from mf to the f after it.
    Song song = pianoSong(2);
    Beat roll = beat(NoteValue::Whole, {note(60)});
    roll.effects.tremoloPicking = NoteValue::Quarter;
    roll.effects.hairpin = ghostnote::core::Hairpin::Crescendo;
    Note loud = note(60);
    loud.effects.dynamic = Dynamic::F;
    voice(song, 1) = {beat(NoteValue::Whole, {loud})};
    const auto forces = [&] {
        voice(song, 0) = {roll};
        std::vector<int> found;
        const Sequence sequence(song);
        for (const PlayedNote& played : sequence.notes()) {
            found.push_back(played.velocity);
        }
        return found;
    };
    CHECK(forces() == std::vector<int>{80, 84, 88, 92, 96});
    // A velocity set by hand stays.
    roll.notes[0].effects.velocity = NoteVelocity{.mode = VelocityMode::Value, .value = 50};
    CHECK(forces() == std::vector<int>{50, 50, 50, 50, 96});
}

TEST_CASE("Sequence: per-note velocity offset and override apply after dynamics, hairpins, and "
          "articulations",
          "[audio][sequence][velocity]") {
    using ghostnote::core::Grace;
    using ghostnote::core::Hairpin;
    // Measure 0: mf (80) under crescendo to f (96) on measure 1 beat 0.
    // Beat 0: C4, Accent (+16 -> 96), Offset +15 -> 111
    // Beat 1 (at 1/4, hairpin 1/4 through +16 = +4 -> 84): D4, Value 50 -> 50 (overrides all)
    // Beat 2 (at 1/2, hairpin +8 -> 88): E4, Ghost (-32 -> 56), Offset -10 -> 46
    // Beat 3 (at 3/4, hairpin +12 -> 92): F4, Marcato (+32 -> 124), Offset +20 -> clamped 127
    Song song = pianoSong(2);
    Note n0 = note(60);
    n0.effects.accent = Accent::Accent;
    n0.effects.velocity = NoteVelocity{.mode = VelocityMode::Offset, .value = 15};
    Note n1 = note(62);
    n1.effects.accent = Accent::Marcato;
    n1.effects.velocity = NoteVelocity{.mode = VelocityMode::Value, .value = 50};
    Note n2 = note(64);
    n2.effects.ghost = true;
    n2.effects.velocity = NoteVelocity{.mode = VelocityMode::Offset, .value = -10};
    Note n3 = note(65);
    n3.effects.accent = Accent::Marcato;
    n3.effects.velocity = NoteVelocity{.mode = VelocityMode::Offset, .value = 20};

    Beat b0 = beat(NoteValue::Quarter, {n0});
    b0.effects.hairpin = Hairpin::Crescendo;
    Beat b1 = beat(NoteValue::Quarter, {n1});
    b1.effects.hairpin = Hairpin::Crescendo;
    Beat b2 = beat(NoteValue::Quarter, {n2});
    b2.effects.hairpin = Hairpin::Crescendo;
    Beat b3 = beat(NoteValue::Quarter, {n3});
    b3.effects.hairpin = Hairpin::Crescendo;

    // Grace note before b3 (at 5/8, hairpin +10 -> 90) with Offset +12 -> 102, and b3 itself
    // checked.
    Note g = note(63);
    g.effects.velocity = NoteVelocity{.mode = VelocityMode::Offset, .value = 12};
    b3.graces = {Grace{.duration = Duration(NoteValue::Eighth), .notes = {g}}};
    voice(song, 0) = {b0, b1, b2, b3};

    // Measure 1: f (96) default, plus FFF (127) + Marcato clamped before Offset -10 -> 117,
    // and PPP (16) + Ghost clamped to 1 before Offset +10 -> 11, and Dynamic default -> 96.
    Note m1n0 = note(67);
    m1n0.effects.dynamic = Dynamic::F;
    Note m1n1 = note(69);
    m1n1.effects.dynamic = Dynamic::FFF;
    m1n1.effects.accent = Accent::Marcato;
    m1n1.effects.velocity = NoteVelocity{.mode = VelocityMode::Offset, .value = -10};
    Note m1n2 = note(71);
    m1n2.effects.dynamic = Dynamic::PPP;
    m1n2.effects.ghost = true;
    m1n2.effects.velocity = NoteVelocity{.mode = VelocityMode::Offset, .value = 10};
    Note m1n3 = note(72);
    m1n3.effects.dynamic = Dynamic::P;
    m1n3.effects.velocity = NoteVelocity{.mode = VelocityMode::Offset, .value = -100};
    voice(song, 1) = {beat(NoteValue::Quarter, {m1n0}), beat(NoteValue::Quarter, {m1n1}),
                      beat(NoteValue::Quarter, {m1n2}), beat(NoteValue::Quarter, {m1n3})};

    const Sequence seq(song);
    REQUIRE(seq.notes().size() == 9);
    CHECK(velocities(seq) == std::vector<int>{111, 50, 46, 102, 127, 96, 117, 11, 1});
    CHECK(seq.notes()[0].velocityOverride ==
          NoteVelocity{.mode = VelocityMode::Offset, .value = 15});
    CHECK(seq.notes()[1].velocityOverride ==
          NoteVelocity{.mode = VelocityMode::Value, .value = 50});
    CHECK(seq.notes()[3].grace == 1);
    CHECK(seq.notes()[3].velocityOverride ==
          NoteVelocity{.mode = VelocityMode::Offset, .value = 12});
    CHECK(seq.notes()[5].velocityOverride == NoteVelocity{});

    // Legato continuation on guitar carries the note's adjusted velocity onto EventKind::Legato.
    Song gtr = guitarSong(1);
    Note g0 = fretted(gtr, 6, 0);
    Note g1 = fretted(gtr, 6, 2);
    g1.effects.legatoFromPrevious = true;
    g1.effects.velocity = NoteVelocity{.mode = VelocityMode::Value, .value = 108};
    voice(gtr, 0) = {beat(NoteValue::Quarter, {g0}), beat(NoteValue::Quarter, {g1}),
                     beat(NoteValue::Half)};
    const Sequence gtrSeq(gtr);
    const auto gtrEvents = gtrSeq.events();
    const auto legatoIt = std::ranges::find(gtrEvents, EventKind::Legato, &NoteEvent::kind);
    REQUIRE(legatoIt != gtrEvents.end());
    CHECK(legatoIt->note.velocity == 108);
}

TEST_CASE("Sequence: played timing offsets and hand-set lengths across measures and articulations",
          "[audio][sequence][timing]") {
    using ghostnote::core::Breath;
    using ghostnote::core::Grace;
    using ghostnote::core::NoteTiming;

    // 1. Cross-measure offsets, song-start clamp with full playedLength, reordering, and duration
    // extension past the written song end (120 bpm: 1 whole = 2.0 s, 480 ticks = 0.5 s).
    Song song = pianoSong(2);
    song.measureHeader(1).tempoChanges = {{.tempo = Tempo(60.0)}}; // m0 = 2.0 s, m1 = 4.0 s

    // m0 beat 0 (written 0.0 s): startOffset -480 clamps to 0.0 s, playedLength 960 adds full 1/2
    // whole = 1.0 s.
    Note clamped = note(60);
    clamped.effects.timing = NoteTiming{.startOffset = -480, .playedLength = 960};
    // m0 beat 1 (written 0.5 s): shifted late past m0 beat 2 (+720 -> +0.75 s = 1.25 s), no
    // playedLength -> keeps staccato (1/2 of 1/4 = 1/8 = 0.25 s -> 1.50 s).
    Note lateStaccato = note(62);
    lateStaccato.effects.staccato = true;
    lateStaccato.effects.timing = NoteTiming{.startOffset = 720};
    // m0 beat 2 (written 1.0 s): unchanged -> 1.0..1.5 s (now precedes lateStaccato in notes()).
    Note midPlain = note(64);
    voice(song, 0) = {beat(NoteValue::Quarter, {clamped}), beat(NoteValue::Quarter, {lateStaccato}),
                      beat(NoteValue::Half, {midPlain})};

    // m1 beat 0 (written 2.0 s): startOffset -480 walks back into m0 (at 3/4 in 120 bpm -> 1.50 s),
    // playedLength 960 spans m0 3/4..1 (0.5 s) + m1 0..1/4 (1.0 s at 60 bpm) -> ends at 3.00 s.
    Note backCross = note(65);
    backCross.effects.timing = NoteTiming{.startOffset = -480, .playedLength = 960};
    // m1 beat 1 (written 3.0 s): startOffset +3840 (+2 wholes = +8.0 s at 60 bpm -> 11.0 s),
    // playedLength 960 (+2.0 s -> 13.0 s), extending Sequence::duration() past 6.0 s.
    Note tailCross = note(67);
    tailCross.effects.timing = NoteTiming{.startOffset = 3840, .playedLength = 960};
    // Grace note before m1 beat 1 (written 1/4 - 1/8 = 1/8 -> 2.5 s) shifted +240 (+1/8 -> 3.0 s)
    // with playedLength 240 (+0.5 s -> 3.5 s).
    Note grace = note(66);
    grace.effects.timing = NoteTiming{.startOffset = 240, .playedLength = 240};
    Beat m1b1{.duration = Duration(NoteValue::Half, 1), .notes = {tailCross}};
    m1b1.graces = {Grace{.duration = Duration(NoteValue::Eighth), .notes = {grace}}};
    voice(song, 1) = {beat(NoteValue::Quarter, {backCross}), m1b1};

    const Sequence seq(song);
    CHECK_THAT(seq.duration(), WithinAbs(13.0, kEpsilon));
    REQUIRE(seq.notes().size() == 6);
    // Ordered by shifted start: 0.0 (60), 1.0 (64), 1.25 (62), 1.5 (65), 3.0 (grace 66), 11.0 (67).
    CHECK(keys(seq) == std::vector<int>{60, 64, 62, 65, 66, 67});
    CHECK_THAT(seq.notes()[0].start, WithinAbs(0.0, kEpsilon));
    CHECK_THAT(seq.notes()[0].end, WithinAbs(1.0, kEpsilon));
    CHECK(seq.notes()[0].timingOverride == clamped.effects.timing);
    CHECK_THAT(seq.notes()[1].start, WithinAbs(1.0, kEpsilon));
    CHECK_THAT(seq.notes()[1].end, WithinAbs(2.0, kEpsilon));
    CHECK_THAT(seq.notes()[2].start, WithinAbs(1.25, kEpsilon));
    CHECK_THAT(seq.notes()[2].end, WithinAbs(1.5, kEpsilon));
    CHECK_THAT(seq.notes()[3].start, WithinAbs(1.5, kEpsilon));
    CHECK_THAT(seq.notes()[3].end, WithinAbs(3.0, kEpsilon));
    CHECK(seq.notes()[4].grace == 1);
    CHECK(seq.notes()[4].timingOverride == grace.effects.timing);
    CHECK_THAT(seq.notes()[4].start, WithinAbs(3.0, kEpsilon));
    CHECK_THAT(seq.notes()[4].end, WithinAbs(3.5, kEpsilon));
    CHECK_THAT(seq.notes()[5].start, WithinAbs(11.0, kEpsilon));
    CHECK_THAT(seq.notes()[5].end, WithinAbs(13.0, kEpsilon));

    // Events reflect shifted starts and ends.
    const auto evs = seq.events();
    const auto onOf = [&](int key) {
        return std::ranges::find_if(evs, [key](const NoteEvent& e) {
            return e.kind == EventKind::NoteOn && e.note.key == key;
        });
    };
    const auto offOf = [&](int key) {
        return std::ranges::find_if(evs, [key](const NoteEvent& e) {
            return e.kind == EventKind::NoteOff && e.note.key == key;
        });
    };
    REQUIRE(onOf(65) != evs.end());
    REQUIRE(offOf(65) != evs.end());
    CHECK_THAT(onOf(65)->time, WithinAbs(1.5, kEpsilon));
    CHECK_THAT(offOf(65)->time, WithinAbs(3.0, kEpsilon));

    // 2. Hand-set playedLength wins over staccato, staccatissimo, tenuto, breath, AND letRing,
    // while cutting off earlier letRing notes on the same string/key.
    Song gtr = guitarSong(1);
    Note ringNote = fretted(gtr, 6, 0);
    ringNote.effects.letRing = true;
    Note overrideNote = fretted(gtr, 6, 3);
    overrideNote.effects.letRing = true;
    overrideNote.effects.staccatissimo = true;
    overrideNote.effects.timing = NoteTiming{.playedLength = 480}; // 1/4 = 0.5 s
    Beat bOverride = beat(NoteValue::Half, {overrideNote});
    bOverride.effects.breath = Breath::Caesura;
    // Another note with letRing + startOffset ONLY (playedLength == 0): letRing still extends it
    // from its shifted end (1.875 s) to song end (2.0 s).
    Note shiftOnly = fretted(gtr, 5, 2);
    shiftOnly.effects.letRing = true;
    shiftOnly.effects.timing = NoteTiming{.startOffset = -120}; // -1/16 = -0.125 s
    voice(gtr, 0) = {beat(NoteValue::Quarter, {ringNote}), bOverride,
                     beat(NoteValue::Quarter, {shiftOnly})};
    const Sequence gtrSeq(gtr);
    REQUIRE(gtrSeq.notes().size() == 3);
    // ringNote (string 6) stops when overrideNote strikes on string 6 at 0.5 s.
    CHECK_THAT(gtrSeq.notes()[0].start, WithinAbs(0.0, kEpsilon));
    CHECK_THAT(gtrSeq.notes()[0].end, WithinAbs(0.5, kEpsilon));
    // overrideNote does NOT ring to song end (2.0 s); hand-set 480 ticks (0.5 s) wins over
    // staccatissimo, breath, and letRing.
    CHECK_THAT(gtrSeq.notes()[1].start, WithinAbs(0.5, kEpsilon));
    CHECK_THAT(gtrSeq.notes()[1].end, WithinAbs(1.0, kEpsilon));
    // shiftOnly has playedLength == 0 so letRing still rings it to song end (2.0 s).
    CHECK_THAT(gtrSeq.notes()[2].start, WithinAbs(1.375, kEpsilon));
    CHECK_THAT(gtrSeq.notes()[2].end, WithinAbs(2.0, kEpsilon));

    // 3. Pitch line follows shifted start and hand-set length.
    Song bent = pianoSong(1);
    Note bendNote = note(60);
    bendNote.effects.bend = BendCurve::bend(200);
    bendNote.effects.timing = NoteTiming{.startOffset = 480, .playedLength = 960}; // 0.5..1.5 s
    voice(bent, 0) = {beat(NoteValue::Quarter, {bendNote}),
                      Beat{.duration = Duration(NoteValue::Half, 1)}};
    const Sequence bentSeq(bent);
    const auto bentEvs = bentSeq.events();
    const auto lastPitch =
        std::ranges::find_if(bentEvs.rbegin(), bentEvs.rend(),
                             [](const NoteEvent& e) { return e.kind == EventKind::Pitch; });
    REQUIRE(lastPitch != bentEvs.rend());
    // Bend reaches top at 50% of played duration (0.5 + 0.5 = 1.0 s).
    CHECK_THAT(lastPitch->time + static_cast<double>(lastPitch->glide), WithinAbs(1.0, kEpsilon));

    // 4. Repeat passes resolve preceding played measure independently per pass.
    Song rep = pianoSong(2);
    rep.measureHeader(0).repeatStart = true;
    rep.measureHeader(1).repeatTimes = 2;
    rep.measureHeader(1).tempoChanges = {{.tempo = Tempo(60.0)}};
    // m0: 2.0 s (120 bpm); m1: 4.0 s (60 bpm). Played order: m0(0..2), m1(2..6), m0(6..8),
    // m1(8..12).
    Note m0First = note(60);
    m0First.effects.timing = NoteTiming{.startOffset = -480, .playedLength = 480};
    voice(rep, 0) = {beat(NoteValue::Whole, {m0First})};
    voice(rep, 1) = {beat(NoteValue::Whole, {note(62)})};
    const Sequence repSeq(rep);
    REQUIRE(repSeq.notes().size() == 4);
    // Pass 0 (m0): clamped to 0.0..0.5 s. Pass 2 (m0 again): walks back into pass 1 (m1 at 60 bpm),
    // 3/4 into m1 = 2.0 + 3.0 = 5.0 s, length 480 in m1 = 1.0 s -> 5.0..6.0 s.
    CHECK_THAT(repSeq.notes()[0].start, WithinAbs(0.0, kEpsilon));
    CHECK_THAT(repSeq.notes()[0].end, WithinAbs(0.5, kEpsilon));
    CHECK_THAT(repSeq.notes()[2].start, WithinAbs(5.0, kEpsilon));
    CHECK_THAT(repSeq.notes()[2].end, WithinAbs(6.0, kEpsilon));
}

namespace {

// Whether every note struck by the events of a track is let go.
bool allLetGo(const Sequence& sequence, std::size_t track) {
    std::array<int, 128> sounding{};
    for (const NoteEvent& event : sequence.trackEvents(track)) {
        if (event.kind == EventKind::NoteOn) {
            ++sounding.at(static_cast<std::size_t>(event.note.key));
        } else if (event.kind == EventKind::NoteOff) {
            --sounding.at(static_cast<std::size_t>(event.note.key));
        }
    }
    return std::ranges::all_of(sounding, [](int count) { return count == 0; });
}

void checkStarts(const Sequence& sequence, const std::vector<std::pair<int, double>>& expected) {
    REQUIRE(sequence.notes().size() == expected.size());
    for (std::size_t i = 0; i < expected.size(); ++i) {
        CAPTURE(i);
        CHECK(sequence.notes()[i].key == expected[i].first);
        CHECK_THAT(sequence.notes()[i].start, WithinAbs(expected[i].second, kEpsilon));
    }
}

} // namespace

TEST_CASE("Sequence: what a measure holds past its end sounds over the next one",
          "[audio][sequence]") {
    // Five quarters in a 4/4 measure at quarter = 120: the fifth sounds with
    // the first note of the next measure, which starts on time all the same.
    Song song = pianoSong(2);
    for (int key = 60; key < 65; ++key) {
        voice(song, 0).push_back(beat(NoteValue::Quarter, {note(key)}));
    }
    for (int key = 65; key < 69; ++key) {
        voice(song, 1).push_back(beat(NoteValue::Quarter, {note(key)}));
    }
    const Sequence sequence(song);
    checkStarts(sequence, {{60, 0.0},
                           {61, 0.5},
                           {62, 1.0},
                           {63, 1.5},
                           {64, 2.0},
                           {65, 2.0},
                           {66, 2.5},
                           {67, 3.0},
                           {68, 3.5}});
    for (const PlayedNote& played : sequence.notes()) {
        CHECK_THAT(played.end - played.start, WithinAbs(0.5, kEpsilon));
    }
    CHECK(allLetGo(sequence, 0));
    CHECK_THAT(sequence.duration(), WithinAbs(4.0, kEpsilon));

    // Played twice, it sounds over the first measure's second pass, then over
    // the second measure.
    song.measureHeader(0).repeatStart = true;
    song.measureHeader(0).repeatTimes = 2;
    const Sequence repeated(song);
    std::vector<double> fifth;
    for (const PlayedNote& played : repeated.notes()) {
        if (played.key == 64) {
            fifth.push_back(played.start);
        }
    }
    REQUIRE(fifth.size() == 2);
    CHECK_THAT(fifth[0], WithinAbs(2.0, kEpsilon));
    CHECK_THAT(fifth[1], WithinAbs(4.0, kEpsilon));
    CHECK(allLetGo(repeated, 0));
}

TEST_CASE("Sequence: a song goes on until what its last measure holds has sounded",
          "[audio][sequence]") {
    Song song = pianoSong(1);
    voice(song, 0) = std::vector<Beat>(5, beat(NoteValue::Quarter, {note(60)}));
    const Sequence sequence(song);
    REQUIRE(sequence.notes().size() == 5);
    CHECK_THAT(sequence.notes().back().start, WithinAbs(2.0, kEpsilon));
    CHECK_THAT(sequence.notes().back().end, WithinAbs(2.5, kEpsilon));
    CHECK(allLetGo(sequence, 0));
    CHECK_THAT(sequence.duration(), WithinAbs(2.5, kEpsilon));
}

TEST_CASE("Sequence: a song goes on until what any measure holds past its end has sounded",
          "[audio][sequence]") {
    // Six quarters in a 4/4 measure at quarter = 120, then a last measure of
    // 1/4: the sixth quarter sounds from 2.5 s, where that one ends, to 3 s.
    Song song = pianoSong(2);
    song.measureHeader(1).timeSignature = TimeSignature(1, 4);
    voice(song, 0) = std::vector<Beat>(6, beat(NoteValue::Quarter, {note(60)}));
    voice(song, 1).push_back(beat(NoteValue::Quarter, {note(72)}));
    const Sequence sequence(song);
    CHECK_THAT(sequence.measures().back().end, WithinAbs(2.5, kEpsilon));
    CHECK(allLetGo(sequence, 0));
    CHECK_THAT(sequence.duration(), WithinAbs(3.0, kEpsilon));

    // Over two short measures, it ends where the second does.
    song.appendMeasures(1);
    song.measureHeader(2).timeSignature = TimeSignature(1, 4);
    CHECK_THAT(Sequence(song).duration(), WithinAbs(3.0, kEpsilon));
}

TEST_CASE("Sequence: a measure made shorter moves no other track's notes", "[audio][sequence]") {
    // Four quarters and two halves left in a measure cut to 2/4: the second
    // measure's notes start with it, at 1 s, in both tracks.
    Song song = pianoSong(2);
    song.addTrack(Track("Bass", Instrument{.kind = InstrumentKind::Keyboard}, {Staff{}}));
    for (std::size_t m = 0; m < 2; ++m) {
        const int up = m == 0 ? 0 : 12;
        voice(song, m) = std::vector<Beat>(4, beat(NoteValue::Quarter, {note(60 + up)}));
        song.track(1).staff(0).measure(m).voices[0].beats = {
            beat(NoteValue::Half, {note(36 + up)}), beat(NoteValue::Half, {note(38 + up)})};
    }
    song.measureHeader(0).timeSignature = TimeSignature(2, 4);
    const Sequence sequence(song);
    const auto firstOf = [&sequence](int key) {
        const auto found = std::ranges::find(sequence.notes(), key, &PlayedNote::key);
        REQUIRE(found != sequence.notes().end());
        return *found;
    };
    CHECK_THAT(firstOf(72).start, WithinAbs(1.0, kEpsilon));
    CHECK_THAT(firstOf(48).start, WithinAbs(1.0, kEpsilon));
    CHECK_THAT(firstOf(48).end, WithinAbs(2.0, kEpsilon));
    CHECK_THAT(firstOf(38).start, WithinAbs(1.0, kEpsilon));
    CHECK(allLetGo(sequence, 0));
    CHECK(allLetGo(sequence, 1));
}

TEST_CASE("Sequence: a triplet feel leaves a written triplet even", "[audio][sequence][feel]") {
    // ADR-0104: at quarter = 120 each note of an eighth triplet lasts a sixth
    // of a second; the pair of eighths after it swings.
    Song song = pianoSong(1);
    song.measureHeader(0).tripletFeel = TripletFeel::Eighth;
    Beat third = beat(NoteValue::Eighth, {note(60)});
    third.duration = Duration(NoteValue::Eighth, 0, ghostnote::core::Tuplet(3, 2));
    const Beat eighth = beat(NoteValue::Eighth, {note(62)});
    voice(song, 0) = {third, third, third, eighth, eighth};
    const Sequence sequence(song);
    const std::array lengths{1.0 / 6.0, 1.0 / 6.0, 1.0 / 6.0, 1.0 / 3.0, 1.0 / 6.0};
    REQUIRE(sequence.notes().size() == lengths.size());
    double start = 0.0;
    for (std::size_t i = 0; i < lengths.size(); ++i) {
        CAPTURE(i);
        const PlayedNote& played = sequence.notes()[i];
        CHECK_THAT(played.start, WithinAbs(start, kEpsilon));
        CHECK_THAT(played.end - played.start, WithinAbs(lengths[i], kEpsilon));
        start += lengths[i];
    }
}

TEST_CASE("Sequence: a place in a measure is played when its note starts", "[audio][sequence]") {
    // The cursor and starting from a note follow what stretches time inside
    // the measure: a fermata (ADR-0085), a tempo change, a triplet feel.
    const auto checkPlaces = [](const Sequence& sequence, const std::vector<double>& shares) {
        REQUIRE(sequence.notes().size() == shares.size());
        for (std::size_t i = 0; i < shares.size(); ++i) {
            CAPTURE(i);
            const double start = sequence.notes()[i].start;
            const std::optional<double> at = sequence.secondsAt(0, shares[i]);
            REQUIRE(at.has_value());
            CHECK_THAT(*at, WithinAbs(start, kEpsilon));
            CHECK_THAT(sequence.shareAt(0, start), WithinAbs(shares[i], kEpsilon));
        }
        CHECK(sequence.shareAt(0, 0.0) == 0.0);
        CHECK(sequence.shareAt(0, sequence.measures()[0].end) == 1.0);
        CHECK(sequence.secondsIn(0, 1.0) == sequence.measures()[0].end);
    };
    const std::vector<double> quarters{0.0, 0.25, 0.5, 0.75};
    const Beat quarter = beat(NoteValue::Quarter, {note(60)});

    Song held = pianoSong(1);
    voice(held, 0) = {quarter, quarter, quarter, quarter};
    voice(held, 0)[1].effects.fermata = Fermata::Long;
    const Sequence fermata(held);
    checkStarts(fermata, {{60, 0.0}, {60, 0.5}, {60, 2.0}, {60, 2.5}});
    checkPlaces(fermata, quarters);
    // At half speed, the same place in the music.
    CHECK_THAT(carriedPosition(fermata, 2.0, Sequence(held, {.speed = 0.5})),
               WithinAbs(4.0, kEpsilon));

    Song slowed = pianoSong(1);
    voice(slowed, 0) = {quarter, quarter, quarter, quarter};
    slowed.measureHeader(0).tempoChanges = {
        TempoChange{.offset = Fraction(1, 2), .tempo = Tempo(40.0)}};
    checkPlaces(Sequence(slowed), quarters);

    Song swung = pianoSong(1);
    swung.measureHeader(0).tripletFeel = TripletFeel::Eighth;
    voice(swung, 0) = std::vector<Beat>(8, beat(NoteValue::Eighth, {note(60)}));
    checkPlaces(Sequence(swung), {0.0, 0.125, 0.25, 0.375, 0.5, 0.625, 0.75, 0.875});
}
