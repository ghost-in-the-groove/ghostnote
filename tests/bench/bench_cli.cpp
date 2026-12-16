// SPDX-License-Identifier: AGPL-3.0-or-later
// Benchmarks of what the chat's read tool runs on the open song (ADR-0231):
// measures printed in the compact notation and written back by steps. The
// chat's limit is a read under 5 ms on the large song, in a release build.
#include <ghostnote/core/document.hpp>
#include <ghostnote/steps/compact_notation.hpp>
#include <ghostnote/steps/edit_steps.hpp>
#include <ghostnote/steps/values.hpp>

#include "bench_songs.hpp"
#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <string>
#include <vector>

using ghostnote::steps::ReadRange;

TEST_CASE("read benchmarks", "[benchmark][cli][read]") {
    const ghostnote::core::Song song = ghostnote::bench::largeSong();
    const ReadRange fourMeasures{.first = 100, .last = 103, .tracks = {}};
    const std::vector<std::string> lines = ghostnote::steps::readLines(song, fourMeasures);

    BENCHMARK("read 4 measures of the large song's 20 tracks") {
        return ghostnote::steps::readLines(song, fourMeasures);
    };
    BENCHMARK("read 4 measures of one track of the large song") {
        return ghostnote::steps::readLines(song,
                                           ReadRange{.first = 100, .last = 103, .tracks = {0}});
    };
    BENCHMARK("read the whole large song") {
        return ghostnote::steps::readLines(
            song, ReadRange{.first = 0, .last = song.measureCount() - 1, .tracks = {}});
    };
    BENCHMARK_ADVANCED("write the 4 measures of 20 tracks back, unchanged")
    (Catch::Benchmark::Chronometer meter) {
        ghostnote::core::Document doc(song);
        ghostnote::steps::StepState state;
        meter.measure([&] {
            for (const std::string& line : lines) {
                ghostnote::steps::runStep(doc, line, state);
            }
            return doc.undoCount();
        });
    };
}

// The values a step or an option reads from words (candidate 13 of the
// architecture review), against the parse each did inline before.
TEST_CASE("values benchmarks", "[benchmark][cli][values]") {
    using ghostnote::core::Tuning;
    BENCHMARK("a tuning by its open strings, parsed as before") {
        auto tuning = Tuning::preset("D2 A2 D3 G3 B3 E4");
        if (!tuning) {
            tuning = Tuning::parse("D2 A2 D3 G3 B3 E4");
        }
        return tuning;
    };
    BENCHMARK("a tuning by its open strings, read") {
        return ghostnote::steps::readTuning("D2 A2 D3 G3 B3 E4");
    };
    BENCHMARK("a tuning that is none, read: the presets listed") {
        return ghostnote::steps::readTuning("lute");
    };
    BENCHMARK("a time signature, read") {
        return ghostnote::steps::readTimeSignature("6/8");
    };
    BENCHMARK("a key, read") {
        return ghostnote::steps::readKey("Bb minor");
    };
    BENCHMARK("a duration, read") {
        return ghostnote::steps::readDuration("16*3:2");
    };
}
