// SPDX-License-Identifier: AGPL-3.0-or-later
#include "play_report.hpp"
#include <catch2/catch_test_macros.hpp>

#include <string>

using ghostnote::audio::BlockTiming;
using ghostnote::cli::PlayReport;
using ghostnote::cli::playReportJson;
using ghostnote::cli::playReportText;
using ghostnote::cli::RecordingReport;

TEST_CASE("play report: JSON and text include block timings when blocks were rendered",
          "[cli][play]") {
    PlayReport base{
        .file = "song.gp",
        .device = "Test / Speakers @ 48000 Hz, 128 samples",
        .from = 0.0,
        .to = 2.0,
        .finished = true,
        .speed = 1.0,
        .metronome = false,
        .countIn = {.clicks = 0, .interval = 0.0},
        .loop = std::nullopt,
        .blocks = {},
    };

    const std::string emptyJson = playReportJson(base);
    CHECK(emptyJson.find(R"("file":"song.gp")") != std::string::npos);
    CHECK(emptyJson.find(R"("finished":true)") != std::string::npos);
    CHECK(emptyJson.find(R"("blocks")") == std::string::npos);
    CHECK(playReportText(base) ==
          "played song.gp from 0.000 s to 2.000 s on Test / Speakers @ 48000 Hz, 128 samples\n");

    BlockTiming timing;
    timing.count = 750;
    timing.sampled = 750;
    timing.sampleRate = 48000.0;
    timing.blockSize = 128;
    timing.budgetUs = 2666.6667;
    timing.medianUs = 120.5;
    timing.p99Us = 350.0;
    timing.worstUs = 410.2;
    timing.overruns = 1;
    timing.medianPercent = 4.5187;
    timing.p99Percent = 13.125;
    timing.worstPercent = 15.3825;
    base.blocks = timing;

    const std::string json = playReportJson(base);
    CHECK(json.find(R"("blocks":{"count":750,"sampled":750,"sampleRate":48000,"blockSize":128,)") !=
          std::string::npos);
    CHECK(json.find(R"("budgetUs":2666.6667,"medianUs":120.5,"p99Us":350,"worstUs":410.2,)") !=
          std::string::npos);
    CHECK(json.find(R"("overruns":1})") != std::string::npos);

    const std::string text = playReportText(base);
    CHECK(text.find("played song.gp from 0.000 s to 2.000 s on ") == 0);
    CHECK(text.find("audio-blocks: 750 blocks @ 48000 Hz, 128 frames (budget 2666.7 us): "
                    "median 120.5 us (4.5 %), 99th percentile 350.0 us (13.1 %), "
                    "worst 410.2 us (15.4 %), 1 overruns\n") != std::string::npos);
}

TEST_CASE("play report: JSON and text include recording when attached", "[cli][play]") {
    const PlayReport withRec{
        .file = "song.gp",
        .device = "Test / Speakers @ 48000 Hz, 128 samples",
        .from = 0.0,
        .to = 2.0,
        .finished = true,
        .speed = 0.75,
        .metronome = false,
        .countIn = {.clicks = 0, .interval = 0.0},
        .loop = std::nullopt,
        .blocks = {},
        .recording =
            RecordingReport{
                .path = "backing.wav",
                .volume = 0.6,
                .muted = true,
                .referenceA4Hz = 432.0,
                .syncPoints = 3,
            },
    };

    const std::string json = playReportJson(withRec);
    CHECK(json.find(R"("recording":{"path":"backing.wav","volume":0.6,"muted":true,)"
                    R"("referenceA4Hz":432,"syncPoints":3})") != std::string::npos);

    const std::string text = playReportText(withRec);
    CHECK(text.find("recording: backing.wav (volume 0.60, A4 432.0 Hz, muted)\n") !=
          std::string::npos);
}

TEST_CASE("play report: JSON and text include first-sample latency when recorded", "[cli][play]") {
    PlayReport report{
        .file = "song.gp",
        .device = "Test / Speakers @ 44100 Hz, 441 samples",
        .from = 0.0,
        .to = 2.0,
        .finished = true,
        .speed = 1.0,
        .metronome = false,
        .countIn = {.clicks = 0, .interval = 0.0},
        .loop = std::nullopt,
        .blocks = {},
        .firstSample = {},
    };

    CHECK(playReportJson(report).find(R"("firstSample")") == std::string::npos);
    CHECK(playReportText(report).find("first-sample:") == std::string::npos);

    report.firstSample = {
        .recorded = true,
        .latencyUs = 12345.6,
        .framesWait = 441,
        .sampleRate = 44100.0,
        .outputLatencyFrames = 882,
        .outputLatencyMs = 20.0,
    };

    const std::string json = playReportJson(report);
    CHECK(json.find(R"("firstSample":{"latencyUs":12345.6,"framesWait":441,)"
                    R"("sampleRate":44100,"outputLatencyFrames":882,"outputLatencyMs":20})") !=
          std::string::npos);

    const std::string text = playReportText(report);
    CHECK(text.find("first-sample: 12.35 ms (12345.6 us, 441 frames @ 44100 Hz; "
                    "device latency 882 frames / 20.0 ms)\n") != std::string::npos);
}
