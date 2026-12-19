// SPDX-License-Identifier: AGPL-3.0-or-later
// Micro-benchmarks for ghostnote_core hot paths. Run optimised builds only:
//   python scripts/ghostnote.py bench
#include <ghostnote/audio/offline_renderer.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/clipboard.hpp>
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/document.hpp>
#include <ghostnote/core/duration.hpp>
#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/fretting.hpp>
#include <ghostnote/core/measure_layout.hpp>
#include <ghostnote/core/parallel.hpp>
#include <ghostnote/core/performance.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/transpose.hpp>
#include <ghostnote/core/validation.hpp>
#include <ghostnote/io/compression.hpp>
#include <ghostnote/io/midi.hpp>
#include <ghostnote/io/musicxml.hpp>
#include <ghostnote/notation/font_outlines.hpp>
#include <ghostnote/notation/page_layout.hpp>
#include <ghostnote/notation/pdf.hpp>
#include <ghostnote/notation/smufl.hpp>
#include <ghostnote/notation/staff_layout.hpp>

#include "bench_songs.hpp"
#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
// windows.h first
#include <malloc.h>
#include <psapi.h>
#else
#include <sys/resource.h>
#endif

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

namespace {

double processCpuSeconds() {
#ifdef _WIN32
    FILETIME created{};
    FILETIME exited{};
    FILETIME kernel{};
    FILETIME user{};
    if (!GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user)) {
        return 0.0;
    }
    const auto to100ns = [](FILETIME ft) -> std::uint64_t {
        return (static_cast<std::uint64_t>(ft.dwHighDateTime) << 32) |
               static_cast<std::uint64_t>(ft.dwLowDateTime);
    };
    return static_cast<double>(to100ns(kernel) + to100ns(user)) * 1e-7;
#else
    rusage ru{};
    if (getrusage(RUSAGE_SELF, &ru) != 0) {
        return 0.0;
    }
    return static_cast<double>(ru.ru_utime.tv_sec + ru.ru_stime.tv_sec) +
           static_cast<double>(ru.ru_utime.tv_usec + ru.ru_stime.tv_usec) * 1e-6;
#endif
}

template <typename Fn>
void measureCore4(const char* label, int rounds, int itersPerRound, Fn&& fn) {
    std::vector<double> wallMs;
    std::vector<double> cpuMs;
    wallMs.reserve(static_cast<std::size_t>(rounds));
    cpuMs.reserve(static_cast<std::size_t>(rounds));
    // Warm up once before timing.
    std::size_t sink = fn();

    for (int r = 0; r < rounds; ++r) {
        const double cpuStart = processCpuSeconds();
        const auto wallStart = std::chrono::steady_clock::now();
        for (int i = 0; i < itersPerRound; ++i) {
            sink += fn();
        }
        const auto wallEnd = std::chrono::steady_clock::now();
        const double cpuEnd = processCpuSeconds();
        const double w = std::chrono::duration<double, std::milli>(wallEnd - wallStart).count() /
                         static_cast<double>(itersPerRound);
        const double c = ((cpuEnd - cpuStart) * 1000.0) / static_cast<double>(itersPerRound);
        wallMs.push_back(w);
        cpuMs.push_back(c);
    }

    std::sort(wallMs.begin(), wallMs.end());
    std::sort(cpuMs.begin(), cpuMs.end());
    const double medWall = wallMs[wallMs.size() / 2];
    const double medCpu = cpuMs[cpuMs.size() / 2];
    const double ratio = medWall > 0.0 ? medCpu / medWall : 0.0;
    std::printf("%-54s | wall %9.3f ms | cpu %9.3f ms | cpu/wall %5.2fx | sink=%zu\n", label,
                medWall, medCpu, ratio, sink % 97);
}

} // namespace

TEST_CASE("CORE-4 threshold scaling", "[.][core4]") {
    using namespace ghostnote::core;
    // Warm up WorkerPool::shared().
    {
        std::atomic<std::size_t> sum{0};
        forEachIndex(0, 64, std::max(1U, std::thread::hardware_concurrency()),
                     [&](std::size_t i) { sum += i; });
    }
    const unsigned cores = std::max(1U, std::thread::hardware_concurrency());
    std::printf("Hardware concurrency: %u\n", cores);

    // 1. Empty / lightweight jobs at 1x, 2x, 8x thresholds.
    const auto runEmpty = [&](const char* name, std::size_t work, std::size_t parallelFrom,
                              std::size_t jobs, int iters) {
        const unsigned t = threadsFor(0, work, parallelFrom, jobs);
        char buf[128];
        std::snprintf(buf, sizeof(buf), "%s (t=%u, j=%zu)", name, t, jobs);
        measureCore4(buf, 5, iters, [&] {
            std::atomic<std::size_t> sum{0};
            forEachIndex(0, jobs, t, [&](std::size_t i) { sum += i; });
            return sum.load();
        });
    };

    std::printf("\n--- Empty jobs ---\n");
    runEmpty("sys_layout 1x (64m)", 64, 64, 2, 10000);
    runEmpty("sys_layout 2x (128m)", 128, 64, 4, 10000);
    runEmpty("sys_layout 8x (512m)", 512, 64, 16, 10000);
    runEmpty("page_layout 1x (48m)", 48, 48, 48, 10000);
    runEmpty("page_layout 2x (96m)", 96, 48, 96, 10000);
    runEmpty("page_layout 8x (384m)", 384, 48, 384, 10000);
    runEmpty("perf 1x (4096)", 4096, 4096, 80, 10000);
    runEmpty("perf 2x (8192)", 8192, 4096, 80, 10000);
    runEmpty("perf 8x (32768)", 32768, 4096, 80, 10000);
    runEmpty("seq/io 1x (20k)", 20000, 20000, 20, 10000);
    runEmpty("seq/io 2x (40k)", 40000, 20000, 20, 10000);
    runEmpty("seq/io 8x (160k)", 160000, 20000, 20, 10000);
    runEmpty("work==jobs p=2 (n=2)", 2, 2, 2, 10000);
    runEmpty("work==jobs p=2 (n=4)", 4, 2, 4, 10000);
    runEmpty("work==jobs p=2 (n=20)", 20, 2, 20, 10000);

    // 2. Real call sites at 1x, 2x, 8x.
    std::printf(
        "\n--- Core soundingNotes (kParallelVoiceMeasures=4096, 20 tracks -> 80 parts) ---\n");
    const Song s52 = ghostnote::bench::largeSong(20, 52);   // 4160 voice-measures (~1x)
    const Song s103 = ghostnote::bench::largeSong(20, 103); // 8240 (~2x)
    const Song s410 = ghostnote::bench::largeSong(20, 410); // 32800 (~8x)
    const Song s500 = ghostnote::bench::largeSong(20, 500); // 40000 (largeSong)
    measureCore4("soundingNotes 1x (20x52, w=4160)", 5, 100,
                 [&] { return soundingNotes(s52).size(); });
    measureCore4("soundingNotes 2x (20x103, w=8240)", 5, 60,
                 [&] { return soundingNotes(s103).size(); });
    measureCore4("soundingNotes 8x (20x410, w=32800)", 5, 25,
                 [&] { return soundingNotes(s410).size(); });
    measureCore4("soundingNotes large (20x500, w=40000)", 5, 20,
                 [&] { return soundingNotes(s500).size(); });

    std::printf("\n--- Audio Sequence (kParallelNotes=20000, 20 tracks) ---\n");
    const Song s63 = ghostnote::bench::largeSong(20, 63);   // 20,160 notes (~1x)
    const Song s125 = ghostnote::bench::largeSong(20, 125); // 40,000 notes (~2x)
    measureCore4("Sequence 1x (20x63, 20160 notes)", 5, 60,
                 [&] { return ghostnote::audio::Sequence(s63).eventCount(); });
    measureCore4("Sequence 2x (20x125, 40000 notes)", 5, 40,
                 [&] { return ghostnote::audio::Sequence(s125).eventCount(); });
    measureCore4("Sequence 8x (20x500, 160000 notes)", 5, 15,
                 [&] { return ghostnote::audio::Sequence(s500).eventCount(); });

    std::printf("\n--- Notation layoutPages (kParallelMeasures=48/64) ---\n");
    const auto loadedFont = ghostnote::notation::EngravingFont::fromMetadataFile(
        std::filesystem::path(GHOSTNOTE_FONT_DIR) / "Bravura.json");
    REQUIRE(loadedFont.has_value());
    const auto& font = *loadedFont;
    const std::array<ghostnote::notation::StaffSelection, 2> both{
        ghostnote::notation::StaffSelection{.view = ghostnote::notation::StaffView::Standard},
        ghostnote::notation::StaffSelection{.view = ghostnote::notation::StaffView::Tablature}};
    std::vector<ghostnote::notation::StaffSelection> score;
    for (std::size_t t = 0; t < s500.trackCount(); ++t) {
        score.push_back({.track = t});
    }
    const auto lay1 = [&](std::size_t m, int iters, const char* lbl) {
        ghostnote::notation::PageLayoutOptions opts;
        opts.measureCount = m;
        measureCore4(lbl, 5, iters, [&] {
            return ghostnote::notation::layoutPages(s500, both, font, opts).size();
        });
    };
    lay1(48, 200, "layoutPages 1-trk 1x (48m)");
    lay1(96, 120, "layoutPages 1-trk 2x (96m)");
    lay1(384, 50, "layoutPages 1-trk 8x (384m)");
    lay1(500, 40, "layoutPages 1-trk large (500m)");

    const auto lay20 = [&](std::size_t m, int iters, const char* lbl) {
        ghostnote::notation::PageLayoutOptions opts;
        opts.measureCount = m;
        measureCore4(lbl, 5, iters, [&] {
            return ghostnote::notation::layoutPages(s500, score, font, opts).size();
        });
    };
    lay20(48, 40, "layoutPages 20-trk 1x (48m)");
    lay20(96, 25, "layoutPages 20-trk 2x (96m)");
    lay20(384, 10, "layoutPages 20-trk 8x (384m)");
    lay20(500, 8, "layoutPages 20-trk large (500m)");

    std::printf("\n--- IO MusicXML / MIDI ---\n");
    const Song s42 = ghostnote::bench::largeSong(20, 42);   // 20,160 beats+notes (~1x)
    const Song s84 = ghostnote::bench::largeSong(20, 84);   // 40,320 (~2x)
    const Song s334 = ghostnote::bench::largeSong(20, 334); // 160,320 (~8x)
    measureCore4("exportMusicXml 1x (20x42, 20k work)", 5, 30,
                 [&] { return ghostnote::io::exportMusicXml(s42).data.size(); });
    measureCore4("exportMusicXml 2x (20x84, 40k work)", 5, 15,
                 [&] { return ghostnote::io::exportMusicXml(s84).data.size(); });
    measureCore4("exportMusicXml 8x (20x334, 160k work)", 5, 5,
                 [&] { return ghostnote::io::exportMusicXml(s334).data.size(); });
    measureCore4("exportMusicXml large (20x500, 240k work)", 5, 4,
                 [&] { return ghostnote::io::exportMusicXml(s500).data.size(); });

    const auto midi63 = ghostnote::io::exportMidi(s63).data;
    const auto midi125 = ghostnote::io::exportMidi(s125).data;
    const auto midi500 = ghostnote::io::exportMidi(s500).data;
    const std::vector<std::uint8_t> m63(midi63.begin(), midi63.end());
    const std::vector<std::uint8_t> m125(midi125.begin(), midi125.end());
    const std::vector<std::uint8_t> m500(midi500.begin(), midi500.end());
    measureCore4("exportMidi 1x (20x63, 20k notes)", 5, 40,
                 [&] { return ghostnote::io::exportMidi(s63).data.size(); });
    measureCore4("exportMidi 2x (20x125, 40k notes)", 5, 25,
                 [&] { return ghostnote::io::exportMidi(s125).data.size(); });
    measureCore4("exportMidi 8x (20x500, 160k notes)", 5, 8,
                 [&] { return ghostnote::io::exportMidi(s500).data.size(); });
    measureCore4("importMidi 1x (20x63, 20k notes)", 5, 40,
                 [&] { return ghostnote::io::importMidi(m63)->song.measureCount(); });
    measureCore4("importMidi 2x (20x125, 40k notes)", 5, 25,
                 [&] { return ghostnote::io::importMidi(m125)->song.measureCount(); });
    measureCore4("importMidi 8x (20x500, 160k notes)", 5, 8,
                 [&] { return ghostnote::io::importMidi(m500)->song.measureCount(); });

    std::printf("\n--- Notation PDF (work==jobs, p=2, 21 pages) ---\n");
    const auto paged = ghostnote::notation::layoutPages(s500, both, font, {});
    const auto outlines = ghostnote::notation::FontOutlines::fromFile(
        std::filesystem::path(GHOSTNOTE_FONT_DIR) / "Bravura.otf");
    REQUIRE(outlines.has_value());
    const ghostnote::notation::PdfOptions pdfCompressed{.compress = ghostnote::io::zlibCompress};
    measureCore4("toPdf compressed (21 pages)", 5, 60, [&] {
        return ghostnote::notation::toPdf(paged, *outlines, pdfCompressed).size();
    });

    std::printf("\n--- OfflineRenderer (kParallelFrames=8192) ---\n");
    const ghostnote::audio::Sequence seq500(s500);
    measureCore4("OfflineRenderer 2s (48000-frame blocks)", 5, 25, [&] {
        ghostnote::audio::OfflineRenderer renderer(s500, seq500, {.sampleRate = 48000.0});
        std::vector<float> block(2 * 48000);
        for (int s = 0; s < 2; ++s) {
            static_cast<void>(renderer.render(block));
        }
        return static_cast<std::size_t>(block[0] != 0.0f);
    });
    measureCore4("OfflineRenderer 1s (512-frame blocks)", 5, 40, [&] {
        ghostnote::audio::OfflineRenderer renderer(s500, seq500, {.sampleRate = 48000.0});
        std::vector<float> block(2 * 512);
        for (int s = 0; s < 94; ++s) {
            static_cast<void>(renderer.render(block));
        }
        return static_cast<std::size_t>(block[0] != 0.0f);
    });

    SUCCEED();
}

namespace {

struct HeapSnapshot {
    std::size_t heapData = 0;
    std::size_t heapOverhead = 0;
    std::size_t heapBlocks = 0;
    std::size_t privateBytes = 0;
    std::size_t workingSet = 0;
};

HeapSnapshot takeHeapSnapshot() {
    HeapSnapshot snap;
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS_EX pmc{};
    if (GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc),
                             sizeof(pmc))) {
        snap.privateBytes = pmc.PrivateUsage;
        snap.workingSet = pmc.WorkingSetSize;
    }
    HANDLE heap = reinterpret_cast<HANDLE>(_get_heap_handle());
    if (heap != nullptr && HeapLock(heap)) {
        PROCESS_HEAP_ENTRY entry{};
        while (HeapWalk(heap, &entry)) {
            if ((entry.wFlags & PROCESS_HEAP_ENTRY_BUSY) != 0) {
                snap.heapData += entry.cbData;
                snap.heapOverhead += entry.cbOverhead;
                ++snap.heapBlocks;
            }
        }
        HeapUnlock(heap);
    }
#endif
    return snap;
}

double mib(std::size_t bytes) {
    return static_cast<double>(bytes) / (1024.0 * 1024.0);
}

double pctGap(std::size_t actual, std::size_t reported) {
    if (reported == 0) {
        return actual == 0 ? 0.0 : 100.0;
    }
    return (static_cast<double>(actual) - static_cast<double>(reported)) * 100.0 /
           static_cast<double>(reported);
}

void measureTranspositions(const char* label, ghostnote::core::Song song) {
    using namespace ghostnote::core;
    Document doc(std::move(song));
    const HeapSnapshot base = takeHeapSnapshot();
    std::printf("\n=== %s ===\n", label);
    std::printf("base: heapData %.2f MiB (%zu blocks), private %.2f MiB, ws %.2f MiB\n",
                mib(base.heapData), base.heapBlocks, mib(base.privateBytes), mib(base.workingSet));
    for (int i = 0; i < 20; ++i) {
        doc.execute(makeTranspose(doc.song(), {.semitones = (i % 2 == 0) ? 1 : -1}));
        if (i == 0 || i == 3 || i == 4 || i == 5 || i == 19) {
            const HeapSnapshot now = takeHeapSnapshot();
            const std::size_t dataDelta =
                now.heapData > base.heapData ? now.heapData - base.heapData : 0;
            const std::size_t totalHeapDelta =
                (now.heapData + now.heapOverhead) > (base.heapData + base.heapOverhead)
                    ? (now.heapData + now.heapOverhead) - (base.heapData + base.heapOverhead)
                    : 0;
            const std::size_t privDelta =
                now.privateBytes > base.privateBytes ? now.privateBytes - base.privateBytes : 0;
            const std::size_t wsDelta =
                now.workingSet > base.workingSet ? now.workingSet - base.workingSet : 0;
            const std::size_t hb = doc.historyBytes();
            std::printf(
                "step %2d: undo=%2zu | history=%.2f MiB | heapData+=%.2f MiB (gap %+.2f%%) | "
                "heapTotal+=%.2f MiB (gap %+.2f%%) | priv+=%.2f MiB | ws+=%.2f MiB\n",
                i + 1, doc.undoCount(), mib(hb), mib(dataDelta), pctGap(dataDelta, hb),
                mib(totalHeapDelta), pctGap(totalHeapDelta, hb), mib(privDelta), mib(wsDelta));
        }
    }
}

} // namespace

TEST_CASE("CORE-5 heldBytes vs real heap growth", "[.][core5]") {
    using namespace ghostnote::core;
    std::printf("Command sizeofs: InsertMeasures=%zu, RemoveMeasures=%zu, InsertTrack=%zu, "
                "RemoveTrack=%zu, ReplaceMeasure=%zu, SetMeasureHeader=%zu, SetSongInfo=%zu, "
                "SetStartTempo=%zu, SetTrackMix=%zu, SetMixChanges=%zu, SetEffects=%zu, "
                "SetRigs=%zu, SetRigChanges=%zu, SetTrackSends=%zu, SetLoops=%zu, "
                "SetRecording=%zu, SetTrackName=%zu, SetTrackColour=%zu, SetTrackProgram=%zu, "
                "SetStaffTuning=%zu, SetMeasureLayouts=%zu, SetLayoutSettings=%zu, "
                "ReplaceSong=%zu, CommandGroup=%zu\n",
                sizeof(InsertMeasures), sizeof(RemoveMeasures), sizeof(InsertTrack),
                sizeof(RemoveTrack), sizeof(ReplaceMeasure), sizeof(SetMeasureHeader),
                sizeof(SetSongInfo), sizeof(SetStartTempo), sizeof(SetTrackMix),
                sizeof(SetMixChanges), sizeof(SetEffects), sizeof(SetRigs), sizeof(SetRigChanges),
                sizeof(SetTrackSends), sizeof(SetLoops), sizeof(SetRecording), sizeof(SetTrackName),
                sizeof(SetTrackColour), sizeof(SetTrackProgram), sizeof(SetStaffTuning),
                sizeof(SetMeasureLayouts), sizeof(SetLayoutSettings), sizeof(ReplaceSong),
                sizeof(CommandGroup));

    measureTranspositions("20x1500 unshared (240k notes)", ghostnote::bench::largeSong(20, 1500));
    measureTranspositions("20x500 unshared (160k notes)", ghostnote::bench::largeSong(20, 500));

    {
        Song pasted = ghostnote::bench::largeSong(20, 50);
        pasted.appendMeasures(1450);
        for (std::size_t m = 50; m < 1500; m += 50) {
            for (std::size_t t = 0; t < pasted.trackCount(); ++t) {
                for (std::size_t i = 0; i < 50; ++i) {
                    auto shared = pasted.track(t).staff(0).sharedMeasure(i);
                    pasted.track(t).staff(0).swapMeasure(m + i, shared);
                }
            }
        }
        measureTranspositions("20x1500 shared (1000 unique measures)", std::move(pasted));
    }

    // Measure header, song info, tuning, and track-name edits.
    {
        Song s = ghostnote::bench::largeSong(20, 1500);
        for (std::size_t m = 0; m < s.measureCount(); ++m) {
            s.measureHeader(m).section = "Section " + std::to_string(m) + " with a longer label";
            s.measureHeader(m).tempoChanges.push_back(
                {.offset = Fraction(1, 4), .tempo = Tempo(125.0)});
        }
        Document doc(std::move(s));
        const HeapSnapshot base = takeHeapSnapshot();
        for (int i = 0; i < 20; ++i) {
            doc.execute(changeTimeSignature(
                doc.song(), 0, (i % 2 == 0) ? TimeSignature(6, 8) : TimeSignature(4, 4)));
        }
        const HeapSnapshot now = takeHeapSnapshot();
        const std::size_t dataDelta =
            now.heapData > base.heapData ? now.heapData - base.heapData : 0;
        const std::size_t totalHeapDelta =
            (now.heapData + now.heapOverhead) > (base.heapData + base.heapOverhead)
                ? (now.heapData + now.heapOverhead) - (base.heapData + base.heapOverhead)
                : 0;
        std::printf("\n=== 20x changeTimeSignature on 1500 measures (with sections & tempo) ===\n");
        std::printf(
            "undo=%zu | history=%zu B | heapData+=%zu B (%.2f MiB) | heapTotal+=%zu B (%.2f MiB)\n",
            doc.undoCount(), doc.historyBytes(), dataDelta, mib(dataDelta), totalHeapDelta,
            mib(totalHeapDelta));
    }

    {
        Document doc(ghostnote::bench::largeSong(1, 16));
        const HeapSnapshot base = takeHeapSnapshot();
        for (int i = 0; i < 200; ++i) {
            SongInfo info;
            info.title = "Title " + std::string(40, 'A') + std::to_string(i);
            info.artist = "Artist " + std::string(40, 'B');
            info.notes = std::string(4096, 'N');
            doc.execute(std::make_unique<SetSongInfo>(std::move(info)));
        }
        const HeapSnapshot now = takeHeapSnapshot();
        const std::size_t dataDelta =
            now.heapData > base.heapData ? now.heapData - base.heapData : 0;
        std::printf("\n=== 200x SetSongInfo (4 KiB notes each) ===\n");
        std::printf("undo=%zu | history=%zu B | heapData+=%zu B (%.2f MiB)\n", doc.undoCount(),
                    doc.historyBytes(), dataDelta, mib(dataDelta));
    }

    {
        Document doc(ghostnote::bench::largeSong(1, 16));
        const HeapSnapshot base = takeHeapSnapshot();
        for (int i = 0; i < 200; ++i) {
            doc.execute(std::make_unique<SetTrackName>(
                0, std::string(512, static_cast<char>('a' + (i % 26)))));
        }
        const HeapSnapshot now = takeHeapSnapshot();
        const std::size_t dataDelta =
            now.heapData > base.heapData ? now.heapData - base.heapData : 0;
        std::printf("\n=== 200x SetTrackName (512 B names) ===\n");
        std::printf("undo=%zu | history=%zu B | heapData+=%zu B (%.2f KiB)\n", doc.undoCount(),
                    doc.historyBytes(), dataDelta, static_cast<double>(dataDelta) / 1024.0);
    }

    {
        const Song s1500 = ghostnote::bench::largeSong(20, 1500);
        const auto cmd = makeTranspose(s1500, {.semitones = 1});
        const auto t0 = std::chrono::steady_clock::now();
        std::size_t bytes = 0;
        for (int i = 0; i < 10; ++i) {
            bytes += cmd->heldBytes();
        }
        const auto t1 = std::chrono::steady_clock::now();
        std::printf("\n=== heldBytes() timing (20x1500 transpose, 30k commands) ===\n");
        std::printf("mean %.3f ms (bytes=%zu)\n",
                    std::chrono::duration<double, std::milli>(t1 - t0).count() / 10.0, bytes / 10);
    }

    SUCCEED();
}
