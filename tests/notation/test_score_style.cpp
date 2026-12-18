// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/notation/pdf.hpp>

#include <catch2/catch_test_macros.hpp>

#include <filesystem>

namespace n = ghostnote::notation;

TEST_CASE("Score style: PDF uses alternate music and chord outlines with per-symbol fallback",
          "[notation][style]") {
    const std::filesystem::path dir = GHOSTNOTE_FONT_DIR;
    const auto base = n::FontOutlines::fromFile(dir / "Bravura.otf");
    const auto baseMetrics = n::EngravingFont::fromMetadataFile(dir / "Bravura.json");
    auto alt = n::FontOutlines::fromFile(dir / "Petaluma.otf");
    const auto metrics = n::EngravingFont::fromMetadataFile(dir / "Petaluma.json");
    const auto chords = n::ChordFont::fromFile(dir / "PetalumaScript.otf");
    REQUIRE(base);
    REQUIRE(baseMetrics);
    REQUIRE(alt);
    REQUIRE(metrics);
    REQUIRE(chords);
    alt->fitTo(*metrics, *baseMetrics);
    CHECK(alt->outline(n::Glyph::FretboardX).empty());
    CHECK(chords->width("Dm7") > 0);
    const n::TextItem centred{.text = "Dm7", .origin = {3, 4}, .role = n::Role::Chord};
    const auto run = n::chordRun(centred, *chords);
    REQUIRE(run);
    CHECK(run->left + chords->width("Dm7") * run->xScale / 2 == centred.origin.x);
    CHECK(chords->width("D♭") == 0);
    std::array<n::DisplayList, 1> pages;
    auto& page = pages.front();
    page.width = 10;
    page.bottom = 12;
    page.glyphs.push_back({.origin = {3, 4}, .glyph = n::Glyph::FretboardX});
    const n::PdfOptions options{
        .style = {n::ScoreFace::Petaluma}, .alternative = &*alt, .chords = &*chords};
    CHECK(n::toPdf(pages, *base) == n::toPdf(pages, *base, options));
    page.glyphs.push_back({.origin = {1, 6}, .glyph = n::Glyph::GClef});
    CHECK(n::toPdf(pages, *base) != n::toPdf(pages, *base, options));
    page.texts.push_back({.text = "Dm7", .origin = {6, 2}, .role = n::Role::Chord});
    const auto jazz = n::toPdf(pages, *base, options);
    CHECK(jazz.find("/C68 Do") != std::string::npos);
    CHECK(jazz.find("(Dm7) Tj") == std::string::npos);
    CHECK_FALSE(n::ScoreStyle::named("missing", "auto"));
    CHECK_FALSE(n::ScoreStyle::named("Petaluma", "unknown"));
}
