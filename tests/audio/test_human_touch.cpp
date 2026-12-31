// SPDX-License-Identifier: AGPL-3.0-or-later
// What the players of a song make of it as it is played (ADR-0513, ADR-0514): where its notes
// start and end, how they are repeated, how their pitch moves, and that nothing is lost when
// playback starts among them.
#include <ghostnote/audio/offline_renderer.hpp>
#include <ghostnote/audio/player.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/audio/sfz.hpp>
#include <ghostnote/audio/sfz_bank.hpp>
#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/percussion.hpp>
#include <ghostnote/core/pitch_line.hpp>
#include <ghostnote/core/playing_style.hpp>
#include <ghostnote/core/song.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <initializer_list>
#include <iterator>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace {

namespace core = ghostnote::core;
using Catch::Matchers::WithinAbs;
using core::Beat;
using core::Duration;
using core::Note;
using core::NoteValue;
using core::Song;
using core::Staff;
using ghostnote::audio::Attack;
using ghostnote::audio::EventKind;
using ghostnote::audio::NoteEvent;
using ghostnote::audio::NoteStrike;
using ghostnote::audio::PlayedNote;
using ghostnote::audio::Sequence;
using ghostnote::audio::SfzBank;

// A track of `preset` that plays `beats` in each of its measures, a second and a half a
// measure of three quarters, two of four.
Song songOf(std::string_view preset, const std::vector<Beat>& beats, std::size_t measures = 16) {
    Song song;
    song.addTrack(core::Track::fromPreset(*core::findInstrumentPreset(preset)));
    song.appendMeasures(measures);
    for (std::size_t m = 0; m < measures; ++m) {
        song.track(0).staff(0).measure(m).voices[0].beats = beats;
    }
    return song;
}

// A beat of `count` equal notes to the whole of the measure.
Beat beatOf(NoteValue value, std::vector<Note> notes) {
    return {.duration = Duration(value), .notes = std::move(notes)};
}
Note keyed(int key) {
    return {.pitch = core::Pitch::fromMidi(key)};
}

// Everything a guitarist's score may say, in a measure of four quarters.
std::vector<Beat> lick(const Staff& staff) {
    const auto note = [&staff](int string, int fret, auto change) {
        Note made = staff.frettedNote(string, fret);
        change(made.effects);
        return made;
    };
    const auto plain = [](core::NoteEffects&) {
    };
    std::vector<Beat> beats;
    beats.push_back(beatOf(NoteValue::Eighth, {note(3, 5, plain)}));
    beats.back().graces = {
        {.duration = Duration(NoteValue::Sixteenth), .notes = {note(3, 3, plain)}}};
    beats.push_back(
        beatOf(NoteValue::Sixteenth, {note(3, 7, [](auto& of) { of.legatoFromPrevious = true; })}));
    beats.push_back(beatOf(NoteValue::Sixteenth,
                           {note(3, 9, [](auto& of) { of.slideOut = core::SlideOut::Legato; })}));
    beats.push_back(beatOf(NoteValue::Eighth, {note(3, 5, [](auto& of) {
                               of.vibrato = core::Vibrato::Wide;
                               of.bend = core::BendCurve::bend(100);
                           })}));
    beats.push_back(beatOf(NoteValue::Eighth, {note(1, 2, plain), note(2, 3, plain),
                                               note(3, 2, plain), note(4, 0, plain)}));
    beats.back().effects.strum = core::Strum::Down;
    beats.push_back(beatOf(NoteValue::Eighth, {note(2, 5, [](auto& of) { of.staccato = true; })}));
    beats.push_back(beatOf(NoteValue::Eighth, {note(2, 5, [](auto& of) { of.letRing = true; })}));
    beats.push_back(beatOf(NoteValue::Eighth, {note(4, 5, plain)}));
    beats.back().effects.tremoloPicking = NoteValue::ThirtySecond;
    beats.push_back(beatOf(NoteValue::Eighth, {note(1, 5, [](auto& of) {
                               of.trill = {.semitones = 2, .speed = NoteValue::ThirtySecond};
                           })}));
    return beats;
}

Song guitarSong() {
    Song song = songOf("electric-guitar", {});
    const std::vector<Beat> beats = lick(song.track(0).staff(0));
    for (std::size_t m = 0; m < song.measureCount(); ++m) {
        song.track(0).staff(0).measure(m).voices[0].beats = beats;
    }
    return song;
}

Song pianoSong() {
    Song song = songOf("piano", {beatOf(NoteValue::Quarter, {keyed(60), keyed(64), keyed(67)}),
                                 beatOf(NoteValue::Eighth, {keyed(72)}),
                                 beatOf(NoteValue::Eighth, {keyed(72)}),
                                 beatOf(NoteValue::Half, {keyed(76)})});
    song.track(0).staff(0).measure(1).voices[0].beats[3].notes[0].effects.ornament =
        core::Ornament::Mordent;
    for (std::size_t m = 0; m < song.measureCount(); ++m) {
        song.track(0).staff(1).measure(m).voices[0].beats = {beatOf(NoteValue::Half, {keyed(48)}),
                                                             beatOf(NoteValue::Half, {keyed(43)})};
    }
    return song;
}

Song violinSong() {
    std::vector<Beat> beats{
        beatOf(NoteValue::Quarter, {keyed(69)}), beatOf(NoteValue::Quarter, {keyed(71)}),
        beatOf(NoteValue::Eighth, {keyed(72)}), beatOf(NoteValue::Eighth, {keyed(74)}),
        beatOf(NoteValue::Quarter, {keyed(76)})};
    beats[0].effects.slur = true;
    beats[4].notes[0].effects.vibrato = core::Vibrato::Slight;
    return songOf("violin", beats);
}

Song drumSong() {
    using core::drumNote;
    Note hat = drumNote(46);
    core::setHatPedal(hat, {.value = 20, .to = 100});
    std::vector<Beat> beats{beatOf(NoteValue::Quarter, {drumNote(36), drumNote(42)}),
                            beatOf(NoteValue::Quarter, {drumNote(38), drumNote(42)}),
                            beatOf(NoteValue::Quarter, {drumNote(36), hat}),
                            beatOf(NoteValue::Quarter, {drumNote(38)})};
    beats[1].graces = {{.duration = Duration(NoteValue::ThirtySecond), .notes = {drumNote(38)}}};
    beats[3].effects.tremoloPicking = NoteValue::ThirtySecond;
    return songOf("drum-kit", beats);
}

Song playedByHand(Song song) {
    song.track(0).setHumanTouch(true);
    return song;
}

// Where a note is written: its attacks in turn.
using Place = std::tuple<unsigned, unsigned, unsigned, unsigned, unsigned, unsigned>;
Place placeOf(const PlayedNote& note) {
    return {note.pass, note.staff, note.voice, note.beat, note.grace, note.note};
}
std::map<Place, std::vector<PlayedNote>> byPlace(const Sequence& sequence) {
    std::map<Place, std::vector<PlayedNote>> places;
    for (const PlayedNote& note : sequence.notes()) {
        places[placeOf(note)].push_back(note);
    }
    return places;
}

// The attack of the note of beat `beat` of played measure `pass`, the first of its chord.
PlayedNote attackAt(const Sequence& sequence, std::size_t pass, std::size_t beat,
                    std::size_t staff = 0) {
    const auto found = std::ranges::find_if(sequence.notes(), [&](const PlayedNote& note) {
        return note.pass == pass && note.beat == beat && note.staff == staff && note.grace == 0;
    });
    REQUIRE(found != sequence.notes().end());
    return *found;
}

float peakLevel(const std::vector<float>& samples) {
    float peak = 0.0f;
    for (const float sample : samples) {
        peak = std::max(peak, std::abs(sample));
    }
    return peak;
}

// The sound of an SFZ text whose samples are generated, each region for the stroke `own`.
std::shared_ptr<const SfzBank> bankOf(std::string_view text, Attack own = Attack::Auto) {
    auto program = ghostnote::audio::parseSfz(
        text, [](std::string_view) -> std::expected<std::string, std::string> {
            return std::unexpected(std::string("no includes here"));
        });
    REQUIRE(program);
    program->defaultAttack = own;
    for (auto& region : program->regions) {
        region.attack = own;
    }
    auto bank = SfzBank::load(*std::move(program), {}, "test");
    REQUIRE(bank);
    return *std::move(bank);
}

// How loud `bank` plays one stroke.
double levelOf(const SfzBank& bank, const core::Instrument& instrument, const NoteStrike& strike) {
    const auto sound = bank.sound(instrument, 48000.0);
    sound->noteOn(strike);
    std::vector<float> left(480);
    std::vector<float> right(480);
    sound->renderStereo(left, right);
    return 2.0 * static_cast<double>(peakLevel(left));
}

} // namespace

TEST_CASE("Human touch: everything written is played, in order, near its place and let go",
          "[audio][sequence][performer]") {
    const auto [name, song] = GENERATE(std::pair<std::string, Song>{"guitar", guitarSong()},
                                       std::pair<std::string, Song>{"piano", pianoSong()},
                                       std::pair<std::string, Song>{"violin", violinSong()},
                                       std::pair<std::string, Song>{"drums", drumSong()});
    CAPTURE(name);
    const Sequence written(song);
    const Song human = playedByHand(song);
    const Sequence sequence(human);
    CHECK(sequence == Sequence(human)); // the same every time
    CHECK_FALSE(sequence == written);
    CHECK(sequence.duration() == written.duration());
    CHECK(std::ranges::is_sorted(sequence.notes(), {}, &PlayedNote::start));
    CHECK(sequence.notes().front().start >= 0.0);

    const auto before = byPlace(written);
    const auto after = byPlace(sequence);
    REQUIRE(after.size() == before.size());
    for (const auto& [place, attacks] : after) {
        const std::vector<PlayedNote>& plain = before.at(place);
        CAPTURE(std::get<0>(place), std::get<3>(place), std::get<4>(place), std::get<5>(place));
        REQUIRE(attacks.size() == plain.size());
        for (std::size_t r = 0; r < attacks.size(); ++r) {
            CHECK(attacks[r].key == plain[r].key);
            CHECK(attacks[r].struck == plain[r].struck); // what is joined stays joined
            CHECK(attacks[r].slideJoin == plain[r].slideJoin);
            CHECK(attacks[r].velocity >= 1);
            CHECK(attacks[r].velocity <= 127);
            // A drum's grace goes from where the score has room for it to just before the beat.
            CHECK(std::abs(attacks[r].start - plain[r].start) <
                  (std::get<4>(place) != 0 ? 0.13 : 0.05));
            CHECK(attacks[r].end > attacks[r].start + 0.002);
        }
    }

    // Each still knows where it starts without its player.
    std::set<Place> met;
    for (std::size_t i = 0; i < sequence.notes().size(); ++i) {
        const Place place = placeOf(sequence.notes()[i]);
        if (met.insert(place).second) {
            CHECK_THAT(sequence.writtenAt(i), WithinAbs(before.at(place).front().start, 1e-9));
        }
    }

    // Every strike is released, once.
    std::map<unsigned, int> held;
    for (const NoteEvent& event : sequence.trackEvents(0)) {
        if (event.kind == EventKind::NoteOn) {
            CHECK(++held[event.note.id] == 1);
        } else if (event.kind == EventKind::NoteOff) {
            CHECK(--held[event.note.id] == 0);
        }
    }
    CHECK(std::ranges::all_of(held, [](const auto& strike) { return strike.second == 0; }));
}

TEST_CASE("Human touch: a track without it plays as it always did",
          "[audio][sequence][performer]") {
    Song song = guitarSong();
    song.addTrack(core::Track::fromPreset(*core::findInstrumentPreset("piano")));
    for (std::size_t m = 0; m < song.measureCount(); ++m) {
        song.track(1).staff(0).measure(m).voices[0].beats = {
            beatOf(NoteValue::Half, {keyed(60), keyed(64)}), beatOf(NoteValue::Half, {keyed(62)})};
    }
    const Sequence before(song);
    song.track(1).setHumanTouch(true);
    const Sequence after(song);
    CHECK(std::ranges::equal(before.trackEvents(0), after.trackEvents(0)));
    CHECK_FALSE(std::ranges::equal(before.trackEvents(1), after.trackEvents(1)));
}

TEST_CASE("Human touch: a hand leaves a string or a key before it plays it again",
          "[audio][sequence][performer]") {
    const auto gapOf = [](const Song& song, std::size_t from, std::size_t to,
                          std::size_t staff = 0) {
        const Sequence sequence(playedByHand(song));
        double sum = 0.0;
        for (std::size_t m = 1; m < 16; ++m) {
            sum += attackAt(sequence, m, to, staff).start - attackAt(sequence, m, from, staff).end;
        }
        return sum / 15.0;
    };
    // A key takes a moment to come up; another key's note reaches the next one.
    CHECK_THAT(gapOf(pianoSong(), 1, 2), WithinAbs(0.035, 0.008));
    CHECK_THAT(gapOf(pianoSong(), 2, 3), WithinAbs(0.0, 0.006));
    // A bow turns between notes, but not in a slur.
    CHECK_THAT(gapOf(violinSong(), 1, 2), WithinAbs(0.008, 0.004));
    CHECK(gapOf(violinSong(), 0, 1) == 0.0);

    // A pick lands on the string it is about to play, a finger stops it for longer.
    Song guitar = songOf("electric-guitar", {});
    for (std::size_t m = 0; m < 16; ++m) {
        guitar.track(0).staff(0).measure(m).voices[0].beats.assign(
            4, beatOf(NoteValue::Quarter, {guitar.track(0).staff(0).frettedNote(5, 3)}));
    }
    CHECK_THAT(gapOf(guitar, 1, 2), WithinAbs(0.01, 0.003));
    guitar.track(0).setPlayingStyle(core::PlayingStyle::Fingers);
    CHECK_THAT(gapOf(guitar, 1, 2), WithinAbs(0.025, 0.006));
}

TEST_CASE("Human touch: a hand leaves the strings of a chord one after another",
          "[audio][sequence][performer]") {
    // A chord and a rest, the same chord twice, and one note alone.
    Song song = songOf("electric-guitar", {});
    const Staff& staff = song.track(0).staff(0);
    std::vector<Note> chord;
    for (int string = 1; string <= 6; ++string) {
        chord.push_back(staff.frettedNote(string, 5));
    }
    for (std::size_t m = 0; m < song.measureCount(); ++m) {
        song.track(0).staff(0).measure(m).voices[0].beats = {
            beatOf(NoteValue::Quarter, chord), beatOf(NoteValue::Quarter, chord),
            Beat{.duration = Duration(NoteValue::Quarter)},
            beatOf(NoteValue::Quarter, {staff.frettedNote(3, 5)})};
    }
    const Sequence sequence(playedByHand(song));
    std::size_t up = 0;
    std::size_t down = 0;
    for (std::uint32_t m = 0; m < 16; ++m) {
        for (const std::uint32_t beat : {0U, 1U}) {
            std::map<int, double> ends;
            for (const PlayedNote& note : sequence.notes()) {
                if (note.pass == m && note.beat == beat) {
                    ends[note.string] = note.end;
                }
                // Not one is left later than its string is struck again.
                CHECK((note.pass != m || note.beat != 0 || note.end < (2.0 * m) + 0.53));
            }
            REQUIRE(ends.size() == 6);
            if (beat == 1) {
                const double apart = ends[1] - ends[6];
                CHECK(std::abs(apart) > 0.01);
                CHECK(std::abs(apart) < 0.08);
                ++(apart > 0.0 ? up : down);
            }
        }
    }
    CHECK(up > down); // from the bass up more often...
    CHECK(down > 0);  // ...and not always
    CHECK(Sequence(playedByHand(song)).notes() == sequence.notes());
}

TEST_CASE("Human touch: a hand cuts some notes dry and leaves others with care",
          "[audio][sequence][performer]") {
    Song song = songOf("electric-guitar", {});
    const Staff& staff = song.track(0).staff(0);
    Note joined = staff.frettedNote(3, 7);
    joined.effects.legatoFromPrevious = true;
    for (std::size_t m = 0; m < song.measureCount(); ++m) {
        song.track(0).staff(0).measure(m).voices[0].beats = {
            beatOf(NoteValue::Sixteenth, {staff.frettedNote(1, 5), staff.frettedNote(2, 5)}),
            Beat{.duration = Duration(NoteValue::Sixteenth)},
            beatOf(NoteValue::Eighth, {staff.frettedNote(3, 5)}),
            beatOf(NoteValue::Eighth, {joined}),
            Beat{.duration = Duration(NoteValue::Eighth)},
            beatOf(NoteValue::Half, {staff.frettedNote(4, 5)})};
    }
    const Sequence sequence(playedByHand(song));
    double brief = 0.0;
    double lasting = 0.0;
    std::set<int> ways;
    for (std::size_t m = 0; m < 16; ++m) {
        CHECK(attackAt(sequence, m, 0).leaves > 0);
        brief += attackAt(sequence, m, 0).leaves / 16.0;
        lasting += attackAt(sequence, m, 5).leaves / 16.0;
        // The hand leaves the string once, off the last note joined.
        CHECK(attackAt(sequence, m, 2).leaves == attackAt(sequence, m, 3).leaves);
        std::set<int> chord;
        for (const PlayedNote& note : sequence.notes()) {
            ways.insert(note.leaves);
            if (note.pass == m && note.beat == 0) {
                chord.insert(note.leaves);
            }
        }
        CHECK(chord.size() == 1);
    }
    CHECK(brief > lasting + 2.0);
    CHECK(*ways.begin() <= 4);
    CHECK(*ways.rbegin() >= 12);
    std::set<int> told;
    for (const NoteEvent& event : sequence.events()) {
        if (event.kind == EventKind::NoteOff) {
            told.insert(event.note.leaves);
        } else {
            CHECK(event.note.leaves == 0);
        }
    }
    CHECK(told.size() > 5);
    // Without a human touch, and on a key, nobody says how.
    for (const Song& other : {song, playedByHand(pianoSong())}) {
        const Sequence plain(other);
        for (const PlayedNote& note : plain.notes()) {
            CHECK(note.leaves == 0);
        }
    }
}

TEST_CASE("Human touch: a note ends where the next chord starts, however that one is spread",
          "[audio][sequence][performer]") {
    // A quarter rolled up over a quarter more, which leaves its lowest string or key for last.
    Song song = songOf(GENERATE("piano", "electric-guitar"), {});
    const Staff& staff = song.track(0).staff(0);
    Beat first{.duration = Duration(NoteValue::Quarter), .notes = {keyed(72)}};
    Beat rolled{.duration = Duration(NoteValue::Half), .notes = {keyed(60), keyed(64), keyed(67)}};
    if (staff.isFretted()) {
        first.notes = {staff.frettedNote(2, 5)};
        rolled.notes = {staff.frettedNote(4, 7), staff.frettedNote(3, 7), staff.frettedNote(2, 8)};
    }
    rolled.effects.strum = core::Strum::Up;
    rolled.effects.strumStyle = core::StrumStyle::Arpeggio;
    rolled.effects.strumTiming.ticks = 480;
    for (std::size_t m = 0; m < song.measureCount(); ++m) {
        song.track(0).staff(0).measure(m).voices[0].beats = {
            first, rolled, Beat{.duration = Duration(NoteValue::Quarter)}};
    }
    const Sequence sequence(playedByHand(song));
    for (std::size_t m = 0; m < 16; ++m) {
        const double beat = (2.0 * static_cast<double>(m)) + 0.5;
        CHECK_THAT(attackAt(sequence, m, 0).end, WithinAbs(beat, 0.045));
        // Its own line goes on until the first of the chord, whichever that is.
        double soonest = beat + 1.0;
        for (const PlayedNote& note : sequence.notes()) {
            if (note.pass == m && note.beat == 1) {
                soonest = std::min(soonest, note.start);
            }
        }
        if (!staff.isFretted()) {
            CHECK_THAT(attackAt(sequence, m, 0).end, WithinAbs(soonest, 0.017));
        }
    }

    // A note on the string the chord comes to last is let go for the chord, not for its string.
    if (staff.isFretted()) {
        for (std::size_t m = 0; m < song.measureCount(); ++m) {
            song.track(0).staff(0).measure(m).voices[0].beats[0].notes = {staff.frettedNote(4, 5)};
        }
        const Sequence last(playedByHand(song));
        for (std::size_t m = 0; m < 16; ++m) {
            const double beat = (2.0 * static_cast<double>(m)) + 0.5;
            CHECK_THAT(attackAt(last, m, 0).end, WithinAbs(beat, 0.045));
        }
    }
}

TEST_CASE("Human touch: a length set by hand stays", "[audio][sequence][performer]") {
    Song song = songOf("flute", std::vector<Beat>(4, beatOf(NoteValue::Quarter, {keyed(72)})));
    for (std::size_t m = 0; m < 16; ++m) {
        std::vector<Beat>& beats = song.track(0).staff(0).measure(m).voices[0].beats;
        beats[1].notes[0].effects.timing.playedLength = 300;
        beats[3].notes[0].effects.timing.playedLength = 480;
    }
    const Sequence written(song);
    const Sequence sequence(playedByHand(song));
    for (std::size_t m = 0; m < 16; ++m) {
        for (const std::size_t beat : {1U, 3U}) {
            const PlayedNote plain = attackAt(written, m, beat);
            const PlayedNote byHand = attackAt(sequence, m, beat);
            CHECK(byHand.start != plain.start);
            // From where it is struck, but not past the end of the song.
            CHECK_THAT(byHand.end, WithinAbs(std::min(byHand.start + plain.end - plain.start,
                                                      written.duration()),
                                             1e-9));
        }
        CHECK(attackAt(sequence, m, 0).end != attackAt(written, m, 0).end);
    }
}

TEST_CASE("Human touch: a length set by hand is joined to the note it reaches, and to no other",
          "[audio][sequence][performer]") {
    Song song = songOf("electric-guitar", {});
    const Staff& staff = song.track(0).staff(0);
    const int length = GENERATE(400, 480, 500); // a quarter is 480
    const bool slides = GENERATE(false, true);
    CAPTURE(length, slides);
    for (std::size_t m = 0; m < 16; ++m) {
        std::vector<Beat> beats(4, beatOf(NoteValue::Quarter, {staff.frettedNote(3, 5)}));
        beats[0].notes[0].effects.timing.playedLength = static_cast<std::uint16_t>(length);
        beats[1].notes[0] = staff.frettedNote(3, 7);
        if (slides) {
            beats[0].notes[0].effects.slideOut = core::SlideOut::Legato;
        } else {
            beats[1].notes[0].effects.legatoFromPrevious = true;
        }
        song.track(0).staff(0).measure(m).voices[0].beats = beats;
    }
    const Sequence written(song);
    const Sequence sequence(playedByHand(song));
    for (std::size_t m = 0; m < 16; ++m) {
        CHECK(attackAt(written, m, 1).struck == (length == 400));
        CHECK(attackAt(sequence, m, 1).struck == (length == 400));
    }
}

TEST_CASE("Human touch: a chord hammered on is joined, whatever the strings it is spread over",
          "[audio][sequence][performer]") {
    Song song = songOf("electric-guitar", {}, 128);
    const Staff& staff = song.track(0).staff(0);
    Beat chord = beatOf(NoteValue::Half, {});
    Beat hammered = chord;
    for (int string = 1; string <= 6; ++string) {
        chord.notes.push_back(staff.frettedNote(string, 3));
        hammered.notes.push_back(staff.frettedNote(string, 5));
        hammered.notes.back().effects.legatoFromPrevious = true;
    }
    for (std::size_t m = 0; m < song.measureCount(); ++m) {
        song.track(0).staff(0).measure(m).voices[0].beats = {chord, hammered};
    }
    const Sequence played(playedByHand(song));
    for (const PlayedNote& note : played.notes()) {
        CHECK(note.struck == (note.beat == 0));
    }
}

TEST_CASE("Human touch: of two voices strummed each its way, one keeps the strum written",
          "[audio][sequence][performer]") {
    Song song = songOf("electric-guitar", {});
    const Staff& staff = song.track(0).staff(0);
    Beat low = beatOf(NoteValue::Quarter,
                      {staff.frettedNote(6, 3), staff.frettedNote(5, 2), staff.frettedNote(4, 0)});
    low.effects.strum = core::Strum::Down;
    Beat high = beatOf(NoteValue::Quarter,
                       {staff.frettedNote(3, 0), staff.frettedNote(2, 0), staff.frettedNote(1, 3)});
    high.effects.strum = core::Strum::Up;
    for (std::size_t m = 0; m < 16; ++m) {
        auto& voices = song.track(0).staff(0).measure(m).voices;
        voices[0].beats.assign(4, low);
        voices[1].beats.assign(4, high);
    }
    double apart = 0.0; // from the first string of the upstroke to its last
    for (const auto& [place, attacks] : byPlace(Sequence(playedByHand(song)))) {
        if (std::get<2>(place) == 1 && attacks.front().string != 2) {
            apart += (attacks.front().string == 3 ? 1.0 : -1.0) * attacks.front().start;
        }
    }
    CHECK_THAT(apart / 64.0, WithinAbs(0.02, 0.003));
}

TEST_CASE("Human touch: a slur goes on from the last of the notes tied",
          "[audio][sequence][performer]") {
    std::vector<Beat> beats(4, beatOf(NoteValue::Quarter, {keyed(72)}));
    beats[1].notes[0].effects.tiedFromPrevious = true;
    beats[2].notes[0] = keyed(74);
    const auto gap = [&beats] {
        const Sequence sequence(playedByHand(songOf("violin", beats)));
        return attackAt(sequence, 3, 2).start - attackAt(sequence, 3, 0).end;
    };
    CHECK(gap() > 0.004);
    beats[0].effects.slur = true; // to the note tied on
    CHECK(gap() > 0.004);
    beats[1].effects.slur = true;
    CHECK(gap() == 0.0);
}

TEST_CASE("Human touch: what is joined to a note moved by hand stays joined",
          "[audio][sequence][performer]") {
    Song song = songOf("electric-guitar", {});
    const Staff& staff = song.track(0).staff(0);
    const int moved = GENERATE(-5, 5, 60);
    const bool slides = GENERATE(false, true);
    CAPTURE(moved, slides);
    for (std::size_t m = 0; m < 16; ++m) {
        std::vector<Beat> beats(4, beatOf(NoteValue::Quarter, {staff.frettedNote(3, 5)}));
        beats[1].notes[0] = staff.frettedNote(3, 7);
        (slides ? beats[0] : beats[1]).notes[0].effects.timing.startOffset =
            static_cast<std::int16_t>(slides ? -moved : moved);
        if (slides) {
            beats[0].notes[0].effects.slideOut = core::SlideOut::Legato;
        } else {
            beats[1].notes[0].effects.legatoFromPrevious = true;
        }
        song.track(0).staff(0).measure(m).voices[0].beats = beats;
    }
    // Only a hole that is heard is left between them.
    const Sequence sequence(playedByHand(song));
    for (std::size_t m = 1; m < 16; ++m) {
        CHECK(attackAt(sequence, m, 1).struck == (moved == 60));
    }
}

TEST_CASE("Human touch: a chord let go after the pedal is down again does not ring on",
          "[audio][sequence][performer]") {
    Song song = songOf("piano", {beatOf(NoteValue::Half, {keyed(48), keyed(55)}),
                                 beatOf(NoteValue::Half, {keyed(50), keyed(57)})});
    for (std::size_t m = 0; m < 16; ++m) {
        for (Beat& beat : song.track(0).staff(0).measure(m).voices[0].beats) {
            beat.effects.pedal = core::Pedal::Change;
        }
    }
    const Sequence sequence(playedByHand(song));
    for (const PlayedNote& note : sequence.notes()) {
        CHECK(note.end - note.start < 1.05); // a second each
        CHECK(note.end - note.start > 0.95);
    }

    // Nobody plays a telephone: what reaches into the pedal rings with it, as it is written.
    song.track(0).setMidiProgram(124);
    for (std::size_t m = 0; m < 16; ++m) {
        for (Note& note : song.track(0).staff(0).measure(m).voices[0].beats[0].notes) {
            note.effects.timing.playedLength = 980; // of 960
        }
    }
    CHECK(Sequence(song).notes() == Sequence(playedByHand(song)).notes());
}

TEST_CASE("Human touch: a hand that repeats a note is not a machine, and is even when quick",
          "[audio][sequence][performer]") {
    Song song = songOf("electric-guitar", {});
    Beat beat = beatOf(NoteValue::Whole, {song.track(0).staff(0).frettedNote(2, 5)});
    const auto repeated = [&](NoteValue value) {
        beat.effects.tremoloPicking = value;
        song.track(0).staff(0).measure(0).voices[0].beats = {beat};
        return byPlace(Sequence(playedByHand(song))).begin()->second;
    };
    const auto uneven = [](const std::vector<PlayedNote>& strokes) {
        double least = 1.0;
        double most = 0.0;
        for (std::size_t r = 0; r + 1 < strokes.size(); ++r) {
            least = std::min(least, strokes[r + 1].start - strokes[r].start);
            most = std::max(most, strokes[r + 1].start - strokes[r].start);
        }
        return most - least;
    };
    const auto slow = repeated(NoteValue::Eighth);
    REQUIRE(slow.size() == 8);
    CHECK(uneven(slow) > 0.004);
    CHECK(uneven(slow) < 0.03);
    const auto strokes = repeated(NoteValue::ThirtySecond);
    REQUIRE(strokes.size() == 32);
    CHECK(uneven(strokes) < 0.001);
    int first = 0;
    int second = 0;
    for (std::size_t r = 0; r + 1 < strokes.size(); ++r) {
        (r % 2 == 0 ? first : second) += strokes[r].velocity;
    }
    CHECK(first / 16.0 > (second / 15.0) + 1.0);
    // The stroke changes hands as it did.
    CHECK(strokes[0].pick == ghostnote::audio::Attack::Down);
    CHECK(strokes[1].pick == ghostnote::audio::Attack::Up);
    // Each ends as the next one starts.
    for (std::size_t r = 0; r + 1 < strokes.size(); ++r) {
        CHECK(strokes[r].end == strokes[r + 1].start);
    }

    // The strings of a chord are struck again by one hand: no further apart than the first time.
    beat.notes.push_back(song.track(0).staff(0).frettedNote(3, 5));
    beat.notes.push_back(song.track(0).staff(0).frettedNote(4, 5));
    song.track(0).staff(0).measure(0).voices[0].beats = {beat};
    std::vector<std::vector<PlayedNote>> strings;
    for (const auto& [place, attacks] : byPlace(Sequence(playedByHand(song)))) {
        if (std::get<0>(place) == 0) {
            strings.push_back(attacks);
        }
    }
    REQUIRE(strings.size() == 3);
    const auto apart = [&strings](std::size_t r) {
        const auto [low, high] =
            std::minmax({strings[0][r].start, strings[1][r].start, strings[2][r].start});
        return high - low;
    };
    CHECK(apart(0) > 0.0);
    for (std::size_t r = 1; r < strings[0].size(); ++r) {
        CHECK(apart(r) <= apart(0) + 1e-9);
    }
}

TEST_CASE("Human touch: soft playing strays by less, and is never lost",
          "[audio][sequence][performer]") {
    const auto spreadAt = [](core::Dynamic dynamic) {
        std::vector<Beat> beats(8, beatOf(NoteValue::Eighth, {core::drumNote(42)}));
        for (Beat& beat : beats) {
            beat.notes[0].effects.dynamic = dynamic;
        }
        const Sequence sequence(playedByHand(songOf("drum-kit", beats)));
        const auto [low, high] = std::ranges::minmax(sequence.notes(), {}, &PlayedNote::velocity);
        return std::pair(low.velocity, high.velocity);
    };
    const auto [softest, soft] = spreadAt(core::Dynamic::PPP); // 16
    CHECK(softest >= 11);
    CHECK(soft <= 21);
    CHECK(softest < soft);
    const auto [low, high] = spreadAt(core::Dynamic::MF); // 80
    CHECK(high - low > 3 * (soft - softest));
}

TEST_CASE("Human touch: a note is struck on the sound it is written on",
          "[audio][sequence][performer]") {
    // Something changes on the second beat of each measure.
    const std::string_view what = GENERATE("arco", "program", "rig");
    CAPTURE(what);
    Song song = songOf("violin", std::vector<Beat>(4, beatOf(NoteValue::Quarter, {keyed(69)})));
    if (what == "arco") {
        for (std::size_t m = 0; m < 16; ++m) {
            std::vector<Beat>& beats = song.track(0).staff(0).measure(m).voices[0].beats;
            beats[0].effects.pizzicato = core::Pizzicato::Pizzicato;
            beats[1].effects.pizzicato = core::Pizzicato::Arco;
        }
    } else if (what == "program") {
        std::vector<core::MixChange> changes;
        for (std::size_t m = 0; m < 16; ++m) {
            changes.push_back({.measure = m,
                               .offset = core::Fraction(1, 4),
                               .parameter = core::MixParameter::Program,
                               .value = m % 2 == 0 ? 41.0 : 40.0});
        }
        song.setMixChanges(0, changes);
    } else {
        song.setRigs(0, {{.id = 1, .name = "one"}, {.id = 2, .name = "two"}});
        std::vector<core::RigChange> changes;
        for (std::size_t m = 0; m < 16; ++m) {
            changes.push_back({.measure = m,
                               .offset = core::Fraction(1, 4),
                               .rig = m % 2 == 0 ? core::RigId{2} : core::RigId{1}});
        }
        song.setRigChanges(0, changes);
    }
    const Sequence sequence(playedByHand(song));
    int early = 0;
    for (std::size_t m = 0; m < 16; ++m) {
        const double beat = (2.0 * static_cast<double>(m)) + 0.5;
        CHECK(attackAt(sequence, m, 1).start >= beat);
        CHECK(attackAt(sequence, m, 1).start < beat + 0.03);
        early += attackAt(sequence, m, 3).start < beat + 1.0 ? 1 : 0;
    }
    CHECK(early > 3); // the others come before their beat as ever
}

TEST_CASE("Human touch: a flam where the sound changes still lands on the beat",
          "[audio][sequence][performer]") {
    // On the first beat of a measure the score has no room for its grace on the sound before.
    const std::size_t on = GENERATE(0U, 1U);
    CAPTURE(on);
    std::vector<Beat> beats(4, beatOf(NoteValue::Quarter, {core::drumNote(38)}));
    beats[on].graces = {
        {.duration = Duration(NoteValue::ThirtySecond), .notes = {core::drumNote(38)}}};
    Song song = songOf("drum-kit", beats);
    song.setRigs(0, {{.id = 1, .name = "one"}, {.id = 2, .name = "two"}});
    std::vector<core::RigChange> changes;
    for (std::size_t m = 0; m < 16; ++m) {
        changes.push_back({.measure = m,
                           .offset = core::Fraction(static_cast<std::int64_t>(on), 4),
                           .rig = m % 2 == 0 ? core::RigId{2} : core::RigId{1}});
    }
    song.setRigChanges(0, changes);
    const Sequence sequence(playedByHand(song));
    for (std::size_t m = 1; m < 16; ++m) {
        const double beat = (2.0 * static_cast<double>(m)) + (0.5 * static_cast<double>(on));
        CAPTURE(m);
        CHECK(attackAt(sequence, m, on).start >= beat);
        CHECK(attackAt(sequence, m, on).start < beat + 0.025);
        std::vector<NoteEvent> strikes;
        std::ranges::copy_if(
            sequence.trackEvents(0), std::back_inserter(strikes), [beat](const NoteEvent& event) {
                return event.kind == EventKind::NoteOn && std::abs(event.time - beat) < 0.1;
            });
        REQUIRE(strikes.size() == 2);
        CHECK(strikes[1].time - strikes[0].time > 0.015);
        CHECK(strikes[1].note.velocity > strikes[0].note.velocity + 10);
    }
}

TEST_CASE("Human touch: the volume is back for a note that comes early after a fade",
          "[audio][sequence][performer]") {
    std::vector<Beat> beats(4, beatOf(NoteValue::Quarter, {keyed(69)}));
    beats[0].effects.fade = core::Fade::Out;
    beats[2].effects.stress = core::Stress::Fortepiano;
    beats[3].effects.fade = core::Fade::In;
    const Song song = playedByHand(songOf("violin", beats));
    const Sequence sequence(song);
    // The volume of the track at `time`, just after what changes there.
    const auto level = [&sequence](double time) {
        const auto swell = sequence.swell(0);
        double value = 1.0;
        for (std::size_t p = 0; p < swell.size(); ++p) {
            if (swell[p].time > time + 1e-9) {
                break;
            }
            value = swell[p].value;
            if (swell[p].gradual && p + 1 < swell.size() && swell[p + 1].time > time) {
                value += (swell[p + 1].value - value) * (time - swell[p].time) /
                         (swell[p + 1].time - swell[p].time);
            }
        }
        return value;
    };
    const auto swell = sequence.swell(0);
    CHECK(std::ranges::is_sorted(swell, {}, &ghostnote::audio::MixPoint::time));
    int early = 0;
    for (std::size_t m = 0; m < 16; ++m) {
        const double bar = 2.0 * static_cast<double>(m);
        const PlayedNote next = attackAt(sequence, m, 1);
        const PlayedNote falls = attackAt(sequence, m, 2);
        const PlayedNote swells = attackAt(sequence, m, 3);
        CAPTURE(m, next.start, falls.start, swells.start);
        early += next.start < bar + 0.5 ? 1 : 0;
        CHECK(level(next.start) == 1.0);
        CHECK(level(next.start - 0.01) < 0.1);
        CHECK(level(falls.start) == 1.0);
        CHECK(level(swells.start - 0.01) < 0.6);
        CHECK(level(swells.start) < 0.05); // it comes in from nothing
        CHECK(level(swells.start + 0.25) > 0.4);
        if (m + 1 < 16) {
            CHECK(level(attackAt(sequence, m + 1, 0).start) == 1.0);
        }
    }
    CHECK(early > 3);
}

TEST_CASE("Human touch: the hardest stroke of a guitar is an accent, and never by chance",
          "[audio][sequence][performer]") {
    Song song = songOf("electric-guitar", {});
    Beat loud = beatOf(NoteValue::Quarter, {song.track(0).staff(0).frettedNote(6, 3)});
    loud.notes[0].effects.dynamic = core::Dynamic::FF;
    loud.effects.hairpin = core::Hairpin::Crescendo;
    Beat hardest = beatOf(NoteValue::Quarter, loud.notes);
    hardest.notes[0].effects.dynamic = core::Dynamic::FFF;
    Beat accented = hardest;
    accented.notes[0].effects.dynamic = core::Dynamic::FF;
    accented.notes[0].effects.accent = core::Accent::Marcato;
    Beat highest = loud;
    highest.notes[0] = song.track(0).staff(0).frettedNote(1, 12);
    highest.notes[0].effects.dynamic = core::Dynamic::FF;
    for (std::size_t m = 0; m < 16; ++m) {
        song.track(0).staff(0).measure(m).voices[0].beats = {loud, loud, highest,
                                                             m % 2 == 0 ? hardest : accented};
    }
    int most = 0;
    const Sequence played(playedByHand(song));
    for (const PlayedNote& note : played.notes()) {
        CHECK((note.velocity == 127) == (note.beat == 3));
        most = std::max<int>(most, note.beat == 3 ? 0 : note.velocity);
    }
    CHECK(most == 126); // the highest, at the end of the crescendo, would go over
}

TEST_CASE("Human touch: a voice or a bow is never quite on the pitch, a key always is",
          "[audio][sequence][performer]") {
    const auto offsets = [](const Song& song) {
        std::vector<int> cents;
        const Sequence heard(song);
        for (const NoteEvent& event : heard.trackEvents(0)) {
            if (event.kind == EventKind::Pitch && event.glide == 0.0f) {
                cents.push_back(event.cents);
            }
        }
        return cents;
    };
    CHECK(offsets(violinSong()).empty());
    const std::vector<int> bowed = offsets(playedByHand(violinSong()));
    CHECK(bowed.size() > 40);
    CHECK(std::ranges::all_of(bowed, [](int cents) { return std::abs(cents) <= 6; }));
    CHECK(offsets(playedByHand(pianoSong())).empty());
}

TEST_CASE("Human touch: a slide on a fretless arrives where the note it joins is",
          "[audio][sequence][performer]") {
    Song song = songOf("fretless-bass", {});
    const Staff& staff = song.track(0).staff(0);
    for (std::size_t m = 0; m < 16; ++m) {
        std::vector<Beat> beats(4, beatOf(NoteValue::Quarter, {staff.frettedNote(2, 5)}));
        beats[0].notes[0].effects.slideOut = core::SlideOut::Legato;
        beats[1].notes[0] = staff.frettedNote(2, 7);
        beats[2].notes[0] = staff.frettedNote(2, 0); // nobody's finger is on it
        song.track(0).staff(0).measure(m).voices[0].beats = beats;
    }
    int cents = 0;
    int slides = 0;
    int strayed = 0;
    const Sequence heard(playedByHand(song));
    for (const NoteEvent& event : heard.trackEvents(0)) {
        if (event.kind == EventKind::Legato) {
            CHECK(event.cents == cents);
            CHECK(std::abs(event.cents - 200) <= 6);
            strayed += event.cents != 200 ? 1 : 0;
            ++slides;
        } else if (event.kind == EventKind::Pitch) {
            CHECK(event.note.key != 38); // the open string
            cents = event.cents;
        }
    }
    CHECK(slides == 16);
    CHECK(strayed > 8);

    // Nor on the one it is pulled off to.
    for (std::size_t m = 0; m < 16; ++m) {
        std::vector<Beat>& beats = song.track(0).staff(0).measure(m).voices[0].beats;
        beats[0].notes[0].effects.slideOut = core::SlideOut::None;
        beats[1].notes[0] = staff.frettedNote(2, 0);
        beats[1].notes[0].effects.legatoFromPrevious = true;
    }
    int pulled = 0;
    const Sequence pulls(playedByHand(song));
    for (const NoteEvent& event : pulls.trackEvents(0)) {
        if (event.kind == EventKind::Legato) {
            CHECK(event.cents == -500);
            ++pulled;
        }
    }
    CHECK(pulled == 16);
}

TEST_CASE("Smart articulations: a shaken note moves its pitch and says so",
          "[audio][sequence][performer]") {
    Song song = songOf("electric-guitar", {}, 1);
    song.track(0).staff(0).measure(0).voices[0].beats = {
        beatOf(NoteValue::Quarter, {song.track(0).staff(0).frettedNote(2, 5)}),
        beatOf(NoteValue::Half, {song.track(0).staff(0).frettedNote(2, 8)})};
    const auto pitched = [](const Sequence& sequence) {
        return std::ranges::count(sequence.trackEvents(0), EventKind::Pitch, &NoteEvent::kind);
    };
    CHECK(pitched(Sequence(song)) == 0);
    song.track(0).setSmartArticulations(true);
    const Sequence even(song);
    CHECK_FALSE(attackAt(even, 0, 0).vibrates);
    CHECK(attackAt(even, 0, 1).vibrates);
    CHECK(pitched(even) > 10);
    CHECK(attackAt(even, 0, 1).start == 0.5); // nothing else of it changes
    // With a human touch the vibrato is a hand's: only up.
    song.track(0).setHumanTouch(true);
    const Sequence human(song);
    CHECK(attackAt(human, 0, 1).vibrates);
    int most = 0;
    for (const NoteEvent& event : human.trackEvents(0)) {
        if (event.kind == EventKind::Pitch) {
            CHECK(event.cents >= 0);
            most = std::max<int>(most, event.cents);
        }
    }
    CHECK(most > 15);
}

TEST_CASE("Human touch: a melody keeps to the recorded force that is written",
          "[audio][sfz][performer]") {
    // Recorded at two forces, as a flute may be: the next is 16 dB louder from one velocity on,
    // and the curve of the first says nothing past its own.
    const auto flute = bankOf("<region> sample=*sine hivel=80 amplitude=10 "
                              "amp_velcurve_40=0.25 amp_velcurve_80=1\n"
                              "<region> sample=*sine lovel=81 amplitude=60\n");
    const auto strokes = [](const Song& song) {
        std::vector<NoteStrike> all;
        const Sequence heard(song);
        for (const NoteEvent& event : heard.trackEvents(0)) {
            if (event.kind == EventKind::NoteOn || event.kind == EventKind::Legato) {
                all.push_back(event.note);
            }
        }
        return all;
    };
    const Song song = songOf("flute", std::vector<Beat>(8, beatOf(NoteValue::Eighth, {keyed(72)})));
    const auto written = strokes(song);
    REQUIRE(std::ranges::all_of(written, [](const NoteStrike& strike) {
        return strike.velocity == 80 && strike.written == 0;
    }));
    const core::Instrument& instrument = song.track(0).instrument();
    const double level = levelOf(*flute, instrument, written.front());
    int harder = 0;
    for (const NoteStrike& strike : strokes(playedByHand(song))) {
        CAPTURE(int{strike.velocity});
        const double by = 20.0 * std::log10(levelOf(*flute, instrument, strike) / level);
        CHECK(std::abs(by) < 3.0);
        CHECK((by > 0.0) == (strike.velocity > 80)); // how hard it is played is still heard
        harder += strike.velocity > 80 ? 1 : 0;
    }
    CHECK(harder > 10);

    // Where one force fades into the next, it does not fall between them.
    const auto faded =
        bankOf("<region> sample=*sine hivel=84 amp_velcurve_80=1 amp_velcurve_84=0\n"
               "<region> sample=*sine lovel=80 amp_velcurve_80=0 amp_velcurve_84=1\n");
    NoteStrike softer(72, 80);
    softer.written = 85;
    CHECK(levelOf(*faded, instrument, softer) > 0.8 * levelOf(*faded, instrument, {72, 85}));

    // What is joined to a note keeps to its own.
    const Song hammered = playedByHand(guitarSong());
    const auto picked = strokes(hammered);
    CHECK(std::ranges::all_of(picked, [](const NoteStrike& strike) { return strike.written > 0; }));
    CHECK(picked.size() == strokes(guitarSong()).size());

    // A pick that only brushes the string leaves out some of the highs, and none of the rest. No
    // stroke does without a player.
    const Song run =
        songOf("electric-guitar", std::vector<Beat>(16, beatOf(NoteValue::Sixteenth, {keyed(64)})));
    const auto brushes = [](const NoteStrike& strike) {
        return strike.eased;
    };
    CHECK(std::ranges::count_if(strokes(playedByHand(run)), brushes) > 10);
    CHECK(std::ranges::none_of(strokes(run), brushes));
    const auto wave = bankOf("<region> sample=*sine\n");
    const auto eased = [&](int key) {
        NoteStrike strike(key, 80);
        const double open = levelOf(*wave, instrument, strike);
        strike.eased = true;
        return levelOf(*wave, instrument, strike) / open;
    };
    CHECK(eased(45) > 0.99);
    CHECK(eased(120) < 0.8); // 8.4 kHz
    CHECK(eased(120) > 0.4);

    // A drum has the force of each stroke.
    const Song drums =
        songOf("drum-kit", std::vector<Beat>(8, beatOf(NoteValue::Eighth, {core::drumNote(42)})));
    const auto hats = strokes(playedByHand(drums));
    CHECK(std::ranges::all_of(hats, [](const NoteStrike& strike) { return strike.written == 0; }));
    CHECK(std::ranges::any_of(hats, [](const NoteStrike& strike) { return strike.velocity > 80; }));

    // Without a slap of its own a bass plucks harder instead, by whichever of the two forces.
    const auto bass = bankOf("<region> sample=*sine hivel=80 amplitude=10\n"
                             "<region> sample=*sine lovel=81 amplitude=60\n",
                             Attack::Finger);
    const core::Instrument fretted{.kind = core::InstrumentKind::Fretted, .midiProgram = 33};
    for (const Attack attack : {Attack::Finger, Attack::Slap, Attack::Pop, Attack::Tap}) {
        for (const int velocity : {70, 100}) {
            CAPTURE(static_cast<int>(attack), velocity);
            NoteStrike strike(40, velocity, ghostnote::audio::Touch::Normal, 0, attack);
            const double plain = levelOf(*bass, fretted, strike);
            strike.written = strike.velocity;
            CHECK(levelOf(*bass, fretted, strike) == plain);
        }
    }

    // The takes of a hammer-on are chosen as those of a picked note.
    const auto sound = bankOf("<region> sample=*sine trigger=first amplitude=10\n"
                              "<region> sample=*sine trigger=legato hivel=80 amplitude=10\n"
                              "<region> sample=*sine trigger=legato lovel=81 amplitude=60\n")
                           ->sound(fretted, 48000.0);
    const auto heard = [&sound] {
        std::vector<float> frames(4800);
        sound->render(frames);
        return peakLevel({frames.end() - 480, frames.end()});
    };
    sound->noteOn({45, 80});
    const float before = heard();
    NoteStrike hammer(45, 84);
    hammer.written = 80;
    sound->legato(hammer, 200.0);
    CHECK(heard() > before);
    CHECK(heard() < 1.5f * before);
}

TEST_CASE("Smart articulations: a sampled kit plays the place a drummer chose, if it has it",
          "[audio][sfz][performer]") {
    const core::Instrument drums{.kind = core::InstrumentKind::Percussion};
    const auto level = [&drums](const auto& bank, int stroke, Attack place) {
        const NoteStrike strike(stroke, 127, ghostnote::audio::Touch::Normal, 0, place);
        return static_cast<int>(std::lround(100.0 * levelOf(*bank, drums, strike)));
    };
    const auto full = bankOf("<control> label_cc4=HiHatPedal set_cc4=96 "
                             "label_key42=Closed hi-hat: tip label_key46=Open hi-hat: edge "
                             "label_key38=Snare label_key1=Snare: off centre label_key91=Rimshot\n"
                             "<region> sample=*sine key=42 locc4=0 hicc4=127 amplitude=10\n"
                             "<region> sample=*sine key=46 locc4=88 hicc4=127 amplitude=20\n"
                             "<region> sample=*sine key=46 locc4=0 hicc4=87 amplitude=30\n"
                             "<region> sample=*sine key=38 amplitude=40\n"
                             "<region> sample=*sine key=1 transpose=40 amplitude=50\n"
                             "<region> sample=*sine key=91 amplitude=60\n");
    CHECK(level(full, 42, Attack::Auto) == 10);
    CHECK(level(full, 42, Attack::HatEdge) == 20); // closed: the pedal is down
    CHECK(level(full, 38, Attack::Auto) == 40);
    CHECK(level(full, 38, Attack::OffCentre) == 50);
    CHECK(level(full, 38, Attack::Rimshot) == 60);

    // A kit whose open hat is only open, and that names no place, plays the drum.
    const auto plain = bankOf("<control> label_key46=Open hi-hat: edge\n"
                              "<region> sample=*sine key=42 amplitude=10\n"
                              "<region> sample=*sine key=46 amplitude=20\n"
                              "<region> sample=*sine key=38 amplitude=40\n"
                              "<region> sample=*sine key=91 amplitude=60\n");
    CHECK(level(plain, 42, Attack::HatEdge) == 10);
    CHECK(level(plain, 38, Attack::OffCentre) == 40);
    CHECK(level(plain, 38, Attack::Rimshot) == 40);

    // The song says where, and the played note says so too.
    Song song = songOf("drum-kit",
                       std::vector<Beat>(8, beatOf(NoteValue::Eighth, {core::drumNote(42)})), 1);
    const auto edges = [&song] {
        const Sequence sequence(song);
        return std::ranges::count_if(sequence.trackEvents(0), [](const NoteEvent& event) {
            return event.kind == EventKind::NoteOn && event.note.attack.type() == Attack::HatEdge;
        });
    };
    CHECK(edges() == 0);
    song.track(0).setSmartArticulations(true);
    CHECK(edges() == 4);
}

TEST_CASE("Human touch: a start among the notes strikes the one that came a little early",
          "[audio][player][performer]") {
    // One quarter in four, on the second beat, so that nothing else sounds.
    Song song = songOf("organ", {Beat{.duration = Duration(NoteValue::Quarter)},
                                 beatOf(NoteValue::Quarter, {keyed(60)}),
                                 Beat{.duration = Duration(NoteValue::Half)}});
    song.track(0).setHumanTouch(true);
    const Sequence sequence(song);
    std::size_t early = 0;
    for (std::size_t m = 0; m < 16; ++m) {
        const double beat = (2.0 * static_cast<double>(m)) + 0.5;
        const PlayedNote note = attackAt(sequence, m, 1);
        const auto at = static_cast<std::size_t>(std::ranges::find(sequence.notes(), note) -
                                                 sequence.notes().begin());
        CHECK_THAT(sequence.dueAt(at), WithinAbs(beat, 1e-9));
        early += note.start < beat ? 1U : 0U;

        ghostnote::audio::OfflineRenderer from(song, sequence,
                                               {.tail = 0.0, .range = std::pair{beat, beat + 0.2}});
        CHECK(peakLevel(from.renderRest()) > 0.02f);
        // A range up to the beat has nothing of it.
        ghostnote::audio::OfflineRenderer until(
            song, sequence, {.tail = 0.1, .range = std::pair{beat - 0.3, beat}});
        CHECK(peakLevel(until.renderRest()) == 0.0f);
    }
    CHECK(early > 3);
    CHECK(early < 13);
}

TEST_CASE("Human touch: a start on a hammered note, or on a grace on the beat, plays it",
          "[audio][player][performer]") {
    const bool drums = GENERATE(false, true);
    CAPTURE(drums);
    Song song = songOf(drums ? "drum-kit" : "electric-guitar", {});
    for (std::size_t m = 0; m < 16; ++m) {
        std::vector<Beat>& beats = song.track(0).staff(0).measure(m).voices[0].beats;
        if (drums) {
            beats = {beatOf(NoteValue::Whole, {core::drumNote(38)})};
            beats[0].graces = {{.duration = Duration(NoteValue::Eighth),
                                .notes = {core::drumNote(38)},
                                .onBeat = true}};
        } else { // from the last note of the measure before
            const Staff& staff = song.track(0).staff(0);
            beats = {beatOf(NoteValue::Quarter, {staff.frettedNote(3, 7)}),
                     Beat{.duration = Duration(NoteValue::Half)},
                     beatOf(NoteValue::Quarter, {staff.frettedNote(3, 5)})};
            beats[0].notes[0].effects.legatoFromPrevious = true;
        }
    }
    const Sequence sequence(playedByHand(song));
    const EventKind kind = drums ? EventKind::NoteOn : EventKind::Legato;
    const auto dispatched = [&](double from, double to) {
        ghostnote::audio::OfflineRenderer renderer(
            song, sequence, {.tail = 0.0, .logEvents = true, .range = std::pair{from, to}});
        CHECK(!renderer.renderRest().empty());
        return std::ranges::count(renderer.log(), kind, &ghostnote::audio::LoggedEvent::kind);
    };
    int early = 0;
    for (std::size_t m = 1; m < 16; ++m) {
        const double bar = 2.0 * static_cast<double>(m);
        early += std::ranges::any_of(sequence.trackEvents(0),
                                     [&](const NoteEvent& event) {
                                         return event.kind == kind && event.time < bar &&
                                                event.time > bar - 0.05;
                                     })
                     ? 1
                     : 0;
        CAPTURE(m);
        CHECK(dispatched(bar, bar + 0.1) == 1);
        CHECK(dispatched(bar - 0.1, bar) == 0); // nor is it in a range that ends there
    }
    CHECK(early > 2);
}

TEST_CASE("Human touch: a start on a flam strikes the drum it leads to, and not its grace",
          "[audio][player][performer]") {
    // The grace is as loud as it gets, and the stroke hardly there.
    Song song = songOf("drum-kit", {beatOf(NoteValue::Whole, {core::drumNote(42)})}, 4);
    for (std::size_t m = 0; m < 4; ++m) {
        Beat& beat = song.track(0).staff(0).measure(m).voices[0].beats[0];
        beat.notes[0].effects.velocity = {.mode = core::VelocityMode::Value, .value = 1};
        beat.graces = {
            {.duration = Duration(NoteValue::ThirtySecond), .notes = {core::drumNote(36)}}};
        beat.graces[0].notes[0].effects.velocity = {.mode = core::VelocityMode::Value,
                                                    .value = 127};
    }
    song.track(0).setHumanTouch(true);
    const Sequence sequence(song);
    const auto peakFrom = [&](double from) {
        ghostnote::audio::OfflineRenderer renderer(song, sequence,
                                                   {.tail = 0.0, .range = std::pair{from, 4.3}});
        return peakLevel(renderer.renderRest());
    };
    CHECK(peakFrom(3.9) > 0.05f);
    CHECK(peakFrom(4.0) < 0.2f * peakFrom(3.9));
    CHECK(peakFrom(4.0) > 0.0f);
}
