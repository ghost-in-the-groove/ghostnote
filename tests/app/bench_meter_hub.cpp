// SPDX-License-Identifier: AGPL-3.0-or-later
// The meter hub's tick (ADR-0413, section 4): hidden from CTest, run by
// `python scripts/ghostnote.py bench -- "Meter hub benchmarks"`. A song plays
// through a device of the benchmark's own, a thirtieth of a second between
// ticks as the timer gives them, and each tick that reads 1, 2 or 4 points is
// timed on its own.
#include <ghostnote/audio/audio_source.hpp>
#include <ghostnote/audio/output_device.hpp>

#include "audio_controller.hpp"
#include "effect_chain_editor.hpp"
#include "meter_hub.hpp"
#include "score_document.hpp"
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
