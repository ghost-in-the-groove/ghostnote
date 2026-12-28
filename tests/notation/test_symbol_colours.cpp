// SPDX-License-Identifier: AGPL-3.0-or-later
// The colours a reader gives a guitar's symbols, on paper of any colour, and in
// the SVG and PDF writers (ADR-0476).
#include <ghostnote/notation/display_list.hpp>
#include <ghostnote/notation/font_outlines.hpp>
#include <ghostnote/notation/pdf.hpp>
#include <ghostnote/notation/svg.hpp>
#include <ghostnote/notation/symbol_colours.hpp>
#include <ghostnote/notation/symbol_drawings.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <set>
#include <string>
#include <string_view>

using ghostnote::notation::contrast;
using ghostnote::notation::CurveItem;
using ghostnote::notation::DisplayList;
using ghostnote::notation::FontOutlines;
using ghostnote::notation::kRoleCount;
using ghostnote::notation::kSymbolChoices;
using ghostnote::notation::kSymbolKindNames;
using ghostnote::notation::kSymbolKinds;
using ghostnote::notation::kSymbolPalettes;
using ghostnote::notation::kSymbolToneNames;
using ghostnote::notation::LineItem;
using ghostnote::notation::Role;
using ghostnote::notation::SymbolChoice;
using ghostnote::notation::SymbolColour;
using ghostnote::notation::SymbolColours;
using ghostnote::notation::SymbolKind;
using ghostnote::notation::symbolKind;
using ghostnote::notation::SymbolPalette;
using ghostnote::notation::TextItem;
using ghostnote::notation::toPdf;
using ghostnote::notation::toSvg;

namespace {

constexpr std::uint32_t kWhite = 0xffffff;
constexpr std::uint32_t kDark = 0x1f1d2b;

// A stem, a palm mute's bar and words, and the wave of a vibrato.
DisplayList marks() {
    DisplayList list;
    list.width = 10.0;
    list.bottom = 5.0;
    list.lines.push_back(
        LineItem{.from = {1.0, 0.0}, .to = {1.0, 3.0}, .thickness = 0.12, .role = Role::Stem});
    list.lines.push_back(
        LineItem{.from = {2.0, 1.0}, .to = {5.0, 1.0}, .thickness = 0.3, .role = Role::PalmMute});
    list.texts.push_back(
        TextItem{.text = "P.M.", .origin = {1.0, 1.0}, .size = 1.5, .role = Role::PalmMute});
    CurveItem wave;
    wave.from = {6.0, 2.0};
    wave.control1 = {6.5, 1.0};
    wave.control2 = {7.0, 1.0};
    wave.to = {7.5, 2.0};
    wave.thickness = wave.endThickness = 0.2;
    wave.role = Role::Vibrato;
    list.curves.push_back(wave);
    return list;
}

std::size_t times(std::string_view text, std::string_view piece) {
    std::size_t found = 0;
    for (std::size_t at = text.find(piece); at != std::string_view::npos;
         at = text.find(piece, at + piece.size())) {
        ++found;
    }
    return found;
}

} // namespace

TEST_CASE("Symbol colours: every choice reads back from its text", "[notation][symbols]") {
    CHECK(SymbolColours{}.toString().empty());
    CHECK(SymbolColours::parse("") == SymbolColours{});
    for (const std::string_view symbol : kSymbolKindNames) {
        for (const std::string_view colour :
             {"grey", "blue", "green", "amber", "red", "pink", "#0a1b2c", "#000000"}) {
            SymbolColours colours;
            REQUIRE(colours.choose(symbol, colour));
            CHECK(SymbolColours::parse(colours.toString()) == colours);
            CHECK(colours != SymbolColours{});
            REQUIRE(colours.choose(symbol, "notes"));
            CHECK(colours == SymbolColours{});
        }
    }
    SymbolColours colours;
    REQUIRE(colours.choose("vibrato", "blue"));
    REQUIRE(colours.choose("let-ring", "#A8261D"));
    CHECK(colours.toString() == "vibrato=blue,let-ring=#a8261d");
    for (const std::string_view wrong :
         {"vibrato", "vibrato=", "vibrato=mauve", "loud=blue", "vibrato=#12345", "vibrato=#12345g",
          "vibrato=#1234567", "vibrato=blue;bend=red", "sunset"}) {
        CHECK_FALSE(SymbolColours::parse(wrong).has_value());
    }
    // The symbols with several drawings are among those with a colour.
    for (const SymbolChoice& choice : kSymbolChoices) {
        CHECK(std::ranges::find(kSymbolKindNames, choice.symbol) != kSymbolKindNames.end());
    }
}

TEST_CASE("Symbol colours: the palettes are apart, named and start with the notes",
          "[notation][symbols]") {
    CHECK(kSymbolPalettes.front().colours == SymbolColours{});
    std::set<std::string> seen;
    for (const SymbolPalette& palette : kSymbolPalettes) {
        CHECK(SymbolColours::parse(palette.name) == palette.colours);
        CHECK(SymbolColours::parse(palette.colours.toString()) == palette.colours);
        seen.insert(palette.colours.toString());
    }
    CHECK(seen.size() == kSymbolPalettes.size());
}

TEST_CASE("Symbol colours: on paper, the strokes nobody wrote are faint", "[notation][symbols]") {
    SymbolColours colours;
    CHECK(colours.onPaper(Role::PlayedStroke) == 0x808080U);
    CHECK_FALSE(colours.onPaper(Role::Notehead).has_value());
    CHECK_FALSE(colours.onPaper(Role::Vibrato).has_value());
    REQUIRE(colours.choose("vibrato", "#a8261d"));
    CHECK(colours.onPaper(Role::Vibrato) == 0xa8261dU);
}

TEST_CASE("Symbol colours: the notes and what any music has take none", "[notation][symbols]") {
    std::set<SymbolKind> reached;
    for (std::size_t role = 0; role < kRoleCount; ++role) {
        if (const auto kind = symbolKind(static_cast<Role>(role))) {
            reached.insert(*kind);
        }
    }
    CHECK(reached.size() == kSymbolKinds.size());
    for (const Role role : {Role::Notehead, Role::FretNumber, Role::Stem, Role::Beam, Role::Rest,
                            Role::StaffLine, Role::Chord, Role::Lyric, Role::Dynamic}) {
        CHECK_FALSE(symbolKind(role).has_value());
    }
}

TEST_CASE("Symbol colours: all can be read on light and on dark paper", "[notation][symbols]") {
    CHECK_FALSE(SymbolColour{}.on(kWhite).has_value());
    for (const std::uint32_t paper : {kWhite, kDark, 0xf4ecd8U, 0x000000U}) {
        for (const std::string_view name : kSymbolToneNames) {
            const auto ink = SymbolColour::parse(name)->on(paper);
            CHECK((!ink || contrast(*ink, paper) >= 4.5));
        }
        // One of the reader's own moves only as far as it has to.
        for (const std::string_view own : {"#ffff00", "#202020", "#ffffff", "#000000", "#7f7f7f"}) {
            const auto ink = SymbolColour::parse(own)->on(paper);
            REQUIRE(ink.has_value());
            CHECK(contrast(*ink, paper) >= 4.5);
        }
    }
    CHECK(SymbolColour::parse("#1d5a96")->on(kWhite) == 0x1d5a96U);
    CHECK(SymbolColour::parse("#ffee88")->on(kDark) == 0xffee88U);
}

TEST_CASE("Symbol colours: SVG and PDF draw them, and nothing changes without any",
          "[notation][symbols]") {
    const DisplayList list = marks();
    SymbolColours colours;
    REQUIRE(colours.choose("palm-mute", "blue"));
    REQUIRE(colours.choose("vibrato", "#a8261d"));

    const std::string plain = toSvg(list);
    CHECK(times(plain, "#1d5a96") == 0);
    const std::string svg = toSvg(list, {.colours = colours});
    CHECK(times(svg, R"(class="palmMute" stroke="#1d5a96")") == 1); // the bar
    CHECK(times(svg, R"(class="t palmMute" fill="#1d5a96")") == 1); // the words
    CHECK(times(svg, R"(class="vibrato" stroke="#a8261d" fill="none")") == 1);
    CHECK(times(svg, R"(class="stem" x1)") == 1); // black, as before

    const auto font =
        FontOutlines::fromFile(std::filesystem::path(GHOSTNOTE_FONT_DIR) / "Bravura.otf");
    REQUIRE(font.has_value());
    const std::string black = toPdf({&list, 1}, *font);
    CHECK(times(black, " rg\n") == 0);
    const std::string pdf = toPdf({&list, 1}, *font, {.colours = colours});
    CHECK(times(pdf, "0.1137 0.3529 0.5882 rg") == 2); // the bar, then the words
    CHECK(times(pdf, " RG\n") == 3);
}
