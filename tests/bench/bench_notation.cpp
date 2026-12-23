// SPDX-License-Identifier: AGPL-3.0-or-later
// Benchmarks for ghostnote_notation: laying out staves and writing them as SVG.
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/entry.hpp>
#include <ghostnote/core/measure_layout.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/validation.hpp>
#include <ghostnote/io/compression.hpp>
#include <ghostnote/notation/caret.hpp>
#include <ghostnote/notation/font_outlines.hpp>
#include <ghostnote/notation/layout_issues.hpp>
#include <ghostnote/notation/page_layout.hpp>
#include <ghostnote/notation/pdf.hpp>
#include <ghostnote/notation/smufl.hpp>
#include <ghostnote/notation/staff_layout.hpp>
#include <ghostnote/notation/staff_size.hpp>
#include <ghostnote/notation/svg.hpp>

#include "bench_songs.hpp"
#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <numeric>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using ghostnote::notation::EngravingFont;
using ghostnote::notation::layoutPages;
using ghostnote::notation::layoutStaff;
using ghostnote::notation::layoutSystem;
using ghostnote::notation::StaffSelection;
using ghostnote::notation::StaffView;

namespace {

const EngravingFont& bravura() {
    static const EngravingFont font = [] {
        auto loaded = EngravingFont::fromMetadataFile(std::filesystem::path(GHOSTNOTE_FONT_DIR) /
                                                      "Bravura.json");
        REQUIRE(loaded.has_value());
        return *std::move(loaded);
    }();
    return font;
}

// The bytes display lists hold: their vectors by capacity, with what their
// items hold (onsets, text beyond the small-string buffer, polygon points).
std::size_t geometryBytes(const std::vector<ghostnote::notation::DisplayList>& pages) {
    return ghostnote::notation::heldBytes(std::span(pages));
}

} // namespace

TEST_CASE("Voice gap bars", "[benchmark][notation][gap-bars]") {
    auto song = ghostnote::bench::largeSong(1);
    auto& staff = song.track(0).staff(0);
    for (std::size_t m = 0; m < song.measureCount(); ++m) {
        auto& voices = staff.measure(m).voices;
        voices[0].beats.resize(4);
        for (std::size_t v = 1; v < voices.size(); ++v) {
            voices[v].beats = voices[0].beats;
            for (auto& beat : voices[v].beats) {
                beat.notes = {staff.frettedNote(static_cast<int>(v), 1)};
            }
        }
    }
    const auto& font = bravura();
    const std::array<StaffSelection, 2> both{StaffSelection{.view = StaffView::Standard},
                                             StaffSelection{.view = StaffView::Tablature}};
    const std::array<std::size_t, 1> tracks{0};
    const auto issues = ghostnote::core::voiceLengthIssues(song, tracks);
    const auto pages = layoutPages(song, both, font);
    const auto& page = pages.front();
    const auto count = ghostnote::notation::gapMarks(page, song, issues, font).size();
    std::printf("%zu short voices on the first page of 500 measures\n", count);
    REQUIRE(count == 4 * page.measures.size());
    BENCHMARK("place four gap bars per measure over notation and tablature on one page") {
        return ghostnote::notation::gapMarks(page, song, issues, font);
    };
}

TEST_CASE("Notation benchmarks", "[benchmark][notation]") {
    const auto song = ghostnote::bench::largeSong();
    const EngravingFont& font = bravura();
    const auto list = layoutStaff(song, 0, 0, font);
    std::printf("one staff of the large song: %zu glyphs, %zu lines, %zu beams, %.0f staff "
                "spaces wide\n",
                list.glyphs.size(), list.lines.size(), list.beams.size(), list.width);

    BENCHMARK("load the Bravura metadata") {
        return EngravingFont::fromMetadataFile(std::filesystem::path(GHOSTNOTE_FONT_DIR) /
                                               "Bravura.json");
    };
    BENCHMARK("lay out one 500-measure staff (4000 two-note chords)") {
        return layoutStaff(song, 0, 0, font);
    };
    BENCHMARK("lay out 8 measures of that staff (a screenful)") {
        return layoutStaff(song, 0, 0, font, {.firstMeasure = 100, .measureCount = 8});
    };
    BENCHMARK("lay out all 20 staves of the large song") {
        std::size_t items = 0;
        for (std::size_t t = 0; t < song.trackCount(); ++t) {
            items += layoutStaff(song, t, 0, font).glyphs.size();
        }
        return items;
    };
    BENCHMARK("write the 500-measure staff as SVG") {
        return ghostnote::notation::toSvg(list);
    };

    const std::array<StaffSelection, 2> both{StaffSelection{.view = StaffView::Standard},
                                             StaffSelection{.view = StaffView::Tablature}};
    const auto system = layoutSystem(song, both, font);
    std::printf("notation and tablature of one track: %zu glyphs, %zu lines, %zu texts\n",
                system.glyphs.size(), system.lines.size(), system.texts.size());
    BENCHMARK("lay out the tablature of one 500-measure staff") {
        const StaffSelection tab{.view = StaffView::Tablature};
        return layoutSystem(song, std::span(&tab, 1), font);
    };
    BENCHMARK("lay out notation and tablature of one 500-measure staff") {
        return layoutSystem(song, both, font);
    };
    BENCHMARK("lay out notation and tablature of 8 measures") {
        return layoutSystem(song, both, font, {.firstMeasure = 100, .measureCount = 8});
    };
    BENCHMARK("write notation and tablature of the staff as SVG") {
        return ghostnote::notation::toSvg(system);
    };

    // Pages (ADR-0014): line breaking and justification on top of the layout.
    ghostnote::notation::PageLayoutOptions pages;
    const auto paged = layoutPages(song, both, font, pages);
    std::size_t systems = 0;
    for (const auto& page : paged) {
        systems += page.systems.size();
    }
    std::printf("notation and tablature on A4: %zu systems on %zu pages, %.1f MB of geometry\n",
                systems, paged.size(), static_cast<double>(geometryBytes(paged)) / 1e6);
    BENCHMARK("lay out notation and tablature of one track on A4 pages") {
        return layoutPages(song, both, font, pages);
    };
    pages.threads = 1;
    BENCHMARK("the same on one thread") {
        return layoutPages(song, both, font, pages);
    };

    // Two voices on one staff (ADR-0151): a second voice a whole step under the
    // first on every beat, so that every column moves a chord aside.
    const StaffSelection standard{.view = StaffView::Standard};
    ghostnote::core::Song voices = song;
    for (std::size_t m = 0; m < voices.measureCount(); ++m) {
        auto& measure = voices.track(0).staff(0).measure(m);
        measure.voices[1].beats = measure.voices[0].beats;
        for (auto& beat : measure.voices[1].beats) {
            for (auto& note : beat.notes) {
                note.pitch = ghostnote::core::Pitch::fromMidi(note.pitch.midiNumber() - 2);
                note.position.reset();
            }
        }
    }
    BENCHMARK("lay out the notation of one track on A4 pages, on one thread") {
        return layoutPages(song, std::span(&standard, 1), font, pages);
    };
    BENCHMARK("the same with a second voice a step under the first") {
        return layoutPages(voices, std::span(&standard, 1), font, pages);
    };

    // Sound changes (ADR-0208): one at the start of every measure, each named
    // above the staff, is the worst case for finding a measure's changes.
    ghostnote::core::Song sounds = song;
    {
        std::vector<ghostnote::core::MixChange> changes;
        changes.reserve(sounds.measureCount());
        for (std::size_t m = 0; m < sounds.measureCount(); ++m) {
            changes.push_back({.measure = m,
                               .parameter = ghostnote::core::MixParameter::Program,
                               .value = static_cast<double>(24 + (m % 8))});
        }
        sounds.setMixChanges(0, std::move(changes));
    }
    BENCHMARK("the same, a sound change in every measure") {
        return layoutPages(sounds, std::span(&standard, 1), font, pages);
    };

    // Tempo context: a tempo change at the start of every measure, every other
    // one gradual, is the worst case for looking up the tempo in force before a
    // system and the end of each ramp.
    ghostnote::core::Song changing = song;
    for (std::size_t m = 0; m < changing.measureCount(); ++m) {
        changing.measureHeader(m).tempoChanges.push_back(
            {.tempo = ghostnote::core::Tempo(100.0 + static_cast<double>(m % 40)),
             .gradual = m % 2 == 0});
    }
    pages.threads = 0;
    BENCHMARK("the same, a tempo change in every measure") {
        return layoutPages(changing, both, font, pages);
    };

    // Keyboard entry (ADR-0032): the app looks for the caret on every page
    // after each move; the last measure is the worst case. Then a click.
    const ghostnote::core::Caret last{.measure = song.measureCount() - 1, .string = 3};
    BENCHMARK("find the caret on the pages of one track (last measure)") {
        for (const auto& page : paged) {
            if (auto box = ghostnote::notation::caretBox(page, song, last, font)) {
                return box;
            }
        }
        return std::optional<ghostnote::notation::Rect>{};
    };
    const auto& lastPage = paged.back();
    const auto box = ghostnote::notation::caretBox(lastPage, song, last, font);
    REQUIRE(box.has_value());
    const ghostnote::notation::Point centre{box->x + box->width / 2, box->y + box->height / 2};
    BENCHMARK("pick the caret a click on a page points at") {
        return ghostnote::notation::caretAt(lastPage, song, centre, ghostnote::core::Caret{}, font);
    };
    std::vector<StaffSelection> score;
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        score.push_back({.track = t});
    }
    {
        const auto all = layoutPages(song, score, font, pages);
        std::printf("all 20 staves on A4: %zu pages, %.1f MB of geometry\n", all.size(),
                    static_cast<double>(geometryBytes(all)) / 1e6);
        // Layout issues (ADR-0150): a sweep over every page; divide by the
        // pages for the cost of one.
        std::printf("layout issues of those pages: %zu\n",
                    ghostnote::notation::layoutIssues(all, font, pages).size());
        BENCHMARK("find the layout issues of all 20 staves on A4 pages") {
            return ghostnote::notation::layoutIssues(all, font, pages);
        };
        // The same pages full of strokes, which are looked at point by point:
        // every beat palm muted or left to ring, slurred, slid or shaken.
        ghostnote::core::Song stroked = song;
        for (std::size_t t = 0; t < stroked.trackCount(); ++t) {
            for (std::size_t m = 0; m < stroked.measureCount(); ++m) {
                auto& beats = stroked.track(t).staff(0).measure(m).voices[0].beats;
                for (std::size_t b = 0; b < beats.size(); ++b) {
                    beats[b].effects.slur = b % 4 != 3;
                    for (auto& note : beats[b].notes) {
                        note.effects.palmMute = b < 4;
                        note.effects.letRing = b >= 4;
                        note.effects.legatoFromPrevious = b % 4 == 1;
                        if (b % 4 == 2) {
                            note.effects.slideOut = ghostnote::core::SlideOut::Shift;
                        } else if (b % 4 == 3) {
                            note.effects.vibrato = ghostnote::core::Vibrato::Wide;
                        }
                    }
                }
            }
        }
        const auto strokes = layoutPages(stroked, score, font, pages);
        std::printf("the same with strokes on every beat: %zu pages, %zu issues\n", strokes.size(),
                    ghostnote::notation::layoutIssues(strokes, font, pages).size());
        BENCHMARK("find the layout issues of all 20 staves with strokes on every beat") {
            return ghostnote::notation::layoutIssues(strokes, font, pages);
        };

        // What the app pays to keep the issues of the pages an edit left as
        // they were: each page compared with itself laid out again, equal to
        // the last item.
        const auto again = layoutPages(song, score, font, pages);
        BENCHMARK("tell which of all 20 staves' A4 pages a layout left as they were") {
            std::size_t same = 0;
            for (std::size_t p = 0; p < all.size() && p < again.size(); ++p) {
                if (all[p] == again[p]) {
                    ++same;
                }
            }
            return same;
        };

        // The gaps of short voices (ADR-0021), which the app marks over each
        // page it shows after a layout: the worst case, every voice of every
        // track a beat short, so that each of a page's measures has one per
        // staff and the issues of the whole song are passed over.
        ghostnote::core::Song gappy = song;
        for (std::size_t t = 0; t < gappy.trackCount(); ++t) {
            for (std::size_t m = 0; m < gappy.measureCount(); ++m) {
                auto& beats = gappy.track(t).staff(0).measure(m).voices[0].beats;
                if (beats.size() > 1) {
                    beats.pop_back();
                }
            }
        }
        std::vector<std::size_t> tracks(gappy.trackCount());
        for (std::size_t t = 0; t < tracks.size(); ++t) {
            tracks[t] = t;
        }
        const auto issues = ghostnote::core::voiceLengthIssues(gappy, tracks);
        const auto gappyPages = layoutPages(gappy, score, font, pages);
        std::printf("short voices of all 20 staves: %zu, on the first A4 page: %zu\n",
                    issues.size(),
                    ghostnote::notation::gapMarks(gappyPages.front(), gappy, issues, font).size());
        BENCHMARK("mark the gaps of a page of all 20 staves, every voice short") {
            return ghostnote::notation::gapMarks(gappyPages.front(), gappy, issues, font);
        };
    }
    pages.threads = 0;
    BENCHMARK("lay out all 20 staves of the large song on A4 pages") {
        return layoutPages(song, score, font, pages);
    };
    pages.threads = 1;
    BENCHMARK("the same on one thread ") {
        return layoutPages(song, score, font, pages);
    };

    // Incremental relayout (ADR-0052): each call lays out the other of two
    // versions of the song a note apart (measure 250 of the first track), as
    // the app does after an edit and its undo.
    pages.threads = 0;
    auto before = std::make_shared<const ghostnote::core::Song>(song);
    ghostnote::core::Song changed = song;
    auto& note = changed.track(0).staff(0).measure(250).voices[0].beats[0].notes.front();
    note.pitch = ghostnote::core::Pitch::fromMidi(note.pitch.midiNumber() + 1);
    auto after = std::make_shared<const ghostnote::core::Song>(std::move(changed));
    const auto relayout = [&](std::span<const StaffSelection> staves, const char* what) {
        ghostnote::notation::PageLayoutCache cache;
        bool flip = false;
        (void)cache.layout(before, staves, font, pages);
        BENCHMARK(what) {
            flip = !flip;
            return cache.layout(flip ? after : before, staves, font, pages);
        };
        const auto reuse = cache.lastReuse();
        std::printf("%s: %zu of %zu measures measured, %zu of %zu systems laid out (%zu more "
                    "moved), %zu of %zu pages handed back as they were\n",
                    what, reuse.measured, reuse.measures, reuse.laidOut, reuse.systems, reuse.moved,
                    reuse.kept, reuse.pages);
    };
    relayout(both, "lay out one track on A4 pages again after an edit");
    relayout(score, "lay out all 20 staves on A4 pages again after an edit");

    // The app's layout issues after an edit (ADR-0150) keep those of the pages
    // the layout left as they were: handed back as the same pages (ADR-0244),
    // told apart by address, and a page laid out again compared item by item.
    {
        ghostnote::notation::PageLayoutCache cache;
        const auto shown = cache.layout(before, score, font, pages);
        const auto edited = cache.layout(after, score, font, pages);
        BENCHMARK("tell which of all 20 staves' A4 pages an edit left as they were") {
            std::size_t same = 0;
            for (std::size_t p = 0; p < shown.size() && p < edited.size(); ++p) {
                if (shown[p] == edited[p] || *shown[p] == *edited[p]) {
                    ++same;
                }
            }
            return same;
        };
    }

    // Layout settings (ADR-0153): each call lays out with the other of two
    // densities, which starts the cache again, as a change of settings does.
    ghostnote::notation::PageLayoutOptions looser = pages;
    looser.density = 1.2;
    const auto resettle = [&](std::span<const StaffSelection> staves, const char* what) {
        ghostnote::notation::PageLayoutCache cache;
        bool flip = false;
        (void)cache.layout(before, staves, font, pages);
        BENCHMARK(what) {
            flip = !flip;
            return cache.layout(before, staves, font, flip ? looser : pages);
        };
    };
    resettle(both, "lay out one track on A4 pages again after a change of layout settings");
    resettle(score, "lay out all 20 staves on A4 pages again after a change of layout settings");

    // Page geometry (width, margins, staff size): keeps measured widths while
    // laying out systems and pages again.
    ghostnote::notation::PageLayoutOptions wider = pages;
    wider.width = 140.0;
    const auto rewidth = [&](std::span<const StaffSelection> staves, const char* what) {
        ghostnote::notation::PageLayoutCache cache;
        bool flip = false;
        (void)cache.layout(before, staves, font, pages);
        BENCHMARK(what) {
            flip = !flip;
            return cache.layout(before, staves, font, flip ? wider : pages);
        };
        const auto reuse = cache.lastReuse();
        std::printf("%s: %zu of %zu measures measured, %zu of %zu systems laid out\n", what,
                    reuse.measured, reuse.measures, reuse.laidOut, reuse.systems);
    };
    rewidth(both, "lay out one track on A4 pages again at another page width");
    rewidth(score, "lay out all 20 staves on A4 pages again at another page width");

    // Room (ADR-0152): the song with room before every beat laid out whole,
    // then again after the room of one beat (measure 250 of the first track)
    // changes, as after an edit.
    const ghostnote::core::Song roomy = ghostnote::bench::withRoomEverywhere(song);
    BENCHMARK("lay out notation and tablature of one track on A4 pages, room before every beat") {
        return layoutPages(roomy, both, font, pages);
    };
    BENCHMARK("lay out all 20 staves on A4 pages, room before every beat") {
        return layoutPages(roomy, score, font, pages);
    };
    ghostnote::core::Song moved = song;
    moved.track(0).staff(0).measure(250).voices[0].beats[3].room = 6;
    after = std::make_shared<const ghostnote::core::Song>(std::move(moved));
    relayout(both, "lay out one track on A4 pages again after a change of room");
    relayout(score, "lay out all 20 staves on A4 pages again after a change of room");

    // A step of a grip's drag (ADR-0152), as the app shows it before the
    // grip is let go: a copy of the song, which shares every measure but the
    // one the command replaces, a quarter staff space more room before one
    // column of measure 250, and the copy laid out by the cache that laid out
    // the step before.
    {
        ghostnote::notation::PageLayoutCache cache;
        (void)cache.layout(before, both, font, pages);
        const ghostnote::core::Caret caret{.measure = 250, .beat = 3};
        const std::array tracks{std::size_t{0}};
        int quarters = 0;
        BENCHMARK("show a step of a drag of a grip on one track's A4 pages") {
            quarters = quarters % 40 + 1; // never the room it has, 0
            auto copy = std::make_shared<ghostnote::core::Song>(song);
            ghostnote::core::setColumnRoom(song, caret, tracks, quarters).command->apply(*copy);
            return cache.layout(std::move(copy), both, font, pages);
        };
    }

    // Stored breaks (ADR-0152) in the first track's measure layouts, which
    // its staves read when shown alone: a system break every 10 measures
    // splits the line breaking; a keep on every measure is the most the line
    // breaker weighs.
    const auto everyMeasure = [&](auto kindAt) {
        ghostnote::core::Song broken = song;
        std::vector<ghostnote::core::MeasureLayout> layouts(song.measureCount());
        for (std::size_t m = 0; m < layouts.size(); ++m) {
            layouts[m].breakBefore = kindAt(m);
        }
        broken.setMeasureLayouts(ghostnote::core::LayoutScope::ofTrack(0),
                                 ghostnote::core::MeasureLayouts(std::move(layouts)));
        return broken;
    };
    const ghostnote::core::Song tenths = everyMeasure([](std::size_t m) {
        return m % 10 == 0 ? ghostnote::core::Break::System : ghostnote::core::Break::Auto;
    });
    const ghostnote::core::Song kept =
        everyMeasure([](std::size_t) { return ghostnote::core::Break::Keep; });
    BENCHMARK("lay out one track on A4 pages, a system break every 10 measures") {
        return layoutPages(tenths, both, font, pages);
    };
    BENCHMARK("lay out one track on A4 pages, every measure kept with the one before") {
        return layoutPages(kept, both, font, pages);
    };
    after = std::make_shared<const ghostnote::core::Song>(tenths);
    relayout(both, "lay out one track on A4 pages again after a change of breaks");

    // A measure's spacing (ADR-0152) in the first track's measure layouts:
    // every measure spaced otherwise laid out whole, then again after the
    // spacing of one measure (measure 250) changes, as after an edit.
    ghostnote::core::Song spaced = song;
    std::vector<ghostnote::core::MeasureLayout> spacings(song.measureCount());
    for (std::size_t m = 0; m < spacings.size(); ++m) {
        spacings[m].spacing = m % 2 == 0 ? 120 : 90;
    }
    spaced.setMeasureLayouts(ghostnote::core::LayoutScope::ofTrack(0),
                             ghostnote::core::MeasureLayouts(std::move(spacings)));
    BENCHMARK("lay out one track on A4 pages, every measure spaced otherwise") {
        return layoutPages(spaced, both, font, pages);
    };
    ghostnote::core::Song respaced = song;
    const std::pair<std::size_t, std::uint8_t> looserOne{250, 150};
    ghostnote::core::changeMeasureSpacing(song, ghostnote::core::LayoutScope::ofTrack(0),
                                          std::span(&looserOne, 1))
        ->apply(respaced);
    after = std::make_shared<const ghostnote::core::Song>(std::move(respaced));
    relayout(both, "lay out one track on A4 pages again after a change of spacing");

    // Locking the breaks of every system reads the system boxes of pages
    // already laid out and makes one command; it lays nothing out itself.
    const auto shown = layoutPages(song, both, font, pages);
    BENCHMARK("lock the breaks of every measure of one track's A4 pages") {
        return ghostnote::core::changeBreaks(
            song, ghostnote::core::LayoutScope::ofTrack(0),
            ghostnote::notation::lockedBreaks(shown, 0, song.measureCount()), "Lock system breaks");
    };
}

namespace {

// One view of the large song laid out as the app lays it out (ADR-0243):
// through a view layout, on pages of the song's layout settings or in strips.
struct LaidOutView {
    ghostnote::notation::ViewLayout layout;
    ghostnote::notation::SharedPages pages;

    LaidOutView(const std::shared_ptr<const ghostnote::core::Song>& song,
                std::span<const StaffSelection> staves, bool continuous)
        : pages(layout
                    .layout(song, staves, bravura(), song->layoutSettings(),
                            {.flow = continuous ? ghostnote::notation::Flow::Strips
                                                : ghostnote::notation::Flow::Pages})
                    .pages) {}
};

} // namespace

// Not a timing: the bytes the app's layout worker keeps for each view of the
// large song (ADR-0175, ADR-0242): what its view layout keeps for the next
// edit, the pages it gave among it (ADR-0244), and the strips cut from its one
// page besides, vectors by capacity (notation::heldBytes), for the six views
// of one track, of every track, and of one track of a song three times as
// long (python scripts/ghostnote.py bench -- "[memory]").
TEST_CASE("layout memory footprint", "[benchmark][notation][memory]") {
    using ghostnote::notation::TrackView;
    const auto song = std::make_shared<const ghostnote::core::Song>(ghostnote::bench::largeSong());
    std::vector<std::size_t> every(song->trackCount());
    for (std::size_t t = 0; t < every.size(); ++t) {
        every[t] = t;
    }
    const std::array<std::size_t, 1> first{0};
    // Notation, tablature and both, on pages and continuous; the sum.
    const auto sixViews = [](const char* name,
                             const std::shared_ptr<const ghostnote::core::Song>& of,
                             std::span<const std::size_t> tracks) {
        std::size_t all = 0;
        for (const bool continuous : {false, true}) {
            for (const auto& [view, what] : {std::pair{TrackView::Standard, "notation"},
                                             std::pair{TrackView::Tablature, "tablature"},
                                             std::pair{TrackView::Both, "both"}}) {
                const auto staves = ghostnote::notation::selectTracks(*of, tracks, view);
                const LaidOutView laidOut(of, staves, continuous);
                const std::size_t kept = laidOut.layout.heldBytes();
                const std::size_t held = laidOut.layout.heldBytes(laidOut.pages);
                std::printf("%s, %s%s: %zu %s, kept for the next edit %.1f MB, besides %.1f MB: "
                            "%.1f MB\n",
                            name, what, continuous ? ", continuous" : "", laidOut.pages.size(),
                            continuous ? "strips" : "pages", static_cast<double>(kept) / 1e6,
                            static_cast<double>(held - kept) / 1e6,
                            static_cast<double>(held) / 1e6);
                all += held;
            }
        }
        std::printf("the six views of %s: %.1f MB\n", name, static_cast<double>(all) / 1e6);
    };
    sixViews("one track", song, first);
    sixViews("every track", song, every);
    sixViews("one track of 1500 measures",
             std::make_shared<const ghostnote::core::Song>(ghostnote::bench::largeSong(1, 1500)),
             first);

    // What counting them costs the layout worker after each layout: the
    // largest view, every track as notation and tablature on pages.
    const auto staves = ghostnote::notation::selectTracks(*song, every, TrackView::Both);
    const LaidOutView score(song, staves, false);
    BENCHMARK("count the bytes the view of every track holds, systems and pages") {
        return score.layout.heldBytes(score.pages);
    };
}

// A view laid out again after an edit (ADR-0052), as the app's layout worker
// lays it out: through a view layout, on pages and in strips, one track and
// every track as notation and tablature. Each call lays out the other of two
// versions of the large song: a note of measure 250 of the first track a
// semitone up, which leaves every system as high as it was, or two octaves
// up, which makes its system taller and moves those under it
// (python scripts/ghostnote.py bench -- "[relayout]").
TEST_CASE("view relayout benchmarks", "[benchmark][notation][relayout]") {
    using ghostnote::notation::Flow;
    using ghostnote::notation::TrackView;
    const auto song = std::make_shared<const ghostnote::core::Song>(ghostnote::bench::largeSong());
    const auto raised = [&song](int semitones) {
        ghostnote::core::Song changed = *song;
        auto& note = changed.track(0).staff(0).measure(250).voices[0].beats[0].notes.front();
        note.pitch = ghostnote::core::Pitch::fromMidi(note.pitch.midiNumber() + semitones);
        return std::make_shared<const ghostnote::core::Song>(std::move(changed));
    };
    const auto semitone = raised(1);
    const auto octaves = raised(24);
    std::vector<std::size_t> every(song->trackCount());
    std::iota(every.begin(), every.end(), std::size_t{0});
    const std::array<std::size_t, 1> first{0};
    for (const auto& [tracks, who] :
         {std::pair{std::span<const std::size_t>(first), "one track"},
          std::pair{std::span<const std::size_t>(every), "every track"}}) {
        const auto staves = ghostnote::notation::selectTracks(*song, tracks, TrackView::Both);
        for (const auto& [flow, where] :
             {std::pair{Flow::Pages, "on pages"}, std::pair{Flow::Strips, "in strips"}}) {
            for (const auto& [after, what] : {std::pair{semitone, "a note a semitone up"},
                                              std::pair{octaves, "a note two octaves up"}}) {
                ghostnote::notation::ViewLayout layout;
                (void)layout.layout(song, staves, bravura(), song->layoutSettings(),
                                    {.flow = flow});
                bool flip = false;
                const std::string name =
                    std::string("lay out ") + who + " " + where + " again after " + what;
                BENCHMARK(std::string(name)) {
                    flip = !flip;
                    return layout.layout(flip ? after : song, staves, bravura(),
                                         song->layoutSettings(), {.flow = flow});
                };
                const auto reuse = layout.lastReuse();
                std::printf("%s: %zu of %zu systems laid out (%zu more moved), %zu of %zu pages "
                            "handed back as they were\n",
                            name.c_str(), reuse.laidOut, reuse.systems, reuse.moved, reuse.kept,
                            reuse.pages);
            }
        }
    }
}

// PDF (ADR-0074): the font's outlines read once, then the A4 pages of one
// track (notation and tablature) written plain and compressed, as the app and
// the CLI write them, on every core and on one thread.
TEST_CASE("PDF benchmarks", "[benchmark][notation][pdf]") {
    const auto song = ghostnote::bench::largeSong();
    const std::array<StaffSelection, 2> both{StaffSelection{.view = StaffView::Standard},
                                             StaffSelection{.view = StaffView::Tablature}};
    const auto paged = layoutPages(song, both, bravura(), {});
    const auto otf = std::filesystem::path(GHOSTNOTE_FONT_DIR) / "Bravura.otf";
    BENCHMARK("read the outlines of the glyphs from Bravura.otf") {
        return ghostnote::notation::FontOutlines::fromFile(otf);
    };
    const auto outlines = ghostnote::notation::FontOutlines::fromFile(otf);
    REQUIRE(outlines.has_value());
    ghostnote::notation::PdfOptions compressed{.compress = ghostnote::io::zlibCompress};
    std::printf("%zu A4 pages as PDF: %zu bytes, %zu compressed\n", paged.size(),
                ghostnote::notation::toPdf(paged, *outlines).size(),
                ghostnote::notation::toPdf(paged, *outlines, compressed).size());
    BENCHMARK("write those pages as PDF") {
        return ghostnote::notation::toPdf(paged, *outlines);
    };
    BENCHMARK("write those pages as PDF, compressed") {
        return ghostnote::notation::toPdf(paged, *outlines, compressed);
    };
    compressed.threads = 1;
    BENCHMARK("the same on one thread") {
        return ghostnote::notation::toPdf(paged, *outlines, compressed);
    };
    BENCHMARK("write those pages as PDF, on one thread") {
        return ghostnote::notation::toPdf(paged, *outlines, {.threads = 1});
    };
}
