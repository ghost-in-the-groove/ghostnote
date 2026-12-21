// SPDX-License-Identifier: AGPL-3.0-or-later
// Recording-to-score synchronization map, fine tuning, relocation, and attack
// snap helpers (ADR-0381).
#include <ghostnote/audio/recording_stream.hpp>
#include <ghostnote/audio/recording_sync.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/duration.hpp>
#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/measure.hpp>
#include <ghostnote/core/pitch.hpp>
#include <ghostnote/core/signature.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tempo.hpp>

#include "../temporary_path.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <limits>
#include <optional>
#include <string>
#include <system_error>
#include <vector>

#if defined(__has_feature)
#if __has_feature(realtime_sanitizer)
#define GHOSTNOTE_HAS_RTSAN 1
#else
#define GHOSTNOTE_HAS_RTSAN 0
#endif
#else
#define GHOSTNOTE_HAS_RTSAN 0
#endif

#if GHOSTNOTE_HAS_RTSAN
#define GHOSTNOTE_NONBLOCKING [[clang::nonblocking]]
#else
#define GHOSTNOTE_NONBLOCKING
#endif

using Catch::Matchers::WithinAbs;
using ghostnote::audio::crossPlatformBasename;
using ghostnote::audio::ExternalRecordingPath;
using ghostnote::audio::findExternalRecordingFile;
using ghostnote::audio::findRecordingFile;
using ghostnote::audio::kMaxRecordingVolume;
using ghostnote::audio::kMaxReferenceA4Hz;
using ghostnote::audio::kMinRecordingVolume;
using ghostnote::audio::kMinReferenceA4Hz;
using ghostnote::audio::parseExternalRecordingPath;
using ghostnote::audio::RecordingPosition;
using ghostnote::audio::RecordingSettings;
using ghostnote::audio::RecordingSyncMap;
using ghostnote::audio::RecordingSyncPoint;
using ghostnote::audio::Sequence;
using ghostnote::audio::SequenceOptions;
using ghostnote::audio::suggestSyncPointNear;
using ghostnote::core::Beat;
using ghostnote::core::Duration;
using ghostnote::core::Fermata;
using ghostnote::core::Fraction;
using ghostnote::core::Instrument;
using ghostnote::core::InstrumentKind;
using ghostnote::core::JumpThen;
using ghostnote::core::JumpTo;
using ghostnote::core::Note;
using ghostnote::core::NoteValue;
using ghostnote::core::Pitch;
using ghostnote::core::Song;
using ghostnote::core::Staff;
using ghostnote::core::Tempo;
using ghostnote::core::TempoChange;
using ghostnote::core::TimeSignature;
using ghostnote::core::Track;

namespace {

constexpr double kEps = 1e-9;

Song simpleSong(std::size_t measures, double bpm = 120.0) {
    Song song;
    song.setStartTempo(Tempo(bpm));
    song.addTrack(
        Track("Guitar", Instrument{.name = "Guitar", .kind = InstrumentKind::Keyboard}, {Staff{}}));
    song.appendMeasures(measures);
    return song;
}

std::array<std::uint8_t, 32> makeHash(std::uint8_t tag) {
    std::array<std::uint8_t, 32> digest{};
    for (std::size_t i = 0; i < digest.size(); ++i) {
        digest[i] = static_cast<std::uint8_t>(tag + static_cast<std::uint8_t>(i));
    }
    return digest;
}

void writeTextFile(const std::filesystem::path& path, const std::string& contents) {
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(contents.data(), static_cast<std::streamsize>(contents.size()));
}

RecordingPosition queryRealtimeAt(const RecordingSyncMap& map, double seqSeconds,
                                  double playbackSpeed, double duration) GHOSTNOTE_NONBLOCKING {
    return map.at(seqSeconds, playbackSpeed, duration);
}

std::optional<double> queryRealtimeSequenceSeconds(const RecordingSyncMap& map,
                                                   double recSeconds) GHOSTNOTE_NONBLOCKING {
    return map.secondsFor(recSeconds);
}

} // namespace

TEST_CASE("RecordingSync: settings clamping, fine tuning, validation, and normalization",
          "[audio][recording_sync]") {
    RecordingSettings defaults;
    CHECK_FALSE(defaults.hasSha256());
    CHECK(defaults.isValid());
    CHECK_THAT(defaults.clampedVolume(), WithinAbs(0.8, kEps));
    CHECK_THAT(defaults.clampedReferenceA4Hz(), WithinAbs(440.0, kEps));
    CHECK_THAT(defaults.tuningSemitones(), WithinAbs(0.0, kEps));

    defaults.sha256[31] = 1;
    CHECK(defaults.hasSha256());

    SECTION("fine tuning and clamping") {
        RecordingSettings s432{.referenceA4Hz = 432.0};
        CHECK(s432.isValid());
        CHECK_THAT(s432.clampedReferenceA4Hz(), WithinAbs(432.0, kEps));
        CHECK_THAT(s432.tuningSemitones(), WithinAbs(-0.317666536, 1e-6));

        RecordingSettings s466{.referenceA4Hz = 466.0};
        CHECK(s466.isValid());
        CHECK_THAT(s466.tuningSemitones(), WithinAbs(12.0 * std::log2(466.0 / 440.0), 1e-9));

        RecordingSettings tooLow{.referenceA4Hz = 300.0};
        CHECK_FALSE(tooLow.isValid());
        CHECK_THAT(tooLow.clampedReferenceA4Hz(), WithinAbs(kMinReferenceA4Hz, kEps));
        CHECK_THAT(tooLow.tuningSemitones(),
                   WithinAbs(12.0 * std::log2(kMinReferenceA4Hz / 440.0), 1e-9));

        RecordingSettings tooHigh{.referenceA4Hz = 500.0};
        CHECK_FALSE(tooHigh.isValid());
        CHECK_THAT(tooHigh.clampedReferenceA4Hz(), WithinAbs(kMaxReferenceA4Hz, kEps));

        RecordingSettings nanRef{.referenceA4Hz = std::numeric_limits<double>::quiet_NaN()};
        CHECK_FALSE(nanRef.isValid());
        CHECK_THAT(nanRef.clampedReferenceA4Hz(), WithinAbs(440.0, kEps));
        CHECK_THAT(nanRef.tuningSemitones(), WithinAbs(0.0, kEps));

        RecordingSettings volLow{.volume = -0.2};
        CHECK_FALSE(volLow.isValid());
        CHECK_THAT(volLow.clampedVolume(), WithinAbs(kMinRecordingVolume, kEps));

        RecordingSettings volInRange{.volume = 1.8};
        CHECK(volInRange.isValid());
        CHECK_THAT(volInRange.clampedVolume(), WithinAbs(1.8, kEps));

        RecordingSettings volAtMax{.volume = kMaxRecordingVolume};
        CHECK(volAtMax.isValid());
        CHECK_THAT(volAtMax.clampedVolume(), WithinAbs(kMaxRecordingVolume, kEps));

        RecordingSettings volHigh{.volume = 2.5};
        CHECK_FALSE(volHigh.isValid());
        CHECK_THAT(volHigh.clampedVolume(), WithinAbs(kMaxRecordingVolume, kEps));

        RecordingSettings volNan{.volume = std::numeric_limits<double>::quiet_NaN()};
        CHECK_FALSE(volNan.isValid());
        CHECK_THAT(volNan.clampedVolume(), WithinAbs(kMinRecordingVolume, kEps));

        RecordingSettings volPosInf{.volume = std::numeric_limits<double>::infinity()};
        CHECK_FALSE(volPosInf.isValid());
        CHECK_THAT(volPosInf.clampedVolume(), WithinAbs(kMinRecordingVolume, kEps));

        RecordingSettings volNegInf{.volume = -std::numeric_limits<double>::infinity()};
        CHECK_FALSE(volNegInf.isValid());
        CHECK_THAT(volNegInf.clampedVolume(), WithinAbs(kMinRecordingVolume, kEps));
    }

    SECTION("sync point validation and normalization") {
        RecordingSettings s;
        s.syncPoints = {
            RecordingSyncPoint{.measure = 2, .recordingSeconds = 8.0},
            RecordingSyncPoint{.measure = 0, .recordingSeconds = 1.0},
            RecordingSyncPoint{.measure = 2, .recordingSeconds = 4.0},
            RecordingSyncPoint{.measure = 1, .recordingSeconds = -0.5},
            RecordingSyncPoint{.measure = 4,
                               .recordingSeconds = std::numeric_limits<double>::quiet_NaN()},
            RecordingSyncPoint{.measure = 3, .recordingSeconds = 6.0},
        };
        CHECK_FALSE(s.isValid());

        s.normalizeSyncPoints();
        REQUIRE(s.syncPoints.size() == 3);
        CHECK(s.syncPoints[0] == RecordingSyncPoint{.measure = 0, .recordingSeconds = 1.0});
        CHECK(s.syncPoints[1] == RecordingSyncPoint{.measure = 2, .recordingSeconds = 4.0});
        CHECK(s.syncPoints[2] == RecordingSyncPoint{.measure = 3, .recordingSeconds = 6.0});
        CHECK(s.isValid());

        RecordingSettings nonMonotonic;
        nonMonotonic.syncPoints = {
            RecordingSyncPoint{.measure = 0, .recordingSeconds = 5.0},
            RecordingSyncPoint{.measure = 1, .recordingSeconds = 5.0},
            RecordingSyncPoint{.measure = 2, .recordingSeconds = 4.0},
            RecordingSyncPoint{.measure = 3, .recordingSeconds = 8.0},
        };
        CHECK_FALSE(nonMonotonic.isValid());
        nonMonotonic.normalizeSyncPoints();
        REQUIRE(nonMonotonic.syncPoints.size() == 2);
        CHECK(nonMonotonic.syncPoints[0] ==
              RecordingSyncPoint{.measure = 0, .recordingSeconds = 5.0});
        CHECK(nonMonotonic.syncPoints[1] ==
              RecordingSyncPoint{.measure = 3, .recordingSeconds = 8.0});
        CHECK(nonMonotonic.isValid());
    }
}

TEST_CASE("RecordingSync: pins inside measures hold their times through a repeat",
          "[audio][recording_sync]") {
    Song song = simpleSong(2);
    song.measureHeader(0).repeatStart = true;
    song.measureHeader(0).repeatTimes = 2;
    const std::array anchors{
        RecordingSyncPoint{.measure = 0, .recordingSeconds = 0.25, .position = 0.25},
        RecordingSyncPoint{.measure = 0, .recordingSeconds = 1.75, .position = 0.75},
    };
    const RecordingSyncMap map(song, anchors);

    CHECK_FALSE(map.at(0.0).active);
    CHECK_THAT(map.at(0.5).recordingSeconds, WithinAbs(0.25, kEps));
    CHECK_THAT(map.at(1.0).recordingSeconds, WithinAbs(1.0, kEps));
    CHECK_THAT(map.at(1.0).stretchRate, WithinAbs(1.5, kEps));
    CHECK_THAT(map.at(2.5).recordingSeconds, WithinAbs(0.25, kEps));
    CHECK_THAT(map.at(3.5).recordingSeconds, WithinAbs(1.75, kEps));
    REQUIRE(map.secondsFor(1.0));
    CHECK_THAT(*map.secondsFor(1.0), WithinAbs(1.0, kEps));
    REQUIRE(map.segmentCount() == 3);
    CHECK_THAT(map.measure(1).start, WithinAbs(-0.25, kEps));
    CHECK_THAT(map.measure(1).end, WithinAbs(2.25, kEps));
    CHECK_THAT(map.measure(2).start, WithinAbs(2.25, kEps));
}

TEST_CASE("RecordingSync: zero and single downbeat anchors across tempos and jumps",
          "[audio][recording_sync]") {
    SECTION("empty song or sequence") {
        Song empty;
        RecordingSyncMap map(empty, {}, 432.0);
        CHECK(map.segmentCount() == 0);
        const RecordingPosition pos = map.at(0.5);
        CHECK_FALSE(pos.active);
        CHECK_THAT(pos.pitchSemitones, WithinAbs(-0.317666536, 1e-6));
        CHECK_FALSE(map.secondsFor(1.0).has_value());
    }

    SECTION("zero anchors and finite recording duration cutoff") {
        const Song song = simpleSong(4, 120.0);
        const RecordingSyncMap map(song, {});
        REQUIRE(map.segmentCount() == 4);

        const RecordingPosition pre = map.at(-0.5);
        CHECK_FALSE(pre.active);
        CHECK_THAT(pre.recordingSeconds, WithinAbs(-0.5, kEps));

        const RecordingPosition start = map.at(0.0, 1.0, 5.0);
        CHECK(start.active);
        CHECK_THAT(start.recordingSeconds, WithinAbs(0.0, kEps));
        CHECK_THAT(start.stretchRate, WithinAbs(1.0, kEps));

        const RecordingPosition beforeEof = map.at(4.99, 1.0, 5.0);
        CHECK(beforeEof.active);
        CHECK_THAT(beforeEof.recordingSeconds, WithinAbs(4.99, kEps));

        const RecordingPosition atEof = map.at(5.0, 1.0, 5.0);
        CHECK_FALSE(atEof.active);
        CHECK_THAT(atEof.recordingSeconds, WithinAbs(5.0, kEps));

        const RecordingPosition pastEnd = map.at(8.0);
        CHECK_FALSE(pastEnd.active);
        CHECK_THAT(pastEnd.recordingSeconds, WithinAbs(8.0, kEps));
    }

    SECTION("single anchor {0, 2.5} with pre-anchor negativity") {
        const Song song = simpleSong(4, 120.0);
        const std::vector<RecordingSyncPoint> anchors{{.measure = 0, .recordingSeconds = 2.5}};
        const RecordingSyncMap map(song, anchors);

        const RecordingPosition bar0 = map.at(0.0);
        CHECK(bar0.active);
        CHECK_THAT(bar0.recordingSeconds, WithinAbs(2.5, kEps));

        const RecordingPosition bar2 = map.at(4.0);
        CHECK(bar2.active);
        CHECK_THAT(bar2.recordingSeconds, WithinAbs(6.5, kEps));

        const RecordingPosition preNeg = map.at(-3.0);
        CHECK_FALSE(preNeg.active);
        CHECK_THAT(preNeg.recordingSeconds, WithinAbs(-0.5, kEps));

        const RecordingPosition preIntro = map.at(-1.0);
        CHECK(preIntro.active);
        CHECK_THAT(preIntro.recordingSeconds, WithinAbs(1.5, kEps));
    }

    SECTION("single non-zero anchor {2, 5.0} and pre-anchor inactive negativity {2, 1.0}") {
        const Song song = simpleSong(4, 120.0);

        const std::vector<RecordingSyncPoint> positiveStart{
            {.measure = 2, .recordingSeconds = 5.0}};
        const RecordingSyncMap mapPos(song, positiveStart);
        CHECK_THAT(mapPos.at(0.0).recordingSeconds, WithinAbs(1.0, kEps));
        CHECK(mapPos.at(0.0).active);
        CHECK_THAT(mapPos.at(2.0).recordingSeconds, WithinAbs(3.0, kEps));
        CHECK_THAT(mapPos.at(4.0).recordingSeconds, WithinAbs(5.0, kEps));
        CHECK_THAT(mapPos.at(6.0).recordingSeconds, WithinAbs(7.0, kEps));

        const std::vector<RecordingSyncPoint> lateStart{{.measure = 2, .recordingSeconds = 1.0}};
        const RecordingSyncMap mapLate(song, lateStart);
        const RecordingPosition m0 = mapLate.at(0.0);
        CHECK_FALSE(m0.active);
        CHECK_THAT(m0.recordingSeconds, WithinAbs(-3.0, kEps));

        const RecordingPosition m1 = mapLate.at(2.0);
        CHECK_FALSE(m1.active);
        CHECK_THAT(m1.recordingSeconds, WithinAbs(-1.0, kEps));

        const RecordingPosition zeroCross = mapLate.at(3.0);
        CHECK(zeroCross.active);
        CHECK_THAT(zeroCross.recordingSeconds, WithinAbs(0.0, kEps));

        const RecordingPosition m2 = mapLate.at(4.0);
        CHECK(m2.active);
        CHECK_THAT(m2.recordingSeconds, WithinAbs(1.0, kEps));
    }

    SECTION("step tempo change and meter change") {
        Song song = simpleSong(3, 120.0);
        song.measureHeader(1).timeSignature = TimeSignature(3, 4);
        song.measureHeader(1).tempoChanges.push_back(
            TempoChange{.offset = Fraction(0), .tempo = Tempo(60.0), .gradual = false});
        song.measureHeader(2).tempoChanges.push_back(
            TempoChange{.offset = Fraction(0), .tempo = Tempo(120.0), .gradual = false});

        // m0: 2.0 s, m1: 3/4 at 60 BPM = 3.0 s, m2: 2.0 s
        const std::vector<RecordingSyncPoint> anchors{{.measure = 1, .recordingSeconds = 10.0}};
        const RecordingSyncMap map(song, anchors);

        CHECK_THAT(map.at(0.0).recordingSeconds, WithinAbs(8.0, kEps));
        CHECK_THAT(map.at(2.0).recordingSeconds, WithinAbs(10.0, kEps));
        CHECK_THAT(map.at(3.5).recordingSeconds, WithinAbs(11.5, kEps));
        CHECK_THAT(map.at(5.0).recordingSeconds, WithinAbs(13.0, kEps));
        CHECK_THAT(map.at(6.999).recordingSeconds, WithinAbs(14.999, 1e-6));
    }

    SECTION("gradual tempo ramp (accelerando, ritardando) and fermata hold") {
        Song song = simpleSong(4, 60.0);
        song.measureHeader(0).tempoChanges.push_back(
            TempoChange{.offset = Fraction(0), .tempo = Tempo(60.0), .gradual = true});
        song.measureHeader(2).tempoChanges.push_back(
            TempoChange{.offset = Fraction(0), .tempo = Tempo(120.0), .gradual = true});
        song.measureHeader(3).tempoChanges.push_back(
            TempoChange{.offset = Fraction(0), .tempo = Tempo(80.0), .gradual = false});

        Beat held{.duration = Duration(NoteValue::Whole),
                  .notes = {Note{.pitch = Pitch::fromMidi(60)}}};
        held.effects.fermata = Fermata::Short;
        song.track(0).staff(0).measure(3).voices[0].beats.push_back(held);

        const Sequence seq(song);
        const std::vector<RecordingSyncPoint> anchors{{.measure = 0, .recordingSeconds = 1.5}};
        const RecordingSyncMap map(song, anchors);

        REQUIRE(seq.measures().size() == 4);
        for (std::size_t m = 0; m < 4; ++m) {
            const double seqStart = seq.measures()[m].start;
            const RecordingPosition pos = map.at(seqStart);
            CHECK(pos.active);
            CHECK_THAT(pos.recordingSeconds, WithinAbs(song.secondsAt(m) + 1.5, 1e-9));
            CHECK_THAT(pos.stretchRate, WithinAbs(1.0, 1e-9));
        }
    }

    SECTION("repeats and D.C. al Fine jump follow Sequence play order") {
        Song song = simpleSong(4, 120.0);
        song.measureHeader(0).repeatStart = true;
        song.measureHeader(1).repeatTimes = 2; // plays: 0, 1, 0, 1, 2, 3
        song.measureHeader(1).fine = true;
        song.measureHeader(3).jump = JumpTo::Start;
        song.measureHeader(3).jumpThen = JumpThen::Fine;

        const Sequence seq(song);
        // Play order: 0, 1, 0, 1, 2, 3, 0, 1 (8 measures, 2.0 s each)
        REQUIRE(seq.measures().size() == 8);
        const std::vector<RecordingSyncPoint> anchors{{.measure = 0, .recordingSeconds = 2.0}};
        const RecordingSyncMap map(song, anchors);

        CHECK_THAT(map.at(0.0).recordingSeconds, WithinAbs(2.0, kEps));  // pass 1 m0
        CHECK_THAT(map.at(2.0).recordingSeconds, WithinAbs(4.0, kEps));  // pass 1 m1
        CHECK_THAT(map.at(4.0).recordingSeconds, WithinAbs(2.0, kEps));  // repeat m0
        CHECK_THAT(map.at(8.0).recordingSeconds, WithinAbs(6.0, kEps));  // m2
        CHECK_THAT(map.at(10.0).recordingSeconds, WithinAbs(8.0, kEps)); // m3 (D.C.)
        CHECK_THAT(map.at(12.0).recordingSeconds, WithinAbs(2.0, kEps)); // D.C. m0
        CHECK_THAT(map.at(14.5).recordingSeconds, WithinAbs(4.5, kEps)); // D.C. m1

        // Inverse lookup finds the first matching occurrence in play order.
        const auto firstHit = map.secondsFor(2.5);
        REQUIRE(firstHit.has_value());
        CHECK_THAT(*firstHit, WithinAbs(0.5, kEps));
    }
}

TEST_CASE("RecordingSync: multi-anchor stretch rates, speed trainer, and round-trip",
          "[audio][recording_sync]") {
    const Song song = simpleSong(4, 120.0); // W = [0, 2, 4, 6, 8]

    SECTION("multi-anchor interpolation, slower recording rate (1.05x), and extrapolation") {
        const std::vector<RecordingSyncPoint> anchors{
            {.measure = 1, .recordingSeconds = 3.0},
            {.measure = 3, .recordingSeconds = 7.2},   // 4.2 s recording for 4.0 s score -> 1.05x
            {.measure = 99, .recordingSeconds = 50.0}, // out-of-range measure ignored
        };
        const RecordingSyncMap map(song, anchors, 432.0);
        REQUIRE(map.segmentCount() == 4);

        // Before first anchor: scale = 1.0 -> R[0] = 1.0
        const RecordingPosition p0 = queryRealtimeAt(map, 0.0, 1.0, 0.0);
        CHECK(p0.active);
        CHECK_THAT(p0.recordingSeconds, WithinAbs(1.0, kEps));
        CHECK_THAT(p0.stretchRate, WithinAbs(1.0, kEps));
        CHECK_THAT(p0.pitchSemitones, WithinAbs(-0.317666536, 1e-6));

        // Exact hit on first anchor (m1 @ 2.0 s)
        const RecordingPosition p1 = map.at(2.0);
        CHECK_THAT(p1.recordingSeconds, WithinAbs(3.0, kEps));
        CHECK_THAT(p1.stretchRate, WithinAbs(1.05, kEps));

        // Mid-bar interpolation (seq 3.0 -> rec 4.05) and playbackSpeed multiplier
        const RecordingPosition mid = map.at(3.0, 0.8);
        CHECK_THAT(mid.recordingSeconds, WithinAbs(4.05, kEps));
        CHECK_THAT(mid.stretchRate, WithinAbs(1.05 * 0.8, kEps));

        // Measure 2 boundary (seq 4.0 -> rec 5.1)
        const RecordingPosition p2 = map.at(4.0);
        CHECK_THAT(p2.recordingSeconds, WithinAbs(5.1, kEps));
        CHECK_THAT(p2.stretchRate, WithinAbs(1.05, kEps));

        // Exact hit on second anchor (m3 @ 6.0 s -> rec 7.2) and post-anchor scale = 1.0
        const RecordingPosition p3 = map.at(6.0);
        CHECK_THAT(p3.recordingSeconds, WithinAbs(7.2, kEps));
        CHECK_THAT(p3.stretchRate, WithinAbs(1.0, kEps));

        // Mid measure 3 (seq 7.0 -> rec 8.2)
        const RecordingPosition p3mid = map.at(7.0);
        CHECK_THAT(p3mid.recordingSeconds, WithinAbs(8.2, kEps));

        // Stretch rate clamping to [0.125, 4.0]
        CHECK_THAT(map.at(3.0, 0.01).stretchRate, WithinAbs(0.125, kEps));
        CHECK_THAT(map.at(3.0, 10.0).stretchRate, WithinAbs(4.0, kEps));
        CHECK_THAT(map.at(3.0, std::numeric_limits<double>::quiet_NaN()).stretchRate,
                   WithinAbs(1.05, kEps));

        // Round-trip inverse lookup (also checked in real-time context)
        for (const double s : {0.5, 2.0, 3.3, 4.75, 6.0, 7.6}) {
            const RecordingPosition forward = queryRealtimeAt(map, s, 1.0, 0.0);
            const auto roundTrip = queryRealtimeSequenceSeconds(map, forward.recordingSeconds);
            REQUIRE(roundTrip.has_value());
            CHECK_THAT(*roundTrip, WithinAbs(s, 1e-9));
        }

        CHECK_FALSE(map.secondsFor(-0.1).has_value());
        CHECK_FALSE(map.secondsFor(0.5).has_value()); // before R[0] = 1.0
        CHECK_FALSE(map.secondsFor(9.5).has_value()); // after R[4] = 9.2
    }

    SECTION("faster recording (126 BPM recording vs 120 BPM score)") {
        const double fastRatio = 120.0 / 126.0;
        const std::vector<RecordingSyncPoint> anchors{
            {.measure = 0, .recordingSeconds = 0.0},
            {.measure = 2, .recordingSeconds = 4.0 * fastRatio},
        };
        const RecordingSyncMap map(song, anchors);
        CHECK_THAT(map.at(1.0).recordingSeconds, WithinAbs(1.0 * fastRatio, kEps));
        CHECK_THAT(map.at(1.0).stretchRate, WithinAbs(fastRatio, kEps));
        CHECK_THAT(map.at(1.0, 0.5).stretchRate, WithinAbs(fastRatio * 0.5, kEps));
    }

    SECTION("Speed Trainer 75% speed: asked at the written tempo, stretched by the speed") {
        const Sequence seq75(song, SequenceOptions{.speed = 0.75});
        const std::vector<RecordingSyncPoint> anchors{
            {.measure = 0, .recordingSeconds = 0.0},
            {.measure = 2, .recordingSeconds = 4.2}, // 1.05x written tempo
        };
        const RecordingSyncMap map(song, anchors);

        // At 75% speed, 2 measures of 2.0s take 4.0 / 0.75 = 5.333333... seconds; the
        // player asks at its seconds times its speed.
        const double m2Start = seq75.measures()[2].start;
        CHECK_THAT(m2Start, WithinAbs(4.0 / 0.75, kEps));

        const RecordingPosition mid = map.at(m2Start * 0.5 * 0.75, 0.75);
        CHECK(mid.active);
        CHECK_THAT(mid.recordingSeconds, WithinAbs(2.1, kEps));
        CHECK_THAT(mid.stretchRate, WithinAbs(1.05 * 0.75, kEps));

        const RecordingPosition atAnchor2 = map.at(m2Start * 0.75, 0.75);
        CHECK_THAT(atAnchor2.recordingSeconds, WithinAbs(4.2, kEps));
        CHECK_THAT(atAnchor2.stretchRate, WithinAbs(0.75, kEps));

        const auto back = map.secondsFor(2.1);
        REQUIRE(back.has_value());
        CHECK_THAT(*back, WithinAbs(2.0, 1e-9));
    }

    SECTION("written tempo variation inside a multi-measure anchor span preserves ratio") {
        Song tempoSong = simpleSong(3, 120.0); // m0: 2.0s, m1: 4.0s (60 BPM), m2: 2.0s
        tempoSong.measureHeader(1).tempoChanges.push_back(
            TempoChange{.offset = Fraction(0), .tempo = Tempo(60.0), .gradual = false});
        tempoSong.measureHeader(2).tempoChanges.push_back(
            TempoChange{.offset = Fraction(0), .tempo = Tempo(120.0), .gradual = false});

        const std::vector<RecordingSyncPoint> anchors{
            {.measure = 0, .recordingSeconds = 0.0},
            {.measure = 2, .recordingSeconds = 12.0}, // 2x written duration (6.0s -> 12.0s)
        };
        const RecordingSyncMap map(tempoSong, anchors);
        CHECK_THAT(map.at(0.0).stretchRate, WithinAbs(2.0, kEps));
        CHECK_THAT(map.at(2.0).recordingSeconds, WithinAbs(4.0, kEps));
        CHECK_THAT(map.at(2.0).stretchRate, WithinAbs(2.0, kEps));
        CHECK_THAT(map.at(6.0).recordingSeconds, WithinAbs(12.0, kEps));
    }
}

TEST_CASE("RecordingSync: built from the song, asked at the written tempo with the speed beside",
          "[audio][recording_sync]") {
    // m0: 2 s at 120 BPM, m1: 4 s at 60 BPM, m2: 2 s at 120 BPM; m0-m1 repeated, so the song
    // plays 0, 1, 0, 1, 2 over [0, 2) [2, 6) [6, 8) [8, 12) [12, 14) at its written tempo.
    Song song = simpleSong(3, 120.0);
    song.measureHeader(0).repeatStart = true;
    song.measureHeader(1).repeatTimes = 2;
    song.measureHeader(1).tempoChanges.push_back(
        TempoChange{.offset = Fraction(0), .tempo = Tempo(60.0), .gradual = false});
    song.measureHeader(2).tempoChanges.push_back(
        TempoChange{.offset = Fraction(0), .tempo = Tempo(120.0), .gradual = false});
    // The recording takes 9 s over the 6 written seconds of m0-m1 (1.5 times slower).
    const std::vector<RecordingSyncPoint> anchors{{.measure = 0, .recordingSeconds = 1.0},
                                                  {.measure = 2, .recordingSeconds = 10.0}};
    const RecordingSyncMap map(song, anchors);
    REQUIRE(map.segmentCount() == 5);

    // Whatever speed the song plays at, a player asks at its own seconds times its speed:
    // the same place in the recording, stretched by the speed.
    const Sequence slow(song, SequenceOptions{.speed = 0.75});
    REQUIRE(slow.measures().size() == 5);
    const std::array starts{0.0, 2.0, 6.0, 8.0, 12.0};
    const std::array recordingStarts{1.0, 4.0, 1.0, 4.0, 10.0};
    const std::array rates{1.5, 1.5, 1.5, 1.5, 1.0};
    for (std::size_t pass = 0; pass < starts.size(); ++pass) {
        CHECK_THAT(slow.measures()[pass].start * slow.speed(), WithinAbs(starts[pass], 1e-9));
        const RecordingPosition full = map.at(starts[pass] + 0.5);
        const RecordingPosition atSpeed = map.at(starts[pass] + 0.5, 0.75);
        CHECK_THAT(full.recordingSeconds,
                   WithinAbs(recordingStarts[pass] + (0.5 * rates[pass]), kEps));
        CHECK_THAT(full.stretchRate, WithinAbs(rates[pass], kEps));
        CHECK_THAT(atSpeed.recordingSeconds, WithinAbs(full.recordingSeconds, kEps));
        CHECK_THAT(atSpeed.stretchRate, WithinAbs(rates[pass] * 0.75, kEps));

        // Each played measure read whole, without a lookup at its boundary.
        const ghostnote::audio::RecordingMeasure played = map.measure(pass);
        CHECK_THAT(played.start, WithinAbs(recordingStarts[pass], kEps));
        CHECK_THAT(played.stretchRate, WithinAbs(rates[pass], kEps));
    }
    CHECK_THAT(map.measure(1).end, WithinAbs(10.0, kEps));
    CHECK_THAT(map.measure(4).end, WithinAbs(12.0, kEps));
    CHECK(map.measure(99) == map.measure(4)); // past the last: the last

    // The inverse finds the first pass through the recording.
    const std::optional<double> back = map.secondsFor(7.0);
    REQUIRE(back.has_value());
    CHECK_THAT(*back, WithinAbs(4.0, kEps));
}

TEST_CASE("RecordingSync: findRecordingFile relocation and hash checks",
          "[audio][recording_sync]") {
    const std::filesystem::path tempRoot =
        ghostnote::testing::temporaryPath("ghostnote_recording_sync_relocate");
    const ghostnote::testing::RemovedAfter cleanup(tempRoot);
    std::error_code initEc;
    std::filesystem::remove_all(tempRoot, initEc);
    std::filesystem::create_directories(tempRoot, initEc);

    const std::filesystem::path missingDir = tempRoot / "missing_folder";
    const std::filesystem::path oldDir = tempRoot / "old";
    const std::filesystem::path altDir1 = tempRoot / "alt1";
    const std::filesystem::path altDir2 = tempRoot / "alt2";

    const std::array<std::uint8_t, 32> targetSha = makeHash(0x41);
    const std::array<std::uint8_t, 32> otherSha = makeHash(0x99);
    const std::array<std::uint8_t, 32> zeroSha{};

    const auto mockHash =
        [&](const std::filesystem::path& p) -> std::optional<std::array<std::uint8_t, 32>> {
        const std::string name = p.filename().string();
        if (name == "exact.wav" || name == "moved.wav" || name == "renamed.FLAC") {
            return targetSha;
        }
        if (name == "wrong.wav" || name == "other.mp3") {
            return otherSha;
        }
        if (name == "notes.txt") {
            return targetSha;
        }
        return std::nullopt;
    };

    SECTION("exact path matches when hash matches") {
        const std::filesystem::path saved = oldDir / "exact.wav";
        writeTextFile(saved, "audio");
        const std::array search{altDir1};
        const auto found = findRecordingFile(saved, targetSha, search, mockHash);
        REQUIRE(found.has_value());
        CHECK(*found == saved);
    }

    SECTION("hash mismatch at saved path is rejected and relocates to searchDir") {
        const std::filesystem::path stale = oldDir / "wrong.wav";
        const std::filesystem::path moved = altDir2 / "moved.wav";
        writeTextFile(stale, "stale");
        writeTextFile(moved, "real");

        const std::array search{missingDir, altDir1, altDir2};
        const auto found = findRecordingFile(stale, targetSha, search, mockHash);
        REQUIRE(found.has_value());
        CHECK(*found == moved);
    }

    SECTION("moved filename in searchDir matches") {
        const std::filesystem::path missingSaved = oldDir / "moved.wav";
        const std::filesystem::path inAlt = altDir1 / "moved.wav";
        writeTextFile(inAlt, "audio");

        const std::array search{altDir1, altDir2};
        const auto found = findRecordingFile(missingSaved, targetSha, search, mockHash);
        REQUIRE(found.has_value());
        CHECK(*found == inAlt);
    }

    SECTION("renamed audio file in searchDir matches by SHA-256, ignoring non-audio files") {
        const std::filesystem::path missingSaved = oldDir / "original.wav";
        writeTextFile(altDir1 / "notes.txt", "text");
        writeTextFile(altDir1 / "other.mp3", "wrong");
        const std::filesystem::path renamed = altDir2 / "renamed.FLAC";
        writeTextFile(renamed, "right");

        const std::array search{altDir1, altDir2};
        const auto found = findRecordingFile(missingSaved, targetSha, search, mockHash);
        REQUIRE(found.has_value());
        CHECK(*found == renamed);
    }

    SECTION("all-zero expected hash checks exact or filename only without shallow scan") {
        const std::filesystem::path missingSaved = oldDir / "original.wav";
        writeTextFile(altDir1 / "renamed.FLAC", "audio");

        const std::array search{altDir1};
        CHECK_FALSE(findRecordingFile(missingSaved, zeroSha, search, mockHash).has_value());

        const std::filesystem::path sameName = altDir1 / "original.wav";
        writeTextFile(sameName, "audio");
        const auto byName = findRecordingFile(missingSaved, zeroSha, search, mockHash);
        REQUIRE(byName.has_value());
        CHECK(*byName == sameName);
    }

    SECTION("default real SHA-256 hash function resolves renamed file on disk") {
        const std::filesystem::path source = oldDir / "song_take.wav";
        const std::filesystem::path moved = altDir1 / "take_renamed.opus";
        writeTextFile(source, "unique-recording-payload-12345");
        const auto realSha = ghostnote::audio::recordingFileSha256(source);
        REQUIRE(realSha.has_value());
        std::error_code ec;
        std::filesystem::remove(source, ec);
        writeTextFile(moved, "unique-recording-payload-12345");

        const std::array search{altDir1};
        const auto found = findRecordingFile(source, *realSha, search);
        REQUIRE(found.has_value());
        CHECK(*found == moved);
    }
}

TEST_CASE("RecordingSync: suggestSyncPointNear", "[audio][recording_sync]") {
    const std::array<double, 4> attacks{0.50, 1.25, 2.00, 3.40};

    CHECK_FALSE(suggestSyncPointNear({}, 1.0).has_value());

    const auto nearMid = suggestSyncPointNear(attacks, 1.18);
    REQUIRE(nearMid.has_value());
    CHECK_THAT(*nearMid, WithinAbs(1.25, kEps));

    const auto exact = suggestSyncPointNear(attacks, 2.00);
    REQUIRE(exact.has_value());
    CHECK_THAT(*exact, WithinAbs(2.00, kEps));

    CHECK_FALSE(suggestSyncPointNear(attacks, 2.50, 0.15).has_value());
    CHECK_FALSE(suggestSyncPointNear(attacks, 1.18, 0.05).has_value());
    CHECK_FALSE(
        suggestSyncPointNear(attacks, std::numeric_limits<double>::quiet_NaN()).has_value());
    CHECK_FALSE(suggestSyncPointNear(attacks, 1.25, -0.1).has_value());
}

TEST_CASE("RecordingSync: cross-platform external path parsing and relocation",
          "[audio][recording_sync]") {
    SECTION("crossPlatformBasename handles POSIX, Windows, and drive-prefixed paths") {
        CHECK(crossPlatformBasename("take.wav") == "take.wav");
        CHECK(crossPlatformBasename("/Users/artist/Audio/take.wav") == "take.wav");
        CHECK(crossPlatformBasename(R"(C:\Users\Artist\Audio\take.wav)") == "take.wav");
        CHECK(crossPlatformBasename("C:take.wav") == "take.wav");
        CHECK(crossPlatformBasename("D:") == "");
        CHECK(crossPlatformBasename(R"(sub\folder\)") == "");
        CHECK(crossPlatformBasename("") == "");
    }

    SECTION("parseExternalRecordingPath normalizes slashes and classifies relative/folder paths") {
        const ExternalRecordingPath winAbs =
            parseExternalRecordingPath(R"(C:\Users\Artist\Audio\take.wav)");
        CHECK(winAbs.portablePath == std::filesystem::path("C:/Users/Artist/Audio/take.wav"));
        CHECK_FALSE(winAbs.relative);
        CHECK_FALSE(winAbs.explicitFolder);
        CHECK(winAbs.basename == "take.wav");

        const ExternalRecordingPath winDriveRel = parseExternalRecordingPath("C:take.wav");
        CHECK_FALSE(winDriveRel.relative);
        CHECK_FALSE(winDriveRel.explicitFolder);
        CHECK(winDriveRel.basename == "take.wav");

        const ExternalRecordingPath posixAbs =
            parseExternalRecordingPath("/Users/artist/Audio/take.wav");
        CHECK_FALSE(posixAbs.relative);
        CHECK_FALSE(posixAbs.explicitFolder);
        CHECK(posixAbs.basename == "take.wav");

        const ExternalRecordingPath relSub = parseExternalRecordingPath(R"(audio\takes\take.wav)");
        CHECK(relSub.portablePath == std::filesystem::path("audio/takes/take.wav"));
        CHECK(relSub.relative);
        CHECK(relSub.explicitFolder);
        CHECK(relSub.basename == "take.wav");

        const ExternalRecordingPath bareRel = parseExternalRecordingPath("take.wav");
        CHECK(bareRel.relative);
        CHECK_FALSE(bareRel.explicitFolder);
        CHECK(bareRel.basename == "take.wav");
    }

    SECTION("findExternalRecordingFile relocates drive paths and honors explicitFolder") {
        const std::filesystem::path tempRoot =
            ghostnote::testing::temporaryPath("ghostnote_recording_sync_external");
        const ghostnote::testing::RemovedAfter cleanup(tempRoot);
        std::error_code ec;
        std::filesystem::remove_all(tempRoot, ec);
        std::filesystem::create_directories(tempRoot, ec);

        const std::filesystem::path scoreDir = tempRoot / "score";
        const std::filesystem::path subDir = scoreDir / "sub";
        const std::filesystem::path altDir = tempRoot / "alt";
        const std::filesystem::path takeBeside = scoreDir / "take.wav";
        const std::filesystem::path takeInSub = subDir / "nested.wav";
        const std::filesystem::path suggestedInAlt = altDir / "suggested.wav";
        writeTextFile(takeBeside, "beside");
        writeTextFile(takeInSub, "nested");
        writeTextFile(suggestedInAlt, "suggested");

        const std::array search{scoreDir, altDir};

        const auto winFound = findExternalRecordingFile(R"(C:\Users\Artist\Audio\take.wav)",
                                                        "recording.audio", scoreDir, search);
        REQUIRE(winFound.has_value());
        CHECK(*winFound == takeBeside);

        const auto driveRelFound =
            findExternalRecordingFile("C:take.wav", "recording.audio", scoreDir, search);
        REQUIRE(driveRelFound.has_value());
        CHECK(*driveRelFound == takeBeside);

        const auto suggestedFound =
            findExternalRecordingFile(R"(D:\Missing\other.wav)", "suggested.wav", scoreDir, search);
        REQUIRE(suggestedFound.has_value());
        CHECK(*suggestedFound == suggestedInAlt);

        const auto subFound =
            findExternalRecordingFile(R"(sub\nested.wav)", "take.wav", scoreDir, search);
        REQUIRE(subFound.has_value());
        CHECK(*subFound == takeInSub);

        // A relative path with an explicit parent folder must not silently fall back to
        // an unrelated file with the same basename or suggestedFilename in searchDirs.
        CHECK_FALSE(
            findExternalRecordingFile(R"(missing_sub\take.wav)", "suggested.wav", scoreDir, search)
                .has_value());
    }
}
