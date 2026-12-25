// SPDX-License-Identifier: AGPL-3.0-or-later
// Bounded chord-shape search handler for `ghostnote-cli chord --search`.
#pragma once

#include <ghostnote/core/chord_search.hpp>

#include <cstddef>
#include <optional>
#include <string>

namespace ghostnote::cli {

struct ChordSearchCliOptions {
    std::string chordName;
    bool hasChordName = false;
    std::string tuning;
    std::optional<int> capo;
    std::string songFile;
    std::size_t track = 1;
    std::size_t staff = 1;
    std::size_t measure = 1;
    std::optional<std::size_t> beat;
    std::size_t voice = 1;
    int maxFret = 24;
    std::string preset = "intermediate";
    std::optional<int> minFret;
    std::optional<int> searchMaxFret;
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

[[nodiscard]] int runChordSearch(bool json, const ChordSearchCliOptions& options);

} // namespace ghostnote::cli
