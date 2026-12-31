// SPDX-License-Identifier: AGPL-3.0-or-later
// What a player makes of a part written plain: the human touch (ADR-0513) and the
// articulations a player chooses (ADR-0514).
#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/percussion.hpp>
#include <ghostnote/core/performance.hpp>
#include <ghostnote/core/performer.hpp>
#include <ghostnote/core/playing_style.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/stray.hpp>
#include <ghostnote/core/tempo_map.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <initializer_list>
#include <iterator>
#include <map>
#include <set>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

using namespace ghostnote::core;

namespace {

constexpr int kKick = 36;
constexpr int kSnare = 38;
constexpr int kHat = 42;
constexpr int kOpenHat = 46;
constexpr auto kQuarter = NoteValue::Quarter;
constexpr auto kEighth = NoteValue::Eighth;
constexpr auto kSixteenth = NoteValue::Sixteenth;

Beat struck(NoteValue value, std::initializer_list<int> drums, Dynamic dynamic = Dynamic::MF) {
    Beat beat{.duration = Duration(value)};
    for (const int id : drums) {
        beat.notes.push_back(drumNote(id));
        beat.notes.back().effects.dynamic = dynamic;
    }
    return beat;
}

// A track of `preset` with a human touch that plays `beats` in each of its measures.
Song songOf(std::string_view preset, const std::vector<Beat>& beats, std::size_t measures = 64) {
    Song song;
    song.addTrack(Track::fromPreset(*findInstrumentPreset(preset)));
    song.appendMeasures(measures);
    for (std::size_t m = 0; m < measures; ++m) {
        song.track(0).staff(0).measure(m).voices[0].beats = beats;
    }
    song.track(0).setHumanTouch(true);
    return song;
}
Song drumSong(const std::vector<Beat>& beats, std::size_t measures = 64) {
    return songOf("drum-kit", beats, measures);
}

// Each note as played, in order: where it is written and what its player makes of it.
struct Played {
    std::size_t track = 0;
    std::size_t measure = 0;
    std::size_t beat = 0;
    std::size_t grace = 0;
    int key = 0; // or the stroke of a drum
    double time = 0.0;
    Rendition made;
    Release release;

    [[nodiscard]] double at() const { return time + made.seconds; }
};

std::vector<Played> played(const Song& song, double speed = 1.0) {
    const TempoMap tempo(song, speed);
    const std::vector<SoundingNote> notes = soundingNotes(song);
    std::vector<Fraction> starts;
    std::vector<double> seconds;
    Fraction at;
    double time = 0.0;
    for (std::size_t m = 0; m < song.measureCount(); ++m) {
        starts.push_back(at);
        seconds.push_back(time);
        const Fraction length = song.measureHeader(m).timeSignature.measureLength();
        at += length;
        time += tempo.secondsInto(m, length.toDouble());
    }
    const Performer performer(song, tempo, PlayedStrokes(song), notes, starts);
    std::vector<Played> result;
    for (std::size_t i = 0; i < notes.size(); ++i) {
        const SoundingNote& note = notes[i];
        const bool drum = song.track(note.track).instrument().kind == InstrumentKind::Percussion;
        const double start =
            seconds[note.measure] +
            tempo.secondsInto(note.measure, (note.start - starts[note.measure]).toDouble());
        result.push_back({.track = note.track,
                          .measure = note.measure,
                          .beat = note.beat,
                          .grace = note.grace,
                          .key = drum ? drumId(noteOf(song, note)) : note.key,
                          .time = start,
                          .made = performer.of(i, note.measure, start),
                          .release = performer.release(i)});
    }
    return result;
}

// The notes of `key` on beat `beat` of their measures.
std::vector<Played> strokesOf(const std::vector<Played>& notes, int key, std::size_t beat) {
    std::vector<Played> own;
    std::ranges::copy_if(notes, std::back_inserter(own), [&](const Played& note) {
        return note.key == key && note.beat == beat && note.grace == 0;
    });
    REQUIRE(!own.empty());
    return own;
}

template <class Value>
double mean(const std::vector<Played>& notes, Value value) {
    double sum = 0.0;
    for (const Played& note : notes) {
        sum += static_cast<double>(value(note));
    }
    return sum / static_cast<double>(notes.size());
}
template <class Value>
double deviation(const std::vector<Played>& notes, Value value) {
    const double middle = mean(notes, value);
    return std::sqrt(mean(notes, [&](const Played& note) {
        const double off = static_cast<double>(value(note)) - middle;
        return off * off;
    }));
}
constexpr auto kVelocity = [](const Played& note) {
    return note.made.velocity;
};
constexpr auto kSeconds = [](const Played& note) {
    return note.made.seconds;
};

// The mean velocity added to `key` on beat `beat` of its measure.
double leaned(const std::vector<Played>& notes, int key, std::size_t beat) {
    return mean(strokesOf(notes, key, beat), kVelocity);
}

// Eighths on the hi-hat, with the kick on one and three and the snare on two and four.
std::vector<Beat> rock(Dynamic dynamic = Dynamic::MF) {
    return {struck(kEighth, {kKick, kHat}, dynamic),  struck(kEighth, {kHat}, dynamic),
            struck(kEighth, {kSnare, kHat}, dynamic), struck(kEighth, {kHat}, dynamic),
            struck(kEighth, {kKick, kHat}, dynamic),  struck(kEighth, {kHat}, dynamic),
            struck(kEighth, {kSnare, kHat}, dynamic), struck(kEighth, {kHat}, dynamic)};
}

// Where `key` lands on each beat of a measure of `song`, with articulations to choose.
std::vector<DrumPlace> places(Song song, int key) {
    song.track(0).setSmartArticulations(true);
    std::vector<DrumPlace> landed;
    for (const Played& note : played(song)) {
        if (note.key == key && note.measure == 1) {
            landed.push_back(note.made.place);
        }
    }
    return landed;
}

Beat keys(NoteValue value, std::initializer_list<int> pitches) {
    Beat beat{.duration = Duration(value)};
    for (const int key : pitches) {
        beat.notes.push_back(Note{.pitch = Pitch::fromMidi(key)});
    }
    return beat;
}

// Fret 2 of each of `strings` of a guitar.
Beat fretted(const Song& song, NoteValue value, std::initializer_list<int> strings) {
    Beat beat{.duration = Duration(value)};
    for (const int string : strings) {
        beat.notes.push_back(song.track(0).staff(0).frettedNote(string, 2));
    }
    return beat;
}
Song guitarSong(NoteValue value, std::initializer_list<int> strings, std::size_t beats,
                Strum strum = Strum::None) {
    Song song = songOf("electric-guitar", {});
    Beat beat = fretted(song, value, strings);
    beat.effects.strum = strum;
    for (std::size_t m = 0; m < song.measureCount(); ++m) {
        song.track(0).staff(0).measure(m).voices[0].beats.assign(beats, beat);
    }
    return song;
}

// The notes of one chord, by when they sound.
std::vector<Played> chordAt(std::vector<Played> notes, std::size_t measure, std::size_t beat) {
    std::erase_if(notes, [&](const Played& note) {
        return note.measure != measure || note.beat != beat || note.grace != 0;
    });
    std::ranges::sort(notes, {}, &Played::at);
    return notes;
}
double across(const std::vector<Played>& chord) {
    return chord.back().at() - chord.front().at();
}

} // namespace

TEST_CASE("Numbers stray near a normal one, the same for the same seed", "[core][performer]") {
    double sum = 0.0;
    double square = 0.0;
    double before = 0.0;
    double near = 0.0;
    double drift = 0.0;
    constexpr int kDraws = 20'000;
    for (int i = 0; i < kDraws; ++i) {
        const std::uint64_t seed = mixed(7, static_cast<std::uint64_t>(i));
        const double z = strayed(seed);
        CHECK(z == strayed(seed));
        CHECK(std::abs(strayed(seed, 1.5)) <= 1.5);
        sum += z;
        square += z * z;
        near += z * before;
        before = z;
        const double w = wandered(3, i * 0.7);
        drift += w * w;
    }
    CHECK(std::abs(sum / kDraws) < 0.03);
    CHECK(std::abs((square / kDraws) - 1.0) < 0.05);
    CHECK(std::abs(near / kDraws) < 0.03);
    CHECK(std::abs((drift / kDraws) - 1.0) < 0.15);
    // A curve, not a jump.
    CHECK(std::abs(wandered(3, 10.0) - wandered(3, 10.01)) < 0.1);
    CHECK(wandered(3, 10.0) != wandered(4, 10.0));
}

TEST_CASE("Human touch: only a track asked for it is played so", "[core][performer]") {
    Song song = drumSong(rock(), 2);
    const auto plain = [](const Played& note) {
        return note.made == Rendition{};
    };
    CHECK(std::ranges::none_of(played(song), plain));
    song.track(0).setHumanTouch(false);
    CHECK(std::ranges::all_of(played(song), plain));

    // A sound effect has nobody to play it.
    Song effect = songOf("piano", {keys(kQuarter, {60})}, 2);
    CHECK(std::ranges::none_of(played(effect), plain));
    CHECK(hasPlayer(effect.track(0).instrument()));
    effect.track(0).setMidiProgram(124); // a telephone
    CHECK(std::ranges::all_of(played(effect), plain));
    CHECK_FALSE(hasPlayer(effect.track(0).instrument()));
}

TEST_CASE("Human touch: the hand that keeps time leans on the beat, by less when two share it",
          "[core][performer]") {
    const std::vector<Played> eighths = played(drumSong(rock()));
    CHECK(leaned(eighths, kHat, 2) > leaned(eighths, kHat, 3) + 10);
    // Two quick strokes among them do not take two hands.
    std::vector<Beat> pair = rock();
    pair[7] = struck(kSixteenth, {kHat});
    pair.push_back(pair[7]);
    CHECK(leaned(played(drumSong(pair)), kHat, 3) == leaned(eighths, kHat, 3));
    CHECK(leaned(eighths, kHat, 2) > leaned(eighths, kHat, 4) + 5); // with the snare
    CHECK(std::abs(leaned(eighths, kSnare, 2)) < 3);

    // Sixteenths: one hand at 90 a minute, two at 140.
    const std::vector<Beat> sixteenths(16, struck(kSixteenth, {kHat}));
    const auto shape = [&](double tempo) {
        Song song = drumSong(sixteenths);
        song.setStartTempo(Tempo(tempo));
        const std::vector<Played> strokes = played(song);
        CHECK(leaned(strokes, kHat, 4) > leaned(strokes, kHat, 6));
        CHECK(leaned(strokes, kHat, 6) > leaned(strokes, kHat, 5));
        return leaned(strokes, kHat, 4) - leaned(strokes, kHat, 5);
    };
    CHECK(shape(90) > shape(140) + 4);

    // One opened between the beats is there to be heard.
    std::vector<Beat> open = rock();
    open[7] = struck(kEighth, {kOpenHat});
    CHECK(leaned(played(drumSong(open)), kOpenHat, 7) > -3);
}

TEST_CASE("Human touch: the hand leans on the beats of the metre, whatever it is",
          "[core][performer]") {
    // The beats are `every` strokes apart, `count` of them to a measure of `time`.
    const auto leans = [](const TimeSignature& time, NoteValue value, std::size_t count,
                          std::size_t every) {
        Song song = drumSong(std::vector<Beat>(count, struck(value, {kHat})));
        for (std::size_t m = 0; m < song.measureCount(); ++m) {
            song.measureHeader(m).timeSignature = time;
        }
        const std::vector<Played> strokes = played(song);
        for (std::size_t at = 0; at < count; ++at) {
            CAPTURE(time.toString(), at);
            if (at % every != 0) {
                CHECK(leaned(strokes, kHat, at) < leaned(strokes, kHat, at - (at % every)) - 5);
            }
        }
    };
    leans(TimeSignature(12, 8), kEighth, 12, 3);
    leans(TimeSignature(12, 16), kSixteenth, 12, 3);
    leans(TimeSignature(6, 16), kSixteenth, 6, 3);
    leans(TimeSignature(3, 8), kEighth, 3, 3);
    leans(TimeSignature(7, 8), kEighth, 7, 2);
}

TEST_CASE("Human touch: a quick snare beside its own beats is a light one, and a fill grows",
          "[core][performer]") {
    std::vector<Beat> beats = rock();
    beats[4] = struck(kSixteenth, {kKick, kHat});
    beats.insert(beats.begin() + 5, struck(kSixteenth, {kSnare}));
    const std::vector<Played> groove = played(drumSong(beats));
    CHECK(leaned(groove, kSnare, 2) > leaned(groove, kSnare, 5) + 12);

    // Half a measure of time and a fill of four on the last beat.
    std::vector<Beat> filled(6, struck(kEighth, {kHat}));
    for (int i = 0; i < 4; ++i) {
        filled.push_back(struck(kSixteenth, {kSnare}));
    }
    const std::vector<Played> fill = played(drumSong(filled));
    CHECK(leaned(fill, kSnare, 8) > leaned(fill, kSnare, 6) - 4);
    CHECK(leaned(fill, kSnare, 9) > leaned(fill, kSnare, 7) + 3);

    // The hands written on it come first.
    filled[7].notes[0].effects.sticking = Sticking::Right;
    CHECK(leaned(played(drumSong(filled)), kSnare, 7) > leaned(fill, kSnare, 7) + 3);

    // Two feet that run are even.
    const std::vector<Played> run =
        played(drumSong(std::vector<Beat>(16, struck(kSixteenth, {kKick}))));
    CHECK(std::abs(leaned(run, kKick, 4) - leaned(run, kKick, 5)) < 1);
    CHECK(deviation(strokesOf(run, kKick, 5), kVelocity) < 1.5);
}

TEST_CASE("Human touch: what the score says of a note stays", "[core][performer]") {
    std::vector<Beat> beats = rock();
    beats[1].notes[0].effects.accent = Accent::Accent;
    beats[3].notes[0].effects.velocity = {.mode = VelocityMode::Value, .value = 70};
    beats[5].notes[0].effects.timing.startOffset = 30;
    const std::vector<Played> strokes = played(drumSong(beats));
    CHECK(std::abs(leaned(strokes, kHat, 1)) < 3);
    CHECK(leaned(strokes, kHat, 5) < -6);
    for (const Played& each : strokes) {
        CHECK((each.beat != 3 || (each.made.velocity == 0 && each.made.force == 0.0f)));
        CHECK((each.beat != 5 || each.made.seconds == 0.0));
    }
}

TEST_CASE("Human touch: a beat with a grace note on it is still that beat", "[core][performer]") {
    std::vector<Beat> beats = rock();
    beats[2].graces = {
        {.duration = Duration(kSixteenth), .notes = {drumNote(kSnare)}, .onBeat = true}};
    const std::vector<Played> strokes = played(drumSong(beats));
    CHECK(std::abs(leaned(strokes, kSnare, 2)) < 3);
    CHECK(leaned(strokes, kHat, 2) > leaned(strokes, kHat, 3) + 10);
    // ...for its place on the drum too, whoever plays it.
    Song song = drumSong(beats);
    CHECK(places(song, kHat)[2] == DrumPlace::Edge);
    song.track(0).setHumanTouch(false);
    CHECK(places(song, kHat)[2] == DrumPlace::Edge);

    std::vector<Beat> line(4, keys(kQuarter, {60}));
    line[0].graces = {
        {.duration = Duration(kEighth), .notes = keys(kEighth, {59}).notes, .onBeat = true}};
    const std::vector<Played> notes = played(songOf("piano", line));
    CHECK(leaned(notes, 60, 0) > leaned(notes, 60, 1) + 2);
}

TEST_CASE("Human touch: a part is played the same at any speed", "[core][performer]") {
    const auto velocities = [](double tempo, double speed = 1.0) {
        Song song = drumSong(std::vector<Beat>(8, struck(kEighth, {kSnare})));
        song.setStartTempo(Tempo(tempo));
        std::vector<int> each;
        std::ranges::transform(played(song, speed), std::back_inserter(each), kVelocity);
        return each;
    };
    // Eighths at 150 a minute are on the line between single strokes and a run of the hands.
    const std::vector<int> strokes = velocities(150);
    CHECK(strokes == velocities(148));
    CHECK(strokes != velocities(152));
    for (const double speed : {0.6, 0.9, 1.25}) {
        CHECK(strokes == velocities(150, speed));
    }
}

TEST_CASE("Human touch: a drum struck alone strays with its hand and no more",
          "[core][performer]") {
    std::size_t together = 0;
    for (const Played& note : played(drumSong(rock()))) {
        if (note.beat % 2 == 1) {
            CHECK(note.made.seconds == note.made.hand);
        } else {
            together += note.made.seconds == note.made.hand ? 1U : 0U;
        }
    }
    CHECK(together == 0);
}

TEST_CASE("Human touch: hands stray one by one from a slow pulse, the same every time",
          "[core][performer]") {
    const std::string_view preset = GENERATE("drum-kit", "electric-guitar", "piano");
    CAPTURE(preset);
    Song song = songOf(preset, {});
    song.setStartTempo(Tempo(80));
    const bool drum = preset == "drum-kit";
    const Beat beat = drum                          ? struck(kSixteenth, {kHat})
                      : preset == "electric-guitar" ? fretted(song, kSixteenth, {5})
                                                    : keys(kSixteenth, {60});
    for (std::size_t m = 0; m < song.measureCount(); ++m) {
        song.track(0).staff(0).measure(m).voices[0].beats.assign(16, beat);
    }
    const std::vector<Played> strokes = played(song);
    const std::vector<Played> again = played(song);
    REQUIRE(strokes.size() == again.size());
    // The change of each interval, which the next one makes up for.
    std::vector<double> gaps;
    for (std::size_t i = 1; i < strokes.size(); ++i) {
        CHECK(strokes[i].made == again[i].made);
        CHECK(std::abs(strokes[i].made.seconds) < 0.02);
        gaps.push_back(strokes[i].made.seconds - strokes[i - 1].made.seconds);
    }
    double square = 0.0;
    double next = 0.0;
    for (std::size_t i = 1; i < gaps.size(); ++i) {
        square += gaps[i] * gaps[i];
        next += gaps[i] * gaps[i - 1];
    }
    const double change = std::sqrt(square / static_cast<double>(gaps.size()));
    CHECK(change > 0.002);
    CHECK(change < 0.0087); // what a drummer was measured to play (Räsänen et al. 2015)
    CHECK(next / square < -0.3);
    CHECK(deviation(strokes, kSeconds) < 0.006);
    CHECK(std::abs(mean(strokes, kSeconds)) < 0.002);
}

TEST_CASE("Human touch: a quick run is even, whatever is struck in it", "[core][performer]") {
    const std::string_view preset =
        GENERATE("drum-kit", "electric-guitar", "electric-bass", "piano");
    CAPTURE(preset);
    // Sixteenths at 170, 88 ms each, with more than one note on every fourth and on the
    // downbeat they end on.
    Song song = songOf(preset, {});
    song.setStartTempo(Tempo(170));
    const bool fretboard = preset == "electric-guitar" || preset == "electric-bass";
    const Beat chord = preset == "drum-kit" ? struck(kSixteenth, {kKick, kSnare, kHat})
                       : fretboard          ? fretted(song, kSixteenth, {2, 3, 4})
                                            : keys(kSixteenth, {48, 60, 64, 72});
    const Beat single = preset == "drum-kit" ? struck(kSixteenth, {kKick})
                        : fretboard          ? fretted(song, kSixteenth, {4})
                                             : keys(kSixteenth, {48});
    for (std::size_t m = 0; m < song.measureCount(); ++m) {
        std::vector<Beat>& beats = song.track(0).staff(0).measure(m).voices[0].beats;
        beats.assign(m % 2 == 0 ? 16 : 1, single);
        for (std::size_t b = 0; b < beats.size(); b += 4) {
            beats[b] = chord;
        }
    }
    // By how much the time from each stroke to the next is off: the ear hears 6 ms.
    const auto unevenness = [&song](double speed) {
        std::map<double, double> first; // what is heard first of each stroke, by when it is written
        for (const Played& note : played(song, speed)) {
            const auto stroke = first.try_emplace(note.time, note.at()).first;
            stroke->second = std::min(stroke->second, note.at());
        }
        double most = 0.0;
        for (auto next = std::next(first.begin()); next != first.end(); ++next) {
            const auto& [due, at] = *std::prev(next);
            if (next->first - due < 0.1 / speed) {
                most = std::max(most, std::abs((next->second - at) - (next->first - due)));
            }
        }
        return most;
    };
    CHECK(unevenness(1.0) < 0.004);
    CHECK(unevenness(0.4) > 0.006); // a hand has time to stray in when it is slow
}

TEST_CASE("Human touch: the players of a song follow one pulse", "[core][performer]") {
    Song song = drumSong(std::vector<Beat>(4, struck(kQuarter, {kKick})), 128);
    song.addTrack(Track::fromPreset(*findInstrumentPreset("electric-bass")));
    song.track(1).setHumanTouch(true);
    for (std::size_t m = 0; m < 128; ++m) {
        song.track(1).staff(0).measure(m).voices[0].beats.assign(
            4, Beat{.duration = Duration(kQuarter),
                    .notes = {song.track(1).staff(0).frettedNote(3, 2)}});
    }
    std::vector<Played> kicks;
    std::vector<Played> bass;
    for (const Played& note : played(song)) {
        (note.track == 0 ? kicks : bass).push_back(note);
    }
    REQUIRE(kicks.size() == bass.size());
    std::vector<Played> apart = kicks;
    for (std::size_t i = 0; i < apart.size(); ++i) {
        apart[i].made.seconds -= bass[i].made.seconds;
        CHECK(std::abs(apart[i].made.seconds) < 0.016);
    }
    // They are nearer to each other than two who do not listen would be.
    const double alone = std::hypot(deviation(kicks, kSeconds), deviation(bass, kSeconds));
    CHECK(deviation(apart, kSeconds) < 0.8 * alone);
    CHECK(deviation(apart, kSeconds) > 0.002);

    // With one who keeps to the grid nobody else wanders: only the hand strays.
    song.track(1).setHumanTouch(false);
    std::vector<Played> still = played(song);
    std::erase_if(still, [](const Played& note) { return note.track != 0; });
    CHECK(deviation(still, kSeconds) < 0.75 * deviation(kicks, kSeconds));
}

TEST_CASE("Human touch: a change in one measure leaves the others as they were",
          "[core][performer]") {
    Song song = drumSong(rock(), 8);
    const std::vector<Played> before = played(song);
    song.track(0).staff(0).measure(3).voices[0].beats = {struck(kQuarter, {kSnare}),
                                                         struck(kQuarter, {kSnare})};
    const std::vector<Played> after = played(song);
    std::size_t compared = 0;
    for (const Played& note : after) {
        const auto was = std::ranges::find_if(before, [&](const Played& other) {
            return other.measure == note.measure && other.beat == note.beat &&
                   other.key == note.key;
        });
        if (note.measure != 3) {
            REQUIRE(was != before.end());
            CHECK(was->made == note.made);
            ++compared;
        }
    }
    CHECK(compared == 7 * 12);

    // Nor does a tempo or a fermata there, which moves all that follows.
    Song slower = drumSong(rock(), 8);
    slower.measureHeader(3).tempoChanges = {{.offset = Fraction(0), .tempo = Tempo(90)}};
    slower.measureHeader(4).tempoChanges = {{.offset = Fraction(0), .tempo = Tempo(120)}};
    slower.track(0).staff(0).measure(2).voices[0].beats[7].effects.fermata = Fermata::Long;
    const std::vector<Played> moved = played(slower);
    REQUIRE(moved.size() == before.size());
    CHECK(moved.back().time > before.back().time + 0.5);
    for (std::size_t i = 0; i < moved.size(); ++i) {
        CHECK(moved[i].made.velocity == before[i].made.velocity);
        CHECK((moved[i].measure == 3 || moved[i].made == before[i].made));
    }
}

TEST_CASE("Human touch: a pick goes over the strings in order, with the beat in the middle",
          "[core][performer]") {
    const std::vector<Played> strummed =
        played(guitarSong(kQuarter, {1, 2, 3, 4, 5, 6}, 4, Strum::None));
    const std::vector<Played> up = played(guitarSong(kQuarter, {1, 2, 3, 4, 5, 6}, 4, Strum::Up));
    double middle = 0.0;
    for (std::size_t m = 1; m < 64; ++m) {
        const std::vector<Played> down = chordAt(strummed, m, 1);
        REQUIRE(down.size() == 6);
        CHECK(std::ranges::is_sorted(down, {}, &Played::key));
        CHECK(across(down) > 0.02);
        CHECK(across(down) < 0.045);
        middle += (down.front().made.seconds + down.back().made.seconds) / 2.0 / 63.0;
        CHECK(std::ranges::is_sorted(chordAt(up, m, 1), std::ranges::greater{}, &Played::key));
    }
    CHECK(std::abs(middle) < 0.003);
    // An upstroke is lighter, more so where it ends.
    CHECK(mean(up, kVelocity) < mean(strummed, kVelocity) - 3);
    const std::vector<Played> last = chordAt(up, 5, 1);
    CHECK(last.back().key < last.front().key);

    // Quick chords are strummed quicker, a fifth of the time there is at most.
    for (const Played& note :
         chordAt(played(guitarSong(kSixteenth, {1, 2, 3, 4, 5, 6}, 16)), 3, 5)) {
        CHECK(std::abs(note.made.seconds) < 0.03);
    }
    CHECK(across(chordAt(played(guitarSong(kSixteenth, {1, 2, 3, 4, 5, 6}, 16)), 3, 5)) <
          0.125 * 0.2 * 1.3);
    // ...and a few strings nearly at once.
    CHECK(across(chordAt(played(guitarSong(kSixteenth, {4, 5, 6}, 16)), 3, 5)) < 0.013);

    // With the hand on the bridge the pick hardly moves from string to string.
    Song muted = guitarSong(kEighth, {4, 5, 6}, 8);
    for (std::size_t m = 0; m < muted.measureCount(); ++m) {
        for (Beat& beat : muted.track(0).staff(0).measure(m).voices[0].beats) {
            for (Note& note : beat.notes) {
                note.effects.palmMute = true;
            }
        }
    }
    const std::vector<Played> open = played(guitarSong(kEighth, {4, 5, 6}, 8));
    const std::vector<Played> chugs = played(muted);
    for (std::size_t m = 1; m < 64; ++m) {
        CHECK(across(chordAt(open, m, 2)) > 0.012);
        CHECK(across(chordAt(chugs, m, 2)) < 0.009);
        CHECK(std::ranges::is_sorted(chordAt(chugs, m, 2), {}, &Played::key));
    }

    // Two voices strummed each its way: the hand has one, the other keeps the one written.
    Song voices = guitarSong(kQuarter, {4, 5, 6}, 4, Strum::Down);
    for (std::size_t m = 0; m < voices.measureCount(); ++m) {
        Beat beat = fretted(voices, kQuarter, {1, 2, 3});
        beat.effects.strum = Strum::Up;
        voices.track(0).staff(0).measure(m).voices[1].beats.assign(4, beat);
    }
    for (const Played& note : played(voices)) {
        CHECK(note.made.strummed == (note.key < 55));
    }

    // Fingers pluck the strings together, in no order.
    Song fingers = guitarSong(kQuarter, {1, 2, 3, 4}, 4);
    fingers.track(0).setPlayingStyle(PlayingStyle::Fingers);
    const std::vector<Played> plucked = played(fingers);
    int ordered = 0;
    for (std::size_t m = 1; m < 64; ++m) {
        const std::vector<Played> chord = chordAt(plucked, m, 2);
        CHECK(across(chord) < 0.03);
        ordered += std::ranges::is_sorted(chord, {}, &Played::key) ? 1 : 0;
    }
    CHECK(ordered < 12);
}

TEST_CASE("Human touch: a string hammered on and on fades until it is picked",
          "[core][performer]") {
    // Sixteenths on one string, all joined but those of `picked`, by beat of each measure.
    const auto velocities = [](const std::set<std::size_t>& picked, bool overTheBar) {
        Song song = guitarSong(kSixteenth, {3}, 16);
        for (std::size_t m = 0; m < song.measureCount(); ++m) {
            auto& beats = song.track(0).staff(0).measure(m).voices[0].beats;
            for (std::size_t b = 0; b < beats.size(); ++b) {
                beats[b].notes[0] = song.track(0).staff(0).frettedNote(3, b % 2 == 0 ? 5 : 7);
                beats[b].notes[0].effects.legatoFromPrevious =
                    !picked.contains(b) && (b > 0 || (overTheBar && m > 0));
            }
        }
        std::vector<int> all;
        for (const Played& note : played(song)) {
            all.push_back(note.made.velocity);
        }
        return all;
    };
    const std::vector<int> on = velocities({}, false);
    const std::vector<int> again = velocities({4}, false);
    CHECK(on[3] == again[3]);
    CHECK(on[5] - again[5] == -8);  // the fifth note joined, and the first
    CHECK(on[7] - again[7] == -6);  // no softer than the sixth, and the third
    CHECK(on[15] - again[15] == 0); // both as soft as they get
    // A slur goes on over the bar line.
    CHECK(velocities({}, true)[17] - on[17] == -10);
}

TEST_CASE("Human touch: a pick only brushes the string inside a quick run", "[core][performer]") {
    const auto eased = [](double tempo, auto change) {
        Song song = guitarSong(kSixteenth, {3}, 8);
        song.setStartTempo(Tempo(tempo));
        const Beat ends = fretted(song, NoteValue::Half, {3});
        for (std::size_t m = 0; m < song.measureCount(); ++m) {
            auto& beats = song.track(0).staff(0).measure(m).voices[0].beats;
            for (Beat& beat : beats) {
                change(beat);
            }
            beats.push_back(ends);
        }
        std::vector<bool> brushed;
        for (const Played& note : played(song)) {
            if (note.measure == 1) {
                brushed.push_back(note.made.eased);
            }
        }
        return brushed;
    };
    const auto plain = [](Beat&) {
    };
    const std::vector<bool> none(9);
    // Not the first, nor the one the run ends on.
    CHECK(eased(120.0, plain) ==
          std::vector<bool>{false, true, true, true, true, true, true, true, false});
    CHECK(eased(100.0, plain) == none);
    CHECK(eased(120.0, [](Beat& beat) { beat.notes[0].effects.palmMute = true; }) == none);
    CHECK(eased(120.0, [](Beat& beat) { beat.notes[0].effects.accent = Accent::Accent; }) == none);
}

TEST_CASE("Human touch: a pianist brings out the top note, a little before the rest",
          "[core][performer]") {
    const std::vector<Played> chords =
        played(songOf("piano", std::vector<Beat>(4, keys(kQuarter, {48, 55, 64, 72}))));
    const auto when = [&](int key) {
        return mean(strokesOf(chords, key, 2), kSeconds);
    };
    CHECK(leaned(chords, 72, 2) > leaned(chords, 64, 2) + 4);
    CHECK(leaned(chords, 48, 2) > leaned(chords, 55, 2));
    CHECK(when(72) < when(64) - 0.003);
    CHECK(when(72) > when(64) - 0.02);

    // The hands are two: they stray more from each other than two fingers of one.
    Song song = songOf("piano", {});
    REQUIRE(song.track(0).staffCount() == 2);
    for (std::size_t m = 0; m < song.measureCount(); ++m) {
        song.track(0).staff(0).measure(m).voices[0].beats.assign(4, keys(kQuarter, {72}));
        song.track(0).staff(1).measure(m).voices[0].beats.assign(4, keys(kQuarter, {48}));
    }
    const std::vector<Played> hands = played(song);
    std::vector<Played> apart = strokesOf(hands, 72, 1);
    const std::vector<Played> left = strokesOf(hands, 48, 1);
    for (std::size_t i = 0; i < apart.size(); ++i) {
        apart[i].made.seconds -= left[i].made.seconds;
    }
    CHECK(deviation(apart, kSeconds) > 0.002);
    CHECK(deviation(apart, kSeconds) < 0.008);

    // ...and each follows its own line: the left does not lean with the melody.
    for (std::size_t m = 0; m < song.measureCount(); ++m) {
        song.track(0).staff(0).measure(m).voices[0].beats[1] = keys(kQuarter, {96});
        song.track(0).staff(0).measure(m).voices[0].beats[3] = keys(kQuarter, {60});
    }
    const std::vector<Played> climbs = played(song);
    CHECK(leaned(climbs, 96, 1) > leaned(climbs, 60, 3) + 4);
    for (const std::size_t beat : {std::size_t{1}, std::size_t{3}}) {
        CHECK(leaned(climbs, 48, beat) == leaned(hands, 48, beat));
    }
}

TEST_CASE("Human touch: force goes with the instrument, and where it does not sound it stays",
          "[core][performer]") {
    const std::vector<Beat> line{keys(kQuarter, {60}), keys(kEighth, {60}), keys(kEighth, {60}),
                                 keys(kQuarter, {60}), keys(kQuarter, {72})};
    const std::vector<Played> piano = played(songOf("piano", line));
    CHECK(leaned(piano, 60, 0) > leaned(piano, 60, 1) + 2);
    CHECK(leaned(piano, 60, 1) > leaned(piano, 60, 2) + 1);
    CHECK(leaned(piano, 72, 4) > leaned(piano, 60, 3)); // it climbs
    CHECK(deviation(strokesOf(piano, 60, 3), kVelocity) > 1.5);
    CHECK(deviation(strokesOf(piano, 60, 3), kVelocity) < 4.5);
    for (const Played& note : played(songOf("organ", line))) {
        CHECK(note.made.velocity == 0);
    }
}

TEST_CASE("Human touch: two voices on one key are one stroke", "[core][performer]") {
    Song song = songOf("piano", {keys(kQuarter, {60, 67})}, 8);
    for (std::size_t m = 0; m < 8; ++m) {
        song.track(0).staff(0).measure(m).voices[1].beats = {keys(kQuarter, {60})};
        song.track(0).staff(1).measure(m).voices[0].beats = {keys(kQuarter, {60})};
    }
    const std::vector<Played> notes = played(song);
    for (std::size_t m = 0; m < 8; ++m) {
        std::vector<Played> own = chordAt(notes, m, 0);
        std::erase_if(own, [](const Played& note) { return note.key != 60; });
        REQUIRE(own.size() == 3);
        CHECK(own[0].made == own[1].made);
        CHECK(own[0].made == own[2].made);
    }

    // What the score says of one of them stays with it.
    int strayed = 0;
    for (std::size_t m = 0; m < 8; ++m) {
        song.track(0).staff(0).measure(m).voices[1].beats[0].notes[0].effects.velocity = {
            .mode = VelocityMode::Value, .value = 70};
        song.track(0).staff(1).measure(m).voices[0].beats[0].notes[0].effects.timing.startOffset =
            30;
    }
    const std::vector<Played> marked = played(song);
    for (std::size_t m = 0; m < 8; ++m) {
        std::vector<Played> own = marked;
        std::erase_if(own, [m](const Played& note) { return note.measure != m || note.key != 60; });
        REQUIRE(own.size() == 3);
        CHECK(own[1].made.velocity == 0);
        CHECK(own[1].made.seconds == own[0].made.seconds);
        CHECK(own[2].made.seconds == 0.0);
        CHECK(own[2].made.velocity == own[0].made.velocity);
        strayed += own[0].made.velocity != 0 && own[0].made.seconds != 0.0 ? 1 : 0;
    }
    CHECK(strayed > 4);

    // A ghost is as light as it is written, and strays with its stroke all the same.
    std::set<int> leans;
    for (std::size_t m = 0; m < 8; ++m) {
        NoteEffects& of = song.track(0).staff(0).measure(m).voices[1].beats[0].notes[0].effects;
        of.velocity = {};
        of.ghost = true;
    }
    const std::vector<Played> ghosts = played(song);
    for (std::size_t m = 0; m < 8; ++m) {
        std::vector<Played> own = ghosts;
        std::erase_if(own, [m](const Played& note) { return note.measure != m || note.key != 60; });
        REQUIRE(own.size() == 3);
        leans.insert(own[0].made.velocity - own[1].made.velocity);
    }
    CHECK(leans.size() == 1);
    CHECK_FALSE(leans.contains(0));

    // A string that another voice holds goes with the strum, whichever is written first.
    for (const bool first : {false, true}) {
        Song shared = guitarSong(kQuarter, {1, 2, 3, 4, 5, 6}, 4, Strum::Down);
        for (std::size_t m = 0; m < shared.measureCount(); ++m) {
            auto& voices = shared.track(0).staff(0).measure(m).voices;
            voices[1].beats.assign(4, fretted(shared, kQuarter, {1}));
            if (first) {
                std::swap(voices[0].beats, voices[1].beats);
            }
        }
        const std::vector<Played> strums = played(shared);
        for (std::size_t m = 1; m < shared.measureCount(); ++m) {
            const std::vector<Played> chord = chordAt(strums, m, 1);
            REQUIRE(chord.size() == 7);
            CHECK(std::ranges::is_sorted(chord, {}, &Played::key));
            CHECK(chord[5].at() == chord[6].at());
            CHECK(chord[5].made.strummed);
            CHECK(chord[6].made.strummed);
        }
    }
}

TEST_CASE("Human touch: a flam lands on the beat, with its grace just before",
          "[core][performer]") {
    std::vector<Beat> beats(4, struck(kQuarter, {kSnare}));
    const Grace grace{.duration = Duration(kEighth), .notes = {drumNote(kSnare)}};
    beats[0].graces = {grace}; // the score has no room for it before the measure
    beats[2].graces = {grace, grace};
    const std::vector<Played> strokes = played(drumSong(beats));
    for (const Played& note : strokes) {
        if (note.measure == 0) {
            continue; // held at the start of the song
        }
        const double beat =
            (2.0 * static_cast<double>(note.measure)) + (0.5 * static_cast<double>(note.beat));
        const double off = note.at() - beat;
        CAPTURE(note.measure, note.beat, note.grace, off);
        const double wanted = note.grace == 0   ? 0.0
                              : note.beat == 0  ? -0.03
                              : note.grace == 1 ? -0.07
                                                : -0.035;
        CHECK(std::abs(off - wanted) < 0.028);
        CHECK((note.grace == 0 || note.made.velocity < -15)); // its stick falls from lower
    }
    // The first stroke of all waits for its grace.
    CHECK(std::ranges::min(strokes, {}, &Played::at).at() >= 0.0);
    CHECK(strokes[1].at() > strokes[0].at() + 0.015);

    // A kick that another voice has there does not wait with them.
    Song kicked = drumSong({struck(NoteValue::Whole, {kSnare})}, 2);
    kicked.track(0).staff(0).measure(0).voices[0].beats[0].graces = {grace, grace};
    kicked.track(0).staff(0).measure(0).voices[1].beats = {struck(kQuarter, {kKick})};
    const std::vector<Played> opening = played(kicked);
    CHECK(strokesOf(opening, kKick, 0).front().at() < 0.02);
    CHECK(strokesOf(opening, kSnare, 0).front().at() > 0.055);

    // Two of different values come in the order they are written.
    std::vector<Beat> uneven{struck(kSixteenth, {kHat}), struck(kSixteenth, {kKick}),
                             struck(kEighth, {kHat}), struck(NoteValue::Half, {kHat})};
    uneven[1].graces = {
        {.duration = Duration(NoteValue::ThirtySecond), .notes = {drumNote(kSnare)}},
        {.duration = Duration(kEighth), .notes = {drumNote(45)}}};
    std::vector<Played> drag = played(drumSong(uneven));
    std::erase_if(drag, [](const Played& note) { return note.beat != 1; });
    std::ranges::stable_sort(drag, {}, &Played::at);
    REQUIRE(drag.size() == 3 * 64);
    for (std::size_t i = 0; i < drag.size(); i += 3) {
        CHECK(drag[i].grace == 1);
        CHECK(drag[i + 1].grace == 2);
        CHECK(drag[i + 2].grace == 0);
    }

    // One with an accent is as loud as it is written; a stress on the beat is not on it.
    beats[0].effects.stress = Stress::Sforzando;
    beats[2].graces[1].notes[0].effects.accent = Accent::Accent;
    for (const Played& note : played(drumSong(beats))) {
        CHECK((note.grace == 0 || (note.made.velocity < -15) == (note.grace == 1)));
    }
}

TEST_CASE("Human touch: a grace note comes before all the strings of its chord",
          "[core][performer]") {
    Song song = guitarSong(kQuarter, {1, 2, 3, 4, 5, 6}, 4);
    song.setStartTempo(Tempo(220));
    for (std::size_t m = 0; m < song.measureCount(); ++m) {
        song.track(0).staff(0).measure(m).voices[0].beats[0].graces = {
            {.duration = Duration(NoteValue::ThirtySecond),
             .notes = fretted(song, kQuarter, {5}).notes}};
    }
    const std::vector<Played> notes = played(song);
    for (const Played& note : notes) { // from the first beat of the song on
        if (note.grace != 0) {
            CAPTURE(note.measure);
            CHECK(note.at() >= 0.0);
            CHECK(note.at() < chordAt(notes, note.measure, 0).front().at() - 0.005);
        }
    }
}

TEST_CASE("Human touch: how a note is let go says who plays it", "[core][performer]") {
    const auto released = [](std::string_view preset) {
        const std::vector<Beat> beats(4, keys(kQuarter, {60}));
        return strokesOf(played(songOf(preset, beats, 2)), 60, 1).front().release;
    };
    CHECK(released("piano").gap == 0.035f);
    std::vector<Beat> rolled(4, keys(kQuarter, {60, 64}));
    rolled[1].effects.strum = Strum::Down; // no pick to land on a key
    CHECK(strokesOf(played(songOf("piano", rolled, 2)), 60, 1).front().release.gap == 0.035f);
    CHECK_FALSE(released("piano").line);
    CHECK(released("flute").line);
    CHECK(released("violin").line);
    CHECK(released("violin").gap < released("flute").gap);
    // A pick lands on the string as it plays it again; a finger takes longer.
    Song guitar = guitarSong(kQuarter, {3}, 4);
    const float pick = played(guitar).front().release.gap;
    guitar.track(0).setPlayingStyle(PlayingStyle::Fingers);
    CHECK(pick < played(guitar).front().release.gap);
}

TEST_CASE("Smart articulations: only the instruments with something to choose have them",
          "[core][performer]") {
    const auto chooses = [](std::string_view preset) {
        return choosesArticulations(Track::fromPreset(*findInstrumentPreset(preset)).instrument());
    };
    CHECK(chooses("drum-kit"));
    CHECK(chooses("electric-guitar"));
    CHECK_FALSE(chooses("piano"));
    CHECK_FALSE(chooses("electric-bass"));
    CHECK_FALSE(chooses("violin"));
}

TEST_CASE("Smart articulations: the hi-hat alternates between its edge and its top",
          "[core][performer]") {
    using enum DrumPlace;
    CHECK(places(drumSong(rock()), kHat) ==
          std::vector{Edge, Own, Edge, Own, Edge, Own, Edge, Own});
    // Soft, all of it with the tip; as loud as it gets, all with the shoulder.
    CHECK(places(drumSong(rock(Dynamic::P)), kHat) == std::vector(8, Own));
    for (const int velocity : {64, 65}) {
        std::vector<Beat> level = rock();
        for (Beat& beat : level) {
            beat.notes.back().effects.velocity = {.mode = VelocityMode::Value,
                                                  .value = static_cast<std::int8_t>(velocity)};
        }
        CHECK(std::ranges::count(places(drumSong(level), kHat), Edge) == (velocity < 65 ? 0 : 4));
    }
    CHECK(places(drumSong(rock(Dynamic::FF)), kHat) == std::vector(8, Edge));
    Song fast = drumSong(rock(Dynamic::FF));
    fast.setStartTempo(Tempo(170));
    CHECK(places(fast, kHat) == std::vector(8, Edge));

    // Sixteenths of one hand alternate, those of two are all tip; two quick strokes among
    // eighths change nothing.
    Song quick = drumSong(std::vector<Beat>(16, struck(kSixteenth, {kHat})));
    quick.setStartTempo(Tempo(90));
    CHECK(std::ranges::count(places(quick, kHat), Edge) == 4);
    quick.setStartTempo(Tempo(140));
    CHECK(std::ranges::count(places(quick, kHat), Edge) == 0);
    std::vector<Beat> pair = rock();
    pair[5] = struck(kSixteenth, {kHat});
    pair.insert(pair.begin() + 5, pair[5]);
    CHECK(places(drumSong(pair), kHat) ==
          std::vector{Edge, Own, Edge, Own, Edge, Own, Own, Edge, Own});

    // An accent takes the edge, a ghost the tip, and what is written stays: a hat that says
    // where its pedal is, an open one.
    std::vector<Beat> beats = rock();
    beats[1].notes[0].effects.accent = Accent::Accent;
    beats[2].notes[1].effects.ghost = true;
    setHatPedal(beats[4].notes[1], {.value = 90});
    beats[7] = struck(kEighth, {kOpenHat});
    CHECK(places(drumSong(beats), kHat) == std::vector{Edge, Edge, Own, Own, Own, Own, Edge});
    CHECK(places(drumSong(beats), kOpenHat) == std::vector{Own});

    // Nothing is chosen for a track that does not ask for it.
    for (const Played& note : played(drumSong(rock()))) {
        CHECK(note.made.place == Own);
    }
}

TEST_CASE("Smart articulations: a loud backbeat takes the rim, a soft snare leaves the middle",
          "[core][performer]") {
    using enum DrumPlace;
    CHECK(places(drumSong(rock()), kSnare) == std::vector{Own, Own});
    CHECK(places(drumSong(rock(Dynamic::FF)), kSnare) == std::vector{Rim, Rim});
    std::vector<Beat> beats = rock();
    beats[2].notes[0].effects.accent = Accent::Marcato;
    beats[6].notes[0].effects.ghost = true;
    CHECK(places(drumSong(beats), kSnare) == std::vector{Rim, OffCentre});
}

TEST_CASE("Smart articulations: a guitarist shakes the note that lasts", "[core][performer]") {
    Song song = guitarSong(kQuarter, {3}, 2);
    song.track(0).setHumanTouch(false);
    song.track(0).setSmartArticulations(true);
    std::vector<Beat>& beats = song.track(0).staff(0).measure(1).voices[0].beats;
    const auto shaken = [&song] {
        std::vector<std::size_t> own;
        for (const Played& note : played(song)) {
            if (note.measure == 1 && note.made.vibrato) {
                own.push_back(note.beat);
            }
        }
        return own;
    };
    CHECK(shaken().empty()); // half a second each
    beats[1].duration = Duration(NoteValue::Half);
    CHECK(shaken() == std::vector<std::size_t>{1});
    // Its player does nothing else to it.
    for (const Played& note : played(song)) {
        CHECK(note.made.seconds == 0.0);
        CHECK(note.made.velocity == 0);
    }
    const auto spoilt = [&](auto change) {
        const Beat before = beats[1];
        change(beats[1]);
        const bool still = !shaken().empty();
        beats[1] = before;
        return !still;
    };
    const Staff& staff = song.track(0).staff(0);
    CHECK(spoilt([&](Beat& beat) { beat.notes[0] = staff.frettedNote(3, 0); }));
    CHECK(spoilt([&](Beat& beat) { beat.notes.push_back(staff.frettedNote(2, 2)); }));
    CHECK(spoilt([](Beat& beat) { beat.notes[0].effects.bend = BendCurve::bend(200); }));
    CHECK(spoilt([](Beat& beat) { beat.notes[0].effects.vibrato = Vibrato::Wide; }));
    CHECK(spoilt([](Beat& beat) { beat.notes[0].effects.palmMute = true; }));
    CHECK(spoilt([](Beat& beat) { beat.notes[0].effects.letRing = true; }));
    // As long as it sounds, which may not be as long as it is written: 960 ticks a second.
    CHECK(spoilt([](Beat& beat) { beat.notes[0].effects.timing.playedLength = 600; }));
    CHECK_FALSE(spoilt([](Beat& beat) { beat.notes[0].effects.timing.playedLength = 900; }));
    CHECK(spoilt([](Beat& beat) { beat.effects.tremoloPicking = NoteValue::ThirtySecond; }));
    // Another string still ringing under it, struck while it sounds, or tied over.
    std::vector<Beat>& under = song.track(0).staff(0).measure(1).voices[1].beats;
    const Beat rest{.duration = Duration(NoteValue::Half)};
    under = {Beat{.duration = Duration(NoteValue::Whole), .notes = {staff.frettedNote(6, 0)}}};
    CHECK(shaken().empty());
    under = {rest, Beat{.duration = Duration(NoteValue::Half), .notes = {staff.frettedNote(6, 0)}}};
    CHECK(shaken().empty());
    under = {Beat{.duration = Duration(kQuarter), .notes = {staff.frettedNote(6, 0)}}};
    CHECK(shaken() == std::vector<std::size_t>{1}); // let go before it
    song.track(0).staff(0).measure(0).voices[1].beats = {
        rest, Beat{.duration = Duration(NoteValue::Half), .notes = {staff.frettedNote(6, 0)}}};
    under = {Beat{.duration = Duration(NoteValue::Whole), .notes = {staff.frettedNote(6, 0)}}};
    under[0].notes[0].effects.tiedFromPrevious = true;
    CHECK(shaken().empty());
    under.clear();

    // Tied over it still shakes, but not where it ends in a slide.
    beats[1] = Beat{.duration = Duration(NoteValue::Half), .notes = {staff.frettedNote(3, 2)}};
    beats.insert(beats.begin() + 1, fretted(song, kQuarter, {3}));
    std::vector<Beat>& after = song.track(0).staff(0).measure(2).voices[0].beats;
    after = {Beat{.duration = Duration(NoteValue::Whole), .notes = {staff.frettedNote(3, 2)}}};
    after[0].notes[0].effects.tiedFromPrevious = true;
    CHECK(shaken() == std::vector<std::size_t>{2});
    after[0].notes[0].effects.slideOut = SlideOut::Downwards;
    CHECK(shaken().empty());
}

TEST_CASE("Smart articulations: a chord or a harmonic that lasts is shaken with the bar, where "
          "the guitar has one",
          "[core][performer]") {
    Song song = guitarSong(kQuarter, {3}, 2);
    song.track(0).setHumanTouch(false);
    song.track(0).setSmartArticulations(true);
    const Staff& staff = song.track(0).staff(0);
    std::vector<Beat>& beats = song.track(0).staff(0).measure(1).voices[0].beats;
    beats[1] =
        Beat{.duration = Duration(NoteValue::Half),
             .notes = {staff.frettedNote(1, 0), staff.frettedNote(2, 1), staff.frettedNote(3, 2)}};
    const auto shaken = [&song](std::size_t measure) {
        std::size_t notes = 0;
        for (const Played& note : played(song)) {
            CHECK_FALSE((note.measure == 1 && note.made.vibrato));
            notes += note.measure == measure && note.made.barVibrato ? 1U : 0U;
        }
        return notes;
    };
    CHECK(shaken(1) == 0); // no bar anywhere: a guitar that may have none
    song.track(0).staff(0).measure(0).voices[0].beats[0].effects.whammyBar =
        BendCurve({{.position = 0, .cents = 0}, {.position = 100, .cents = -200}});
    CHECK(shaken(1) == 3);
    beats[1].notes[1].effects.palmMute = true;
    CHECK(shaken(1) == 0); // all of it, or none
    beats[1].notes = {staff.frettedNote(3, 12)};
    beats[1].notes[0].effects.harmonic.kind = HarmonicKind::Natural;
    CHECK(shaken(1) == 1);
}

TEST_CASE("How a player strays from the pitch goes with the instrument", "[core][performer]") {
    const auto touch = [](std::string_view preset, bool alone = true, int fret = 7) {
        Song song = songOf(preset, {}, 1);
        const Staff& staff = song.track(0).staff(0);
        const Note note =
            staff.isFretted() ? staff.frettedNote(2, fret) : Note{.pitch = Pitch::fromMidi(60)};
        return pitchTouchOf(song.track(0), note, alone, mixed(1, 2));
    };
    CHECK(touch("electric-guitar").seed != 0);
    CHECK(touch("electric-guitar").pushed);
    CHECK(touch("electric-guitar").cents == 0.0);
    CHECK_FALSE(touch("classical-guitar").pushed);
    CHECK(touch("classical-guitar", true, 2).pushed);
    CHECK(touch("violin").cents != 0.0);
    CHECK(std::abs(touch("violin").cents) <= 6.0);
    CHECK(touch("violin", false).cents == 0.0);
    CHECK(touch("piano").cents == 0.0);
    CHECK(touch("fretless-bass").cents != 0.0);
    CHECK(touch("fretless-bass", true, 0).cents == 0.0); // no finger on it
    CHECK(touch("drum-kit").seed == 0);
    Song still = songOf("violin", {}, 1);
    still.track(0).setHumanTouch(false);
    CHECK(pitchTouchOf(still.track(0), Note{}, true, 5).seed == 0);
}
