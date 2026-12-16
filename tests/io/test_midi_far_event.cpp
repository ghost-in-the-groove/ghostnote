// SPDX-License-Identifier: AGPL-3.0-or-later
// A small MIDI file with an event far from the start is a huge number of
// measures. The import's work follows the notes, not those empty measures, and
// the budget on tracks * staves * measures bounds what is left (a fuzzer found
// a 516-byte file that took tens of seconds).
#include <ghostnote/core/song.hpp>
#include <ghostnote/io/midi.hpp>

#include "import_budget.hpp"
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <string>
#include <vector>

namespace {

using ghostnote::io::importMidi;
namespace detail = ghostnote::io::detail;

void be(std::string& out, std::uint32_t value, int bytes) {
    for (int i = bytes - 1; i >= 0; --i) {
        out.push_back(static_cast<char>((value >> (8 * i)) & 0xFFU));
    }
}

void event(std::string& body, std::uint32_t delta, std::initializer_list<int> bytes) {
    std::string groups;
    do {
        groups.insert(groups.begin(), static_cast<char>(delta & 0x7FU));
        delta >>= 7U;
    } while (delta != 0);
    for (std::size_t i = 0; i + 1 < groups.size(); ++i) {
        groups[i] = static_cast<char>(groups[i] | 0x80);
    }
    body += groups;
    for (const int byte : bytes) {
        body.push_back(static_cast<char>(byte));
    }
}

// One format 0 track: `channels` channels each play a note at the start and
// another `measures` 4/4 measures later (480 ticks a quarter note).
std::vector<std::uint8_t> farEventFile(int channels, std::uint32_t measures) {
    std::string body;
    for (int c = 0; c < channels; ++c) {
        event(body, 0, {0x90 | c, 60, 80});
    }
    for (int c = 0; c < channels; ++c) {
        event(body, c == 0 ? 480U : 0U, {0x80 | c, 60, 0});
    }
    for (int c = 0; c < channels; ++c) {
        event(body, c == 0 ? (measures * 1920U) - 480U : 0U, {0x90 | c, 62, 80});
    }
    for (int c = 0; c < channels; ++c) {
        event(body, c == 0 ? 480U : 0U, {0x80 | c, 62, 0});
    }
    event(body, 0, {0xFF, 0x2F, 0x00});
    std::string file = "MThd";
    be(file, 6, 4);
    be(file, 0, 2);
    be(file, 1, 2);
    be(file, 480, 2);
    file += "MTrk";
    be(file, static_cast<std::uint32_t>(body.size()), 4);
    file += body;
    return {file.begin(), file.end()};
}

std::size_t beatsOf(const ghostnote::core::Song& song) {
    std::size_t beats = 0;
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        const ghostnote::core::Track& track = song.track(t);
        for (std::size_t s = 0; s < track.staffCount(); ++s) {
            for (std::size_t m = 0; m < track.staff(s).measureCount(); ++m) {
                for (const ghostnote::core::Voice& voice : track.staff(s).measure(m).voices) {
                    beats += voice.beats.size();
                }
            }
        }
    }
    return beats;
}

} // namespace

TEST_CASE("midi: a far event costs beats for the notes, not for the empty measures",
          "[io][midi][security]") {
    // 7 piano channels (two staves each) * 33,000 measures: just under the
    // budget of 500,000 slots.
    constexpr int kChannels = 7;
    constexpr std::uint32_t kMeasures = 33'000;
    static_assert(2 * kChannels * kMeasures < 500'000);
    const auto imported = importMidi(farEventFile(kChannels, kMeasures));
    REQUIRE(imported.has_value());
    const ghostnote::core::Song& song = imported->song;
    CHECK(song.trackCount() == static_cast<std::size_t>(kChannels));
    CHECK(song.measureCount() >= kMeasures);
    // Each channel: a note and the rest of its first measure, then the second
    // note and the rest of its measure: a few beats, whatever lies between.
    CHECK(beatsOf(song) <= static_cast<std::size_t>(kChannels) * 12);
}

TEST_CASE("midi: a far event over the budget on tracks, staves and measures is refused",
          "[io][midi][security]") {
    constexpr int kChannels = 8;
    constexpr std::uint32_t kMeasures = 33'000; // 528,000 slots
    static_assert(2 * kChannels * kMeasures > 500'000);
    const auto imported = importMidi(farEventFile(kChannels, kMeasures));
    REQUIRE_FALSE(imported.has_value());
    CHECK(imported.error().message.contains("tracks * staves * measures"));
    CHECK(imported.error().message.contains(
        std::to_string(detail::kDefaultImportBudget.maxTrackStaffMeasures)));
}

TEST_CASE("midi: a note never released, held across thousands of measures, is refused",
          "[io][midi][security]") {
    // A note-on with no note-off lasts to the end of the track: here 5,000
    // measures, a tied beat in each, from a few bytes.
    std::string body;
    event(body, 0, {0x90, 40, 80});
    event(body, 5'000U * 1920U, {0x91, 60, 80});
    event(body, 480, {0x81, 60, 0});
    event(body, 0, {0xFF, 0x2F, 0x00});
    std::string file = "MThd";
    be(file, 6, 4);
    be(file, 0, 2);
    be(file, 1, 2);
    be(file, 480, 2);
    file += "MTrk";
    be(file, static_cast<std::uint32_t>(body.size()), 4);
    file += body;
    const auto imported = importMidi(std::vector<std::uint8_t>(file.begin(), file.end()));
    REQUIRE_FALSE(imported.has_value());
    CHECK(imported.error().message.contains("measures per note"));
    CHECK(imported.error().message.contains(
        std::to_string(detail::kDefaultImportBudget.maxMeasuresPerNote)));
}
