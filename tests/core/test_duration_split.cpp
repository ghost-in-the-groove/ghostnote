// SPDX-License-Identifier: AGPL-3.0-or-later
// The one rule that spells a length as note values (duration_split.hpp), checked
// over many lengths: the parts add up to the length, none has more dots than
// Duration allows, they run from the largest to the smallest, and a length that
// plain values can write never gets a tuplet.
#include <ghostnote/core/duration.hpp>
#include <ghostnote/core/duration_split.hpp>
#include <ghostnote/core/fraction.hpp>

#include <catch2/catch_test_macros.hpp>

#include <bit>
#include <cstdint>
#include <vector>

using namespace ghostnote::core;

namespace {

Fraction sumOf(const std::vector<Duration>& parts) {
    Fraction total;
    for (const Duration& part : parts) {
        total += part.length();
    }
    return total;
}

bool largestFirst(const std::vector<Duration>& parts) {
    for (std::size_t i = 1; i < parts.size(); ++i) {
        if (parts[i].length() > parts[i - 1].length()) {
            return false;
        }
    }
    return true;
}

bool hasTuplet(const std::vector<Duration>& parts) {
    for (const Duration& part : parts) {
        if (!part.tuplet().isNone()) {
            return true;
        }
    }
    return false;
}

} // namespace

TEST_CASE("Spelling a length: every multiple of a 128th adds up, within the dots allowed",
          "[core][duration]") {
    // Up to eight whole notes, in 128ths.
    for (std::int64_t units = 1; units <= 8 * 128; ++units) {
        const Fraction length(units, 128);
        INFO("length " << units << "/128");
        const std::vector<Duration> plain = splitIntoPlainDurations(length);
        REQUIRE_FALSE(plain.empty());
        CHECK(sumOf(plain) == length);
        CHECK(largestFirst(plain));
        CHECK_FALSE(hasTuplet(plain));
        for (const Duration& part : plain) {
            CHECK(part.dots() <= Duration::kMaxDots);
        }
        // Never more parts than a double whole for each 256 and a plain value
        // for each bit of the rest.
        const auto bound =
            static_cast<std::size_t>(units / 256) +
            static_cast<std::size_t>(std::popcount(static_cast<std::uint64_t>(units % 256)));
        CHECK(plain.size() <= bound);
        // The general rule spells a length plain values can write the same way.
        CHECK(splitIntoDurations(length) == plain);
    }
}

TEST_CASE("Spelling a length: tuplet lengths add up and plain ones are refused",
          "[core][duration]") {
    for (const std::int64_t denominator : {3, 5, 6, 7, 9, 12, 20}) {
        for (std::int64_t numerator = 1; numerator <= 4 * denominator; ++numerator) {
            const Fraction length(numerator, denominator);
            if (length.denominator() == 1 ||
                (length.denominator() & (length.denominator() - 1)) == 0) {
                continue; // a binary length: the cases above
            }
            INFO("length " << numerator << "/" << denominator);
            CHECK(splitIntoPlainDurations(length).empty());
            const std::vector<Duration> parts = splitIntoDurations(length);
            REQUIRE_FALSE(parts.empty());
            CHECK(sumOf(parts) == length);
            CHECK(hasTuplet(parts));
        }
    }
}

TEST_CASE("Spelling a length: nothing for a length that is not above zero", "[core][duration]") {
    CHECK(splitIntoPlainDurations(Fraction(0)).empty());
    CHECK(splitIntoPlainDurations(Fraction(-1, 4)).empty());
    CHECK(splitIntoDurations(Fraction(0)).empty());
    CHECK(splitIntoDurations(Fraction(-3, 8)).empty());
    // Off the 1/128 grid by more than three dots reach.
    CHECK(splitIntoPlainDurations(Fraction(1, 4096)).empty());
}

TEST_CASE("Spelling a length: a gap of 11/16 is a half and a dotted eighth everywhere",
          "[core][duration]") {
    const std::vector<Duration> expected{Duration(NoteValue::Half), Duration(NoteValue::Eighth, 1)};
    CHECK(splitIntoPlainDurations(Fraction(11, 16)) == expected);
    CHECK(splitIntoDurations(Fraction(11, 16)) == expected);
}

TEST_CASE("Spelling a length: the preferred duration is kept when it is the length",
          "[core][duration]") {
    const Duration triplet(NoteValue::Eighth, 0, Tuplet(3, 2));
    CHECK(splitIntoDurations(triplet.length(), triplet) == std::vector<Duration>{triplet});
    const Duration dotted(NoteValue::Quarter, 1);
    CHECK(splitIntoDurations(dotted.length(), dotted) == std::vector<Duration>{dotted});
    // Another length ignores it.
    CHECK(splitIntoDurations(Fraction(1, 2), triplet) ==
          std::vector<Duration>{Duration(NoteValue::Half)});
}
