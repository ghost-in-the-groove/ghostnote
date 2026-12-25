// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tuning.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <set>
#include <string>
#include <string_view>
#include <vector>

using ghostnote::core::Clef;
using ghostnote::core::defaultStringCount;
using ghostnote::core::findInstrumentFamily;
using ghostnote::core::findInstrumentPreset;
using ghostnote::core::instrumentFamilies;
using ghostnote::core::InstrumentFamily;
using ghostnote::core::instrumentFamilyName;
using ghostnote::core::InstrumentKind;
using ghostnote::core::InstrumentPreset;
using ghostnote::core::instrumentPresets;
using ghostnote::core::nameOf;
using ghostnote::core::soundPresets;
using ghostnote::core::Track;
using ghostnote::core::Tuning;

TEST_CASE("Instrument catalogue defines all nine families and partitions every preset once",
          "[core][instrument]") {
    constexpr std::array<std::string_view, 9> kExpectedFamilies{
        "guitars", "basses", "keyboards", "percussion", "strings",
        "winds",   "brass",  "voices",    "folk",
    };

    const auto families = instrumentFamilies();
    REQUIRE(families.size() == kExpectedFamilies.size());
    for (std::size_t i = 0; i < families.size(); ++i) {
        CHECK(families[i].id == kExpectedFamilies[i]);
        CHECK(families[i].id == nameOf(families[i].family));
        CHECK_FALSE(families[i].name.empty());
        CHECK(instrumentFamilyName(families[i].family) == families[i].name);
        REQUIRE(findInstrumentFamily(families[i].id) == &families[i]);
    }
    CHECK(findInstrumentFamily("unknown-family") == nullptr);

    std::vector<std::string_view> viaFamilies;
    std::set<std::string_view> uniqueIds;
    for (const auto& family : families) {
        const auto presets = instrumentPresets(family.family);
        INFO(family.id);
        CHECK_FALSE(presets.empty());
        for (const InstrumentPreset& preset : presets) {
            CHECK(preset.family == family.family);
            CHECK(uniqueIds.insert(preset.id).second);
            viaFamilies.push_back(preset.id);
        }
    }

    const auto allPresets = instrumentPresets();
    REQUIRE(viaFamilies.size() == allPresets.size());
    for (std::size_t i = 0; i < allPresets.size(); ++i) {
        CHECK(viaFamilies[i] == allPresets[i].id);
        CHECK(findInstrumentPreset(allPresets[i].id) == &allPresets[i]);
    }
}

TEST_CASE("Every instrument preset has valid defaults, distinct id and useful aliases",
          "[core][instrument]") {
    // Original stable preset IDs stay valid across versions.
    constexpr std::array<std::string_view, 19> kStableIds{
        "electric-guitar",
        "distortion-guitar",
        "acoustic-guitar",
        "classical-guitar",
        "seven-string-guitar",
        "electric-bass",
        "five-string-bass",
        "fretless-bass",
        "ukulele",
        "mandolin",
        "banjo",
        "drum-kit",
        "piano",
        "voice",
        "violin",
        "flute",
        "trumpet",
        "alto-sax",
        "tenor-sax",
    };
    for (const std::string_view id : kStableIds) {
        INFO(id);
        CHECK(findInstrumentPreset(id) != nullptr);
    }

    for (const InstrumentPreset& preset : instrumentPresets()) {
        INFO(preset.id);
        CHECK_FALSE(preset.id.empty());
        CHECK_FALSE(preset.name.empty());
        CHECK(preset.midiProgram >= 0);
        CHECK(preset.midiProgram <= 127);
        CHECK((preset.staffCount == 1 || preset.staffCount == 2));
        CHECK_FALSE(preset.aliases.empty());

        std::set<std::string_view> seenAliases;
        for (const std::string_view alias : preset.aliases) {
            CHECK_FALSE(alias.empty());
            CHECK(seenAliases.insert(alias).second);
        }

        if (preset.kind == InstrumentKind::Fretted) {
            CHECK_FALSE(preset.tuningPreset.empty());
            const auto tuning = Tuning::preset(preset.tuningPreset);
            REQUIRE(tuning.has_value());
            CHECK(defaultStringCount(preset) == tuning->stringCount());
        } else {
            CHECK(preset.tuningPreset.empty());
            CHECK(defaultStringCount(preset) == 0);
        }

        const Track track = Track::fromPreset(preset);
        CHECK(track.instrument().kind == preset.kind);
        CHECK(track.instrument().midiProgram == preset.midiProgram);
        CHECK(track.instrument().writtenOffset == preset.writtenOffset);
        CHECK(static_cast<int>(track.staffCount()) == preset.staffCount);
    }
}

TEST_CASE("Key presets resolve to the right family, staves, tuning and sound setup",
          "[core][instrument]") {
    SECTION("electric bass") {
        const auto* preset = findInstrumentPreset("electric-bass");
        REQUIRE(preset != nullptr);
        CHECK(preset->family == InstrumentFamily::Basses);
        CHECK(defaultStringCount(*preset) == 4);

        const Track track = Track::fromPreset(*preset);
        CHECK(track.instrument().kind == InstrumentKind::Fretted);
        CHECK(track.instrument().midiProgram == 33);
        CHECK(track.instrument().writtenOffset == 12);
        REQUIRE(track.staffCount() == 1);
        CHECK(track.staff(0).clef() == Clef::Bass8vb);
        REQUIRE(track.staff(0).tuning().has_value());
        CHECK(track.staff(0).tuning()->stringCount() == 4);
        CHECK(track.staff(0).tuning()->toString() == "E1 A1 D2 G2");
    }

    SECTION("seven-string guitar") {
        const auto* preset = findInstrumentPreset("seven-string-guitar");
        REQUIRE(preset != nullptr);
        CHECK(preset->family == InstrumentFamily::Guitars);
        CHECK(defaultStringCount(*preset) == 7);

        const Track track = Track::fromPreset(*preset);
        CHECK(track.instrument().kind == InstrumentKind::Fretted);
        CHECK(track.instrument().midiProgram == 30);
        CHECK(track.instrument().writtenOffset == 12);
        REQUIRE(track.staffCount() == 1);
        CHECK(track.staff(0).clef() == Clef::Treble8vb);
        REQUIRE(track.staff(0).tuning().has_value());
        CHECK(track.staff(0).tuning()->stringCount() == 7);
        CHECK(track.staff(0).tuning()->toString() == "B1 E2 A2 D3 G3 B3 E4");
    }

    SECTION("piano") {
        const auto* preset = findInstrumentPreset("piano");
        REQUIRE(preset != nullptr);
        CHECK(preset->family == InstrumentFamily::Keyboards);
        CHECK(defaultStringCount(*preset) == 0);

        const Track track = Track::fromPreset(*preset);
        CHECK(track.instrument().kind == InstrumentKind::Keyboard);
        CHECK(track.instrument().midiProgram == 0);
        CHECK(track.instrument().writtenOffset == 0);
        REQUIRE(track.staffCount() == 2);
        CHECK(track.staff(0).clef() == Clef::Treble);
        CHECK(track.staff(1).clef() == Clef::Bass);
        CHECK_FALSE(track.staff(0).isFretted());
        CHECK_FALSE(track.staff(1).isFretted());
    }

    SECTION("drum kit") {
        const auto* preset = findInstrumentPreset("drum-kit");
        REQUIRE(preset != nullptr);
        CHECK(preset->family == InstrumentFamily::Percussion);
        CHECK(defaultStringCount(*preset) == 0);

        const Track track = Track::fromPreset(*preset);
        CHECK(track.instrument().kind == InstrumentKind::Percussion);
        CHECK(track.instrument().midiProgram == 0);
        CHECK(track.instrument().writtenOffset == 0);
        REQUIRE(track.staffCount() == 1);
        CHECK(track.staff(0).clef() == Clef::Percussion);
        CHECK_FALSE(track.staff(0).isFretted());
    }

    SECTION("strings, winds, brass, voices and folk families") {
        const Track viola = Track::fromPreset(*findInstrumentPreset("viola"));
        CHECK(viola.staff(0).clef() == Clef::Alto);
        CHECK(viola.instrument().midiProgram == 41);

        const Track cello = Track::fromPreset(*findInstrumentPreset("cello"));
        CHECK(cello.staff(0).clef() == Clef::Bass);
        CHECK(cello.instrument().midiProgram == 42);

        const Track clarinet = Track::fromPreset(*findInstrumentPreset("clarinet"));
        CHECK(clarinet.instrument().writtenOffset == 2);
        CHECK(clarinet.instrument().midiProgram == 71);

        const Track horn = Track::fromPreset(*findInstrumentPreset("french-horn"));
        CHECK(horn.instrument().writtenOffset == 7);
        CHECK(horn.instrument().midiProgram == 60);

        const Track ukulele = Track::fromPreset(*findInstrumentPreset("ukulele"));
        CHECK(ukulele.staff(0).clef() == Clef::Treble);
        REQUIRE(ukulele.staff(0).tuning().has_value());
        CHECK(ukulele.staff(0).tuning()->toString() == "G4 C4 E4 A4");
    }

    SECTION("instruments that sound far from what they read") {
        CHECK(findInstrumentPreset("piccolo")->writtenOffset == -12);
        CHECK(findInstrumentPreset("glockenspiel")->writtenOffset == -24);
        CHECK(findInstrumentPreset("baritone-sax")->writtenOffset == 21);
    }
}

TEST_CASE("Every General MIDI sound is an instrument too, outside the catalogue",
          "[core][instrument]") {
    const auto sounds = soundPresets();
    REQUIRE(sounds.size() == 128);
    for (std::size_t program = 0; program < sounds.size(); ++program) {
        const InstrumentPreset& sound = sounds[program];
        INFO(sound.id);
        CHECK(sound.id == "midi-" + std::to_string(program));
        CHECK(sound.midiProgram == static_cast<int>(program));
        CHECK_FALSE(sound.name.empty());
        CHECK(findInstrumentPreset(sound.id) == &sound);
        const Track track = Track::fromPreset(sound);
        CHECK(track.staffCount() == static_cast<std::size_t>(sound.staffCount));
        CHECK(track.instrument().midiProgram == static_cast<int>(program));
    }
    CHECK(findInstrumentPreset("midi-128") == nullptr);
    CHECK(findInstrumentPreset("midi-") == nullptr);
    CHECK(findInstrumentPreset("midi-07") == nullptr);
    for (const InstrumentPreset& preset : instrumentPresets()) {
        CHECK_FALSE(preset.id.starts_with("midi-"));
    }
}

TEST_CASE("A fretted staff's clef follows its highest open string", "[core][instrument]") {
    for (const std::string_view name : Tuning::presetNames()) {
        INFO(name);
        if (name.starts_with("guitar")) {
            CHECK(frettedClef(*Tuning::preset(name)) == Clef::Treble8vb);
        } else if (name.starts_with("bass")) {
            CHECK(frettedClef(*Tuning::preset(name)) == Clef::Bass8vb);
        }
    }
    CHECK(frettedClef(*Tuning::parse("B0 E1 A1 D2 G2 C3 F3")) == Clef::Bass8vb); // seven strings
    CHECK(frettedClef(*Tuning::parse("E1 A1 D2 F#3")) == Clef::Treble8vb);
    // The banjo's first string is not its highest.
    CHECK(frettedClef(*Tuning::parse("G4 D3 G3 B3 D3")) == Clef::Treble8vb);
}
