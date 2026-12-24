// SPDX-License-Identifier: AGPL-3.0-or-later
// A chord name is read once: the symbols, the root and the bass are the same
// for the builder, the description, transposition and the writers.
#include <ghostnote/core/chord_builder.hpp>
#include <ghostnote/core/chord_description.hpp>
#include <ghostnote/core/chord_name.hpp>
#include <ghostnote/core/transpose.hpp>

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

namespace {

using namespace ghostnote::core;

constexpr ChordPitch pitch(Step step, int alter = 0) {
    return ChordPitch{.step = step, .alter = alter};
}

/// Names every reader of a chord name refuses for their root: "C#b7" has a
/// sharp and a flat, "C###" three accidentals.
constexpr std::array<std::string_view, 8> kRefusedRoots{"C#b7",  "Cb#m", "C###", "Cbbb7",
                                                        "Gb#/D", "H7",   "N.C.", ""};

} // namespace

TEST_CASE("A chord pitch is a letter and up to two accidentals of one kind", "[core][chord]") {
    struct Case {
        std::string_view text;
        ChordPitch pitch;
        std::size_t length;
    };
    constexpr std::array<Case, 8> kCases{{
        {"C", pitch(Step::C), 1},
        {"Bb7", pitch(Step::B, -1), 2},
        {"F##m", pitch(Step::F, 2), 3},
        {"Dbb", pitch(Step::D, -2), 3},
        {"Ab/E", pitch(Step::A, -1), 2},
        {"C\xE2\x99\xAF"
         "m",
         pitch(Step::C, 1), 4}, // C, sharp sign
        {"E\xE2\x99\xAD\xE2\x99\xAD", pitch(Step::E, -2), 7},
        {"G#5", pitch(Step::G, 1), 2},
    }};
    for (const Case& c : kCases) {
        CAPTURE(c.text);
        const auto read = readChordPitch(c.text);
        REQUIRE(read);
        CHECK(read->pitch == c.pitch);
        CHECK(read->length == c.length);
    }
    for (const std::string_view refused : kRefusedRoots) {
        CAPTURE(refused);
        CHECK_FALSE(readChordPitch(refused));
    }
    CHECK_FALSE(readChordPitch("C\xE2\x99\xAF\xE2\x99\xAD")); // sharp then flat sign
}

TEST_CASE("Chord symbols are normalised to ASCII once", "[core][chord]") {
    struct Case {
        std::string_view text;
        std::string_view ascii;
    };
    constexpr std::array<Case, 23> kCases{{
        {"C\xE2\x99\xAF"
         "m7\xE2\x99\xAD"
         "5",
         "C#m7b5"},
        {"B\xC2\xB0", "Bdim"},
        {"B\xC2\xB0"
         "7",
         "Bdim7"},
        {"C\xC3\xB8", "Cm7b5"},
        {"C\xC3\xB8"
         "7",
         "Cm7b5"},
        {"C\xC3\x98", "Cm7b5"},
        {"C\xCE\x94", "Cmaj7"},
        {"C\xCE\x94"
         "9",
         "Cmaj9"},
        {"C\xE2\x88\x86", "Cmaj7"},
        {"Cma7", "Cmaj7"},
        {"CMa9", "Cmaj9"},
        {"Cmi7", "Cm7"},
        {"Cmi9/G", "Cm9/G"},
        {"Cmi", "Cm"},
        {"Cmi/G", "Cm/G"},
        {"CmiMa7", "Cmmaj7"},
        {"Cmib5", "Cmb5"},
        {"Cmin", "Cmin"},
        {"Cm(ma7)", "Cm(maj7)"},
        {"Cmaj7", "Cmaj7"},
        {"Cmin7", "Cmin7"},
        {"Cmadd9", "Cmadd9"},
        {"C7(omit5)", "C7(omit5)"},
    }};
    for (const Case& c : kCases) {
        CAPTURE(c.text);
        CHECK(normalizeChordSymbols(c.text) == c.ascii);
    }
    CHECK(normalizeChordSymbols("Am7/G").size() == 5);
}

TEST_CASE("Every reader of a chord name refuses the same roots", "[core][chord]") {
    // Fault: splitChordName() read "C#b7" as the root C with the suffix "7"
    // (transposed, exported to MusicXML, taken as a chord in text tablature)
    // while describeChordName() refused the sharp and flat mixed.
    for (const std::string_view name : kRefusedRoots) {
        CAPTURE(name);
        CHECK_FALSE(splitChordName(name));
        CHECK_FALSE(parseChordDescription(name));
        CHECK_FALSE(describeChordName(name));
        CHECK(queryChordByName(name).status != ChordQueryStatus::Resolved);
        // A refused name is plain text for transposition: it stays as written.
        CHECK(transposedChordName(name, Interval{.steps = 1, .semitones = 2}) == name);
    }
}

TEST_CASE("The split and the description agree on the root and the bass", "[core][chord]") {
    constexpr std::array<std::string_view, 12> kNames{"C",
                                                      "Bb7/F",
                                                      "F#m7b5",
                                                      "C6/9",
                                                      "G7sus4",
                                                      "Cmaj7",
                                                      "Ebdim",
                                                      "A##m",
                                                      "Dbb7/Fb",
                                                      "C/E",
                                                      "Gadd9",
                                                      "C\xE2\x99\xAF"
                                                      "m7/G\xE2\x99\xAD"};
    for (const std::string_view name : kNames) {
        CAPTURE(name);
        const auto parts = splitChordName(name);
        const auto chord = parseChordDescription(name);
        REQUIRE(parts);
        REQUIRE(chord);
        CHECK(chord->root == parts->root);
        CHECK(chord->bass == parts->bass);
    }
    // The unicode root is the ASCII one, and a transposed name writes ASCII.
    const auto sharp = splitChordName("C\xE2\x99\xAF"
                                      "m7");
    REQUIRE(sharp);
    CHECK(sharp->root == pitch(Step::C, 1));
    CHECK(sharp->suffix == "m7");
    CHECK(transposedChordName("C\xE2\x99\xAF"
                              "m7",
                              Interval{.steps = 1, .semitones = 2}) == "D#m7");
}

TEST_CASE("Every suffix and alias of the vocabulary reads on a root", "[core][chord]") {
    // The suffix is read by one parser: what the vocabulary lists, in the
    // builder's aliases, the description reads.
    for (const ChordVocabularyEntry& entry : chordVocabulary()) {
        if (entry.suffix == "/bass") {
            continue;
        }
        CAPTURE(entry.label, entry.suffix);
        const std::string name = "C" + std::string(entry.suffix);
        CHECK(parseChordDescription(name));
        std::size_t from = 0;
        while (from < entry.aliases.size()) {
            const std::size_t comma = entry.aliases.find(',', from);
            std::string_view alias =
                entry.aliases.substr(from, comma == std::string_view::npos ? comma : comma - from);
            from = comma == std::string_view::npos ? entry.aliases.size() : comma + 1;
            while (alias.starts_with(' ')) {
                alias.remove_prefix(1);
            }
            if (alias.empty()) {
                continue;
            }
            CAPTURE(alias);
            CHECK(parseChordDescription("C" + std::string(alias)));
        }
    }
}
