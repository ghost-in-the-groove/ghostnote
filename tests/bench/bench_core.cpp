// SPDX-License-Identifier: AGPL-3.0-or-later
// Micro-benchmarks for ghostnote_core hot paths. Run optimised builds only:
//   python scripts/ghostnote.py bench
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/document.hpp>
#include <ghostnote/core/duration.hpp>
#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/fretting.hpp>
#include <ghostnote/core/measure_layout.hpp>
#include <ghostnote/core/parallel.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/transpose.hpp>
#include <ghostnote/core/validation.hpp>

#include "bench_songs.hpp"
#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdio>
#include <memory>
#include <thread>
#include <vector>

using ghostnote::core::Duration;
using ghostnote::core::Fraction;
using ghostnote::core::NoteValue;
using ghostnote::core::Tuplet;

namespace {

// A mix of written durations as they appear in real guitar parts.
std::vector<Duration> sampleDurations(std::size_t count) {
    const std::array<Duration, 6> palette{
        Duration(NoteValue::Eighth),
        Duration(NoteValue::Sixteenth),
        Duration(NoteValue::Quarter, 1),
        Duration(NoteValue::Eighth, 0, Tuplet(3, 2)),
        Duration(NoteValue::Sixteenth, 0, Tuplet(5, 4)),
        Duration(NoteValue::ThirtySecond),
    };
    std::vector<Duration> out;
    out.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        out.push_back(palette[i % palette.size()]);
    }
    return out;
}

} // namespace

TEST_CASE("core benchmarks", "[benchmark][core]") {
    const auto durations = sampleDurations(10'000);

    BENCHMARK("sum 10k mixed durations (one long voice)") {
        Fraction position;
        for (const auto& d : durations) {
            position += d.length();
        }
        return position;
    };

    std::vector<Fraction> lengths;
    lengths.reserve(durations.size());
    for (const auto& d : durations) {
        lengths.push_back(d.length());
    }

    BENCHMARK("sort 10k fractions") {
        auto copy = lengths;
        std::sort(copy.begin(), copy.end());
        return copy.front();
    };
}

TEST_CASE("parallel job benchmarks", "[benchmark][core]") {
    // What a parallel call costs before any job does work: layout, import and
    // sequencing make several such calls per edit or file.
    const unsigned cores = std::max(1U, std::thread::hardware_concurrency());
    BENCHMARK("run 64 empty jobs on every core") {
        std::atomic<std::size_t> sum{0};
        ghostnote::core::forEachIndex(0, 64, cores, [&](std::size_t i) { sum += i; });
        return sum.load();
    };
}

TEST_CASE("song benchmarks", "[benchmark][core][song]") {
    BENCHMARK("build a 20-track x 500-measure song") {
        return ghostnote::bench::largeSong().measureCount();
    };

    const ghostnote::core::Song song = ghostnote::bench::largeSong();

    BENCHMARK("copy the large song (snapshot)") {
        ghostnote::core::Song copy = song;
        return copy.trackCount();
    };

    BENCHMARK_ADVANCED("insert a measure at the start of the large song")
    (Catch::Benchmark::Chronometer meter) {
        std::vector<ghostnote::core::Song> songs(static_cast<std::size_t>(meter.runs()), song);
        meter.measure([&](int i) {
            songs[static_cast<std::size_t>(i)].insertMeasures(0);
            return songs[static_cast<std::size_t>(i)].measureCount();
        });
    };

    // Layout adjustments (ADR-0152): the song's and every track's.
    const ghostnote::core::Song broken = ghostnote::bench::withBreaksEverywhere(song);

    BENCHMARK("copy the large song, a break before every measure of every scope") {
        ghostnote::core::Song copy = broken;
        return copy.trackCount();
    };

    BENCHMARK_ADVANCED("insert a measure at the start of the same")
    (Catch::Benchmark::Chronometer meter) {
        std::vector<ghostnote::core::Song> songs(static_cast<std::size_t>(meter.runs()), broken);
        meter.measure([&](int i) {
            songs[static_cast<std::size_t>(i)].insertMeasures(0);
            return songs[static_cast<std::size_t>(i)].measureCount();
        });
    };

    // Room before every beat (ADR-0152): in the beats, so a copy shares the
    // measures as it does without it.
    const ghostnote::core::Song roomy = ghostnote::bench::withRoomEverywhere(song);
    BENCHMARK("copy the large song, room before every beat") {
        ghostnote::core::Song copy = roomy;
        return copy.trackCount();
    };

    // Clearing layout adjustments (ADR-0152): the count reads a byte per beat;
    // clearing the room of one track copies its measures that hold room.
    const ghostnote::core::LayoutScope everyTrack = ghostnote::core::LayoutScope::song();
    BENCHMARK("count the layout adjustments of the large song, room before every beat") {
        return ghostnote::core::layoutAdjustmentCount(roomy, everyTrack, 0, roomy.measureCount(),
                                                      ghostnote::core::LayoutParts::all())
            .total();
    };
    BENCHMARK("count them in the large song without any") {
        return ghostnote::core::layoutAdjustmentCount(song, everyTrack, 0, song.measureCount(),
                                                      ghostnote::core::LayoutParts::all())
            .total();
    };
    BENCHMARK("clear the room of one track of the large song") {
        return ghostnote::core::resetLayout(roomy, ghostnote::core::LayoutScope::ofTrack(0), 0,
                                            roomy.measureCount(),
                                            ghostnote::core::LayoutParts::all());
    };

    BENCHMARK("seconds at the end of the large song (tempo map walk)") {
        return song.durationSeconds();
    };

    BENCHMARK("sum every voice length of the large song") {
        ghostnote::core::Fraction total;
        for (std::size_t t = 0; t < song.trackCount(); ++t) {
            const auto& staff = song.track(t).staff(0);
            for (std::size_t m = 0; m < song.measureCount(); ++m) {
                total += staff.measure(m).voices[0].length();
            }
        }
        return total;
    };

    BENCHMARK("validate the large song (fills, frets, ties)") {
        return ghostnote::core::validate(song).size();
    };

    // The short and long voices of every track, as the app finds them after a
    // layout: whole, then after an edit of one measure, given what was found
    // in the song before it.
    std::vector<std::size_t> shown(song.trackCount());
    for (std::size_t t = 0; t < shown.size(); ++t) {
        shown[t] = t;
    }
    BENCHMARK("find the short and long voices of the large song's 20 tracks") {
        return ghostnote::core::voiceLengthIssues(song, shown).size();
    };
    {
        const auto found = ghostnote::core::voiceLengthIssues(song, shown);
        ghostnote::core::Song edited = song;
        edited.track(0).staff(0).measure(250).voices[0].beats.pop_back();
        BENCHMARK("find them again after an edit of one measure") {
            return ghostnote::core::voiceLengthIssues(edited, shown, &song, found).size();
        };
    }

    // Song::tempoAt() walks the headers from the start: asking it at every
    // measure of a song with a change in each is the worst case.
    ghostnote::core::Song changing = song;
    for (std::size_t m = 0; m < changing.measureCount(); ++m) {
        changing.measureHeader(m).tempoChanges.push_back(
            {.tempo = ghostnote::core::Tempo(100.0 + static_cast<double>(m % 40))});
    }
    BENCHMARK("the tempo at each of 500 measures, a change in every one") {
        double sum = 0.0;
        for (std::size_t m = 0; m < changing.measureCount(); ++m) {
            sum += changing.tempoAt(m).bpm();
        }
        return sum;
    };
}

TEST_CASE("edit benchmarks", "[benchmark][core][document]") {
    using namespace ghostnote::core;
    Document doc(ghostnote::bench::largeSong());
    const Measure edited = doc.song().track(7).staff(0).measure(250);

    // Each run applies an edit and undoes it, so the document is the same after
    // every run and the history stays empty.
    BENCHMARK("edit one measure and undo (large song)") {
        doc.execute(std::make_unique<ReplaceMeasure>(7, 0, 250, edited));
        doc.undo();
        return doc.undoCount();
    };

    BENCHMARK("remove 100 measures from every track and undo (large song)") {
        doc.execute(std::make_unique<RemoveMeasures>(200, 100));
        doc.undo();
        return doc.song().measureCount();
    };

    BENCHMARK("remove a track and undo (large song)") {
        doc.execute(std::make_unique<RemoveTrack>(0));
        doc.undo();
        return doc.song().trackCount();
    };
}

// The same edits while a copy of the song shares its measures, as the app's
// snapshot for the layout and the sequence does (ADR-0051). Each run takes a
// new copy first: "copy the large song (snapshot)" is what that costs.
TEST_CASE("edit benchmarks with a snapshot alive", "[benchmark][core][document]") {
    using namespace ghostnote::core;
    Document doc(ghostnote::bench::largeSong());
    const Measure edited = doc.song().track(7).staff(0).measure(250);

    BENCHMARK("edit one measure and undo, a snapshot alive") {
        const Song snapshot = doc.song();
        doc.execute(std::make_unique<ReplaceMeasure>(7, 0, 250, edited));
        doc.undo();
        return snapshot.measureCount();
    };

    BENCHMARK("remove 100 measures from every track and undo, a snapshot alive") {
        const Song snapshot = doc.song();
        doc.execute(std::make_unique<RemoveMeasures>(200, 100));
        doc.undo();
        return snapshot.measureCount();
    };

    BENCHMARK("transpose every track a semitone and undo, a snapshot alive") {
        const Song snapshot = doc.song();
        doc.execute(makeTranspose(doc.song(), {.semitones = 1}));
        doc.undo();
        return snapshot.measureCount();
    };
}

// Whole-song transposition command construction (CORE-2): 20 fretted tracks at
// 500 measures and 4x longer (2000 measures) to expose quadratic tuning scans.
TEST_CASE("transpose benchmarks", "[benchmark][core][transpose]") {
    using namespace ghostnote::core;
    const Song song = ghostnote::bench::largeSong();
    const Song longSong = ghostnote::bench::largeSong(20, 2000);

    BENCHMARK("makeTranspose: 20 tracks x 500 measures") {
        return makeTranspose(song, {.semitones = 1});
    };

    BENCHMARK("makeTranspose: 20 tracks x 2000 measures") {
        return makeTranspose(longSong, {.semitones = 1});
    };

    Song target = song;
    std::unique_ptr<Command> transposed = makeTranspose(target, {.semitones = 1});
    BENCHMARK("apply and revert makeTranspose: 20 tracks x 500 measures") {
        transposed->apply(target);
        transposed->revert(target);
        return target.measureCount();
    };

    Document doc(song);
    doc.execute(makeTranspose(doc.song(), {.semitones = 1}));
    doc.undo();
    BENCHMARK("redo and undo a whole-song transposition: 20 tracks x 500 measures") {
        doc.redo();
        doc.undo();
        return doc.undoCount();
    };
}

// Fretting (ADR-0196) searches the ways to play every moment of a passage:
// one track of the large song (4 000 two-note chords), and every track.
TEST_CASE("fretting benchmarks", "[benchmark][core][fretting]") {
    using namespace ghostnote::core;
    const Song song = ghostnote::bench::largeSong();

    BENCHMARK("choose strings and frets for one track of 500 measures") {
        return chooseFrets(song, {.tracks = {7}}).moves.size();
    };

    BENCHMARK("choose strings and frets for 20 tracks of 500 measures") {
        return chooseFrets(song, {}).moves.size();
    };

    BENCHMARK("choose strings and frets for 8 measures of a track") {
        return chooseFrets(song, {.first = 250, .count = 8, .tracks = {7}}).moves.size();
    };
}

// Not a timing: prints the size of the model's value types so memory changes show
// up next to the benchmarks (python scripts/ghostnote.py bench -- "[memory]").
TEST_CASE("model memory footprint", "[benchmark][core][memory]") {
    using namespace ghostnote::core;
    std::printf("sizeof: Note %zu, NoteEffects %zu, BendCurve %zu, Harmonic %zu, Beat %zu, "
                "BeatEffects %zu, Voice %zu, Measure %zu, Track %zu, Song %zu, Rig %zu, "
                "RigBlock %zu\n",
                sizeof(Note), sizeof(NoteEffects), sizeof(BendCurve), sizeof(Harmonic),
                sizeof(Beat), sizeof(BeatEffects), sizeof(Voice), sizeof(Measure), sizeof(Track),
                sizeof(Song), sizeof(Rig), sizeof(RigBlock));
    // What a song holds, vectors by capacity (approximateBytes, ADR-0121).
    const Song song = ghostnote::bench::largeSong();
    std::size_t bytes = 0;
    std::size_t beats = 0;
    std::size_t notes = 0;
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        const Track& track = song.track(t);
        bytes += approximateBytes(track);
        for (std::size_t s = 0; s < track.staffCount(); ++s) {
            for (std::size_t m = 0; m < track.staff(s).measureCount(); ++m) {
                for (const Voice& voice : track.staff(s).measure(m).voices) {
                    beats += voice.beats.size();
                    for (const Beat& beat : voice.beats) {
                        notes += beat.notes.size();
                    }
                }
            }
        }
    }
    std::printf("large song: %zu tracks, %zu measures, %zu beats, %zu notes: %.1f MB of tracks, "
                "%.0f bytes per note\n",
                song.trackCount(), song.measureCount(), beats, notes,
                static_cast<double>(bytes) / 1e6,
                static_cast<double>(bytes) / static_cast<double>(std::max<std::size_t>(notes, 1)));
    SUCCEED();
}
