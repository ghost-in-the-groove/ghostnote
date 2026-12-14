// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/chord_description.hpp>
#include <ghostnote/core/chord_reverse.hpp>

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <vector>

namespace core = ghostnote::core;
using core::Pitch;
using core::Step;
using core::Tuning;

TEST_CASE("Chord reverse finds C major for x32010 and D major with capo at 2",
          "[core][chord_reverse]") {
    const Tuning guitar = Tuning::standardGuitar();

    const auto openC = core::searchChordFromFretShape(guitar, "x32010");
    REQUIRE(openC.has_value());
    CHECK_FALSE(openC->isKeyboard);
    CHECK_FALSE(openC->silent);
    CHECK(openC->hasExactMatch);
    CHECK(openC->capo == 0);
    CHECK(openC->shapeInput == "x32010");
    REQUIRE(openC->strings.size() == 6);
    CHECK(openC->strings[0].string == 6);
    CHECK(openC->strings[0].relativeFret == -1);
    CHECK_FALSE(openC->strings[0].pitch.has_value());
    CHECK(openC->strings[1].string == 5);
    CHECK(openC->strings[1].pitch == Pitch{Step::C, 0, 3});
    CHECK(openC->strings[5].string == 1);
    CHECK(openC->strings[5].pitch == Pitch{Step::E, 0, 4});
    REQUIRE_FALSE(openC->identification.candidates.empty());
    CHECK(openC->identification.candidates.front().name == "C");
    CHECK(openC->identification.candidates.front().exact);

    // Proposed candidate name reopens chord description without altering the original shape.
    const auto described = core::describeChordName(openC->identification.candidates.front().name);
    REQUIRE(described.has_value());
    CHECK(described->canonicalName == "C");
    CHECK(openC->shapeInput == "x32010");

    // Same relative frets with capo 2 -> D major.
    const auto capoD = core::searchChordFromFretShape(guitar, "x32010", 2);
    REQUIRE(capoD.has_value());
    CHECK(capoD->capo == 2);
    CHECK(capoD->shapeInput == "x32010");
    CHECK(capoD->hasExactMatch);
    CHECK(capoD->strings[1].relativeFret == 3);
    CHECK(capoD->strings[1].physicalFret == 5);
    CHECK(capoD->strings[1].pitch == Pitch{Step::D, 0, 3});
    REQUIRE_FALSE(capoD->identification.candidates.empty());
    CHECK(capoD->identification.candidates.front().name == "D");
    CHECK(capoD->identification.candidates.front().exact);
}

TEST_CASE("Chord reverse handles bass, custom tunings, silence, and high frets",
          "[core][chord_reverse]") {
    const Tuning bass = Tuning::standardBass();
    const auto bassC = core::searchChordFromFretShape(bass, "x320");
    REQUIRE(bassC.has_value());
    CHECK(bassC->hasExactMatch);
    REQUIRE_FALSE(bassC->identification.candidates.empty());
    CHECK(bassC->identification.candidates.front().name == "C");

    // Drop D: 000232 -> D5/D? D2 A2 D3 A3 D4 F#4 -> D major!
    const auto dropD = Tuning::preset("guitar-drop-d");
    REQUIRE(dropD.has_value());
    const auto dChord = core::searchChordFromFretShape(*dropD, "000232");
    REQUIRE(dChord.has_value());
    CHECK(dChord->hasExactMatch);
    REQUIRE_FALSE(dChord->identification.candidates.empty());
    CHECK(dChord->identification.candidates.front().name == "D");

    // Delimited high-fret shape: x-10-12-12-12-10 -> G major.
    const auto gBarr = core::searchChordFromFretShape(Tuning::standardGuitar(), "x-10-12-12-12-10");
    REQUIRE(gBarr.has_value());
    CHECK(gBarr->shapeInput == "x-10-12-12-12-10");
    CHECK(gBarr->hasExactMatch);
    REQUIRE_FALSE(gBarr->identification.candidates.empty());
    CHECK(gBarr->identification.candidates.front().name == "G");

    // Silence: all strings muted.
    const auto silent = core::searchChordFromFretShape(Tuning::standardGuitar(), "xxxxxx");
    REQUIRE(silent.has_value());
    CHECK(silent->silent);
    CHECK_FALSE(silent->hasExactMatch);
    CHECK(silent->identification.candidates.empty());
}

TEST_CASE("Chord reverse handles keyboard input, non-chord clusters, and invalid inputs",
          "[core][chord_reverse]") {
    const std::array cmaj7{Pitch{Step::C, 0, 4}, Pitch{Step::E, 0, 4}, Pitch{Step::G, 0, 4},
                           Pitch{Step::B, 0, 4}};
    const auto kbd = core::searchChordFromKeyboard(cmaj7);
    CHECK(kbd.isKeyboard);
    CHECK_FALSE(kbd.silent);
    CHECK(kbd.hasExactMatch);
    CHECK(kbd.shapeInput == "C4 E4 G4 B4");
    REQUIRE_FALSE(kbd.identification.candidates.empty());
    CHECK(kbd.identification.candidates.front().name == "Cmaj7");

    const std::array midiInversion{64, 67, 72}; // E4 G4 C5 -> C/E
    const auto kbdMidi = core::searchChordFromKeyboardMidi(midiInversion);
    REQUIRE(kbdMidi.has_value());
    CHECK(kbdMidi->hasExactMatch);
    REQUIRE_FALSE(kbdMidi->identification.candidates.empty());
    CHECK(kbdMidi->identification.candidates.front().name == "C/E");

    // Empty keyboard input -> silence.
    const auto emptyKbd = core::searchChordFromKeyboard({});
    CHECK(emptyKbd.isKeyboard);
    CHECK(emptyKbd.silent);
    CHECK_FALSE(emptyKbd.hasExactMatch);

    // Chromatic cluster -> no exact chord match.
    const std::array cluster{Pitch{Step::C, 0, 4}, Pitch{Step::C, 1, 4}, Pitch{Step::D, 0, 4},
                             Pitch{Step::D, 1, 4}, Pitch{Step::F, 1, 4}};
    const auto noExact = core::searchChordFromKeyboard(cluster);
    CHECK_FALSE(noExact.silent);
    CHECK_FALSE(noExact.hasExactMatch);
    CHECK(noExact.shapeInput == "C4 C#4 D4 D#4 F#4");

    // Error cases.
    CHECK_FALSE(core::searchChordFromFretShape(Tuning::standardGuitar(), "x320").has_value());
    CHECK_FALSE(core::searchChordFromFretShape(Tuning::standardGuitar(), "x3z010").has_value());
    CHECK_FALSE(core::searchChordFromFretShape(Tuning::standardGuitar(), "x-10-12-12-12-10", 0, 11)
                    .has_value());
    CHECK_FALSE(core::searchChordFromFretShape(Tuning::standardGuitar(), "x32010", -1).has_value());
    const std::array badMidi{128};
    CHECK_FALSE(core::searchChordFromKeyboardMidi(badMidi).has_value());
}
