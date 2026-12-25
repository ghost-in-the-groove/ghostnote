// SPDX-License-Identifier: AGPL-3.0-or-later
// Pure C++ unit tests for the lower panel's recording waveform lane geometry,
// sync-marker hit testing, attack projection/snapping, and drag alignment
// (ADR-0383).
#include <ghostnote/audio/recording_stream.hpp>
#include <ghostnote/audio/recording_sync.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tempo.hpp>

#include "lower_panel.hpp"
#include "recording_lane.hpp"
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <vector>

namespace {

using Catch::Approx;
using ghostnote::app::computeDraggedSyncSeconds;
using ghostnote::app::hitRecordingSyncMarker;
using ghostnote::app::kRecordingLanePad;
using ghostnote::app::PlayedTime;
using ghostnote::app::RecordingAttackTick;
using ghostnote::app::RecordingLaneDrag;
using ghostnote::app::RecordingLaneGeometry;
using ghostnote::app::recordingLaneGeometry;
using ghostnote::app::RecordingSyncMarker;
using ghostnote::app::RecordingWaveColumn;
using ghostnote::app::snapRecordingTargetSeconds;
using ghostnote::app::TimeWindow;
using ghostnote::audio::PeakPair;
using ghostnote::audio::RecordingPeaks;
using ghostnote::audio::RecordingSyncMap;
using ghostnote::audio::RecordingSyncPoint;
using ghostnote::audio::Sequence;
using ghostnote::audio::SequenceOptions;
using ghostnote::core::Instrument;
using ghostnote::core::InstrumentKind;
using ghostnote::core::Song;
using ghostnote::core::Staff;
using ghostnote::core::Tempo;
using ghostnote::core::Track;

Song plainSong(std::size_t measures = 4, double bpm = 120.0) {
    Song song;
    song.setStartTempo(Tempo(bpm));
    song.addTrack(
        Track("Guitar", Instrument{.name = "Guitar", .kind = InstrumentKind::Keyboard}, {Staff{}}));
    song.appendMeasures(measures);
    return song;
}

Song repeatedSong() {
    Song song = plainSong(4, 120.0);
    song.measureHeader(0).repeatStart = true;
    song.measureHeader(1).repeatTimes = 2; // Plays: 0, 1, 0, 1, 2, 3 (2.0s each)
    return song;
}

// Builds silent peaks at 100 buckets/second (sampleRate = 1000, framesPerBucket = 10 -> 10
// ms/bucket).
RecordingPeaks makePeaks(std::size_t bucketCount, std::uint32_t sampleRate = 1000,
                         std::uint32_t framesPerBucket = 10) {
    RecordingPeaks peaks;
    peaks.sampleRate = sampleRate;
    peaks.framesPerBucket = framesPerBucket;
    peaks.totalFrames =
        static_cast<std::uint64_t>(bucketCount) * static_cast<std::uint64_t>(framesPerBucket);
    peaks.buckets.assign(bucketCount, PeakPair{.low = 0, .high = 0});
    return peaks;
}

} // namespace

TEST_CASE("Recording lane: empty, invalid, and degenerate bounds", "[app][recording_lane]") {
    const Song emptySong;
    const Sequence emptySeq(emptySong);
    const RecordingPeaks peaks = makePeaks(200);
    const TimeWindow win{.start = 0.0, .pixelsPerSecond = 100.0, .width = 200.0};

    const RecordingLaneGeometry onEmpty =
        recordingLaneGeometry(PlayedTime(emptySeq, emptySong, win), peaks, {}, {}, 80.0);
    CHECK(onEmpty.centerY == Approx(40.0));
    CHECK(onEmpty.columns.empty());
    CHECK(onEmpty.markers.empty());
    CHECK(onEmpty.attacks.empty());

    const Song song = plainSong(2);
    const Sequence seq(song);

    CHECK(recordingLaneGeometry(PlayedTime(seq, song, win), peaks, {}, {}, 0.0) ==
          RecordingLaneGeometry{});
    CHECK(recordingLaneGeometry(PlayedTime(seq, song, win), peaks, {}, {}, -10.0) ==
          RecordingLaneGeometry{});
    CHECK(
        recordingLaneGeometry(
            PlayedTime(seq, song, TimeWindow{.start = 0.0, .pixelsPerSecond = 100.0, .width = 0.0}),
            peaks, {}, {}, 80.0)
            .columns.empty());
    CHECK(
        recordingLaneGeometry(
            PlayedTime(seq, song, TimeWindow{.start = 0.0, .pixelsPerSecond = 0.0, .width = 200.0}),
            peaks, {}, {}, 80.0)
            .columns.empty());
    CHECK(recordingLaneGeometry(
              PlayedTime(seq, song,
                         TimeWindow{.start = std::numeric_limits<double>::quiet_NaN(),
                                    .pixelsPerSecond = 100.0,
                                    .width = 200.0}),
              peaks, {}, {}, 80.0)
              .columns.empty());

    // Height <= 2 * kRecordingLanePad collapses waveform columns cleanly to centerY.
    RecordingPeaks loud = makePeaks(400);
    loud.buckets[5] = PeakPair{.low = -127, .high = 127};
    const RecordingLaneGeometry tiny =
        recordingLaneGeometry(PlayedTime(seq, song, win), loud, {}, {}, 6.0);
    CHECK(tiny.centerY == Approx(3.0));
    REQUIRE(!tiny.columns.empty());
    for (const RecordingWaveColumn& col : tiny.columns) {
        CHECK(col.topY == Approx(3.0f));
        CHECK(col.bottomY == Approx(3.0f));
        CHECK(col.bottomY >= col.topY);
    }
}

TEST_CASE("Recording lane: 1:1, zoomed-in, zoomed-out, and wide-viewport column mapping",
          "[app][recording_lane]") {
    const Song song = plainSong(2); // 0..4s
    const Sequence seq(song);
    constexpr double kHeight = 108.0; // centerY = 54, halfSpan = 54 - 4 = 50

    // 100 buckets/second (0..4.0s).
    RecordingPeaks peaks = makePeaks(400);
    peaks.buckets[0] = PeakPair{.low = 0, .high = 0};       // silence
    peaks.buckets[10] = PeakPair{.low = -127, .high = 127}; // full scale at t = 0.10s
    peaks.buckets[11] = PeakPair{.low = 64, .high = 127};   // asymmetric positive at t = 0.11s
    peaks.buckets[25] = PeakPair{.low = -64, .high = 64};   // half scale at t = 0.25s

    SECTION("1:1 mapping (1 bucket per pixel, no neighbor bleed)") {
        const TimeWindow win{.start = 0.0, .pixelsPerSecond = 100.0, .width = 50.0};
        const RecordingLaneGeometry geom =
            recordingLaneGeometry(PlayedTime(seq, song, win), peaks, {}, {}, kHeight);
        REQUIRE(geom.columns.size() == 50);
        CHECK(geom.centerY == Approx(54.0));

        // Pixel 0 -> bucket 0 (silence)
        CHECK(geom.columns[0].x == Approx(0.0f));
        CHECK(geom.columns[0].topY == Approx(54.0f));
        CHECK(geom.columns[0].bottomY == Approx(54.0f));

        // Pixel 9 -> bucket 9 (silence, no bleed from bucket 10)
        CHECK(geom.columns[9].topY == Approx(54.0f));
        CHECK(geom.columns[9].bottomY == Approx(54.0f));

        // Pixel 10 -> bucket 10 (full scale: [+1.0, -1.0] -> [kPad, height - kPad])
        CHECK(geom.columns[10].x == Approx(10.0f));
        CHECK(geom.columns[10].topY == Approx(static_cast<float>(kRecordingLanePad)));
        CHECK(geom.columns[10].bottomY == Approx(static_cast<float>(kHeight - kRecordingLanePad)));

        // Pixel 11 -> bucket 11 (asymmetric: low = +64/127, high = +127/127)
        CHECK(geom.columns[11].topY == Approx(static_cast<float>(kRecordingLanePad)));
        CHECK(geom.columns[11].bottomY ==
              Approx(static_cast<float>(54.0 - (64.0 / 127.0) * 50.0)).margin(0.05));
        CHECK(geom.columns[11].bottomY >= geom.columns[11].topY);
    }

    SECTION("zoomed-in mapping (5 pixels per bucket)") {
        const TimeWindow win{.start = 0.10, .pixelsPerSecond = 500.0, .width = 10.0};
        const RecordingLaneGeometry geom =
            recordingLaneGeometry(PlayedTime(seq, song, win), peaks, {}, {}, kHeight);
        REQUIRE(geom.columns.size() == 10);
        // Pixels 0..4 cover [0.100, 0.110) -> bucket 10 (full scale).
        for (std::size_t px = 0; px < 5; ++px) {
            CHECK(geom.columns[px].topY == Approx(static_cast<float>(kRecordingLanePad)));
            CHECK(geom.columns[px].bottomY ==
                  Approx(static_cast<float>(kHeight - kRecordingLanePad)));
        }
        // Pixels 5..9 cover [0.110, 0.120) -> bucket 11 (asymmetric positive).
        for (std::size_t px = 5; px < 10; ++px) {
            CHECK(geom.columns[px].topY == Approx(static_cast<float>(kRecordingLanePad)));
            CHECK(geom.columns[px].bottomY < 54.0f);
            CHECK(geom.columns[px].bottomY >= geom.columns[px].topY);
        }
    }

    SECTION("zoomed-out mapping (5 buckets folded per pixel)") {
        // 20 px/s -> 1 px = 0.05s = 5 buckets.
        // px 2 = [0.10, 0.15) includes bucket 10 (-127..127) and 11 (64..127) -> min=-127, max=127.
        // px 5 = [0.25, 0.30) includes bucket 25 (-64..64) -> min=-64, max=64.
        const TimeWindow win{.start = 0.0, .pixelsPerSecond = 20.0, .width = 20.0};
        const RecordingLaneGeometry geom =
            recordingLaneGeometry(PlayedTime(seq, song, win), peaks, {}, {}, kHeight);
        REQUIRE(geom.columns.size() == 20);

        CHECK(geom.columns[0].topY == Approx(54.0f));
        CHECK(geom.columns[0].bottomY == Approx(54.0f));

        CHECK(geom.columns[2].topY == Approx(static_cast<float>(kRecordingLanePad)));
        CHECK(geom.columns[2].bottomY == Approx(static_cast<float>(kHeight - kRecordingLanePad)));

        const float expectedHalfTop = static_cast<float>(54.0 - (64.0 / 127.0) * 50.0);
        const float expectedHalfBot = static_cast<float>(54.0 + (64.0 / 127.0) * 50.0);
        CHECK(geom.columns[5].topY == Approx(expectedHalfTop).margin(0.05));
        CHECK(geom.columns[5].bottomY == Approx(expectedHalfBot).margin(0.05));
    }

    SECTION("extreme viewport width stays bounded to O(visible pixels)") {
        const TimeWindow huge{.start = 0.0, .pixelsPerSecond = 2500.0, .width = 10000.0};
        const RecordingLaneGeometry geom =
            recordingLaneGeometry(PlayedTime(seq, song, huge), peaks, {}, {}, kHeight);
        CHECK(!geom.columns.empty());
        CHECK(geom.columns.size() <= 4096);
    }
}

TEST_CASE("Recording lane: stretched sync maps, pre-recording silence, cutoff, and Speed Trainer",
          "[app][recording_lane]") {
    const Song song = plainSong(4); // m0:[0,2], m1:[2,4], m2:[4,6], m3:[6,8]
    const Sequence seq(song);
    constexpr double kHeight = 108.0;

    SECTION("pre-recording silence before anchor produces zero early columns and stops at EOF") {
        // 300 buckets = 3.0s recording.
        RecordingPeaks peaks = makePeaks(300);
        peaks.buckets[50] = PeakPair{.low = -127, .high = 127}; // at rec = 0.50s (m1 downbeat)

        // Anchor m1 (seq=2.0s) to rec=0.50s -> rec=0.0s crosses at seq=1.50s (x = 150 px).
        // Recording ends at rec=3.0s -> seq=4.50s (x = 450 px).
        const std::array anchors{RecordingSyncPoint{.measure = 1, .recordingSeconds = 0.50}};
        const TimeWindow win{.start = 0.0, .pixelsPerSecond = 100.0, .width = 600.0};
        const RecordingLaneGeometry geom =
            recordingLaneGeometry(PlayedTime(seq, song, win), peaks, anchors, {}, kHeight);

        REQUIRE(!geom.columns.empty());
        CHECK(geom.columns.front().x >= 150.0f);
        CHECK(geom.columns.back().x < 450.0f);
        CHECK(geom.columns.size() == 300); // [150, 450)

        // m1 downbeat at x = 200.0 must render the spike from rec = 0.50s.
        const auto m1Col = std::ranges::find_if(
            geom.columns, [](const RecordingWaveColumn& c) { return c.x == 200.0f; });
        REQUIRE(m1Col != geom.columns.end());
        CHECK(m1Col->topY == Approx(static_cast<float>(kRecordingLanePad)));
        CHECK(m1Col->bottomY == Approx(static_cast<float>(kHeight - kRecordingLanePad)));
    }

    SECTION("1.2x stretched and 0.5x compressed sync spans + Speed Trainer invariance") {
        // 800 buckets = 8.0s recording.
        RecordingPeaks peaks = makePeaks(800);
        // Spike at rec = 2.40s (bucket 240) and rec = 3.40s (bucket 340).
        peaks.buckets[240] = PeakPair{.low = -127, .high = 127};
        peaks.buckets[340] = PeakPair{.low = -127, .high = 127};

        // Span [m0..m1] (2.0s written -> 2.4s rec = 1.2x);
        // Span [m1..m3] (4.0s written -> 2.0s rec = 0.5x: m1=2.40s -> m3=4.40s, so m2=3.40s!).
        const std::array anchors{
            RecordingSyncPoint{.measure = 0, .recordingSeconds = 0.0},
            RecordingSyncPoint{.measure = 1, .recordingSeconds = 2.4},
            RecordingSyncPoint{.measure = 3, .recordingSeconds = 4.4},
        };
        const TimeWindow win{.start = 0.0, .pixelsPerSecond = 100.0, .width = 800.0};

        const RecordingLaneGeometry at100 =
            recordingLaneGeometry(PlayedTime(seq, song, win), peaks, anchors, {}, kHeight);

        // m1 at x=200px (rec=2.40s) and m2 at x=400px (rec=3.40s) must both align with spikes.
        const auto at200 = std::ranges::find_if(
            at100.columns, [](const RecordingWaveColumn& c) { return c.x == 200.0f; });
        const auto at400 = std::ranges::find_if(
            at100.columns, [](const RecordingWaveColumn& c) { return c.x == 400.0f; });
        REQUIRE(at200 != at100.columns.end());
        REQUIRE(at400 != at100.columns.end());
        CHECK(at200->topY == Approx(static_cast<float>(kRecordingLanePad)));
        CHECK(at400->topY == Approx(static_cast<float>(kRecordingLanePad)));

        // At Speed Trainer 75%, TimeWindow stays at written tempo and geometry must still match!
        const Sequence seq75(song, SequenceOptions{.speed = 0.75});
        const std::array<double, 2> attacks{2.4, 3.4};
        const RecordingLaneGeometry at75 =
            recordingLaneGeometry(PlayedTime(seq75, song, win), peaks, anchors, attacks, kHeight);
        CHECK(at75.columns == at100.columns);
        REQUIRE(at75.attacks.size() == 2);
        CHECK(at75.attacks[0].x == Approx(200.0));
        CHECK(at75.attacks[1].x == Approx(400.0));
    }
}

TEST_CASE("Recording lane: markers across repeats and marker hit testing",
          "[app][recording_lane]") {
    const Song song = repeatedSong(); // Play order: m0, m1, m0, m1, m2, m3 (2.0s each)
    const Sequence seq(song);

    // Put a loud spike at rec=4.95s (near end of m1) and keep rec=1.00s..2.00s quiet to verify
    // that the repeat jump at x=400px does NOT fold [1.0, 5.0] across the repeat boundary.
    RecordingPeaks peaks = makePeaks(1000);
    peaks.buckets[250] = PeakPair{.low = -127, .high = 127}; // rec = 2.50s (inside m0/m1)

    const std::array anchors{
        RecordingSyncPoint{.measure = 0, .recordingSeconds = 1.0},
        RecordingSyncPoint{.measure = 2, .recordingSeconds = 5.0},
        RecordingSyncPoint{.measure = 4, .recordingSeconds = 9.0},
    };
    const TimeWindow win{.start = 0.0, .pixelsPerSecond = 100.0, .width = 1300.0};
    const RecordingLaneGeometry geom =
        recordingLaneGeometry(PlayedTime(seq, song, win), peaks, anchors, {}, 80.0);

    // 6 played measure downbeats + closing pinned anchor at measure 4 (x = 1200 px).
    REQUIRE(geom.markers.size() == 7);

    // Pass 0: m0 (pinned)
    CHECK(geom.markers[0].measure == 0);
    CHECK(geom.markers[0].pass == 0);
    CHECK(geom.markers[0].pinned);
    CHECK(geom.markers[0].recordingSeconds == Approx(1.0));
    CHECK(geom.markers[0].x == Approx(0.0));

    // Pass 1: m1 (unpinned)
    CHECK(geom.markers[1].measure == 1);
    CHECK(geom.markers[1].pass == 1);
    CHECK_FALSE(geom.markers[1].pinned);
    CHECK(geom.markers[1].recordingSeconds == Approx(3.0));
    CHECK(geom.markers[1].x == Approx(200.0));

    // Pass 2: repeat of m0 (pinned again at x = 400 px)
    CHECK(geom.markers[2].measure == 0);
    CHECK(geom.markers[2].pass == 2);
    CHECK(geom.markers[2].pinned);
    CHECK(geom.markers[2].recordingSeconds == Approx(1.0));
    CHECK(geom.markers[2].x == Approx(400.0));

    // Pass 3: repeat of m1 (unpinned)
    CHECK(geom.markers[3].measure == 1);
    CHECK(geom.markers[3].pass == 3);
    CHECK_FALSE(geom.markers[3].pinned);

    // Pass 4: m2 (pinned)
    CHECK(geom.markers[4].measure == 2);
    CHECK(geom.markers[4].pass == 4);
    CHECK(geom.markers[4].pinned);
    CHECK(geom.markers[4].recordingSeconds == Approx(5.0));
    CHECK(geom.markers[4].x == Approx(800.0));

    // Pass 5: m3 (unpinned)
    CHECK(geom.markers[5].measure == 3);
    CHECK(geom.markers[5].pass == 5);
    CHECK_FALSE(geom.markers[5].pinned);
    CHECK(geom.markers[5].recordingSeconds == Approx(7.0));
    CHECK(geom.markers[5].x == Approx(1000.0));

    // Closing barline anchor (measure 4, pinned)
    CHECK(geom.markers[6].measure == 4);
    CHECK(geom.markers[6].pinned);
    CHECK(geom.markers[6].recordingSeconds == Approx(9.0));
    CHECK(geom.markers[6].x == Approx(1200.0));

    // Boundary pixel just before repeat jump (x = 399, rec = [4.99, 5.00)) must NOT fold rec=2.50!
    const auto jumpEdge = std::ranges::find_if(
        geom.columns, [](const RecordingWaveColumn& c) { return c.x == 399.0f; });
    REQUIRE(jumpEdge != geom.columns.end());
    CHECK(jumpEdge->topY == Approx(40.0f));
    CHECK(jumpEdge->bottomY == Approx(40.0f));

    SECTION("hitRecordingSyncMarker inside/outside radius, empty, and tie preference") {
        CHECK_FALSE(hitRecordingSyncMarker(RecordingLaneGeometry{}, 10.0, 20.0).has_value());
        CHECK_FALSE(hitRecordingSyncMarker(geom, std::numeric_limits<double>::quiet_NaN(), 20.0)
                        .has_value());
        CHECK_FALSE(hitRecordingSyncMarker(geom, 200.0, 20.0, -1.0).has_value());

        const auto hitM1 = hitRecordingSyncMarker(geom, 208.0, 35.0, 10.0);
        REQUIRE(hitM1.has_value());
        CHECK(*hitM1 == 1);

        CHECK_FALSE(hitRecordingSyncMarker(geom, 211.0, 35.0, 10.0).has_value());

        // Tie-breaker favors pinned over unpinned when equidistant.
        RecordingLaneGeometry tieGeom;
        tieGeom.markers.push_back(RecordingSyncMarker{.measure = 1, .x = 95.0, .pinned = false});
        tieGeom.markers.push_back(RecordingSyncMarker{.measure = 2, .x = 105.0, .pinned = true});
        const auto tied = hitRecordingSyncMarker(tieGeom, 100.0, 20.0, 10.0);
        REQUIRE(tied.has_value());
        CHECK(*tied == 1);
    }
}

TEST_CASE("Recording lane: following the play order, a repeat has markers of its own",
          "[app][recording_lane]") {
    const Song song = repeatedSong(); // Play order: m0, m1, m0, m1, m2, m3 (2.0s each)
    const Sequence seq(song);
    const std::array anchors{
        RecordingSyncPoint{.measure = 0, .recordingSeconds = 1.0},
        RecordingSyncPoint{.measure = 0, .recordingSeconds = 5.0, .occurrence = 1},
    };
    const TimeWindow win{.start = 0.0, .pixelsPerSecond = 100.0, .width = 1300.0};
    const RecordingLaneDrag drag{.measure = 1, .targetRecordingSeconds = 7.5, .occurrence = 1};
    const RecordingLaneGeometry geom = recordingLaneGeometry(
        PlayedTime(seq, song, win), makePeaks(2000), anchors, {}, 80.0, 440.0, &drag, true);

    REQUIRE(geom.markers.size() == 6);
    CHECK(geom.markers[0].pinned);
    CHECK(geom.markers[0].occurrence == 0);
    CHECK_FALSE(geom.markers[1].pinned); // the drag is on the other time measure 1 is played
    CHECK(geom.markers[1].recordingSeconds == Approx(3.0));
    CHECK(geom.markers[2].pinned);
    CHECK(geom.markers[2].occurrence == 1);
    CHECK(geom.markers[2].recordingSeconds == Approx(5.0));
    CHECK(geom.markers[3].pinned);
    CHECK(geom.markers[3].occurrence == 1);
    CHECK(geom.markers[3].recordingSeconds == Approx(7.5));
    CHECK_FALSE(geom.markers[4].pinned);
    CHECK(geom.markers[4].recordingSeconds == Approx(9.5));
}

TEST_CASE("Recording lane: attack tick projection, local-rate snapping, and non-imposed drag",
          "[app][recording_lane]") {
    const Song song = repeatedSong(); // m0, m1, m0, m1, m2, m3
    const Sequence seq75(song, SequenceOptions{.speed = 0.75});
    const RecordingPeaks peaks = makePeaks(1000);

    // Anchor m0=0.0s, m2=6.0s -> first 4s written span maps to 6.0s recording (1.5x local rate).
    const std::array anchors{
        RecordingSyncPoint{.measure = 0, .recordingSeconds = 0.0},
        RecordingSyncPoint{.measure = 2, .recordingSeconds = 6.0},
    };
    const RecordingSyncMap syncMap(song, anchors);

    // Attack at 3.0s hits the exact boundary between m0 (0..3s rec) and m1 (3..6s rec) -> must NOT
    // duplicate within pass 0->1, yet MUST appear again on repeat pass 2->3!
    const std::array attacks{1.5, 3.0, 7.0};
    const TimeWindow win{.start = 0.0, .pixelsPerSecond = 100.0, .width = 1200.0};

    const RecordingLaneGeometry base =
        recordingLaneGeometry(PlayedTime(seq75, song, win), peaks, anchors, attacks, 80.0);
    // Pass 0 m0: 1.5 (x=100)
    // Pass 1 m1: 3.0 (x=200)
    // Pass 2 m0: 1.5 (x=500)
    // Pass 3 m1: 3.0 (x=600)
    // Pass 4 m2: 7.0 (x=900)
    REQUIRE(base.attacks.size() == 5);
    CHECK(base.attacks[0].x == Approx(100.0));
    CHECK(base.attacks[1].x == Approx(200.0));
    CHECK(base.attacks[2].x == Approx(500.0));
    CHECK(base.attacks[3].x == Approx(600.0));
    CHECK(base.attacks[4].x == Approx(900.0));
    for (const RecordingAttackTick& tick : base.attacks) {
        CHECK_FALSE(tick.suggested);
    }

    // Snap radius conversion at 1.5x local rate with 100 px/s and Speed Trainer 0.75x:
    // 10 px / 100 px/s * 1.5 = 0.15s recording radius!
    // Dragging at 2.86s is 0.14s away from 3.0s -> snaps to 3.0s!
    const auto snapped = snapRecordingTargetSeconds(syncMap, attacks, win, 2.86, 10.0);
    REQUIRE(snapped.has_value());
    CHECK(*snapped == Approx(3.0));

    // At 2.84s (0.16s away > 0.15s), outside threshold -> returns nullopt (free drag).
    CHECK_FALSE(snapRecordingTargetSeconds(syncMap, attacks, win, 2.84, 10.0).has_value());

    // After m2 (1.0x local rate -> 0.10s radius), 6.86s is 0.14s away -> outside 0.10s radius!
    CHECK_FALSE(snapRecordingTargetSeconds(syncMap, attacks, win, 6.86, 10.0).has_value());
    // Whereas 6.91s is 0.09s away -> snaps to 7.0s!
    const auto snappedPost = snapRecordingTargetSeconds(syncMap, attacks, win, 6.91, 10.0);
    REQUIRE(snappedPost.has_value());
    CHECK(*snappedPost == Approx(7.0));

    // Dragging left of the first segment still uses the local rate around the first segment.
    const std::array preAnchors{RecordingSyncPoint{.measure = 0, .recordingSeconds = 2.0}};
    const RecordingSyncMap preMap(song, preAnchors);
    const std::array preAttacks{1.5};
    const auto snappedPre = snapRecordingTargetSeconds(preMap, preAttacks, win, 1.44, 10.0);
    REQUIRE(snappedPre.has_value());
    CHECK(*snappedPre == Approx(1.5));
}

TEST_CASE("Recording lane: zero-copy drag preview and computeDraggedSyncSeconds alignment proof",
          "[app][recording_lane]") {
    const Song song = plainSong(4); // m0:[0,2], m1:[2,4], m2:[4,6], m3:[6,8]
    const Sequence seq(song);
    constexpr double kHeight = 108.0;

    // Put a single prominent drum peak at rec = 2.60s (bucket 260).
    RecordingPeaks peaks = makePeaks(800);
    peaks.buckets[260] = PeakPair{.low = -127, .high = 127};

    // Initially, m0 is at rec=0.0s and m2 is at rec=4.8s -> stretchRate = 1.2x.
    // Measure 1 (seq = 2.0s) is currently at rec = 2.40s, so the peak at rec = 2.60s renders
    // slightly to the right of m1's barline at seq = 2.60 / 1.2 = 2.1666667s (x = 216.67 px).
    const std::array anchors{
        RecordingSyncPoint{.measure = 0, .recordingSeconds = 0.0},
        RecordingSyncPoint{.measure = 2, .recordingSeconds = 4.8},
    };
    const std::array attacks{2.60};
    const TimeWindow win{.start = 0.0, .pixelsPerSecond = 100.0, .width = 800.0};

    const RecordingLaneGeometry before =
        recordingLaneGeometry(PlayedTime(seq, song, win), peaks, anchors, attacks, kHeight);
    const double m1Seq = 2.0;
    const double m1OriginalRec = before.markers[1].recordingSeconds;
    CHECK(m1OriginalRec == Approx(2.40));
    CHECK_FALSE(before.markers[1].pinned);

    // Where the user sees the peak on the TimeWindow:
    const double peakSeq = 2.60 / 1.2;
    const double newAnchorRec = computeDraggedSyncSeconds(m1Seq, m1OriginalRec, peakSeq, 1.2);
    CHECK(newAnchorRec == Approx(2.60));

    // Zero-copy live drag preview pinning measure 1 onto the peak at 2.60s:
    const RecordingLaneDrag drag{
        .moving = false,
        .measure = 1,
        .targetRecordingSeconds = newAnchorRec,
        .snappedAttackSeconds = 2.60,
    };
    const RecordingLaneGeometry preview = recordingLaneGeometry(
        PlayedTime(seq, song, win), peaks, anchors, attacks, kHeight, 440.0, &drag);

    // Measure 1 marker is now pinned at rec = 2.60s.
    REQUIRE(preview.markers.size() == 4);
    CHECK(preview.markers[1].pinned);
    CHECK(preview.markers[1].recordingSeconds == Approx(2.60));
    CHECK(preview.markers[1].x == Approx(200.0));

    // Attack tick at 2.60s moved right onto m1's barline (x = 200 px) and is flagged suggested!
    REQUIRE(preview.attacks.size() == 1);
    CHECK(preview.attacks[0].x == Approx(200.0));
    CHECK(preview.attacks[0].suggested);

    // Loud peak column now aligns directly onto measure 1's downbeat at x = 200 px!
    const auto alignedCol = std::ranges::find_if(
        preview.columns, [](const RecordingWaveColumn& c) { return c.x == 200.0f; });
    REQUIRE(alignedCol != preview.columns.end());
    CHECK(alignedCol->topY == Approx(static_cast<float>(kRecordingLanePad)));
    CHECK(alignedCol->bottomY == Approx(static_cast<float>(kHeight - kRecordingLanePad)));

    // Pulling an early peak (to the left) onto a later barline shifts earlier and clamps >= 0.
    CHECK(computeDraggedSyncSeconds(4.0, 4.0, 3.25, 1.0) == Approx(3.25));
    CHECK(computeDraggedSyncSeconds(4.0, 1.0, 2.0, 1.0) == Approx(0.0));
    CHECK_FALSE(std::signbit(computeDraggedSyncSeconds(4.0, 1.0, 2.0, 1.0)));
    CHECK(computeDraggedSyncSeconds(0.0, std::numeric_limits<double>::quiet_NaN(), 1.0, 1.0) ==
          Approx(0.0));

    // Dragging an existing single anchor (`moving = true`) shifts the entire song's peaks/markers.
    const std::array singleAnchor{RecordingSyncPoint{.measure = 0, .recordingSeconds = 1.0}};
    const RecordingLaneDrag moveFirst{
        .moving = true,
        .measure = 0,
        .targetRecordingSeconds = 2.60,
        .snappedAttackSeconds = std::nullopt,
    };
    const RecordingLaneGeometry shifted = recordingLaneGeometry(
        PlayedTime(seq, song, win), peaks, singleAnchor, attacks, kHeight, 440.0, &moveFirst);
    REQUIRE(shifted.markers.size() == 4);
    CHECK(shifted.markers[0].recordingSeconds == Approx(2.60));
    CHECK(shifted.markers[1].recordingSeconds == Approx(4.60));
    REQUIRE(shifted.attacks.size() == 1);
    CHECK(shifted.attacks[0].x == Approx(0.0));
    CHECK_FALSE(shifted.attacks[0].suggested);
    const auto shiftedCol0 = std::ranges::find_if(
        shifted.columns, [](const RecordingWaveColumn& c) { return c.x == 0.0f; });
    REQUIRE(shiftedCol0 != shifted.columns.end());
    CHECK(shiftedCol0->topY == Approx(static_cast<float>(kRecordingLanePad)));
}
