// SPDX-License-Identifier: AGPL-3.0-or-later
// Painting benchmarks: hidden from CTest, run by `python scripts/ghostnote.py bench`.
#include <ghostnote/notation/page_layout.hpp>
#include <ghostnote/notation/smufl.hpp>
#include <ghostnote/notation/staff_layout.hpp>

#include "../bench/bench_songs.hpp"
#include "page_bands.hpp"
#include "score_painter.hpp"
#include <QString>
#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <utility>

TEST_CASE("Painting benchmarks", "[!benchmark][app][.]") {
    const std::filesystem::path fonts = GHOSTNOTE_FONT_DIR;
    auto metrics = ghostnote::notation::EngravingFont::fromMetadataFile(fonts / "Bravura.json");
    REQUIRE(metrics.has_value());
    const ghostnote::app::ScorePainter painter(ghostnote::app::ScoreFonts::fromDirectory(
        QString::fromStdU16String(fonts.generic_u16string())));
    const auto song = ghostnote::bench::largeSong();

    const std::array<std::size_t, 1> track{0};
    const auto both =
        ghostnote::notation::selectTracks(song, track, ghostnote::notation::TrackView::Both);
    const auto pages = ghostnote::notation::layoutPages(
        song, both, *metrics, ghostnote::notation::pageOptions(ghostnote::notation::kA4));
    const auto& page = pages.at(1);
    std::printf("a page of notation and tablature: %zu glyphs, %zu lines, %zu texts\n",
                page.glyphs.size(), page.lines.size(), page.texts.size());

    // 100 % on a 96 dpi screen is 6.6 pixels per staff space.
    BENCHMARK("paint an A4 page of notation and tablature at 100 %") {
        return painter.render(page, 6.6);
    };
    BENCHMARK("paint the same page in Petaluma at 100 %") {
        return painter.render(page, 6.6, 1.0, {}, {ghostnote::notation::ScoreFace::Petaluma});
    };
    BENCHMARK("the same on a high-density screen (2 device pixels per pixel)") {
        return painter.render(page, 6.6, 2.0);
    };
    BENCHMARK("the same at 200 % on a high-density screen") {
        return painter.render(page, 13.2, 2.0);
    };
    const std::atomic<std::uint64_t> staleTicket{2};
    BENCHMARK("the same at 200 % on a high-density screen when superseded before start") {
        return painter.render(page, 13.2, 2.0, {}, {}, staleTicket, 1);
    };

    // The page in bands (ADR-0248): what an edit in one system paints, and
    // what cutting the page costs the interface thread once it is laid out.
    const auto bands = ghostnote::app::pageBands(page, *metrics);
    REQUIRE(bands.size() > 2);
    const ghostnote::app::PageBand& band = bands[bands.size() / 2];
    std::printf("in %zu bands, the middle one %.1f of the page's %.1f staff spaces\n", bands.size(),
                band.bottom - band.top, page.bottom - page.top);
    BENCHMARK("paint the band of one system of it at 200 % on a high-density screen") {
        return painter.render(*band.list, 13.2, 2.0);
    };
    BENCHMARK("cut the page into its bands") {
        return ghostnote::app::pageBands(page, *metrics);
    };

    std::vector<std::size_t> all;
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        all.push_back(t);
    }
    const auto score =
        ghostnote::notation::selectTracks(song, all, ghostnote::notation::TrackView::Both);
    const auto scorePages = ghostnote::notation::layoutPages(
        song, score, *metrics, ghostnote::notation::pageOptions(ghostnote::notation::kA4));
    const auto& full = scorePages.at(1);
    std::printf("a page of all 20 staves: %zu glyphs, %zu lines, %zu texts\n", full.glyphs.size(),
                full.lines.size(), full.texts.size());
    BENCHMARK("paint an A4 page of the 20-staff score at 100 %, high density") {
        return painter.render(full, 6.6, 2.0);
    };

    // What a page left as it was by a relayout costs instead of a paint.
    const auto pagesAgain = ghostnote::notation::layoutPages(
        song, both, *metrics, ghostnote::notation::pageOptions(ghostnote::notation::kA4));
    const auto scoreAgain = ghostnote::notation::layoutPages(
        song, score, *metrics, ghostnote::notation::pageOptions(ghostnote::notation::kA4));
    REQUIRE(pagesAgain.at(1) == page);
    BENCHMARK("compare the page of notation and tablature with the same page laid out again") {
        return pagesAgain.at(1) == page;
    };
    BENCHMARK("compare the page of all 20 staves with the same page laid out again") {
        return scoreAgain.at(1) == full;
    };
}
