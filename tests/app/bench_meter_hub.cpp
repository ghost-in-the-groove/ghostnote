// SPDX-License-Identifier: AGPL-3.0-or-later
// The meter hub's tick (ADR-0413, section 4): hidden from CTest, run by
// `python scripts/ghostnote.py bench -- "Meter hub benchmarks"`. A song plays
// through a device of the benchmark's own, a thirtieth of a second between
// ticks as the timer gives them, and each tick that reads 1, 2 or 4 points is
// timed on its own.
#include <ghostnote/audio/audio_source.hpp>
#include <ghostnote/audio/output_device.hpp>
#include <ghostnote/audio/reverb.hpp>
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/compressor_curve.hpp>
#include <ghostnote/core/delay_repeats.hpp>
#include <ghostnote/core/saturation_curve.hpp>

#include "audio_controller.hpp"
#include "compressor_geometry.hpp"
#include "delay_geometry.hpp"
#include "effect_chain_editor.hpp"
#include "geometry_node.hpp"
#include "meter_hub.hpp"
#include "multiband_geometry.hpp"
#include "reverb_geometry.hpp"
#include "saturation_geometry.hpp"
#include "score_document.hpp"
#include "track_card.hpp"
#include "transient_geometry.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <memory>
#include <numeric>
#include <span>
#include <string>
#include <vector>

namespace {

using ghostnote::audio::MeterPoint;

// A device that plays its source only when told to.
class BenchDevice final : public ghostnote::audio::OutputDevice {
public:
    void play(double seconds) {
        if (source_ == nullptr) {
            return;
        }
        auto frames = static_cast<std::size_t>(std::lround(seconds * 48000.0));
        std::array<float, 512> left{};
        std::array<float, 512> right{};
        while (frames > 0) {
            const std::size_t n = std::min(frames, left.size());
            source_->render(std::span(left).first(n), std::span(right).first(n));
            frames -= n;
        }
    }

    std::expected<void, std::string>
    open(const ghostnote::audio::OutputDeviceChoice& /*device*/) override {
        open_ = true;
        return {};
    }
    std::vector<ghostnote::audio::OutputDeviceInfo> outputDevices() override { return {}; }
    [[nodiscard]] std::string deviceDescription() const override { return "Bench"; }
    [[nodiscard]] double sampleRate() const override { return open_ ? 48000.0 : 0.0; }
    void setSource(ghostnote::audio::AudioSource* source) override { source_ = source; }
    void playTone(double /*frequencyHz*/, double /*seconds*/) noexcept override {}
    void stop() noexcept override {}
    [[nodiscard]] bool isPlaying() const noexcept override { return false; }
    [[nodiscard]] ghostnote::audio::BlockTiming blockTiming() const override { return {}; }
    void resetBlockTiming() noexcept override {}

private:
    bool open_ = false;
    ghostnote::audio::AudioSource* source_ = nullptr;
};

template <typename Done>
bool settle(Done done) {
    QElapsedTimer clock;
    clock.start();
    while (!done() && clock.elapsed() < 10000) {
        QCoreApplication::processEvents();
    }
    return done();
}

double microseconds(std::chrono::nanoseconds time) {
    return static_cast<double>(time.count()) / 1000.0;
}

} // namespace

TEST_CASE("Meter hub benchmarks", "[!benchmark][app][meters][.]") {
    auto made = std::make_unique<BenchDevice>();
    BenchDevice& device = *made;
    ghostnote::app::ScoreDocument score;
    AudioController audio([&made] { return std::move(made); });
    score.newSong(QStringLiteral("electric-guitar"));
    audio.setDocument(&score);
    REQUIRE(settle([&score] { return !score.busy() && score.sequence() != nullptr; }));
    // A note in each of the first measures, so that the meters read sound.
    for (int measure = 0; measure < 4; ++measure) {
        score.caretToMeasure(measure);
        score.typeDigit(5);
        REQUIRE(settle([&score] { return !score.busy(); }));
    }
    ghostnote::app::MeterHub hub;
    hub.setTransport(&audio);
    audio.togglePlayback();
    REQUIRE(settle([&audio] { return audio.playingSong(); }));

    const std::array points{MeterPoint::master(), MeterPoint::ofTrack(0),
                            MeterPoint::ofBus(ghostnote::core::Bus::Reverb),
                            MeterPoint::ofBus(ghostnote::core::Bus::Delay)};
    constexpr int kTicks = 240;
    std::printf("\nMeter hub: one tick (a thirtieth of a second of sound read), %d ticks\n",
                kTicks);
    for (const std::size_t count : {std::size_t{1}, std::size_t{2}, std::size_t{4}}) {
        for (std::size_t p = 0; p < count; ++p) {
            hub.ask(points[p]);
        }
        REQUIRE(hub.running());
        std::vector<double> ticks;
        for (int t = 0; t < kTicks; ++t) {
            if (t % 60 == 0) {
                audio.seek(0.0); // the notes again, not the silence after them
                QCoreApplication::processEvents();
            }
            device.play(static_cast<double>(ghostnote::app::MeterHub::kInterval) / 1000.0);
            hub.tick();
            ticks.push_back(microseconds(hub.lastTick()));
        }
        std::ranges::sort(ticks);
        const double mean =
            std::accumulate(ticks.begin(), ticks.end(), 0.0) / static_cast<double>(ticks.size());
        std::printf("  %zu point(s): median %.1f us, mean %.1f us, 95th %.1f us, most %.1f us\n",
                    count, ticks[ticks.size() / 2], mean, ticks[(ticks.size() * 95) / 100],
                    ticks.back());
        for (std::size_t p = 0; p < count; ++p) {
            hub.letGo(points[p]);
        }
        CHECK(hub.meters() == 0);
    }
}

// The equaliser's view (ADR-0424): the Effects tab's two points (the chain's
// and the master), then the same with the spectra before and after an
// equaliser, the tick timed as above.
TEST_CASE("Meter hub benchmarks: an equaliser's spectra", "[!benchmark][app][meters][eq][.]") {
    auto made = std::make_unique<BenchDevice>();
    BenchDevice& device = *made;
    ghostnote::app::ScoreDocument score;
    AudioController audio([&made] { return std::move(made); });
    score.newSong(QStringLiteral("electric-guitar"));
    audio.setDocument(&score);
    REQUIRE(settle([&score] { return !score.busy() && score.sequence() != nullptr; }));
    for (int measure = 0; measure < 4; ++measure) {
        score.caretToMeasure(measure);
        score.typeDigit(5);
        REQUIRE(settle([&score] { return !score.busy(); }));
    }
    ghostnote::app::EffectChainEditor chain;
    chain.setDocument(&score);
    REQUIRE(chain.add(QStringLiteral("eq")));
    REQUIRE(settle([&score] { return !score.busy(); }));
    const auto id = static_cast<ghostnote::core::EffectId>(chain.currentId());
    const auto place = ghostnote::core::ChainPlace::ofTrack(0);
    ghostnote::app::MeterHub hub;
    hub.setTransport(&audio);
    audio.togglePlayback();
    REQUIRE(settle([&audio] { return audio.playingSong(); }));

    constexpr int kTicks = 240;
    std::printf("\nMeter hub: one tick with an equaliser's view, %d ticks\n", kTicks);
    const auto measure = [&](const char* what) {
        std::vector<double> ticks;
        for (int t = 0; t < kTicks; ++t) {
            if (t % 60 == 0) {
                audio.seek(0.0);
                QCoreApplication::processEvents();
            }
            device.play(static_cast<double>(ghostnote::app::MeterHub::kInterval) / 1000.0);
            hub.tick();
            ticks.push_back(microseconds(hub.lastTick()));
        }
        std::ranges::sort(ticks);
        const double mean =
            std::accumulate(ticks.begin(), ticks.end(), 0.0) / static_cast<double>(ticks.size());
        std::printf("  %s: median %.1f us, mean %.1f us, 95th %.1f us\n", what,
                    ticks[ticks.size() / 2], mean, ticks[(ticks.size() * 95) / 100]);
    };
    hub.ask(MeterPoint::ofTrack(0));
    hub.ask(MeterPoint::master());
    measure("the chain's point and the master");
    hub.ask(MeterPoint::before(place, id), true);
    hub.ask(MeterPoint::after(place, id), true);
    measure("the same and the spectra before and after the eq");
    hub.letGo(MeterPoint::before(place, id), true);
    hub.letGo(MeterPoint::after(place, id), true);
    hub.letGo(MeterPoint::ofTrack(0));
    hub.letGo(MeterPoint::master());
    CHECK(hub.meters() == 0);
}

// The compressor's view (ADR-0442): the hub's tick with the chain's point and
// the two points inside the chain, then what a frame writes (the history's
// and the transfer display's vertices) and what a value moved costs core.
TEST_CASE("Meter hub benchmarks: a compressor's view", "[!benchmark][app][meters][compressor][.]") {
    auto made = std::make_unique<BenchDevice>();
    BenchDevice& device = *made;
    ghostnote::app::ScoreDocument score;
    AudioController audio([&made] { return std::move(made); });
    score.newSong(QStringLiteral("electric-guitar"));
    audio.setDocument(&score);
    REQUIRE(settle([&score] { return !score.busy() && score.sequence() != nullptr; }));
    for (int measure = 0; measure < 4; ++measure) {
        score.caretToMeasure(measure);
        score.typeDigit(5);
        REQUIRE(settle([&score] { return !score.busy(); }));
    }
    ghostnote::app::EffectChainEditor chain;
    chain.setDocument(&score);
    REQUIRE(chain.add(QStringLiteral("compressor")));
    REQUIRE(settle([&score] { return !score.busy(); }));
    const auto id = static_cast<ghostnote::core::EffectId>(chain.currentId());
    const auto place = ghostnote::core::ChainPlace::ofTrack(0);
    ghostnote::app::MeterHub hub;
    hub.setTransport(&audio);
    audio.togglePlayback();
    REQUIRE(settle([&audio] { return audio.playingSong(); }));

    constexpr int kTicks = 240;
    std::printf("\nMeter hub: one tick with a compressor's view, %d ticks\n", kTicks);
    const auto measure = [&](const char* what) {
        std::vector<double> ticks;
        for (int t = 0; t < kTicks; ++t) {
            if (t % 60 == 0) {
                audio.seek(0.0);
                QCoreApplication::processEvents();
            }
            device.play(static_cast<double>(ghostnote::app::MeterHub::kInterval) / 1000.0);
            hub.tick();
            ticks.push_back(microseconds(hub.lastTick()));
        }
        std::ranges::sort(ticks);
        const double mean =
            std::accumulate(ticks.begin(), ticks.end(), 0.0) / static_cast<double>(ticks.size());
        std::printf("  %s: median %.1f us, mean %.1f us, 95th %.1f us\n", what,
                    ticks[ticks.size() / 2], mean, ticks[(ticks.size() * 95) / 100]);
    };
    hub.ask(MeterPoint::ofTrack(0));
    hub.ask(MeterPoint::master());
    measure("the chain's point and the master");
    hub.ask(MeterPoint::before(place, id));
    hub.ask(MeterPoint::after(place, id));
    measure("the same and the points before and after the compressor");
    hub.letGo(MeterPoint::before(place, id));
    hub.letGo(MeterPoint::after(place, id));
    hub.letGo(MeterPoint::ofTrack(0));
    hub.letGo(MeterPoint::master());
    CHECK(hub.meters() == 0);

    // A frame: the history full, written into its nodes as a paint does, and
    // the transfer display's curve, dot and guides.
    ghostnote::app::LevelHistory history;
    for (std::size_t i = 0; i < ghostnote::app::LevelHistory::kSamples; ++i) {
        history.push({.input = -20.0f + static_cast<float>(i % 17),
                      .output = -24.0f + static_cast<float>(i % 11),
                      .reduction = static_cast<float>(i % 9)});
    }
    std::vector<ghostnote::app::ArcVertex> vertices;
    QSGGeometryNode* node = ghostnote::app::newGeometryNode(QSGGeometry::DrawTriangleStrip);
    const QColor colour(0x40, 0x80, 0xc0, 0x80);
    constexpr int kFrames = 2000;
    const auto time = [&](auto&& work) {
        std::vector<double> times;
        for (int i = 0; i < kFrames; ++i) {
            const auto start = std::chrono::steady_clock::now();
            work();
            times.push_back(microseconds(std::chrono::steady_clock::now() - start));
        }
        std::ranges::sort(times);
        return times[times.size() / 2];
    };
    using ghostnote::app::LevelSeries;
    const double historyFrame = time([&] {
        for (const LevelSeries series :
             {LevelSeries::Input, LevelSeries::Output, LevelSeries::Reduction}) {
            vertices.clear();
            ghostnote::app::appendHistoryArea(vertices, history, series, 480.0, 200.0);
            ghostnote::app::fillGeometryNode(node, vertices, colour);
        }
        vertices.clear();
        ghostnote::app::appendHistoryLine(vertices, history, LevelSeries::Output, 480.0, 200.0,
                                          1.5);
        ghostnote::app::fillGeometryNode(node, vertices, colour);
    });
    const ghostnote::app::CompressorAxes axes{.width = 200.0, .height = 200.0, .top = 0.0};
    ghostnote::core::CompressorCurve curve;
    const auto effect = ghostnote::core::Effect::of(ghostnote::core::EffectKind::Compressor);
    static_cast<void>(curve.take(effect.values));
    const double dotFrame = time([&] {
        vertices.clear();
        ghostnote::app::appendLevelGuides(vertices, axes, 120.0, 80.0);
        ghostnote::app::fillGeometryNode(node, vertices, colour);
        vertices.clear();
        ghostnote::app::appendDisc(vertices, 120.0, 80.0, 3.5);
        ghostnote::app::fillGeometryNode(node, vertices, colour);
    });
    const double curveFrame = time([&] {
        vertices.clear();
        ghostnote::app::appendTransferCurve(vertices, curve.output(), axes, 1.75);
        ghostnote::app::fillGeometryNode(node, vertices, colour);
    });
    // A value moved: core works the curve out again; one it does not depend on.
    auto moved = effect.values;
    double threshold = -30.0;
    const double take = time([&] {
        threshold = threshold < -20.0 ? threshold + 0.1 : -40.0;
        moved[ghostnote::core::CompressorParameter::kThreshold] = threshold;
        static_cast<void>(curve.take(moved));
    });
    const double untouched = time([&] {
        moved[ghostnote::core::CompressorParameter::kAttack] += 0.001;
        static_cast<void>(curve.take(moved));
    });
    std::printf("Compressor view, median of %d: history written %.1f us (4 nodes, 240 samples),"
                " dot and guides %.1f us, curve %.1f us, curve worked out %.1f us,"
                " value it does not depend on %.2f us\n",
                kFrames, historyFrame, dotFrame, curveFrame, take, untouched);
    delete node;
}

// The saturation's view (ADR-0444): the hub's tick with the chain's point and
// the one before the saturation, then what a frame writes (the curve, the dot
// and guides, the harmonics' bars) and what a value moved costs core.
TEST_CASE("Meter hub benchmarks: a saturation's view", "[!benchmark][app][meters][saturation][.]") {
    auto made = std::make_unique<BenchDevice>();
    BenchDevice& device = *made;
    ghostnote::app::ScoreDocument score;
    AudioController audio([&made] { return std::move(made); });
    score.newSong(QStringLiteral("electric-guitar"));
    audio.setDocument(&score);
    REQUIRE(settle([&score] { return !score.busy() && score.sequence() != nullptr; }));
    for (int measure = 0; measure < 4; ++measure) {
        score.caretToMeasure(measure);
        score.typeDigit(5);
        REQUIRE(settle([&score] { return !score.busy(); }));
    }
    ghostnote::app::EffectChainEditor chain;
    chain.setDocument(&score);
    REQUIRE(chain.add(QStringLiteral("saturation")));
    REQUIRE(settle([&score] { return !score.busy(); }));
    const auto id = static_cast<ghostnote::core::EffectId>(chain.currentId());
    const auto place = ghostnote::core::ChainPlace::ofTrack(0);
    ghostnote::app::MeterHub hub;
    hub.setTransport(&audio);
    audio.togglePlayback();
    REQUIRE(settle([&audio] { return audio.playingSong(); }));

    constexpr int kTicks = 240;
    std::printf("\nMeter hub: one tick with a saturation's view, %d ticks\n", kTicks);
    const auto measure = [&](const char* what) {
        std::vector<double> ticks;
        for (int t = 0; t < kTicks; ++t) {
            if (t % 60 == 0) {
                audio.seek(0.0);
                QCoreApplication::processEvents();
            }
            device.play(static_cast<double>(ghostnote::app::MeterHub::kInterval) / 1000.0);
            hub.tick();
            ticks.push_back(microseconds(hub.lastTick()));
        }
        std::ranges::sort(ticks);
        const double mean =
            std::accumulate(ticks.begin(), ticks.end(), 0.0) / static_cast<double>(ticks.size());
        std::printf("  %s: median %.1f us, mean %.1f us, 95th %.1f us\n", what,
                    ticks[ticks.size() / 2], mean, ticks[(ticks.size() * 95) / 100]);
    };
    hub.ask(MeterPoint::ofTrack(0));
    hub.ask(MeterPoint::master());
    measure("the chain's point and the master");
    hub.ask(MeterPoint::before(place, id));
    measure("the same and the level before the saturation");
    hub.letGo(MeterPoint::before(place, id));
    hub.letGo(MeterPoint::ofTrack(0));
    hub.letGo(MeterPoint::master());
    CHECK(hub.meters() == 0);

    std::vector<ghostnote::app::ArcVertex> vertices;
    QSGGeometryNode* node = ghostnote::app::newGeometryNode(QSGGeometry::DrawTriangleStrip);
    const QColor colour(0x40, 0x80, 0xc0, 0x80);
    constexpr int kFrames = 2000;
    const auto time = [&](auto&& work) {
        std::vector<double> times;
        for (int i = 0; i < kFrames; ++i) {
            const auto start = std::chrono::steady_clock::now();
            work();
            times.push_back(microseconds(std::chrono::steady_clock::now() - start));
        }
        std::ranges::sort(times);
        return times[times.size() / 2];
    };
    const ghostnote::app::SaturationAxes axes{.width = 200.0, .height = 200.0, .top = 2.0};
    ghostnote::core::SaturationCurve curve;
    ghostnote::core::SaturationHarmonics harmonics;
    auto effect = ghostnote::core::Effect::of(ghostnote::core::EffectKind::Saturation);
    static_cast<void>(curve.take(effect.values, ghostnote::core::SaturationBand::Mid));
    static_cast<void>(harmonics.take(curve.shape(), -12.0));
    const double dotFrame = time([&] {
        vertices.clear();
        ghostnote::app::appendSaturationGuides(vertices, axes, 120.0, 80.0);
        ghostnote::app::fillGeometryNode(node, vertices, colour);
        vertices.clear();
        ghostnote::app::appendDisc(vertices, 120.0, 80.0, 3.5);
        ghostnote::app::fillGeometryNode(node, vertices, colour);
        vertices.clear();
        ghostnote::app::appendDisc(vertices, 80.0, 120.0, 3.5);
        ghostnote::app::fillGeometryNode(node, vertices, colour);
    });
    const double curveFrame = time([&] {
        vertices.clear();
        ghostnote::app::appendSaturationCurve(vertices, curve.output(), axes, 1.75);
        ghostnote::app::fillGeometryNode(node, vertices, colour);
    });
    const double barsFrame = time([&] {
        vertices.clear();
        ghostnote::app::appendHarmonicBars(vertices, harmonics.levels(), 0, 8, 200.0, 120.0);
        ghostnote::app::fillGeometryNode(node, vertices, colour);
    });
    // A value moved: core works the curve and the harmonics out again; one
    // they do not depend on.
    double drive = 6.0;
    const double take = time([&] {
        drive = drive < 36.0 ? drive + 0.1 : 6.0;
        effect.values[ghostnote::core::SaturationParameter::kDrive] = drive;
        static_cast<void>(curve.take(effect.values, ghostnote::core::SaturationBand::Mid));
    });
    double level = -30.0;
    const double harmonicsTake = time([&] {
        level = level < -6.0 ? level + 0.5 : -30.0;
        static_cast<void>(harmonics.take(curve.shape(), level));
    });
    const double untouched = time([&] {
        effect.values[ghostnote::core::SaturationParameter::kTone] += 0.001;
        static_cast<void>(curve.take(effect.values, ghostnote::core::SaturationBand::Mid));
    });
    std::printf("Saturation view, median of %d: dot and guides %.1f us, curve %.1f us (513"
                " points), harmonics' bars %.1f us, curve worked out %.1f us, harmonics worked"
                " out %.1f us, value it does not depend on %.2f us\n",
                kFrames, dotFrame, curveFrame, barsFrame, take, harmonicsTake, untouched);
    delete node;
}

// The reverb's and the delay's views (ADR-0446): what a frame writes (the decay
// curve, the tail's lines, the repeats' bars) and what a value moved costs
// the audio and core libraries. Neither view asks the hub for a point.
TEST_CASE("Reverb and delay view benchmarks", "[!benchmark][app][reverb][delay][.]") {
    std::vector<ghostnote::app::ArcVertex> vertices;
    QSGGeometryNode* node = ghostnote::app::newGeometryNode(QSGGeometry::DrawTriangleStrip);
    const QColor colour(0x40, 0x80, 0xc0, 0x80);
    constexpr int kFrames = 2000;
    const auto time = [&](auto&& work) {
        std::vector<double> times;
        for (int i = 0; i < kFrames; ++i) {
            const auto start = std::chrono::steady_clock::now();
            work();
            times.push_back(microseconds(std::chrono::steady_clock::now() - start));
        }
        std::ranges::sort(times);
        return times[times.size() / 2];
    };
    using ghostnote::core::EffectKind;
    auto reverb = ghostnote::core::Effect::of(EffectKind::Reverb);
    const ghostnote::app::DecayAxes decay{.width = 300.0, .height = 120.0};
    std::vector<double> frequencies(ghostnote::app::kDecayPoints + 3);
    for (std::size_t i = 0; i < ghostnote::app::kDecayPoints; ++i) {
        frequencies[i] = ghostnote::app::decayPointHz(i);
    }
    frequencies[ghostnote::app::kDecayPoints] = 100.0;
    frequencies[ghostnote::app::kDecayPoints + 1] = 1000.0;
    frequencies[ghostnote::app::kDecayPoints + 2] = 8000.0;
    std::vector<double> seconds(frequencies.size());
    std::vector<float> curve(ghostnote::app::kDecayPoints);
    const double decayWorked = time([&] {
        reverb.values[ghostnote::core::ReverbParameter::kDecay] += 0.01;
        ghostnote::audio::reverbDecayCurve(reverb, 48000.0, frequencies, seconds);
    });
    for (std::size_t i = 0; i < curve.size(); ++i) {
        curve[i] = static_cast<float>(seconds[i]);
    }
    const double oneFrequency =
        time([&] { static_cast<void>(ghostnote::audio::reverbDecay(reverb, 48000.0, 1000.0)); });
    const double curveFrame = time([&] {
        vertices.clear();
        ghostnote::app::appendDecayCurve(vertices, curve, decay, 1.75);
        ghostnote::app::fillGeometryNode(node, vertices, colour);
    });
    const double crossoverFrame = time([&] {
        vertices.clear();
        const std::array<double, 2> crossovers{250.0, 4000.0};
        ghostnote::app::appendCrossovers(vertices, decay, crossovers, 1.0);
        ghostnote::app::fillGeometryNode(node, vertices, colour);
    });
    const ghostnote::app::TailAxes tail{.width = 300.0, .height = 120.0, .span = 5.0};
    const double tailFrame = time([&] {
        vertices.clear();
        ghostnote::app::appendTailGrid(vertices, tail, 1.0);
        ghostnote::app::appendTailGap(vertices, tail, 0.01);
        ghostnote::app::fillGeometryNode(node, vertices, colour);
    });
    const double untouched = time([&] {
        reverb.values[ghostnote::core::ReverbParameter::kMix] += 0.001;
        static_cast<void>(reverb.values[ghostnote::core::ReverbParameter::kMix]);
    });
    std::printf(
        "Reverb view, median of %d: the curve worked out for a value moved (%zu frequencies) %.1f "
        "us,"
        " one frequency %.1f us, the curve's strip %.1f us, the crossovers %.1f us, the tail's grid"
        " and gap %.1f us (a value it does not depend on is not worked out: %.2f us to compare)\n",
        kFrames, frequencies.size(), decayWorked, oneFrequency, curveFrame, crossoverFrame,
        tailFrame, untouched);

    auto delay = ghostnote::core::Effect::of(EffectKind::Delay);
    delay.values[ghostnote::core::DelayParameter::kFeedback] = 60.0;
    delay.values[ghostnote::core::DelayParameter::kMode] = 1.0;
    delay.values[ghostnote::core::DelayParameter::kHighCut] = 4000.0;
    ghostnote::core::DelayRepeats repeats;
    static_cast<void>(repeats.take(delay.values, 2.0));
    const ghostnote::app::RepeatAxes axes{
        .width = 600.0, .height = 120.0, .span = 8.0, .beat = 0.5};
    double feedback = 20.0;
    const double repeatsWorked = time([&] {
        feedback = feedback < 90.0 ? feedback + 0.1 : 20.0;
        delay.values[ghostnote::core::DelayParameter::kFeedback] = feedback;
        static_cast<void>(repeats.take(delay.values, 2.0));
    });
    const double sameTake = time([&] {
        delay.values[ghostnote::core::DelayParameter::kWidth] += 0.001;
        static_cast<void>(repeats.take(delay.values, 2.0));
    });
    const double barsFrame = time([&] {
        vertices.clear();
        ghostnote::app::appendRepeatBars(vertices, repeats.repeats(), axes, false);
        ghostnote::app::appendRepeatBars(vertices, repeats.repeats(), axes, true);
        ghostnote::app::fillGeometryNode(node, vertices, colour);
    });
    const double ticksFrame = time([&] {
        vertices.clear();
        ghostnote::app::appendRepeatTicks(vertices, repeats.repeats(), axes, true);
        ghostnote::app::appendRepeatTicks(vertices, repeats.repeats(), axes, false);
        ghostnote::app::fillGeometryNode(node, vertices, colour);
    });
    const double gridFrame = time([&] {
        vertices.clear();
        ghostnote::app::appendRepeatGrid(vertices, axes, 1.0);
        ghostnote::app::fillGeometryNode(node, vertices, colour);
    });
    std::printf(
        "Delay view, median of %d: the repeats worked out for a value moved (%zu repeats)"
        " %.1f us, a value they do not depend on %.2f us, the bars (both sides) %.1f us, the"
        " ticks %.1f us, the grid %.1f us\n",
        kFrames, repeats.repeats().size(), repeatsWorked, sameTake, barsFrame, ticksFrame,
        gridFrame);
    delete node;
}

TEST_CASE("Meter hub benchmarks: a transient shaper's view and the limiter's numbers",
          "[!benchmark][app][meters][transient-shaper][limiter][.]") {
    auto made = std::make_unique<BenchDevice>();
    BenchDevice& device = *made;
    ghostnote::app::ScoreDocument score;
    AudioController audio([&made] { return std::move(made); });
    score.newSong(QStringLiteral("electric-guitar"));
    audio.setDocument(&score);
    REQUIRE(settle([&score] { return !score.busy() && score.sequence() != nullptr; }));
    for (int measure = 0; measure < 4; ++measure) {
        score.caretToMeasure(measure);
        score.typeDigit(5);
        REQUIRE(settle([&score] { return !score.busy(); }));
    }
    ghostnote::app::EffectChainEditor chain;
    chain.setDocument(&score);
    REQUIRE(chain.add(QStringLiteral("transient-shaper")));
    REQUIRE(settle([&score] { return !score.busy(); }));
    const auto id = static_cast<ghostnote::core::EffectId>(chain.currentId());
    const auto place = ghostnote::core::ChainPlace::ofTrack(0);
    ghostnote::app::MeterHub hub;
    hub.setTransport(&audio);
    audio.togglePlayback();
    REQUIRE(settle([&audio] { return audio.playingSong(); }));

    constexpr int kTicks = 240;
    std::printf("\nMeter hub: one tick with a transient shaper's view, %d ticks\n", kTicks);
    const auto measure = [&](const char* what) {
        std::vector<double> ticks;
        for (int t = 0; t < kTicks; ++t) {
            if (t % 60 == 0) {
                audio.seek(0.0);
                QCoreApplication::processEvents();
            }
            device.play(static_cast<double>(ghostnote::app::MeterHub::kInterval) / 1000.0);
            hub.tick();
            ticks.push_back(microseconds(hub.lastTick()));
        }
        std::ranges::sort(ticks);
        const double mean =
            std::accumulate(ticks.begin(), ticks.end(), 0.0) / static_cast<double>(ticks.size());
        std::printf("  %s: median %.1f us, mean %.1f us, 95th %.1f us\n", what,
                    ticks[ticks.size() / 2], mean, ticks[(ticks.size() * 95) / 100]);
    };
    hub.ask(MeterPoint::ofTrack(0));
    hub.ask(MeterPoint::master());
    measure("the chain's point and the master");
    hub.ask(MeterPoint::before(place, id));
    measure("the same and the point before the shaper");
    hub.listen(MeterPoint::before(place, id),
               ghostnote::audio::FollowerSettings{
                   .speed = 100.0, .link = 100.0, .attack = 9.0, .sustain = -6.0});
    measure("the same with the followers run over it");
    hub.listen(MeterPoint::before(place, id), std::nullopt);
    hub.letGo(MeterPoint::before(place, id));
    hub.letGo(MeterPoint::ofTrack(0));
    hub.letGo(MeterPoint::master());
    CHECK(hub.meters() == 0);

    std::vector<ghostnote::app::ArcVertex> vertices;
    QSGGeometryNode* node = ghostnote::app::newGeometryNode(QSGGeometry::DrawTriangleStrip);
    const QColor colour(0x40, 0x80, 0xc0, 0x80);
    constexpr int kFrames = 2000;
    const auto time = [&](auto&& work) {
        std::vector<double> times;
        for (int i = 0; i < kFrames; ++i) {
            const auto start = std::chrono::steady_clock::now();
            work();
            times.push_back(microseconds(std::chrono::steady_clock::now() - start));
        }
        std::ranges::sort(times);
        return times[times.size() / 2];
    };
    ghostnote::app::FollowerHistory history;
    for (std::size_t i = 0; i < ghostnote::app::FollowerHistory::kSamples; ++i) {
        const auto x = static_cast<float>(i % 40);
        history.push({.peak = -6.0f - x, .fast = -10.0f - x, .slow = -20.0f, .gain = x - 20.0f});
    }
    const double historyFrame = time([&] {
        vertices.clear();
        ghostnote::app::appendPeakArea(vertices, history, 360.0, 200.0);
        ghostnote::app::fillGeometryNode(node, vertices, colour);
        vertices.clear();
        ghostnote::app::appendActingArea(vertices, history, true, 360.0, 200.0);
        ghostnote::app::fillGeometryNode(node, vertices, colour);
        vertices.clear();
        ghostnote::app::appendActingArea(vertices, history, false, 360.0, 200.0);
        ghostnote::app::fillGeometryNode(node, vertices, colour);
        vertices.clear();
        ghostnote::app::appendGainArea(vertices, history, 360.0, 200.0);
        ghostnote::app::fillGeometryNode(node, vertices, colour);
        for (const auto series :
             {ghostnote::app::FollowerSeries::Slow, ghostnote::app::FollowerSeries::Fast}) {
            vertices.clear();
            ghostnote::app::appendFollowerLine(vertices, history, series, 360.0, 200.0, 1.5);
            ghostnote::app::fillGeometryNode(node, vertices, colour);
        }
    });
    const ghostnote::app::ResponseAxes axes{.width = 200.0, .height = 150.0};
    const double responseFrame = time([&] {
        vertices.clear();
        ghostnote::app::appendResponseCurve(vertices, 9.0, -6.0, axes, 1.75);
        ghostnote::app::fillGeometryNode(node, vertices, colour);
    });
    std::printf("Transient shaper view, median of %d: the history's seven nodes %.1f us (240"
                " samples), the response curve %.1f us (161 points)\n",
                kFrames, historyFrame, responseFrame);
    delete node;
}

TEST_CASE("Meter hub benchmarks: a multiband's view", "[!benchmark][app][meters][multiband][.]") {
    auto made = std::make_unique<BenchDevice>();
    BenchDevice& device = *made;
    ghostnote::app::ScoreDocument score;
    AudioController audio([&made] { return std::move(made); });
    score.newSong(QStringLiteral("electric-guitar"));
    audio.setDocument(&score);
    REQUIRE(settle([&score] { return !score.busy() && score.sequence() != nullptr; }));
    for (int measure = 0; measure < 4; ++measure) {
        score.caretToMeasure(measure);
        score.typeDigit(5);
        REQUIRE(settle([&score] { return !score.busy(); }));
    }
    ghostnote::app::EffectChainEditor chain;
    chain.setDocument(&score);
    REQUIRE(chain.add(QStringLiteral("multiband")));
    REQUIRE(settle([&score] { return !score.busy(); }));
    const auto id = static_cast<ghostnote::core::EffectId>(chain.currentId());
    const auto place = ghostnote::core::ChainPlace::ofTrack(0);
    ghostnote::app::MeterHub hub;
    hub.setTransport(&audio);
    audio.togglePlayback();
    REQUIRE(settle([&audio] { return audio.playingSong(); }));

    constexpr int kTicks = 240;
    std::printf("\nMeter hub: one tick with a multiband's view, %d ticks\n", kTicks);
    const auto measure = [&](const char* what) {
        std::vector<double> ticks;
        for (int t = 0; t < kTicks; ++t) {
            if (t % 60 == 0) {
                audio.seek(0.0);
                QCoreApplication::processEvents();
            }
            device.play(static_cast<double>(ghostnote::app::MeterHub::kInterval) / 1000.0);
            hub.tick();
            ticks.push_back(microseconds(hub.lastTick()));
        }
        std::ranges::sort(ticks);
        const double mean =
            std::accumulate(ticks.begin(), ticks.end(), 0.0) / static_cast<double>(ticks.size());
        std::printf("  %s: median %.1f us, mean %.1f us, 95th %.1f us\n", what,
                    ticks[ticks.size() / 2], mean, ticks[(ticks.size() * 95) / 100]);
    };
    hub.ask(MeterPoint::ofTrack(0));
    hub.ask(MeterPoint::master());
    measure("the chain's point and the master");
    hub.ask(MeterPoint::before(place, id));
    hub.ask(MeterPoint::after(place, id));
    measure("the same and the points before and after the multiband");
    hub.letGo(MeterPoint::before(place, id));
    hub.letGo(MeterPoint::after(place, id));
    hub.letGo(MeterPoint::ofTrack(0));
    hub.letGo(MeterPoint::master());
    CHECK(hub.meters() == 0);

    std::vector<ghostnote::app::ArcVertex> vertices;
    QSGGeometryNode* node = ghostnote::app::newGeometryNode(QSGGeometry::DrawTriangles);
    const QColor colour(0x40, 0x80, 0xc0, 0x80);
    constexpr int kFrames = 2000;
    const auto spans = ghostnote::app::bandSpans(200.0, 2500.0, 3);
    const auto axes = ghostnote::app::bandAxes(600.0, 180.0);
    const std::array<double, 3> gains{3.0, -2.0, 1.0};
    const std::array<float, 3> reductions{6.0f, 9.0f, 3.0f};
    std::vector<double> times;
    for (int i = 0; i < kFrames; ++i) {
        const auto start = std::chrono::steady_clock::now();
        vertices.clear();
        ghostnote::app::appendBandColumns(vertices, spans, axes, 0b111);
        ghostnote::app::fillGeometryNode(node, vertices, colour);
        vertices.clear();
        ghostnote::app::appendBandReductions(vertices, spans, gains, reductions, axes);
        ghostnote::app::fillGeometryNode(node, vertices, colour);
        vertices.clear();
        ghostnote::app::appendBandGains(vertices, spans, gains, axes, 2.0, 0b111);
        ghostnote::app::fillGeometryNode(node, vertices, colour);
        vertices.clear();
        ghostnote::app::appendCrossoverLines(vertices, spans, axes, 1.5);
        ghostnote::app::fillGeometryNode(node, vertices, colour);
        times.push_back(microseconds(std::chrono::steady_clock::now() - start));
    }
    std::ranges::sort(times);
    std::printf("Multiband view, median of %d: the display's geometry nodes %.1f us\n", kFrames,
                times[times.size() / 2]);
    delete node;
}

TEST_CASE("Track card benchmarks: the hub with the card in sight and a knob held",
          "[!benchmark][app][meters][eq][card][.]") {
    auto made = std::make_unique<BenchDevice>();
    BenchDevice& device = *made;
    ghostnote::app::ScoreDocument score;
    AudioController audio([&made] { return std::move(made); });
    score.newSong(QStringLiteral("electric-guitar"));
    audio.setDocument(&score);
    REQUIRE(settle([&score] { return !score.busy() && score.sequence() != nullptr; }));
    for (int measure = 0; measure < 4; ++measure) {
        score.caretToMeasure(measure);
        score.typeDigit(5);
        REQUIRE(settle([&score] { return !score.busy(); }));
    }
    ghostnote::app::EffectChainEditor chain;
    chain.setDocument(&score);
    const auto place = ghostnote::core::ChainPlace::ofTrack(0);
    for (const char* kind : {"eq", "eq", "compressor"}) {
        REQUIRE(chain.add(QString::fromLatin1(kind)));
    }
    for (std::size_t at = 0; at < 2; ++at) {
        auto change = ghostnote::core::addEqBand(
            *score.song(), place, at,
            ghostnote::core::EqBand{.shape = ghostnote::core::EqShape::Bell,
                                    .frequency = 800.0 * static_cast<double>(at + 1),
                                    .gain = 4.0,
                                    .q = 1.0});
        REQUIRE(score.executeEdit(std::move(change)));
    }
    REQUIRE(settle([&score] { return !score.busy(); }));
    ghostnote::app::MeterHub hub;
    hub.setTransport(&audio);
    audio.togglePlayback();
    REQUIRE(settle([&audio] { return audio.playingSong(); }));

    constexpr int kTicks = 240;
    std::printf("\nTrack card: one hub tick, %d ticks\n", kTicks);
    const auto measure = [&](const char* what) {
        std::vector<double> ticks;
        for (int t = 0; t < kTicks; ++t) {
            if (t % 60 == 0) {
                audio.seek(0.0);
                QCoreApplication::processEvents();
            }
            device.play(static_cast<double>(ghostnote::app::MeterHub::kInterval) / 1000.0);
            hub.tick();
            ticks.push_back(microseconds(hub.lastTick()));
        }
        std::ranges::sort(ticks);
        const double mean =
            std::accumulate(ticks.begin(), ticks.end(), 0.0) / static_cast<double>(ticks.size());
        std::printf("  %s: median %.1f us, mean %.1f us, 95th %.1f us\n", what,
                    ticks[ticks.size() / 2], mean, ticks[(ticks.size() * 95) / 100]);
    };
    hub.ask(MeterPoint::master());
    measure("the master alone");
    hub.ask(MeterPoint::ofTrack(0));
    measure("the master and the card's point");
    hub.letGo(MeterPoint::ofTrack(0));
    hub.letGo(MeterPoint::master());
    CHECK(hub.meters() == 0);

    // A knob held on an equaliser: the card's curve moves with each value.
    ghostnote::app::TrackCard card;
    card.setDocument(&score);
    card.setTrack(0);
    card.setActive(true);
    REQUIRE(card.hasCurve());
    const auto& effect = score.song()->effects(place)[0];
    std::size_t gain = 0;
    for (std::size_t p = 0; p < effect.values.size(); ++p) {
        if (effect.values[p] == 4.0) {
            gain = p;
        }
    }
    constexpr int kMoves = 4000;
    std::vector<double> times;
    for (int i = 0; i < kMoves; ++i) {
        const double value = -12.0 + (24.0 * static_cast<double>(i % 97) / 96.0);
        const auto start = std::chrono::steady_clock::now();
        score.previewEffect({.place = place, .id = effect.id, .parameter = gain, .value = value});
        times.push_back(microseconds(std::chrono::steady_clock::now() - start));
    }
    std::ranges::sort(times);
    std::printf("Track card: a knob held on one of two equalisers, %d moves\n"
                "  median %.1f us, 95th %.1f us, worked out %llu, added up %llu\n",
                kMoves, times[times.size() / 2], times[(times.size() * 95) / 100],
                static_cast<unsigned long long>(card.works()),
                static_cast<unsigned long long>(card.sums()));
    // The same without the card: what the preview costs by itself.
    card.setActive(false);
    times.clear();
    for (int i = 0; i < kMoves; ++i) {
        const double value = -12.0 + (24.0 * static_cast<double>(i % 97) / 96.0);
        const auto start = std::chrono::steady_clock::now();
        score.previewEffect({.place = place, .id = effect.id, .parameter = gain, .value = value});
        times.push_back(microseconds(std::chrono::steady_clock::now() - start));
    }
    std::ranges::sort(times);
    std::printf("  the preview alone, the card out of sight: median %.1f us\n",
                times[times.size() / 2]);
    std::printf("  sizeof the card %zu bytes; a curve of 24 bands at %zu points holds %zu bytes\n",
                sizeof(ghostnote::app::TrackCard), ghostnote::app::TrackCard::kPoints,
                (24 + 1) * ghostnote::app::TrackCard::kPoints * sizeof(float) +
                    ghostnote::app::TrackCard::kPoints * sizeof(double));
    CHECK(card.curve().size() == ghostnote::app::TrackCard::kPoints);
}
