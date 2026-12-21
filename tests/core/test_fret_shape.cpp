// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/chord_browser.hpp>
#include <ghostnote/core/chord_fingering.hpp>
#include <ghostnote/core/chord_reverse.hpp>
#include <ghostnote/core/fret_shape.hpp>
#include <ghostnote/core/measure.hpp>
#include <ghostnote/core/tuning.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <vector>

namespace core = ghostnote::core;

TEST_CASE("Fret shape parser returns canonical string-1-first order and accepts optional counts",
          "[core][fret_shape]") {
    const auto openC = core::parseCanonicalFretShape("x32010", 6);
    REQUIRE(openC.has_value());
    CHECK(openC->relativeFrets == std::vector<int>{0, 1, 0, 2, 3, -1});
    CHECK(openC->canonical == "x32010");
    CHECK(core::parseFretShape("x32010", 6) == openC->relativeFrets);

    // Optional string count infers string count in 1..12 without probing.
    const auto inferredBass = core::parseCanonicalFretShape("x320");
    REQUIRE(inferredBass.has_value());
    CHECK(inferredBass->relativeFrets == std::vector<int>{0, 2, 3, -1});
    CHECK(inferredBass->canonical == "x320");

    const auto inferredSingle = core::parseCanonicalFretShape("5");
    REQUIRE(inferredSingle.has_value());
    CHECK(inferredSingle->relativeFrets == std::vector<int>{5});
    CHECK(inferredSingle->canonical == "5");

    // Compact two-digit text without delimiters represents one fret per string.
    const auto inferredTwo = core::parseCanonicalFretShape("12");
    REQUIRE(inferredTwo.has_value());
    CHECK(inferredTwo->relativeFrets == std::vector<int>{2, 1});
    CHECK(inferredTwo->canonical == "12");

    // Whitespace trimming, comma, slash, and dash-as-mute when delimited.
    const auto spaced = core::parseCanonicalFretShape("  - 3 2 0 1 0 \t\n", 6);
    REQUIRE(spaced.has_value());
    CHECK(spaced->relativeFrets == openC->relativeFrets);
    CHECK(spaced->canonical == "x32010");

    const auto slashed = core::parseCanonicalFretShape("x/10/12/12/12/10", 6);
    REQUIRE(slashed.has_value());
    CHECK(slashed->relativeFrets == std::vector<int>{10, 12, 12, 12, 10, -1});
    CHECK(slashed->canonical == "x-10-12-12-12-10");

    const auto commaMuted = core::parseCanonicalFretShape("-,3,2,0,1,0");
    REQUIRE(commaMuted.has_value());
    CHECK(commaMuted->relativeFrets == openC->relativeFrets);

    const auto dashed = core::parseCanonicalFretShape("X-10-12-12-12-10", 6);
    REQUIRE(dashed.has_value());
    CHECK(dashed->relativeFrets == slashed->relativeFrets);
    CHECK(dashed->canonical == "x-10-12-12-12-10");

    // Rejections: empty, bad expected count, >12 strings, empty dash token, bad fret token.
    CHECK_FALSE(core::parseCanonicalFretShape("   ").has_value());
    CHECK_FALSE(core::parseCanonicalFretShape("x32010", 0).has_value());
    CHECK_FALSE(core::parseCanonicalFretShape("x32010", 13).has_value());
    CHECK_FALSE(core::parseCanonicalFretShape("x32010", 4).has_value());
    CHECK_FALSE(core::parseCanonicalFretShape("0000000000000").has_value());
    CHECK_FALSE(core::parseCanonicalFretShape("x--3-2-0-1-0", 6).has_value());
    CHECK_FALSE(core::parseCanonicalFretShape("-3-2-0-1-0", 6).has_value());
    CHECK_FALSE(core::parseCanonicalFretShape("x-31-2-0-1-0", 6).has_value());
    CHECK_FALSE(core::parseCanonicalFretShape("x3z010", 6).has_value());
}

TEST_CASE("Fret shape formatter handles high frets and negative values consistently",
          "[core][fret_shape]") {
    CHECK(core::formatFretShape({}).empty());
    CHECK(core::formatFretShape(std::vector<int>{0, 1, 0, 2, 3, -1}) == "x32010");
    CHECK(core::formatFretShape(std::vector<int>{10, 10, 11, 12, 12, 10}) == "10-12-12-11-10-10");
    CHECK(core::formatFretShape(std::vector<int>{0, 1, 0, 2, 3, -2}) == "x-3-2-0-1-0");
}

TEST_CASE("Reverse chord search accepts canonical string-1-first frets and formats low-to-high",
          "[core][fret_shape][chord_reverse]") {
    const core::Tuning guitar = core::Tuning::standardGuitar();
    const std::vector<int> openCStringFirst{0, 1, 0, 2, 3, -1};
    const auto result = core::searchChordFromFretShape(guitar, openCStringFirst);
    REQUIRE(result.has_value());
    CHECK(result->shapeInput == "x32010");
    CHECK(result->hasExactMatch);
    REQUIRE(result->strings.size() == 6);
    CHECK(result->strings[0].string == 6);
    CHECK(result->strings[0].relativeFret == -1);
    CHECK(result->strings[5].string == 1);
    CHECK(result->strings[5].relativeFret == 0);
    REQUIRE_FALSE(result->identification.candidates.empty());
    CHECK(result->identification.candidates.front().name == "C");
}

TEST_CASE("ChordDiagram::ofFrets and computeDiagramBaseFret share ADR-0080 fret-4 framing",
          "[core][fret_shape][chord]") {
    CHECK(core::kDiagramFretsFromNut == 4);

    // At or below fret 4, both start at the nut (1).
    const core::ChordDiagram nutDiagram = core::ChordDiagram::ofFrets({-1, 3, 2, 0, 1, 0});
    CHECK(nutDiagram.firstFret == 1);
    CHECK(core::computeDiagramBaseFret(1, 3) == 1);

    const core::ChordDiagram fret4Diagram = core::ChordDiagram::ofFrets({1, 4, 4, 3, 2, 1});
    CHECK(fret4Diagram.firstFret == 1);
    CHECK(core::computeDiagramBaseFret(1, 4) == 1);

    // At fret 5, both frame from the lowest stopped fret (ADR-0080).
    const core::ChordDiagram fret5Diagram = core::ChordDiagram::ofFrets({-1, 3, 5, 5, 5, 3});
    CHECK(fret5Diagram.firstFret == 3);
    CHECK(core::computeDiagramBaseFret(3, 5) == 3);

    const core::ChordDiagram openAndMuted = core::ChordDiagram::ofFrets({0, 0, -1, 0});
    CHECK(openAndMuted.firstFret == 1);
    CHECK(core::computeDiagramBaseFret(0, 0) == 1);
}

TEST_CASE("Shared ChordDiagram validation enforces strings, frets, muting, and base fret",
          "[core][fret_shape][chord]") {
    using core::ChordDiagramIssue;

    CHECK(core::validateDiagramFrets({}).value().issue == ChordDiagramIssue::EmptyOrTooManyStrings);
    const std::vector<int> thirteen(13, 0);
    CHECK(core::validateDiagramFrets(thirteen).value().issue ==
          ChordDiagramIssue::EmptyOrTooManyStrings);

    const std::vector<int> fourStrings{0, 0, 0, 3};
    const auto mismatch = core::validateDiagramFrets(fourStrings, 6);
    REQUIRE(mismatch.has_value());
    CHECK(mismatch->issue == ChordDiagramIssue::StringCountMismatch);
    CHECK(mismatch->value == 4);
    CHECK(mismatch->expected == 6);

    const std::vector<int> badFret{0, 31, 0, 0};
    const auto fretErr = core::validateDiagramFrets(badFret);
    REQUIRE(fretErr.has_value());
    CHECK(fretErr->issue == ChordDiagramIssue::FretOutOfRange);
    CHECK(fretErr->value == 31);

    const std::vector<int> allMuted{-1, -1, -1, -1};
    CHECK(core::validateDiagramFrets(allMuted).value().issue == ChordDiagramIssue::AllMuted);

    const std::vector<std::int8_t> frets{3, 5, 5, 5, 3, -1};
    CHECK(core::validateDiagramBaseFret(frets, 0).value().issue ==
          ChordDiagramIssue::BaseFretOutOfRange);
    CHECK(core::validateDiagramBaseFret(frets, 31).value().issue ==
          ChordDiagramIssue::BaseFretOutOfRange);
    const auto below = core::validateDiagramBaseFret(frets, 4);
    REQUIRE(below.has_value());
    CHECK(below->issue == ChordDiagramIssue::StoppedFretBelowBaseFret);
    CHECK(below->value == 3);
    CHECK(below->expected == 4);

    // Valid build frames at fret 3 automatically, or accepts explicit baseFret <= lowest stopped.
    const std::vector<int> barreInts{3, 5, 5, 5, 3, -1};
    const auto autoFramed = core::buildChordDiagram(barreInts, 6);
    REQUIRE(autoFramed.has_value());
    CHECK(autoFramed->firstFret == 3);
    CHECK(autoFramed->frets == frets);

    const auto explicitBase = core::buildChordDiagram(barreInts, 6, 2);
    REQUIRE(explicitBase.has_value());
    CHECK(explicitBase->firstFret == 2);
}
