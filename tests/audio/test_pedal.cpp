// SPDX-License-Identifier: AGPL-3.0-or-later
// Foot pedals through MIDI (ADR-0199): what a press is, and which action each
// press asks for; and a pedal's values moving a rig's macro (ADR-0441).
#include <ghostnote/audio/pedal.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <initializer_list>
#include <optional>
#include <string>
#include <vector>

using Catch::Approx;
using ghostnote::audio::MidiMessage;
using ghostnote::audio::PedalAction;
using ghostnote::audio::pedalActionName;
using ghostnote::audio::pedalActionNamed;
using ghostnote::audio::PedalMacro;
using ghostnote::audio::PedalMap;
using ghostnote::audio::PedalMove;
using ghostnote::audio::PedalSource;
using ghostnote::audio::PedalTrigger;
using ghostnote::audio::positionOf;
using ghostnote::audio::pressOf;
using ghostnote::audio::sourceOf;
using Kind = ghostnote::audio::PedalTrigger::Kind;

namespace {

MidiMessage message(const char* text) {
    const auto parsed = MidiMessage::parse(text);
    REQUIRE(parsed.has_value());
    return *parsed;
}

PedalTrigger trigger(const char* text) {
    const auto parsed = PedalTrigger::parse(text);
    REQUIRE(parsed.has_value());
    return *parsed;
}

// The actions `messages` ask for, by name, one per press.
std::vector<std::string> actions(PedalMap& map, std::initializer_list<const char*> messages) {
    std::vector<std::string> out;
    for (const char* text : messages) {
        if (const auto action = map.take(message(text))) {
            out.emplace_back(pedalActionName(*action));
        }
    }
    return out;
}

} // namespace

TEST_CASE("Pedal: messages and triggers read and written", "[audio][pedal]") {
    CHECK(message("B0 40 7F") == MidiMessage{.status = 0xB0, .data1 = 0x40, .data2 = 0x7F});
    CHECK(message("b9 43 00").toString() == "B9 43 00");
    CHECK(message("C0 03").toString() == "C0 03"); // a program change has one data byte
    CHECK_FALSE(MidiMessage::parse("C0 03 00").has_value());
    CHECK_FALSE(MidiMessage::parse("40 7F").has_value());    // no status byte
    CHECK_FALSE(MidiMessage::parse("F8").has_value());       // a system message
    CHECK_FALSE(MidiMessage::parse("B0 80 00").has_value()); // a data byte above 127
    CHECK_FALSE(MidiMessage::parse("B0 40").has_value());
    CHECK_FALSE(MidiMessage::parse("").has_value());

    CHECK(trigger("cc 64 ch 1") ==
          PedalTrigger{.kind = Kind::Controller, .number = 64, .channel = 0});
    CHECK(trigger("note 60 ch 10").toString() == "note 60 ch 10");
    CHECK(trigger("program 3 ch 16").channel == 15);
    CHECK_FALSE(PedalTrigger::parse("cc 128 ch 1").has_value());
    CHECK_FALSE(PedalTrigger::parse("cc 64 ch 0").has_value());
    CHECK_FALSE(PedalTrigger::parse("cc 64 ch 17").has_value());
    CHECK_FALSE(PedalTrigger::parse("cc 64").has_value());
    CHECK_FALSE(PedalTrigger::parse("pitch 64 ch 1").has_value());

    CHECK(pedalActionName(PedalAction::NextPage) == "next-page");
    CHECK(pedalActionNamed("play-pause") == PedalAction::PlayPause);
    CHECK_FALSE(pedalActionNamed("rewind").has_value());
}

TEST_CASE("Pedal: a press is a controller going down, a note starting or a program",
          "[audio][pedal]") {
    CHECK(pressOf(message("B0 40 7F")) == trigger("cc 64 ch 1"));
    CHECK(pressOf(message("B0 40 40")) == trigger("cc 64 ch 1")); // 64 is down
    CHECK_FALSE(pressOf(message("B0 40 3F")).has_value());        // below 64 is up
    CHECK(pressOf(message("99 24 64")) == trigger("note 36 ch 10"));
    CHECK_FALSE(pressOf(message("99 24 00")).has_value()); // a note-on at 0 is a note-off
    CHECK_FALSE(pressOf(message("89 24 40")).has_value());
    CHECK(pressOf(message("C2 05")) == trigger("program 5 ch 3"));
    CHECK_FALSE(pressOf(message("E0 00 40")).has_value()); // pitch bend
}

TEST_CASE("Pedal: each press asks for its action once", "[audio][pedal]") {
    PedalMap map;
    CHECK(actions(map, {"B0 40 7F"}).empty()); // nothing bound yet
    map.bind(PedalAction::PlayPause, trigger("cc 64 ch 1"));
    map.bind(PedalAction::NextPage, trigger("note 60 ch 1"));
    map.bind(PedalAction::PreviousPage, trigger("program 2 ch 1"));

    // A pedal held down sends its value again; it presses once until it is up.
    CHECK(actions(map, {"B0 40 7F", "B0 40 7F", "B0 40 00", "B0 40 7F"}) ==
          std::vector<std::string>{"play-pause", "play-pause"});
    // An expression pedal sweeping through 64 presses as it crosses.
    CHECK(actions(map, {"B0 40 00", "B0 40 20", "B0 40 50", "B0 40 70", "B0 40 30", "B0 40 70"}) ==
          std::vector<std::string>{"play-pause", "play-pause"});
    CHECK(actions(map, {"90 3C 64", "80 3C 00", "90 3C 00", "C0 02", "C0 03"}) ==
          std::vector<std::string>{"next-page", "previous-page"});
    // Another channel, another controller or a release asks for nothing.
    CHECK(actions(map, {"B1 40 7F", "B0 41 7F", "91 3C 64"}).empty());
}

TEST_CASE("Pedal: a trigger asks for one action at a time", "[audio][pedal]") {
    PedalMap map;
    map.bind(PedalAction::PlayPause, trigger("cc 64 ch 1"));
    map.bind(PedalAction::NextPage, trigger("cc 64 ch 1"));
    CHECK_FALSE(map.trigger(PedalAction::PlayPause).has_value());
    CHECK(map.trigger(PedalAction::NextPage) == trigger("cc 64 ch 1"));
    CHECK(actions(map, {"B0 40 7F"}) == std::vector<std::string>{"next-page"});

    map.unbind(PedalAction::NextPage);
    CHECK(actions(map, {"B0 40 00", "B0 40 7F"}).empty());
    CHECK(map == PedalMap{});
}

namespace {

PedalSource source(const char* text) {
    const auto parsed = PedalSource::parse(text);
    REQUIRE(parsed.has_value());
    return *parsed;
}

PedalMacro macro(const char* text) {
    const auto parsed = PedalMacro::parse(text);
    REQUIRE(parsed.has_value());
    return *parsed;
}

// The value the macro in `slot` is moved to by `text`, or -1 when none moves.
double valueOf(const PedalMap& map, const char* text, int slot = -1) {
    const auto moved = map.move(message(text));
    if (!moved || (slot >= 0 && moved->slot != slot)) {
        return -1.0;
    }
    return moved->value;
}

} // namespace

TEST_CASE("Pedal: a source is a controller, a pitch bend or a pressure, read and written",
          "[audio][pedal][macro]") {
    CHECK(source("cc 74 ch 1") ==
          PedalSource{.kind = PedalSource::Kind::Controller, .number = 74, .channel = 0});
    CHECK(source("bend ch 16").toString() == "bend ch 16");
    CHECK(source("pressure ch 2").toString() == "pressure ch 2");
    CHECK(source("cc 119 ch 1").number == 119);
    CHECK_FALSE(PedalSource::parse("cc 120 ch 1").has_value()); // channel modes
    CHECK_FALSE(PedalSource::parse("cc 74 ch 0").has_value());
    CHECK_FALSE(PedalSource::parse("cc 74 ch 17").has_value());
    CHECK_FALSE(PedalSource::parse("cc 74").has_value());
    CHECK_FALSE(PedalSource::parse("bend 1 ch 1").has_value());
    CHECK_FALSE(PedalSource::parse("note 60 ch 1").has_value());
    CHECK_FALSE(PedalSource::parse("").has_value());

    // What a message moves, whatever its value; a note or a program moves
    // nothing, and neither does a channel mode message.
    CHECK(sourceOf(message("B0 4A 00")) == source("cc 74 ch 1"));
    CHECK(sourceOf(message("B0 4A 7F")) == source("cc 74 ch 1"));
    CHECK(sourceOf(message("E3 00 40")) == source("bend ch 4"));
    CHECK(sourceOf(message("D1 10")) == source("pressure ch 2"));
    CHECK_FALSE(sourceOf(message("B0 7B 00")).has_value()); // all notes off
    CHECK_FALSE(sourceOf(message("90 3C 64")).has_value());
    CHECK_FALSE(sourceOf(message("C0 03")).has_value());
    CHECK_FALSE(positionOf(message("90 3C 64")).has_value());

    // Where it puts it: 7 bits of a controller and a pressure, the pitch
    // bend's 14 (the least significant byte first).
    CHECK(*positionOf(message("B0 4A 00")) == Approx(0.0));
    CHECK(*positionOf(message("B0 4A 7F")) == Approx(1.0));
    CHECK(*positionOf(message("B0 4A 40")) == Approx(64.0 / 127.0));
    CHECK(*positionOf(message("D0 7F")) == Approx(1.0));
    CHECK(*positionOf(message("E0 00 00")) == Approx(0.0));
    CHECK(*positionOf(message("E0 7F 7F")) == Approx(1.0));
    CHECK(*positionOf(message("E0 00 40")) == Approx(8192.0 / 16383.0));
    CHECK(*positionOf(message("E0 01 00")) == Approx(1.0 / 16383.0));
}

TEST_CASE("Pedal: a macro's range is the value at the heel and at the toe, read and written",
          "[audio][pedal][macro]") {
    CHECK(macro("cc 74 ch 1") == PedalMacro{.source = source("cc 74 ch 1"), .heel = 0, .toe = 100});
    CHECK(macro("cc 74 ch 1 from 20 to 80").heel == 20);
    CHECK(macro("cc 74 ch 1 from 20 to 80").toe == 80);
    CHECK(macro("bend ch 1 from 100 to 0").toString() == "bend ch 1 from 100 to 0");
    CHECK(macro("pressure ch 3").toString() == "pressure ch 3 from 0 to 100");
    CHECK(macro(macro("cc 7 ch 2 from 10 to 90").toString().c_str()) ==
          macro("cc 7 ch 2 from 10 to 90"));
    CHECK_FALSE(PedalMacro::parse("cc 74 ch 1 from 0").has_value());
    CHECK_FALSE(PedalMacro::parse("cc 74 ch 1 from 0 to 101").has_value());
    CHECK_FALSE(PedalMacro::parse("cc 74 ch 1 to 0 from 10").has_value());
    CHECK_FALSE(PedalMacro::parse("cc 74 ch 1 from a to 10").has_value());
    CHECK_FALSE(PedalMacro::parse("cc 74 from 0 to 10").has_value());
    CHECK_FALSE(PedalMacro::parse("note 60 ch 1").has_value());
    CHECK_FALSE(PedalMacro::parse("").has_value());

    const PedalMacro straight = macro("cc 74 ch 1 from 20 to 80");
    CHECK_FALSE(straight.inverted());
    CHECK(straight.valueAt(0.0) == Approx(0.2));
    CHECK(straight.valueAt(0.5) == Approx(0.5));
    CHECK(straight.valueAt(1.0) == Approx(0.8));
    CHECK(straight.valueAt(7.0) == Approx(0.8)); // never past the toe
    const PedalMacro inverted = macro("cc 74 ch 1 from 100 to 0");
    CHECK(inverted.inverted());
    CHECK(inverted.valueAt(0.0) == Approx(1.0));
    CHECK(inverted.valueAt(0.25) == Approx(0.75));
    CHECK(inverted.valueAt(1.0) == Approx(0.0));
}

TEST_CASE("Pedal: a controller moves the macro it is bound to, by its range, every message",
          "[audio][pedal][macro]") {
    PedalMap map;
    CHECK_FALSE(map.movesMacros());
    CHECK_FALSE(map.move(message("B0 4A 40")).has_value()); // nothing bound
    map.bindMacro(2, macro("cc 74 ch 1"));
    map.bindMacro(5, macro("cc 74 ch 2 from 100 to 0"));
    map.bindMacro(0, macro("bend ch 1 from 25 to 75"));
    map.bindMacro(7, macro("pressure ch 1"));
    CHECK(map.movesMacros());

    CHECK(map.move(message("B0 4A 7F")) == PedalMove{.slot = 2, .value = 1.0});
    CHECK(valueOf(map, "B0 4A 00") == Approx(0.0));
    CHECK(valueOf(map, "B0 4A 40", 2) == Approx(64.0 / 127.0));
    // Each message moves it again, a repeated value too, unlike a press.
    CHECK(valueOf(map, "B0 4A 40", 2) == Approx(64.0 / 127.0));
    // Another channel, inverted.
    CHECK(valueOf(map, "B1 4A 00", 5) == Approx(1.0));
    CHECK(valueOf(map, "B1 4A 7F", 5) == Approx(0.0));
    // A pitch bend over a narrowed range, a pressure.
    CHECK(valueOf(map, "E0 00 00", 0) == Approx(0.25));
    CHECK(valueOf(map, "E0 7F 7F", 0) == Approx(0.75));
    CHECK(valueOf(map, "D0 7F", 7) == Approx(1.0));
    // Controllers not bound, and messages that are not a source.
    CHECK_FALSE(map.move(message("B0 4B 7F")).has_value());
    CHECK_FALSE(map.move(message("B2 4A 7F")).has_value());
    CHECK_FALSE(map.move(message("90 3C 64")).has_value());
    CHECK_FALSE(map.move(message("C0 03")).has_value());

    // The range changes in place and is kept in whole percent up to 100.
    map.setMacroRange(2, 100, 0);
    CHECK(valueOf(map, "B0 4A 00") == Approx(1.0));
    map.setMacroRange(2, 250, 0);
    CHECK(map.macro(2)->heel == 100);
    map.setMacroRange(3, 10, 20); // no source there: nothing is made
    CHECK_FALSE(map.macro(3).has_value());
    CHECK(map.macro(9) == std::nullopt);  // out of range
    map.bindMacro(9, macro("cc 1 ch 1")); // out of range: nothing is bound
    CHECK_FALSE(map.move(message("B0 01 40")).has_value());

    map.unbindMacro(2);
    CHECK_FALSE(map.move(message("B0 4A 7F")).has_value());
    map.unbindMacro(9);
}

TEST_CASE("Pedal: one source does one thing: the second assignment takes it from the first",
          "[audio][pedal][macro]") {
    PedalMap map;
    // A macro taken by another slot.
    map.bindMacro(1, macro("cc 74 ch 1"));
    map.bindMacro(4, macro("cc 74 ch 1 from 10 to 20"));
    CHECK_FALSE(map.macro(1).has_value());
    CHECK(map.macro(4)->heel == 10);
    CHECK(map.move(message("B0 4A 7F"))->slot == 4);
    // Rebinding the same slot to its own source only changes it.
    map.bindMacro(4, macro("cc 74 ch 1 from 30 to 40"));
    CHECK(map.macro(4)->heel == 30);

    // A controller that presses an action goes to the macro that learns it,
    // and the macro's goes to the action that is bound to it.
    map.bind(PedalAction::PlayPause, trigger("cc 64 ch 1"));
    CHECK(actions(map, {"B0 40 7F"}) == std::vector<std::string>{"play-pause"});
    map.bindMacro(6, macro("cc 64 ch 1"));
    CHECK_FALSE(map.trigger(PedalAction::PlayPause).has_value());
    CHECK(actions(map, {"B0 40 00", "B0 40 7F"}).empty());
    CHECK(map.move(message("B0 40 7F"))->slot == 6);
    map.bind(PedalAction::NextPage, trigger("cc 64 ch 1"));
    CHECK_FALSE(map.macro(6).has_value());
    CHECK(map.trigger(PedalAction::NextPage) == trigger("cc 64 ch 1"));
    CHECK_FALSE(map.move(message("B0 40 7F")).has_value());
    // The same number on another channel, and a note, are other sources.
    map.bindMacro(6, macro("cc 64 ch 2"));
    map.bind(PedalAction::PreviousPage, trigger("note 64 ch 2"));
    CHECK(map.trigger(PedalAction::NextPage).has_value());
    CHECK(map.trigger(PedalAction::PreviousPage).has_value());
    CHECK(map.macro(6).has_value());
    // A pitch bend never fights a press.
    map.bindMacro(0, macro("bend ch 1"));
    map.bind(PedalAction::PlayPause, trigger("cc 0 ch 1"));
    CHECK(map.macro(0).has_value());

    // Two maps are equal when their triggers and macros are.
    PedalMap one;
    PedalMap other;
    CHECK(one == other);
    one.bindMacro(1, macro("cc 74 ch 1"));
    CHECK_FALSE(one == other);
    other.bindMacro(1, macro("cc 74 ch 1"));
    CHECK(one == other);
}

TEST_CASE("Pedal: values and presses go apart, whatever the pedal sends", "[audio][pedal][macro]") {
    PedalMap map;
    map.bind(PedalAction::PlayPause, trigger("cc 64 ch 1"));
    map.bindMacro(1, macro("cc 11 ch 1"));
    // An expression pedal's sweep moves the macro and presses nothing; the
    // sustain pedal presses and moves nothing.
    std::vector<double> values;
    for (const char* text : {"B0 0B 00", "B0 0B 20", "B0 0B 60", "B0 0B 7F", "B0 0B 7F"}) {
        CHECK_FALSE(map.take(message(text)).has_value());
        values.push_back(valueOf(map, text, 1));
    }
    CHECK(values.front() == Approx(0.0));
    CHECK(values.back() == Approx(1.0));
    CHECK(values.size() == 5);
    CHECK(actions(map, {"B0 40 7F", "B0 40 00", "B0 40 7F"}).size() == 2);
    CHECK_FALSE(map.move(message("B0 40 7F")).has_value());
}
