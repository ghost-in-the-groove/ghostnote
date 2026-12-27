// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/document.hpp>
#include <ghostnote/core/layout_settings.hpp>
#include <ghostnote/core/song.hpp>

#include <catch2/catch_test_macros.hpp>

#include <limits>
#include <stdexcept>
#include <string>

using ghostnote::core::changeLayoutSettings;
using ghostnote::core::checkLayoutSettings;
using ghostnote::core::Document;
using ghostnote::core::LayoutSettings;
using ghostnote::core::Song;

TEST_CASE("A song's layout settings start as the layout's defaults", "[core][layout_settings]") {
    const Song song;
    const LayoutSettings& settings = song.layoutSettings();
    CHECK(settings == LayoutSettings{});
    CHECK(settings.paperWidth == 210.0);
    CHECK(settings.paperHeight == 297.0);
    CHECK(settings.staffSpace == 1.75);
    CHECK(settings.margin == 15.0);
    CHECK_FALSE(settings.density); // left to the reader (ADR-0505)
    CHECK(settings.lastSystemFill == 0.6);
    CHECK_NOTHROW(checkLayoutSettings(settings));
}

TEST_CASE("Layout settings are changed as one undo step that does not change the sound",
          "[core][layout_settings]") {
    Document doc{Song{}};
    const LayoutSettings looser{.staffSpace = 2.0, .density = 120};
    CHECK_FALSE(changeLayoutSettings(doc.song(), LayoutSettings{}));
    doc.execute(changeLayoutSettings(doc.song(), looser));
    CHECK(doc.song().layoutSettings() == looser);
    CHECK(doc.undoName() == "Change layout settings");
    CHECK(doc.lastChanges().notation);
    CHECK_FALSE(doc.lastChanges().sound);
    CHECK_FALSE(changeLayoutSettings(doc.song(), looser));
    doc.undo();
    CHECK(doc.song().layoutSettings() == LayoutSettings{});
    doc.redo();
    CHECK(doc.song().layoutSettings() == looser);
}

TEST_CASE("Layout settings outside their ranges are rejected, naming the setting",
          "[core][layout_settings]") {
    const auto rejected = [](LayoutSettings settings) {
        try {
            checkLayoutSettings(settings);
        } catch (const std::invalid_argument& error) {
            return std::string(error.what());
        }
        return std::string();
    };
    constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();
    CHECK(rejected({.paperWidth = 20.0}).find("paper width") != std::string::npos);
    CHECK(rejected({.paperHeight = kNaN}).find("paper height") != std::string::npos);
    CHECK(rejected({.staffSpace = 0.1}).find("staff space") != std::string::npos);
    CHECK(rejected({.margin = 71.0}).find("margin") != std::string::npos); // over a third
    CHECK(rejected({.margin = -1.0}).find("margin") != std::string::npos);
    CHECK(rejected({.density = 60}).find("density") != std::string::npos);
    CHECK(rejected({.density = 151}).find("density") != std::string::npos);
    CHECK(rejected({.staffDistance = 25.0}).find("staff distance") != std::string::npos);
    CHECK(rejected({.staffInkGap = -0.5}).find("staff ink gap") != std::string::npos);
    CHECK(rejected({.systemDistance = kNaN}).find("system distance") != std::string::npos);
    CHECK(rejected({.systemInkGap = 21.0}).find("system ink gap") != std::string::npos);
    CHECK(rejected({.lastSystemFill = 1.5}).find("last system") != std::string::npos);
    CHECK(rejected({.paperWidth = 100.0, .margin = 30.0}).empty());

    Song song;
    CHECK_THROWS_AS(song.setLayoutSettings({.density = 10}), std::invalid_argument);
    CHECK(song.layoutSettings() == LayoutSettings{});
    CHECK_THROWS_AS(changeLayoutSettings(song, {.margin = 200.0}), std::invalid_argument);
}
