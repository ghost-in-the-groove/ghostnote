// SPDX-License-Identifier: AGPL-3.0-or-later
// How a track's strings are plucked where nothing is written (ADR-0495).
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/document.hpp>
#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/performance.hpp>
#include <ghostnote/core/playing_style.hpp>
#include <ghostnote/core/song.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace ghostnote::core;

namespace {

Track trackOf(std::string_view preset) {
    return Track::fromPreset(*findInstrumentPreset(preset));
}

Beat beat(NoteValue value, int string = 3) {
    Beat made{.duration = Duration(value)};
    if (string > 0) {
        made.notes = {Note{.position = FretPosition{.string = static_cast<std::int8_t>(string)}}};
    }
    return made;
}

// The strokes of the first note of each beat, a letter each: d and u the
// pick, p, i, m and a the fingers, s and o a slap and a pop, - none.
std::string played(PlayingStyle style, std::vector<Beat> beats) {
    const Voice voice{.beats = std::move(beats)};
    std::vector<HandStroke> turns;
    addBeatTurns(style, voice, turns);
    REQUIRE(turns.size() == voice.beats.size());
    std::string text;
    for (std::size_t i = 0; i < turns.size(); ++i) {
        const auto& notes = voice.beats[i].notes;
        const int string = notes.empty() ? 0 : notes[0].position->string;
        text += "-dupimaso"[static_cast<std::size_t>(strokeOn(style, turns[i], string))];
    }
    return text;
}

constexpr auto kQuarter = NoteValue::Quarter;
constexpr auto kEighth = NoteValue::Eighth;
constexpr auto kSixteenth = NoteValue::Sixteenth;

} // namespace

TEST_CASE("Playing style: the instrument says the usual one and those it is played in") {
    const auto usual = [](std::string_view preset) {
        return playingStyleOf(trackOf(preset));
    };
    CHECK(usual("electric-guitar") == PlayingStyle::Pick);
    CHECK(usual("seven-string-guitar") == PlayingStyle::Pick);
    CHECK(usual("classical-guitar") == PlayingStyle::Fingers);
    CHECK(usual("electric-bass") == PlayingStyle::FingersAlternate);
    CHECK(usual("banjo") == PlayingStyle::ThreeFinger);
    CHECK(usual("ukulele") == PlayingStyle::Fingers);
    CHECK(usual("mandolin") == PlayingStyle::Pick);
    CHECK(usual("midi-34") == PlayingStyle::Pick);
    CHECK(usual("midi-36") == PlayingStyle::Slap);
    for (const std::string_view none : {"piano", "violin", "drum-kit", "flute"}) {
        CAPTURE(none);
        CHECK(playingStyles(trackOf(none)).empty());
        CHECK(usual(none) == PlayingStyle::Auto);
    }

    Track bass = trackOf("electric-bass");
    bass.setPlayingStyle(PlayingStyle::Slap);
    CHECK(playingStyleOf(bass) == PlayingStyle::Slap);
    // Kept, and without effect, while the sound is not one played so.
    bass.setMidiProgram(27);
    CHECK(playingStyleOf(bass) == PlayingStyle::Pick);
    CHECK(bass.playingStyle() == PlayingStyle::Slap);
}

TEST_CASE("Playing style: the pick goes down on the beat whatever is struck between") {
    using enum PlayingStyle;
    CHECK(played(Pick, {beat(kQuarter), beat(kQuarter), beat(kQuarter)}) == "ddd");
    CHECK(played(Pick, {beat(kEighth), beat(kEighth), beat(kQuarter), beat(kEighth)}) == "dudd");
    CHECK(played(Pick, {beat(kSixteenth), beat(kSixteenth), beat(kSixteenth), beat(kSixteenth),
                        beat(kQuarter)}) == "dudud");
    // After a rest and in a syncopation it is where it would have been.
    CHECK(played(Pick, {beat(kEighth, 0), beat(kEighth), beat(kEighth, 0), beat(kEighth)}) ==
          "dudu");
    CHECK(played(Pick, {beat(kEighth), beat(kQuarter), beat(kQuarter), beat(kEighth)}) == "duuu");
    CHECK(played(Pick, {beat(kEighth), beat(kSixteenth), beat(kSixteenth), beat(kQuarter)}) ==
          "ddud");
    // A triplet starts down in every beat.
    const Duration triplet(kEighth, 0, Tuplet(3, 2));
    std::vector<Beat> triplets(6, beat(kEighth));
    for (Beat& each : triplets) {
        each.duration = triplet;
    }
    CHECK(played(Pick, triplets) == "duddud");
    CHECK(played(PickDown, {beat(kEighth), beat(kEighth)}) == "dd");
}

TEST_CASE("Playing style: strokes by turns follow those written and skip what is not plucked") {
    using enum PlayingStyle;
    std::vector<Beat> beats(6, beat(kEighth));
    CHECK(played(PickAlternate, beats) == "dududu");
    beats[1] = beat(kEighth, 0);
    beats[3].notes[0].effects.legatoFromPrevious = true;
    CHECK(played(PickAlternate, beats) == "dduudu");
    beats[4].effects.pickStroke = PickStroke::Down;
    CHECK(played(PickAlternate, beats) == "dduudu");
    beats[4].effects.pickStroke = PickStroke::Up;
    CHECK(played(PickAlternate, beats) == "dduuud");

    beats.assign(4, beat(kEighth, 2));
    CHECK(played(FingersAlternate, beats) == "imim");
    beats[1].notes[0].effects.pluck = Finger::Index;
    CHECK(played(FingersAlternate, beats) == "iimi");
    // A chord takes a finger for each string.
    beats[2].notes.push_back(beats[0].notes[0]);
    CHECK(played(FingersAlternate, beats) == "iimm");
}

TEST_CASE("Playing style: the string says which finger strikes it") {
    using enum PlayingStyle;
    const auto strings = [](PlayingStyle style, int count) {
        std::vector<Beat> beats;
        for (int string = 1; string <= count; ++string) {
            beats.push_back(beat(kEighth, string));
        }
        return played(style, std::move(beats));
    };
    CHECK(strings(Fingers, 6) == "amippp");
    CHECK(strings(Hybrid, 6) == "aamddd");
    CHECK(strings(Slap, 4) == "ooss");
    CHECK(strings(Clawhammer, 5) == "iiiip");
    CHECK(strings(Thumb, 4) == "pppp");
    // Three fingers never use one twice in a row.
    CHECK(played(ThreeFinger, {beat(kEighth, 3), beat(kEighth, 2), beat(kEighth, 5),
                               beat(kEighth, 1), beat(kEighth, 3), beat(kEighth, 3)}) == "pipmpi");
}

TEST_CASE("Playing style: every note of a song finds its stroke") {
    Song song;
    song.appendMeasures(2);
    song.addTrack(trackOf("piano"));
    song.addTrack(trackOf("electric-guitar"));
    Staff& staff = song.track(1).staff(0);
    const Beat eighth{.duration = Duration(kEighth), .notes = {staff.frettedNote(3, 2)}};
    staff.measure(0).voices[1].beats = {eighth, eighth};
    staff.measure(1).voices[0].beats = {eighth, eighth, eighth};
    const PlayedStrokes strokes(song);
    std::vector<HandStroke> heard;
    for (const SoundingNote& note : soundingNotes(song)) {
        heard.push_back(strokes.of(note, note.measure, 3));
    }
    using enum HandStroke;
    CHECK(heard == std::vector<HandStroke>{Down, Up, Down, Up, Down});
}

TEST_CASE("Playing style: a change is one undo step, and none for a style it is not played in") {
    Document document;
    document.execute(insertTrack(document.song(), 0, trackOf("electric-guitar")));
    const auto style = [&] {
        return document.song().track(0).playingStyle();
    };
    document.execute(changePlayingStyle(document.song(), 0, PlayingStyle::Hybrid));
    CHECK(style() == PlayingStyle::Hybrid);
    CHECK(document.undoName() == "Change playing style");
    CHECK(changePlayingStyle(document.song(), 0, PlayingStyle::Hybrid) == nullptr);
    CHECK_THROWS_AS(changePlayingStyle(document.song(), 0, PlayingStyle::Slap),
                    std::invalid_argument);
    CHECK_THROWS_AS(changePlayingStyle(document.song(), 1, PlayingStyle::Pick), std::out_of_range);
    document.undo();
    CHECK(style() == PlayingStyle::Auto);
    document.redo();
    CHECK(style() == PlayingStyle::Hybrid);
}
