// SPDX-License-Identifier: AGPL-3.0-or-later
// The options of `ghostnote-cli chord`, and its bounded chord-shape search.
#pragma once

#include <ghostnote/core/chord_search.hpp>
#include <ghostnote/core/song.hpp>

#include <cstddef>
#include <expected>
#include <optional>
#include <string>
#include <vector>

namespace ghostnote::cli {

/// The options of `ghostnote-cli chord`.
struct ChordOptions {
    std::string name;
    bool hasName = false;
    bool vocabulary = false;
    bool identify = false;
    std::string libraryFile;
    std::vector<std::string> notes;
    std::string shape;
    std::string tuning;
    std::optional<int> capo;
    std::vector<std::string> keys;
    std::string songFile;
    std::size_t track = 1;
    std::size_t staff = 1;
    std::size_t measure = 1;
    std::optional<std::size_t> toMeasure;
    std::optional<std::size_t> beat;
    std::size_t voice = 1;
    bool combineVoices = false;
    int maxFret = 24;
    bool search = false;
    std::string preset = "intermediate";
    std::optional<int> minFret;
    std::optional<int> maxSpan;
    std::optional<int> maxFingers;
    std::size_t pageOffset = 0;
    std::size_t pageSize = 24;
    std::size_t maxNodes = 250'000;
    std::size_t maxCandidates = core::ChordSearchBounds{}.maxRetainedCandidates;
    std::string rankPreference;
    std::string prevShape;
    std::string nextShape;
};

/// The song of --song, with the track, staff and measure asked for in it; the
/// exit code when there is no such file or place, which it has said.
[[nodiscard]] std::expected<core::Song, int> openChordSong(const ChordOptions& options);

[[nodiscard]] int runChordSearch(bool json, const ChordOptions& options);

} // namespace ghostnote::cli
