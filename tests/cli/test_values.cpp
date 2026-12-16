// SPDX-License-Identifier: AGPL-3.0-or-later
// The values ghostnote-cli reads from words, the same for a command's options
// and an edit step's words: what each takes, and what a failure says.
#include <ghostnote/steps/names.hpp>
#include <ghostnote/steps/values.hpp>

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstddef>

using namespace ghostnote::steps;

TEST_CASE("values: a time signature, a tuning, a key and a duration read from words") {
    const auto time = readTimeSignature("6/8");
    REQUIRE(time.has_value());
    CHECK(time->numerator() == 6);
    CHECK(time->denominator() == 8);
    const auto noTime = readTimeSignature("6/7");
    REQUIRE_FALSE(noTime.has_value());
    CHECK(noTime.error().message == "not a time signature: 6/7");
    CHECK(noTime.error().hint ==
          "a time signature is beats and their note value, such as 4/4 or 6/8");

    // A preset, or open strings from the lowest.
    const auto preset = readTuning("guitar-drop-d");
    REQUIRE(preset.has_value());
    CHECK(preset->toString() == "D2 A2 D3 G3 B3 E4");
    const auto strings = readTuning("E1 A1 D2 G2");
    REQUIRE(strings.has_value());
    CHECK(strings->stringCount() == 4);
    const auto noTuning = readTuning("lute");
    REQUIRE_FALSE(noTuning.has_value());
    CHECK(noTuning.error().message == "not a tuning: lute");
    CHECK(noTuning.error().hint.starts_with("a tuning is a preset"));
    CHECK(noTuning.error().valid == tuningPresetIds());

    const auto key = readKey("Bb minor");
    REQUIRE(key.has_value());
    CHECK(key->toString() == "Bb minor");
    const auto noKey = readKey("H major");
    REQUIRE_FALSE(noKey.has_value());
    CHECK(noKey.error().message == "not a key: H major");
    CHECK(noKey.error().valid == keyNames());

    const auto duration = readDuration("16*3:2");
    REQUIRE(duration.has_value());
    CHECK(duration->toString() == "16*3:2");
    const auto noDuration = readDuration("3");
    REQUIRE_FALSE(noDuration.has_value());
    CHECK(noDuration.error().message == "not a duration: 3");
    CHECK(noDuration.error().hint.starts_with("a duration is 1, 2, 4, 8"));
}

TEST_CASE("values: --measures names the first and the last measure, from 0") {
    using Given = std::array<std::size_t, 2>;
    // None given: every measure, none of an empty song.
    const auto every = readMeasures({}, 8);
    REQUIRE(every.has_value());
    CHECK(every->first == 0);
    CHECK(every->last == 7);
    const auto empty = readMeasures({}, 0);
    REQUIRE(empty.has_value());
    CHECK(empty->last == 0);

    const Given some{2, 5};
    const auto range = readMeasures(some, 8);
    REQUIRE(range.has_value());
    CHECK(range->first == 2);
    CHECK(range->last == 5);
    const Given one{3, 3};
    CHECK(readMeasures(one, 8)->last == 3);

    const Given backwards{5, 2};
    const auto wrong = readMeasures(backwards, 8);
    REQUIRE_FALSE(wrong.has_value());
    CHECK(wrong.error().message == "measures 5 to 2: the song has 8 measures");
    CHECK(wrong.error().hint == "--measures FIRST LAST, counted from 0 to 7");
    const Given past{2, 8};
    CHECK_FALSE(readMeasures(past, 8).has_value());
}
