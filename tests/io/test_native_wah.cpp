// SPDX-License-Identifier: AGPL-3.0-or-later
// The wah pedal's marks (ADR-0429) in song.json: written by name beside the
// beat's other effects, a rest's too; read back as they were; a name this
// Ghostnote does not know refused as a wrong value.
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/io/native_format.hpp>

#include <catch2/catch_test_macros.hpp>

#include <string>

namespace core = ghostnote::core;
using ghostnote::io::songFromJson;
using ghostnote::io::songToJson;

namespace {

core::Song withMarks() {
    core::Song song;
    song.addTrack(core::Track::fromPreset(*core::findInstrumentPreset("electric-guitar")));
    song.appendMeasures(1);
    core::Staff& staff = song.track(0).staff(0);
    core::Beat open{.duration = core::Duration(core::NoteValue::Quarter),
                    .notes = {staff.frettedNote(3, 7)}};
    open.effects.wah = core::Wah::Open;
    core::Beat closed = open;
    closed.effects.wah = core::Wah::Closed;
    closed.effects.pickStroke = core::PickStroke::Down;
    core::Beat rest{.duration = core::Duration(core::NoteValue::Quarter)};
    rest.effects.wah = core::Wah::Open;
    staff.measure(0).voices[0].beats = {
        open, closed, rest,
        core::Beat{.duration = core::Duration(core::NoteValue::Quarter),
                   .notes = {staff.frettedNote(3, 9)}}};
    return song;
}

} // namespace

TEST_CASE("native wah: marks survive a round trip, on notes and rests", "[io][native]") {
    const core::Song song = withMarks();
    const std::string json = songToJson(song);
    const auto loaded = songFromJson(json);
    REQUIRE(loaded.has_value());
    CHECK(*loaded == song);
    const auto& beats = loaded->track(0).staff(0).measure(0).voices[0].beats;
    CHECK(beats[0].effects.wah == core::Wah::Open);
    CHECK(beats[1].effects.wah == core::Wah::Closed);
    CHECK(beats[2].effects.wah == core::Wah::Open);
    CHECK(beats[3].effects.wah == core::Wah::None);
    CHECK(json.find(R"("effects":{"wah":"open"})") != std::string::npos);
    CHECK(json.find(R"("effects":{"pickStroke":"down","wah":"closed"})") != std::string::npos);
    CHECK(json.find(R"("wah":"none")") == std::string::npos); // the default is not written
}

TEST_CASE("native wah: a name that is not open or closed is refused", "[io][native]") {
    std::string json = songToJson(withMarks());
    const std::size_t at = json.find(R"("wah":"open")");
    REQUIRE(at != std::string::npos);
    json.replace(at, 12, R"("wah":"wide")");
    const auto loaded = songFromJson(json);
    REQUIRE_FALSE(loaded.has_value());
    CHECK(loaded.error().message.find("wah") != std::string::npos);
}
