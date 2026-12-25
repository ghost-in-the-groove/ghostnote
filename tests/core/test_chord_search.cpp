// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/chord_description.hpp>
#include <ghostnote/core/chord_filters.hpp>
#include <ghostnote/core/chord_fingering.hpp>
#include <ghostnote/core/chord_instrument.hpp>
#include <ghostnote/core/chord_search.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/pitch.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tuning.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace ghostnote::core;

std::set<std::vector<int>> exhaustiveTinyNeckSearch(const Tuning& tuning,
                                                    const ChordAnalysis& chord, int capo,
                                                    const ChordShapeFilters& filters,
                                                    int maxPhysicalFret) {
    std::set<std::vector<int>> valid;
    const int n = tuning.stringCount();
    const HandLimits limits{
        .maxFingers = filters.maxFingers,
        .maxSpan = filters.maxSpan,
        .maxFret = maxPhysicalFret,
        .allowBarres = filters.barres != TriStatePolicy::Forbid,
        .maxBarreSpan = filters.maxSpan,
    };

    std::array<bool, 12> allowedPc{};
    for (const ChordTone& t : chord.tones) {
        allowedPc[static_cast<std::size_t>(t.pitchClass)] = true;
    }

    std::vector<int> cur(static_cast<std::size_t>(n), -1);
    const auto enumerate = [&](auto&& self, int s) -> void {
        if (s == n) {
            int sounding = 0;
            int open = 0;
            int muted = 0;
            for (int f : cur) {
                if (f < 0) {
                    ++muted;
                } else {
                    ++sounding;
                    if (f == 0) {
                        ++open;
                    }
                }
            }
            if (sounding < filters.minSoundingStrings) {
                return;
            }
            if (filters.maxSoundingStrings && sounding > *filters.maxSoundingStrings) {
                return;
            }
            if (filters.openStrings == TriStatePolicy::Forbid && open > 0) {
                return;
            }
            if (filters.openStrings == TriStatePolicy::Require && open == 0) {
                return;
            }
            if (filters.mutedStrings == TriStatePolicy::Forbid && muted > 0) {
                return;
            }
            if (filters.mutedStrings == TriStatePolicy::Require && muted == 0) {
                return;
            }
            const FingeringValidation v =
                validateChordFingering(tuning, cur, capo, limits, {}, &chord);
            if (!v.playable) {
                return;
            }
            std::optional<int> lowestMidi;
            for (const StringFingering& sf : v.strings) {
                if (sf.midi) {
                    if (!allowedPc[static_cast<std::size_t>(*sf.midi % 12)]) {
                        return;
                    }
                    lowestMidi = lowestMidi ? std::min(*lowestMidi, *sf.midi) : sf.midi;
                }
            }
            if (filters.requireBass || chord.description.bass) {
                const int expectedBassPc =
                    (Pitch(chord.bassPitch.step, chord.bassPitch.alter, 4).midiNumber() % 12 + 12) %
                    12;
                if (!lowestMidi || (*lowestMidi % 12) != expectedBassPc) {
                    return;
                }
            }
            valid.insert(cur);
            return;
        }
        cur[static_cast<std::size_t>(s)] = -1;
        self(self, s + 1);
        for (int f = filters.minFret; f <= filters.maxFret; ++f) {
            cur[static_cast<std::size_t>(s)] = f;
            self(self, s + 1);
        }
    };
    enumerate(enumerate, 0);
    return valid;
}

} // namespace

TEST_CASE("Chord search matches exhaustive enumeration on tiny 3-string and 4-string necks",
          "[core][chord][search]") {
    const Tuning bass3({Pitch(Step::G, 0, 2), Pitch(Step::D, 0, 2), Pitch(Step::A, 0, 1)});
    const ChordAnalysis cMajor = *describeChordName("C");
    ChordShapeFilters filters;
    filters.minFret = 0;
    filters.maxFret = 4;
    filters.maxSpan = 3;
    filters.minSoundingStrings = 2;
    filters.requireBass = true;
    filters.allowedOmissions.clear();

    const std::set<std::vector<int>> expected3 =
        exhaustiveTinyNeckSearch(bass3, cMajor, 0, filters, 4);
    const ChordSearchPage actual3 = searchChordShapes(
        ChordSearchRequest{
            .chord = cMajor,
            .tuning = bass3,
            .capo = 0,
            .maxPhysicalFret = 4,
            .filters = filters,
            .bounds = {.pageSize = 256},
        },
        0);

    REQUIRE(actual3.status == ChordSearchStatus::Complete);
    REQUIRE_FALSE(expected3.empty());
    CHECK(actual3.totalRetained == expected3.size());
    std::set<std::vector<int>> actualSet3;
    for (const ChordSearchCandidate& cand : actual3.candidates) {
        actualSet3.insert(cand.relativeFrets);
        CHECK(cand.fingering.playable);
    }
    CHECK(actualSet3 == expected3);
    CHECK(actual3.stats.prunedByBass + actual3.stats.prunedByMissingTones +
              actual3.stats.prunedBySpan >
          0);

    // Default allowedOmissions ({5}) permits omitting the fifth on a triad.
    ChordShapeFilters defaultOmissions = filters;
    defaultOmissions.allowedOmissions = {5};
    const ChordSearchPage actualDefaultOmissions = searchChordShapes(
        ChordSearchRequest{
            .chord = cMajor,
            .tuning = bass3,
            .capo = 0,
            .maxPhysicalFret = 4,
            .filters = defaultOmissions,
            .bounds = {.pageSize = 256},
        },
        0);
    std::set<std::vector<int>> defaultOmissionShapes;
    for (const ChordSearchCandidate& cand : actualDefaultOmissions.candidates) {
        defaultOmissionShapes.insert(cand.relativeFrets);
    }
    CHECK(defaultOmissionShapes.contains(std::vector<int>{-1, 2, 3}));

    // Re-entrant tuning (ukulele: A4 E4 C4 G4) exhaustive comparison for C,
    // whose shapes may have any of its notes lowest.
    const Tuning uke = *Tuning::preset("ukulele");
    filters.minSoundingStrings = 3;
    ChordShapeFilters anyLowest = filters;
    anyLowest.requireBass = false;
    const std::set<std::vector<int>> expectedUke =
        exhaustiveTinyNeckSearch(uke, cMajor, 0, anyLowest, 4);
    const ChordSearchPage actualUke = searchChordShapes(
        ChordSearchRequest{
            .chord = cMajor,
            .tuning = uke,
            .capo = 0,
            .maxPhysicalFret = 4,
            .filters = filters,
            .bounds = {.pageSize = 256},
        },
        0);

    REQUIRE(actualUke.status == ChordSearchStatus::Complete);
    REQUIRE_FALSE(expectedUke.empty());
    CHECK(actualUke.totalRetained == expectedUke.size());
    std::set<std::vector<int>> actualSetUke;
    for (const ChordSearchCandidate& cand : actualUke.candidates) {
        actualSetUke.insert(cand.relativeFrets);
        CHECK(cand.lowestSoundingMidi.has_value());
    }
    CHECK(actualSetUke == expectedUke);
    CHECK(actualSetUke.contains(std::vector<int>{3, 0, 0, 0}));

    // On re-entrant ukulele (C4 and E4 sit below G4), C/G with 3+ strings has no valid shape in
    // 0..4.
    const ChordAnalysis cOverG = *describeChordName("C/G");
    CHECK(exhaustiveTinyNeckSearch(uke, cOverG, 0, filters, 4).empty());
    const ChordSearchPage actualUkeCG = searchChordShapes(
        ChordSearchRequest{
            .chord = cOverG,
            .tuning = uke,
            .capo = 0,
            .maxPhysicalFret = 4,
            .filters = filters,
            .bounds = {.pageSize = 256},
        },
        0);
    CHECK(actualUkeCG.status == ChordSearchStatus::NoValidShape);
}

TEST_CASE("Chord search offers the usual shapes of instruments with no bass",
          "[core][chord][search]") {
    struct Usual {
        std::string_view tuning;
        std::string_view chord;
        std::vector<int> frets; // string 1 first
    };
    const auto usual = GENERATE(values<Usual>({{"ukulele", "Am", {0, 0, 0, 2}},
                                               {"ukulele", "F", {0, 1, 0, 2}},
                                               {"ukulele", "A", {0, 0, 1, 2}},
                                               {"ukulele", "G", {2, 3, 2, 0}},
                                               {"mandolin", "C", {0, 3, 2, 0}},
                                               {"banjo", "G", {0, 0, 0, 0, 0}}}));
    CAPTURE(usual.tuning, usual.chord);
    const ChordSearchPage page = searchChordShapes(
        ChordSearchRequest{
            .chord = *describeChordName(usual.chord),
            .tuning = *Tuning::preset(usual.tuning),
            .filters = chordFilterPreset(ChordDifficulty::Beginner),
            .bounds = {.pageSize = 256},
        },
        0);
    CHECK(
        std::ranges::contains(page.candidates, usual.frets, &ChordSearchCandidate::relativeFrets));

    // A slash chord still has its bass lowest, and a guitar its root.
    const ChordShapeFilters filters = chordFilterPreset(ChordDifficulty::Intermediate);
    CHECK_FALSE(rootLowest(filters, *Tuning::preset(usual.tuning)));
    CHECK(rootLowest(filters, Tuning::standardGuitar()));
}

TEST_CASE(
    "Chord search deduplicates ordered shapes, formats shapes, and picks deterministic fingerings",
    "[core][chord][search]") {
    const std::vector<int> openC{0, 1, 0, 2, 3, -1};
    CHECK(formatFretShape(openC) == "x32010");
    CHECK(parseFretShape(formatFretShape(openC), 6) == openC);

    const std::vector<int> highFret{10, 10, 11, 12, 12, 10};
    CHECK(formatFretShape(highFret) == "10-12-12-11-10-10");
    CHECK(parseFretShape(formatFretShape(highFret), 6) == highFret);

    ChordShapeFilters filters;
    filters.maxFret = 5;
    const ChordSearchRequest req{
        .chord = *describeChordName("C"),
        .tuning = Tuning::standardGuitar(),
        .filters = filters,
        .bounds = {.pageSize = 64},
    };

    const ChordSearchPage firstRun = searchChordShapes(req, 0);
    const ChordSearchPage secondRun = searchChordShapes(req, 0);
    REQUIRE(firstRun.status == ChordSearchStatus::Complete);
    CHECK(firstRun.candidates == secondRun.candidates);

    std::set<std::vector<int>> orderedShapes;
    bool sawOpenC = false;
    for (const ChordSearchCandidate& cand : firstRun.candidates) {
        CHECK(orderedShapes.insert(cand.relativeFrets).second);
        if (cand.relativeFrets == openC) {
            sawOpenC = true;
            CHECK(cand.shapeText == "x32010");
        }
    }
    CHECK(sawOpenC);
}

TEST_CASE("Chord search paging terminates cleanly without repeats", "[core][chord][search]") {
    ChordShapeFilters filters;
    filters.maxFret = 5;
    const ChordSearchRequest req{
        .chord = *describeChordName("C"),
        .tuning = Tuning::standardGuitar(),
        .filters = filters,
        .bounds = {.pageSize = 3},
    };

    ChordSearchCache cache;
    std::vector<std::vector<int>> collected;
    std::size_t offset = 0;
    std::size_t totalExpected = 0;

    for (int iterations = 0; iterations < 100; ++iterations) {
        const ChordSearchPage page = searchChordShapes(req, offset, &cache);
        REQUIRE(page.status == ChordSearchStatus::Complete);
        totalExpected = page.totalRetained;
        for (const ChordSearchCandidate& cand : page.candidates) {
            collected.push_back(cand.relativeFrets);
        }
        if (!page.hasMore) {
            CHECK(page.nextPageOffset == page.totalRetained);
            break;
        }
        CHECK(page.nextPageOffset > offset);
        offset = page.nextPageOffset;
    }

    CHECK(collected.size() == totalExpected);
    const std::set<std::vector<int>> unique(collected.begin(), collected.end());
    CHECK(unique.size() == collected.size());

    // Asking past the end terminates immediately with empty results.
    const ChordSearchPage pastEnd = searchChordShapes(req, totalExpected + 10, &cache);
    CHECK(pastEnd.candidates.empty());
    CHECK_FALSE(pastEnd.hasMore);
    CHECK(pastEnd.nextPageOffset == totalExpected);
    CHECK(cache.entryCount() == 1);
}

TEST_CASE(
    "Chord search distinguishes no-valid-shape, limit-reached, invalid-filters, and unsupported",
    "[core][chord][search]") {
    // No valid shape: 2-string bass tuning cannot sound 4 distinct tones of Cmaj7.
    const Tuning twoStrings({Pitch(Step::A, 0, 2), Pitch(Step::E, 0, 2)});
    ChordShapeFilters twoStrFilters;
    twoStrFilters.maxFret = 4;
    twoStrFilters.minSoundingStrings = 2;
    const ChordSearchPage impossible = searchChordShapes(ChordSearchRequest{
        .chord = *describeChordName("Cmaj7"), .tuning = twoStrings, .filters = twoStrFilters});
    CHECK(impossible.status == ChordSearchStatus::NoValidShape);
    CHECK(impossible.candidates.empty());
    CHECK_FALSE(impossible.stats.workLimitHit);
    CHECK_FALSE(impossible.stats.candidateLimitHit);

    // Search limit reached: work node bound hit.
    ChordShapeFilters broad;
    broad.maxFret = 12;
    const ChordSearchPage workCapped = searchChordShapes(ChordSearchRequest{
        .chord = *describeChordName("C"),
        .tuning = Tuning::standardGuitar(),
        .filters = broad,
        .bounds = {.maxVisitedNodes = 25, .maxRetainedCandidates = 500, .pageSize = 10},
    });
    CHECK(workCapped.status == ChordSearchStatus::SearchLimitReached);
    CHECK(workCapped.stats.workLimitHit);
    CHECK(workCapped.stats.visitedNodes <= 25);

    // Search limit reached: candidate limit bound hit.
    const ChordSearchPage candCapped = searchChordShapes(ChordSearchRequest{
        .chord = *describeChordName("C"),
        .tuning = Tuning::standardGuitar(),
        .filters = broad,
        .bounds = {.maxVisitedNodes = 250'000, .maxRetainedCandidates = 2, .pageSize = 10},
    });
    CHECK(candCapped.status == ChordSearchStatus::SearchLimitReached);
    CHECK(candCapped.stats.candidateLimitHit);
    CHECK(candCapped.totalRetained == 2);

    // Invalid filters.
    ChordShapeFilters bad = chordFilterPreset(ChordDifficulty::Intermediate);
    bad.minFret = 8;
    bad.maxFret = 4;
    const ChordSearchPage invalid = searchChordShapes(ChordSearchRequest{
        .chord = *describeChordName("C"),
        .tuning = Tuning::standardGuitar(),
        .filters = bad,
    });
    CHECK(invalid.status == ChordSearchStatus::InvalidFilters);
    CHECK_FALSE(invalid.filterIssues.empty());

    // Unsupported instrument (drums / non-fretted).
    Song song;
    song.addTrack(Track::fromPreset(*findInstrumentPreset("drum-kit")));
    song.appendMeasures(1);
    const ResolvedInstrument drums = resolveChordInstrument(song, 0, 0);
    const ChordSearchPage unsupported = searchChordShapes(drums, *describeChordName("C"));
    CHECK(unsupported.status == ChordSearchStatus::UnsupportedInstrument);
    CHECK_FALSE(unsupported.limitation.empty());
}

TEST_CASE("Chord search never leaves the fifth out of a power chord", "[core][chord][search]") {
    const ChordAnalysis c5 = *describeChordName("C5");
    const ChordSearchPage page = searchChordShapes(ChordSearchRequest{
        .chord = c5,
        .tuning = Tuning::standardGuitar(),
        .bounds = {.pageSize = 200},
    });
    REQUIRE_FALSE(page.candidates.empty());
    for (const ChordSearchCandidate& candidate : page.candidates) {
        INFO(candidate.shapeText);
        CHECK(std::ranges::any_of(candidate.fingering.strings, [](const StringFingering& string) {
            return string.midi && *string.midi % 12 == 7;
        }));
    }
}

TEST_CASE("Chord search handles 12-string necks and enforces bounded cache memory",
          "[core][chord][search]") {
    const Tuning twelveString({
        Pitch(Step::E, 0, 4),
        Pitch(Step::E, 0, 4),
        Pitch(Step::B, 0, 3),
        Pitch(Step::B, 0, 3),
        Pitch(Step::G, 0, 3),
        Pitch(Step::G, 0, 4),
        Pitch(Step::D, 0, 3),
        Pitch(Step::D, 0, 4),
        Pitch(Step::A, 0, 2),
        Pitch(Step::A, 0, 3),
        Pitch(Step::E, 0, 2),
        Pitch(Step::E, 0, 3),
    });

    ChordShapeFilters broad = chordFilterPreset(ChordDifficulty::Advanced);
    broad.maxFret = 24;
    broad.minSoundingStrings = 6;
    const ChordSearchPage twelve = searchChordShapes(ChordSearchRequest{
        .chord = *describeChordName("G"),
        .tuning = twelveString,
        .maxPhysicalFret = 24,
        .filters = broad,
        .bounds = {.maxVisitedNodes = 50'000, .maxRetainedCandidates = 32, .pageSize = 8},
    });
    CHECK((twelve.status == ChordSearchStatus::Complete ||
           twelve.status == ChordSearchStatus::SearchLimitReached));
    CHECK(twelve.candidates.size() <= 8);
    CHECK(twelve.stats.visitedNodes <= 50'000);
    CHECK(twelve.totalRetained <= 32);

    // Impossible 12-string request with 6x6 conflicting required/muted constraint stays fast.
    ChordShapeFilters impossibleFilters;
    impossibleFilters.minSoundingStrings = 4;
    impossibleFilters.forcedMutedStrings = {1, 2, 3, 4, 5, 6, 7, 8, 9};
    const ChordSearchPage impossible12 = searchChordShapes(ChordSearchRequest{
        .chord = *describeChordName("C"),
        .tuning = twelveString,
        .filters = impossibleFilters,
    });
    CHECK(impossible12.status == ChordSearchStatus::InvalidFilters);

    // Cache byte & entry caps evict LRU entries and never exceed configured bounds.
    ChordSearchCache smallCache(32 * 1024, 2);
    ChordShapeFilters f;
    f.maxFret = 5;
    for (const char* name : {"C", "G", "D", "Am"}) {
        const ChordSearchPage page = searchChordShapes(
            ChordSearchRequest{
                .chord = *describeChordName(name),
                .tuning = Tuning::standardGuitar(),
                .filters = f,
                .bounds = {.maxRetainedCandidates = 10, .pageSize = 5, .maxCacheBytes = 32 * 1024},
            },
            0, &smallCache);
        CHECK(page.status != ChordSearchStatus::InvalidFilters);
        CHECK(smallCache.entryCount() <= smallCache.maxEntries());
        CHECK(smallCache.cachedBytes() <= smallCache.maxBytes());
    }
    smallCache.clear();
    CHECK(smallCache.entryCount() == 0);
    CHECK(smallCache.cachedBytes() == 0);
}

TEST_CASE("Chord search keeps the open shapes of a seven-string guitar", "[core][chord][search]") {
    // They mute the low B, which the search tries last.
    const Tuning seven({Pitch(Step::E, 0, 4), Pitch(Step::B, 0, 3), Pitch(Step::G, 0, 3),
                        Pitch(Step::D, 0, 3), Pitch(Step::A, 0, 2), Pitch(Step::E, 0, 2),
                        Pitch(Step::B, 0, 1)});
    const ChordSearchPage page = searchChordShapes(ChordSearchRequest{
        .chord = *describeChordName("Em7"),
        .tuning = seven,
        .filters = chordFilterPreset(ChordDifficulty::Intermediate),
        .bounds = {.pageSize = 100'000},
    });
    CHECK(page.status == ChordSearchStatus::Complete);
    CHECK(std::ranges::any_of(page.candidates, [](const ChordSearchCandidate& candidate) {
        return candidate.shapeText == "x020000";
    }));
}
