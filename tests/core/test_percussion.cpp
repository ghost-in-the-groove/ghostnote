// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/percussion_edit.hpp>

#include <catch2/catch_test_macros.hpp>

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
