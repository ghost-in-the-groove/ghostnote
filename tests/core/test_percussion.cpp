// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/percussion_edit.hpp>

#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <utility>
using namespace ghostnote::core;

namespace {
Document kitDocument() {
    Song song;
    song.appendMeasures(2);
    song.addTrack(Track::fromPreset(*findInstrumentPreset("drum-kit")));
    return Document(std::move(song));
}
const Beat& first(const Document& doc, std::size_t t = 0) {
    return doc.song().track(t).staff(0).measure(0).voices[0].beats.front();
}
void put(Document& doc, int id) {
    auto entry = enterDrum(doc.song(), Caret{}, Duration(NoteValue::Quarter), id, false);
    REQUIRE(entry.command);
    doc.execute(std::move(entry.command));
}
} // namespace
TEST_CASE("Percussion: change one articulation, keep the pedal and undo", "[core][percussion]") {
    auto doc = kitDocument();
    put(doc, 42);
    put(doc, 44);
    put(doc, 36);
    const auto before = first(doc);
    put(doc, 92);
    REQUIRE(first(doc).notes.size() == 3);
    CHECK(drumId(first(doc).notes.front()) == 92);
    CHECK(first(doc).notes.front().pitch.midiNumber() == 46);
    CHECK(drumChoice(42, 1) == 42);
    CHECK(drumChoice(42, 2) == 92);
    CHECK(drumChoice(42, 3) == 46);
    doc.undo();
    CHECK(first(doc) == before);
}
TEST_CASE("Percussion: extraction moves every conga in a shared beat, preserving rests",
          "[core][percussion]") {
    auto doc = kitDocument();
    put(doc, 36);
    put(doc, 63);
    put(doc, 108);
    const auto before = doc.song();
    auto plan = inspectDrums(before.track(0));
    CHECK(plan.used[63]);
    CHECK_FALSE(plan.used[62]);
    CHECK(plan.mixed());
    doc.execute(extractDrums(doc.song(), 0, DrumGroup::Congas, "Congas"));
    REQUIRE(doc.song().trackCount() == 2);
    CHECK(first(doc).notes.size() == 1);
    CHECK(first(doc, 1).notes.size() == 2);
    CHECK(first(doc).duration == first(doc, 1).duration);
    doc.undo();
    CHECK(doc.song() == before);
    doc.redo();
    CHECK(doc.song().trackCount() == 2);
}
TEST_CASE("Percussion: solo is scoped to the kit and gain and pan can be undone",
          "[core][percussion]") {
    auto doc = kitDocument();
    doc.execute(
        mixDrums(doc.song(), 0, DrumGroup::Congas, {.volume = 65, .pan = -40, .solo = true}));
    const auto& instrument = doc.song().track(0).instrument();
    CHECK(drumMix(instrument, 63).volume == 65);
    CHECK(drumMix(instrument, 64).pan == -40);
    CHECK(drumMix(instrument, 38).mute);
    doc.undo();
    CHECK_FALSE(drumMix(doc.song().track(0).instrument(), 38).mute);
}
TEST_CASE("Percussion: a track keeps the microphones it moves, and no other",
          "[core][percussion]") {
    auto doc = kitDocument();
    const auto before = doc.song();
    const auto levels = [&doc](std::size_t track = 0) {
        const auto all = drumMicrophones(doc.song().track(track).instrument());
        return std::vector<DrumMicrophone>(all.begin(), all.end());
    };
    doc.execute(mixMicrophone(doc.song(), 0, 25, 90));
    CHECK_FALSE(doc.lastChanges().sound); // what rings goes on
    doc.execute(mixMicrophone(doc.song(), 0, 23, 0));
    CHECK(levels() == std::vector<DrumMicrophone>{{23, 0}, {25, 90}});
    CHECK(mixMicrophone(doc.song(), 0, 25, 90) == nullptr);
    CHECK(mixMicrophone(doc.song(), 0, 24, std::nullopt) == nullptr);

    // One track more from the kit has the same microphones.
    put(doc, 63);
    doc.execute(extractDrums(doc.song(), 0, DrumGroup::Congas, "Congas"));
    CHECK(levels(1) == levels(0));
    doc.undo();
    doc.undo();

    doc.execute(mixMicrophone(doc.song(), 0, 25, 40));
    CHECK(levels() == std::vector<DrumMicrophone>{{23, 0}, {25, 40}});
    doc.execute(mixMicrophone(doc.song(), 0, 25, std::nullopt));
    doc.execute(mixMicrophone(doc.song(), 0, 23, std::nullopt));
    CHECK(doc.song() == before); // a kit with nothing set is none
    doc.undo();
    CHECK(levels() == std::vector<DrumMicrophone>{{23, 0}});
    CHECK_THROWS_AS(mixMicrophone(doc.song(), 0, 128, 1), std::invalid_argument);
    CHECK_THROWS_AS(mixMicrophone(doc.song(), 0, 23, 128), std::invalid_argument);
}
TEST_CASE("Percussion: the lane follows the hand while Enter leaves the pedal alone",
          "[core][percussion]") {
    auto doc = kitDocument();
    put(doc, 44);
    put(doc, 42);
    const Duration quarter(NoteValue::Quarter);
    auto open = enterDrum(doc.song(), Caret{}, quarter, 46, false);
    REQUIRE(open.caret.string == 3);
    doc.execute(std::move(open.command));
    auto half = enterDrum(doc.song(), open.caret, quarter, 92, false);
    REQUIRE(half.caret.string == 2);
    doc.execute(std::move(half.command));
    CHECK(doc.lastChanges().notation);
    CHECK(doc.lastChanges().sound);
    REQUIRE(first(doc).notes.size() == 2);
    doc.execute(toggleDrum(doc.song(), half.caret, quarter).command);
    REQUIRE(first(doc).notes.size() == 1);
    CHECK(drumId(first(doc).notes[0]) == 44);
}

TEST_CASE("Percussion: the hand that strikes is drawn anew", "[core][percussion]") {
    auto doc = kitDocument();
    const Caret snare{.string = drumLaneOf(38)};
    doc.execute(enterDrum(doc.song(), snare, Duration(NoteValue::Quarter), 38, false).command);
    doc.execute(setSticking(doc.song(), snare, Sticking::Right).command);
    CHECK(doc.lastChanges().notation);
}
TEST_CASE("Percussion: the open kit index follows replacements and undo", "[core][percussion]") {
    auto doc = kitDocument();
    DrumIndex index;
    CHECK_FALSE(index.update(doc.song().track(0)).kit);
    put(doc, 42);
    put(doc, 63);
    CHECK(index.update(doc.song().track(0)).mixed());
    put(doc, 92);
    CHECK(index.update(doc.song().track(0)).used[42] == 0);
    doc.undo();
    CHECK(index.update(doc.song().track(0)).used[42] == 1);
    CHECK(index.update(doc.song().track(0)).used[92] == 0);
}
TEST_CASE("Percussion: a separated solo cannot silence the rest of the kit", "[core][percussion]") {
    auto doc = kitDocument();
    put(doc, 38);
    put(doc, 63);
    doc.execute(mixDrums(doc.song(), 0, DrumGroup::Congas, {.volume = 80, .solo = true}));
    const auto before = doc.song();
    doc.execute(extractDrums(doc.song(), 0, DrumGroup::Congas, "Congas"));
    CHECK_FALSE(drumMix(doc.song().track(0).instrument(), 38).mute);
    CHECK(drumMix(doc.song().track(1).instrument(), 63).volume == 80);
    doc.undo();
    CHECK(before == doc.song());
}
TEST_CASE("Percussion: extraction leaves the marks of the place on rests", "[core][percussion]") {
    auto doc = kitDocument();
    put(doc, 63);
    Measure measure = doc.song().track(0).staff(0).measure(0);
    auto& beats = measure.voices[0].beats;
    beats[0].effects.fermata = Fermata::Normal;
    beats[0].effects.pickStroke = PickStroke::Down;
    beats.push_back(Beat{.duration = Duration(NoteValue::Quarter)});
    beats[1].effects.fermata = Fermata::Long;
    beats[1].effects.pedal = Pedal::Down;
    doc.execute(std::make_unique<ReplaceMeasure>(0, 0, 0, std::move(measure)));
    const auto before = doc.song();
    doc.execute(extractDrums(doc.song(), 0, DrumGroup::Congas, "Congas"));
    const auto& left = doc.song().track(0).staff(0).measure(0).voices[0].beats;
    // The stroke went with its conga, the fermata is of the place.
    CHECK(left.at(0) ==
          Beat{.duration = Duration(NoteValue::Quarter), .effects = {.fermata = Fermata::Normal}});
    CHECK(left.at(1) == before.track(0).staff(0).measure(0).voices[0].beats.at(1));
    const auto& taken = doc.song().track(1).staff(0).measure(0).voices[0].beats;
    CHECK(taken.at(0) == before.track(0).staff(0).measure(0).voices[0].beats.at(0));
    CHECK(taken.at(1) == Beat{.duration = Duration(NoteValue::Quarter)});
    doc.undo();
    CHECK(doc.song() == before);
}
