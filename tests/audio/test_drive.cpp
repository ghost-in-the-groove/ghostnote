// SPDX-License-Identifier: AGPL-3.0-or-later
// An amplifier's drive for clean sampled guitars (ADR-0203).
#include <ghostnote/audio/drive.hpp>
#include <ghostnote/core/instrument.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <numbers>
#include <span>
#include <vector>

using ghostnote::audio::Drive;
using ghostnote::audio::driveFor;
using ghostnote::audio::DriveKind;
using ghostnote::audio::driveName;
using ghostnote::audio::namesADrive;
using ghostnote::core::Instrument;
using ghostnote::core::InstrumentKind;

namespace {

constexpr double kRate = 48000.0;

std::vector<float> sine(double frequency, double amplitude, double seconds) {
    std::vector<float> out(static_cast<std::size_t>(seconds * kRate));
    for (std::size_t i = 0; i < out.size(); ++i) {
        out[i] = static_cast<float>(amplitude * std::sin(2.0 * std::numbers::pi * frequency *
                                                         static_cast<double>(i) / kRate));
    }
    return out;
}

// The amplitude of `frequency` in `x`, by the Goertzel algorithm.
double amplitudeAt(std::span<const float> x, double frequency) {
    const double w = 2.0 * std::numbers::pi * frequency / kRate;
    const double coefficient = 2.0 * std::cos(w);
    double s1 = 0.0;
    double s2 = 0.0;
    for (const float v : x) {
        const double s = static_cast<double>(v) + (coefficient * s1) - s2;
        s2 = s1;
        s1 = s;
    }
    const double power = (s1 * s1) + (s2 * s2) - (coefficient * s1 * s2);
    return 2.0 * std::sqrt(std::max(power, 0.0)) / static_cast<double>(x.size());
}

struct Harmonics {
    double second; // relative to the fundamental
    double third;
};

// The second and third harmonics of a sine of 220 Hz after `kind`, once the
// filters have settled.
Harmonics harmonicsOf(DriveKind kind) {
    std::vector<float> x = sine(220.0, 0.3, 1.1);
    Drive(kind, kRate).process(x);
    const std::span<const float> settled = std::span<const float>(x).subspan(4800, 48000);
    const double first = amplitudeAt(settled, 220.0);
    REQUIRE(first > 0.01);
    return {.second = amplitudeAt(settled, 440.0) / first,
            .third = amplitudeAt(settled, 660.0) / first};
}

} // namespace

TEST_CASE("drive: overdriven and distortion guitars are driven, nothing else", "[audio][drive]") {
    const auto with = [](int program, InstrumentKind kind = InstrumentKind::Fretted) {
        return driveFor(Instrument{.name = "Guitar", .kind = kind, .midiProgram = program});
    };
    CHECK(with(29) == DriveKind::Overdrive);
    CHECK(with(30) == DriveKind::Distortion);
    CHECK(with(30, InstrumentKind::Pitched) == DriveKind::Distortion);
    CHECK_FALSE(with(30, InstrumentKind::Percussion).has_value());
    for (const int program : {0, 24, 25, 27, 28, 31, 33}) {
        INFO(program);
        CHECK_FALSE(with(program).has_value());
    }
    CHECK(driveName(DriveKind::Overdrive) == "overdrive");
    CHECK(driveName(DriveKind::Distortion) == "distortion");
}

TEST_CASE("drive: a library whose name says it is driven is not driven twice", "[audio][drive]") {
    for (const char* name : {"Hi-Gain Lead", "crunch rhythm", "Overdriven Guitar", "DISTORTION",
                             "Big Muff fuzz", "high gain", "Dirty Strat"}) {
        INFO(name);
        CHECK(namesADrive(name));
    }
    for (const char* name :
         {"test-guitar", "Clean Electric Guitar", "FreePats Electric Guitar", "Nylon", ""}) {
        INFO(name);
        CHECK_FALSE(namesADrive(name));
    }
}

TEST_CASE("drive: a sine comes out with harmonics, the overdrive's even ones too",
          "[audio][drive]") {
    const Harmonics overdrive = harmonicsOf(DriveKind::Overdrive);
    const Harmonics distortion = harmonicsOf(DriveKind::Distortion);
    // A valve driven unevenly adds the second harmonic; a symmetric clipper
    // mostly odd ones, more of them the harder it is driven.
    CHECK(overdrive.second > 0.05);
    CHECK(overdrive.third > 0.05);
    CHECK(distortion.third > 0.15);
    CHECK(distortion.second < overdrive.second / 2.0);
}

TEST_CASE("drive: never past full scale, and silence stays silence", "[audio][drive]") {
    for (const DriveKind kind : {DriveKind::Overdrive, DriveKind::Distortion}) {
        Drive drive(kind, kRate);
        // A square wave of 82 Hz, ten times full scale, the DC blocker's worst.
        std::vector<float> loud(48000);
        for (std::size_t i = 0; i < loud.size(); ++i) {
            loud[i] = (i / 292) % 2 == 0 ? 10.0f : -10.0f;
        }
        drive.process(loud);
        CHECK(std::ranges::all_of(loud, [](float v) { return std::isfinite(v); }));
        CHECK(std::ranges::max(loud) <= 1.0f);
        CHECK(std::ranges::min(loud) >= -1.0f);
        CHECK(std::ranges::max(loud) > 0.1f);
        // A second of silence after it dies away to nothing, never to the
        // tiny numbers that slow a processor down.
        std::vector<float> quiet(48000, 0.0f);
        drive.process(quiet);
        CHECK(quiet.back() == 0.0f);

        std::vector<float> silence(4800, 0.0f);
        Drive(kind, kRate).process(silence);
        CHECK(std::ranges::all_of(silence, [](float v) { return v == 0.0f; }));
    }
}

TEST_CASE("drive: the output does not depend on how it is split, and reset forgets",
          "[audio][drive]") {
    const std::vector<float> input = sine(110.0, 0.4, 0.1);
    const auto driven = [&](std::size_t block) {
        Drive drive(DriveKind::Distortion, kRate);
        std::vector<float> x = input;
        for (std::size_t at = 0; at < x.size(); at += block) {
            drive.process(std::span(x).subspan(at, std::min(block, x.size() - at)));
        }
        return x;
    };
    const std::vector<float> whole = driven(input.size());
    CHECK(driven(1) == whole);
    CHECK(driven(7) == whole);
    CHECK(driven(256) == whole);

    Drive drive(DriveKind::Distortion, kRate);
    std::vector<float> first = sine(330.0, 0.5, 0.05);
    drive.process(first);
    drive.reset();
    std::vector<float> again = input;
    drive.process(again);
    CHECK(again == whole);
}

TEST_CASE("drive: asleep on silence, woken by the samples alone", "[audio][drive]") {
    // A note, a rest far longer than the drive's tail, a note: however the
    // frames are split, the same samples, and the rest silent once the tail
    // has rung out.
    std::vector<float> input = sine(110.0, 0.4, 0.05);
    const std::size_t rest = input.size();
    input.resize(rest + 9000, 0.0f);
    const std::vector<float> again = sine(220.0, 0.3, 0.05);
    input.insert(input.end(), again.begin(), again.end());
    const auto driven = [&](std::size_t block) {
        Drive drive(DriveKind::Overdrive, kRate);
        std::vector<float> x = input;
        for (std::size_t at = 0; at < x.size(); at += block) {
            drive.process(std::span(x).subspan(at, std::min(block, x.size() - at)));
        }
        return x;
    };
    const std::vector<float> whole = driven(input.size());
    CHECK(driven(1) == whole);
    CHECK(driven(64) == whole);
    CHECK(driven(441) == whole);
    CHECK(std::all_of(whole.begin() + static_cast<std::ptrdiff_t>(rest) + 8000,
                      whole.begin() + static_cast<std::ptrdiff_t>(rest) + 9000,
                      [](float x) { return x == 0.0f; }));
    CHECK(std::any_of(whole.end() - 1000, whole.end(), [](float x) { return x != 0.0f; }));
}
