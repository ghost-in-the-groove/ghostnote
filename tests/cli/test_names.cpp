// SPDX-License-Identifier: AGPL-3.0-or-later
// The names ghostnote-cli takes, and the nearest of them to a word that is none
// of them (ADR-0230).
#include <ghostnote/steps/names.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <string>
#include <string_view>
#include <vector>

using ghostnote::steps::instrumentPresetIds;
using ghostnote::steps::keyNames;
using ghostnote::steps::nearestNames;
using ghostnote::steps::tuningPresetIds;

namespace {

bool holds(const std::vector<std::string>& names, std::string_view name) {
    return std::ranges::find(names, name) != names.end();
}

} // namespace

TEST_CASE("Names: the nearest of a list to a word that is none of them", "[cli][names]") {
    constexpr std::array<std::string_view, 6> kVerbs{"fret",  "fretting", "repeat",
                                                     "pitch", "shift",    "remove-track"};
    // A word holding a name, or held by one, comes first, in the list's order.
    CHECK(nearestNames("fret-number", kVerbs) == std::vector<std::string>{"fret"});
    CHECK(nearestNames("track", kVerbs) == std::vector<std::string>{"remove-track"});
    // A few letters away: a letter dropped, added, changed or two swapped.
    CHECK(nearestNames("repaet", kVerbs) == std::vector<std::string>{"repeat"});
    CHECK(nearestNames("pich", kVerbs) == std::vector<std::string>{"pitch"});
    CHECK(nearestNames("Shift", kVerbs) == std::vector<std::string>{"shift"}); // capitals aside
    // Nothing near: none.
    CHECK(nearestNames("explode", kVerbs).empty());
    // Two letters held by a name are not near it.
    CHECK(nearestNames("re", kVerbs).empty());
    // At most as many as asked.
    CHECK(nearestNames("fre", kVerbs, 1) == std::vector<std::string>{"fret"});
}

TEST_CASE("Names: the presets, tunings and keys the command line takes", "[cli][names]") {
    const std::vector<std::string> presets = instrumentPresetIds();
    CHECK(holds(presets, "electric-guitar"));
    CHECK(holds(presets, "drum-kit"));
    CHECK_FALSE(holds(presets, "guitar"));

    const std::vector<std::string> tunings = tuningPresetIds();
    CHECK(holds(tunings, "guitar"));
    CHECK(holds(tunings, "guitar-drop-d"));

    // Every key, from seven flats to seven sharps, major then minor.
    const std::vector<std::string> keys = keyNames();
    REQUIRE(keys.size() == 30);
    CHECK(keys.front() == "Cb major");
    CHECK(keys[7] == "C major");
    CHECK(keys.back() == "A# minor");
    CHECK(holds(keys, "Bb minor"));
}
