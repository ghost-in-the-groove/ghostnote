// SPDX-License-Identifier: AGPL-3.0-or-later
// Loudness (ADR-0252): the integrated loudness of EBU Tech 3341's test
// signals, within the 0.1 LU it allows, at 48 and 44.1 kHz; and the gains an
// export is normalised by.
#include <ghostnote/audio/loudness.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <initializer_list>
#include <numbers>
#include <span>
#include <utility>
#include <vector>

using ghostnote::audio::loudnessGain;
using ghostnote::audio::LoudnessMeter;
using ghostnote::audio::peakGain;

namespace {

// A stereo sine of 1 kHz, the same in both channels, a part at each level in
// dBFS for so many seconds, fed to `meter` a tenth of a second at a time
// (odd lengths, to cross the meter's steps).
void feed(LoudnessMeter& meter, double rate,
          std::initializer_list<std::pair<double, double>> parts) {
    std::size_t frame = 0;
    for (const auto& [dbfs, seconds] : parts) {
        const double amplitude = std::pow(10.0, dbfs / 20.0);
        const auto frames = static_cast<std::size_t>(seconds * rate);
        std::vector<float> block;
        for (std::size_t done = 0; done < frames;) {
            const std::size_t count = std::min<std::size_t>(4411, frames - done);
            block.resize(2 * count);
            for (std::size_t i = 0; i < count; ++i, ++frame) {
                const auto sample =
                    static_cast<float>(amplitude * std::sin(2.0 * std::numbers::pi * 1000.0 *
                                                            static_cast<double>(frame) / rate));
                block[2 * i] = sample;
                block[(2 * i) + 1] = sample;
            }
            meter.add(block);
            done += count;
        }
    }
}

} // namespace

TEST_CASE("loudness: EBU Tech 3341's test signals measure what it says, within 0.1 LU") {
    const double rate = GENERATE(48000.0, 44100.0);
    INFO("rate " << rate);
    SECTION("a sine at -23 dBFS is -23 LUFS") {
        LoudnessMeter meter(rate);
        feed(meter, rate, {{-23.0, 20.0}});
        CHECK(meter.integrated() == Catch::Approx(-23.0).margin(0.1));
    }
    SECTION("a sine at -33 dBFS is -33 LUFS") {
        LoudnessMeter meter(rate);
        feed(meter, rate, {{-33.0, 20.0}});
        CHECK(meter.integrated() == Catch::Approx(-33.0).margin(0.1));
    }
    SECTION("the relative gate leaves out what is 13 dB quieter") {
        LoudnessMeter meter(rate);
        feed(meter, rate, {{-36.0, 10.0}, {-23.0, 60.0}, {-36.0, 10.0}});
        CHECK(meter.integrated() == Catch::Approx(-23.0).margin(0.1));
    }
    SECTION("the absolute gate leaves out what is under -70 LUFS") {
        LoudnessMeter meter(rate);
        feed(meter, rate,
             {{-72.0, 10.0}, {-36.0, 10.0}, {-23.0, 60.0}, {-36.0, 10.0}, {-72.0, 10.0}});
        CHECK(meter.integrated() == Catch::Approx(-23.0).margin(0.1));
    }
}

TEST_CASE("loudness: silence and less than a block have none") {
    LoudnessMeter meter(48000.0);
    CHECK(std::isinf(meter.integrated()));
    feed(meter, 48000.0, {{-20.0, 0.3}});
    CHECK(std::isinf(meter.integrated())); // under 400 ms
    LoudnessMeter quiet(48000.0);
    feed(quiet, 48000.0, {{-80.0, 5.0}});
    CHECK(std::isinf(quiet.integrated())); // all under the absolute gate
}

TEST_CASE("loudness: the gains that normalise to a peak or a loudness") {
    CHECK(peakGain(0.5f, 0.0) == Catch::Approx(2.0));
    CHECK(peakGain(1.0f, -6.0) == Catch::Approx(0.501187).epsilon(1e-5));
    CHECK(peakGain(0.0f, -1.0) == 1.0);
    // 9 LU up, the peak staying under -1 dBFS.
    CHECK(loudnessGain(-23.0, 0.1f, -14.0, -1.0) == Catch::Approx(std::pow(10.0, 9.0 / 20.0)));
    // A peak of 0.5 may rise 5 dB at most to -1 dBFS: the loudness falls short.
    CHECK(loudnessGain(-23.0, 0.5f, -14.0, -1.0) ==
          Catch::Approx(std::pow(10.0, -1.0 / 20.0) / 0.5));
    // Too loud: brought down.
    CHECK(loudnessGain(-8.0, 0.99f, -14.0, -1.0) == Catch::Approx(std::pow(10.0, -6.0 / 20.0)));
    CHECK(loudnessGain(-std::numeric_limits<double>::infinity(), 0.0f, -14.0, -1.0) == 1.0);
}

TEST_CASE("loudness: one channel alone is 3 dB under both", "[audio][loudness]") {
    // BS.1770 sums the channels' powers: a sine at -23 dBFS in the left
    // channel only is -26 LUFS.
    constexpr double kRate = 48000.0;
    LoudnessMeter meter(kRate);
    std::vector<float> block(2 * 48000);
    const double amplitude = std::pow(10.0, -23.0 / 20.0);
    for (int second = 0; second < 10; ++second) {
        for (std::size_t i = 0; i < 48000; ++i) {
            const double t = static_cast<double>((static_cast<std::size_t>(second) * 48000) + i);
            block[2 * i] = static_cast<float>(
                amplitude * std::sin(2.0 * std::numbers::pi * 1000.0 * t / kRate));
            block[(2 * i) + 1] = 0.0f;
        }
        meter.add(block);
    }
    CHECK(meter.integrated() == Catch::Approx(-26.01).margin(0.1));
}

TEST_CASE("loudness: the true peak finds the peaks between the samples", "[audio][loudness]") {
    using ghostnote::audio::TruePeakMeter;
    constexpr double kRate = 48000.0;
    // A stereo sine of `amplitude` at `frequency` from `phase`, a second
    // long, faded in and out over 10 ms (a sine cut off at once rings past
    // its own peak), fed in blocks of 1001 frames, the right side at half.
    const auto measured = [&](double frequency, double amplitude, double phase) {
        TruePeakMeter meter;
        std::vector<float> all;
        constexpr std::size_t kFrames = 48000;
        constexpr std::size_t kFade = 480;
        for (std::size_t i = 0; i < kFrames; ++i) {
            const std::size_t edge = std::min(i, kFrames - 1 - i);
            const double fade =
                edge >= kFade ? 1.0
                              : 0.5 - (0.5 * std::cos(std::numbers::pi * static_cast<double>(edge) /
                                                      static_cast<double>(kFade)));
            const double x =
                fade * amplitude *
                std::sin((2.0 * std::numbers::pi * frequency * static_cast<double>(i) / kRate) +
                         phase);
            all.push_back(static_cast<float>(x));
            all.push_back(static_cast<float>(x / 2.0));
        }
        for (std::size_t at = 0; at < all.size(); at += 2002) {
            meter.add(std::span<const float>(all).subspan(
                at, std::min<std::size_t>(2002, all.size() - at)));
        }
        return 20.0 * std::log10(static_cast<double>(meter.peak()));
    };
    // EBU Tech 3341's kind of cases: a 1 kHz sine at -6 dBFS reads -6 dBTP;
    // a sine at a quarter of the rate sampled 45 degrees off its peaks,
    // whose samples read -9 dBFS, reads -6 dBTP.
    CHECK(measured(1000.0, 0.5, 0.0) == Catch::Approx(-6.02).margin(0.05));
    CHECK(measured(kRate / 4.0, 0.5, std::numbers::pi / 4.0) == Catch::Approx(-6.02).margin(0.05));
    CHECK(measured(kRate / 6.0, 0.5, 0.2) == Catch::Approx(-6.02).margin(0.05));
    // A lone sample at 0.45 first, then that quarter-rate sine: its samples
    // (0.354) stay under the first one, its peaks between them (0.5) do not.
    TruePeakMeter later;
    std::vector<float> spike(2 * 4800, 0.0f);
    spike[2 * 100] = 0.45f;
    later.add(spike);
    std::vector<float> sine;
    for (std::size_t i = 0; i < 4800; ++i) {
        const double fade = std::min(1.0, static_cast<double>(std::min(i, 4799 - i)) / 480.0);
        const auto x = static_cast<float>(
            fade * 0.5 *
            std::sin((std::numbers::pi / 2.0 * static_cast<double>(i)) + (std::numbers::pi / 4.0)));
        sine.push_back(x);
        sine.push_back(x);
    }
    later.add(sine);
    CHECK(static_cast<double>(later.peak()) == Catch::Approx(0.5).margin(0.003));
    // However the frames are split, the same reading to the bit.
    TruePeakMeter whole;
    whole.add(sine);
    for (const std::size_t frames :
         {std::size_t{1}, std::size_t{3}, std::size_t{7}, std::size_t{65}}) {
        TruePeakMeter split;
        for (std::size_t at = 0; at < sine.size(); at += 2 * frames) {
            split.add(std::span<const float>(sine).subspan(
                at, std::min<std::size_t>(2 * frames, sine.size() - at)));
        }
        CHECK(split.peak() == whole.peak());
    }
    // Silence reads nothing.
    TruePeakMeter silent;
    const std::vector<float> zeros(9600, 0.0f);
    silent.add(zeros);
    CHECK(silent.peak() == 0.0f);
}
