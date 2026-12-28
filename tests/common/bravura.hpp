// SPDX-License-Identifier: AGPL-3.0-or-later
// The app's music font, for the tests that lay out a score.
#pragma once

#include <ghostnote/notation/smufl.hpp>

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <utility>

namespace ghostnote::test {

/// Bravura's measurements, read once.
inline const notation::EngravingFont& bravura() {
    static const notation::EngravingFont font = [] {
        auto loaded = notation::EngravingFont::fromMetadataFile(
            std::filesystem::path(GHOSTNOTE_FONT_DIR) / "Bravura.json");
        REQUIRE(loaded.has_value());
        return *std::move(loaded);
    }();
    return font;
}

} // namespace ghostnote::test
