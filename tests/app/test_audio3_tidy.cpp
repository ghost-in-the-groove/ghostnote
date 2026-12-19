// SPDX-License-Identifier: AGPL-3.0-or-later
// AUDIO-3: retired songs and sound banks are freed shortly after publishing
// while paused, with zero timer wake-ups once tidy() has run (DESIGN-6).
#include <ghostnote/audio/audio_source.hpp>
#include <ghostnote/audio/block_timer.hpp>
#include <ghostnote/audio/output_device.hpp>
#include <ghostnote/audio/sound_bank.hpp>
#include <ghostnote/core/instrument.hpp>

#include "audio_controller.hpp"
#include "score_document.hpp"
#include <QAbstractEventDispatcher>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QTimer>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <thread>
#include <vector>

namespace {

using ghostnote::app::ScoreDocument;
using ghostnote::audio::OutputDeviceChoice;
using ghostnote::audio::OutputDeviceInfo;

template <typename Done>
bool settle(Done done, int timeoutMs = 5000) {
    QElapsedTimer clock;
    clock.start();
    while (!done() && clock.elapsed() < timeoutMs) {
        QCoreApplication::processEvents();
        if (!done()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }
    return done();
}

void waitInLoop(int ms) {
    QEventLoop loop;
    QTimer::singleShot(ms, &loop, &QEventLoop::quit);
    loop.exec();
}

// Waits `ms` in a sleeping event loop (WaitForMoreEvents) and counts how many
// times the dispatcher's aboutToBlock fires during the wait.
int countIdleAboutToBlock(int ms) {
    int blocks = 0;
    QEventLoop loop;
    QTimer stop;
    stop.setSingleShot(true);
    QObject::connect(&stop, &QTimer::timeout, &loop, &QEventLoop::quit);
    auto* dispatcher = QAbstractEventDispatcher::instance(loop.thread());
    REQUIRE(dispatcher != nullptr);
    const QMetaObject::Connection conn = QObject::connect(
        dispatcher, &QAbstractEventDispatcher::aboutToBlock, &loop, [&blocks] { ++blocks; });
    stop.start(ms);
    loop.exec();
    QObject::disconnect(conn);
    return blocks;
}

class FakeDevice final : public ghostnote::audio::OutputDevice {
public:
    float play(double seconds) {
        if (source_ == nullptr) {
            return 0.0f;
        }
        auto frames = static_cast<std::size_t>(std::lround(seconds * rate_));
        std::vector<float> left(256);
        std::vector<float> right(256);
        float peak = 0.0f;
        while (frames > 0) {
            const std::size_t count = std::min(frames, left.size());
            source_->render(std::span(left.data(), count), std::span(right.data(), count));
            for (const float sample : std::span(left).first(count)) {
                peak = std::max(peak, std::abs(sample));
            }
            frames -= count;
        }
        return peak;
    }

    std::expected<void, std::string> open(const OutputDeviceChoice& /*device*/) override {
        open_ = true;
        return {};
    }
    std::vector<OutputDeviceInfo> outputDevices() override { return {}; }
    [[nodiscard]] std::string deviceDescription() const override {
        return open_ ? "Fake / Default" : std::string();
    }
    [[nodiscard]] double sampleRate() const override { return open_ ? rate_ : 0.0; }
    void setSource(ghostnote::audio::AudioSource* source) override { source_ = source; }
    void playTone(double /*frequencyHz*/, double /*seconds*/) noexcept override {}
    void stop() noexcept override {}
    [[nodiscard]] bool isPlaying() const noexcept override { return false; }
    [[nodiscard]] ghostnote::audio::BlockTiming blockTiming() const override { return {}; }
    void resetBlockTiming() noexcept override {}

private:
    double rate_ = 48000.0;
    bool open_ = false;
    ghostnote::audio::AudioSource* source_ = nullptr;
};

class TrackedSound final : public ghostnote::audio::TrackSound {
public:
    TrackedSound(std::unique_ptr<ghostnote::audio::TrackSound> inner, std::shared_ptr<int> token)
        : inner_(std::move(inner)), token_(std::move(token)) {}

    void noteOn(int key, int velocity, ghostnote::audio::Touch touch) noexcept override {
        inner_->noteOn(key, velocity, touch);
    }
    void noteOff(int key) noexcept override { inner_->noteOff(key); }
    void glide(int key, double cents, double seconds) noexcept override {
        inner_->glide(key, cents, seconds);
    }
    void releaseAll() noexcept override { inner_->releaseAll(); }
    void reset() noexcept override { inner_->reset(); }
    void render(std::span<float> out) noexcept override { inner_->render(out); }
    [[nodiscard]] std::size_t activeVoices() const noexcept override {
        return inner_->activeVoices();
    }

private:
    std::unique_ptr<ghostnote::audio::TrackSound> inner_;
    std::shared_ptr<int> token_;
};

class TrackedBank final : public ghostnote::audio::SoundBank {
public:
    [[nodiscard]] int made() const { return made_.load(); }

    [[nodiscard]] std::weak_ptr<int> token(std::size_t index) const {
        const std::scoped_lock lock(mutex_);
        return tokens_.at(index);
    }

    [[nodiscard]] std::unique_ptr<ghostnote::audio::TrackSound>
    sound(const ghostnote::core::Instrument& instrument, double sampleRate) const override {
        auto token = std::make_shared<int>(made_.fetch_add(1) + 1);
        {
            const std::scoped_lock lock(mutex_);
            tokens_.push_back(token);
        }
        return std::make_unique<TrackedSound>(
            ghostnote::audio::builtinBank()->sound(instrument, sampleRate), std::move(token));
    }
    [[nodiscard]] std::string
    soundName(const ghostnote::core::Instrument& instrument) const override {
        return ghostnote::audio::builtinBank()->soundName(instrument);
    }

private:
    mutable std::mutex mutex_;
    mutable std::vector<std::weak_ptr<int>> tokens_;
    mutable std::atomic<int> made_{0};
};

struct PausedAudioFixture {
    std::unique_ptr<FakeDevice> ownedDevice = std::make_unique<FakeDevice>();
    FakeDevice& device = *ownedDevice;
    ScoreDocument score;
    AudioController audio;

    PausedAudioFixture() : audio([this] { return std::move(ownedDevice); }) {
        score.newSong(QStringLiteral("electric-guitar"));
        REQUIRE(settle([this] { return !score.busy() && score.sequence() != nullptr; }));
        const auto before = score.sequence();
        score.typeDigit(5);
        REQUIRE(settle([this, &before] {
            return !score.busy() && score.sequence() != before &&
                   !score.sequence()->trackEvents(0).empty();
        }));
        audio.setDocument(&score);
    }

    void startAndPause(const std::shared_ptr<const ghostnote::audio::SoundBank>& bank) {
        audio.setSoundBank(bank);
        audio.togglePlayback();
        REQUIRE(settle([this] { return audio.playingSong(); }));
        device.play(0.05);
        audio.togglePlayback();
        REQUIRE(settle([this] { return !audio.playingSong(); }));
    }
};

} // namespace

TEST_CASE("audio3: switching sound bank while paused frees the retired bank via single-shot tidy") {
    PausedAudioFixture fixture;

    auto bank1 = std::make_shared<TrackedBank>();
    std::weak_ptr<const ghostnote::audio::SoundBank> weakBank1 = bank1;

    fixture.startAndPause(bank1);
    REQUIRE(bank1->made() == 1);
    std::weak_ptr<int> weakSound1 = bank1->token(0);
    bank1.reset();
    REQUIRE_FALSE(weakSound1.expired());
    REQUIRE_FALSE(weakBank1.expired());

    // Switch to a second bank while paused; no Play, Seek, or Edit follows.
    auto bank2 = std::make_shared<TrackedBank>();
    const auto* bank2Raw = bank2.get();
    fixture.audio.setSoundBank(std::move(bank2));
    REQUIRE(settle([bank2Raw] { return bank2Raw->made() >= 1; }));
    REQUIRE(settle([&weakBank1] { return weakBank1.expired(); }));
    std::weak_ptr<int> weakSound2 = bank2Raw->token(0);

    // Simulate one paused audio callback taking the newly published song and retiring the old one.
    fixture.device.play(0.01);
    REQUIRE_FALSE(weakSound1.expired());

    // Single-shot tidyTimer_ (~100 ms) frees the retired Loaded and sound1 without Play/Seek/Edit.
    waitInLoop(250);
    CHECK(weakSound1.expired());
    CHECK_FALSE(weakSound2.expired());

    // DESIGN-6: once tidy() has run, no further timer wake-ups occur while idle.
    const int blocks = countIdleAboutToBlock(350);
    CHECK(blocks <= 2);
}

TEST_CASE("audio3: useBuiltinSound while paused frees retired bank and stays idle") {
    PausedAudioFixture fixture;

    auto bank1 = std::make_shared<TrackedBank>();
    std::weak_ptr<const ghostnote::audio::SoundBank> weakBank1 = bank1;

    fixture.startAndPause(bank1);
    REQUIRE(bank1->made() == 1);
    std::weak_ptr<int> weakSound1 = bank1->token(0);
    bank1.reset();
    REQUIRE_FALSE(weakSound1.expired());

    // Switch to built-in bank while paused (drops bank1 once publishSequence runs).
    fixture.audio.useBuiltinSound();
    REQUIRE(settle([&weakBank1] { return weakBank1.expired(); }));

    // Paused audio callback swaps pending_ -> current_ and parks old current_ in retired_.
    fixture.device.play(0.01);
    REQUIRE_FALSE(weakSound1.expired());

    // Waiting ~250 ms in event loop runs single-shot tidy() without Play/Seek/Edit.
    waitInLoop(250);
    CHECK(weakSound1.expired());

    // DESIGN-6: zero recurring wake-ups while idle after tidy().
    const int blocks = countIdleAboutToBlock(350);
    CHECK(blocks <= 2);
}

TEST_CASE("audio3: replacing song while paused frees retired song and stays idle") {
    PausedAudioFixture fixture;

    auto bank1 = std::make_shared<TrackedBank>();
    const auto* bank1Raw = bank1.get();
    fixture.startAndPause(bank1);
    REQUIRE(bank1Raw->made() == 1);
    std::weak_ptr<int> weakSound1 = bank1Raw->token(0);
    REQUIRE_FALSE(weakSound1.expired());

    // Replace the open song while paused (same SoundBank) so a new PreparedSong is published.
    const auto prevSequence = fixture.score.sequence();
    fixture.score.newSong(QStringLiteral("electric-guitar"));
    REQUIRE(settle([&fixture, &prevSequence] {
        return !fixture.score.busy() && fixture.score.sequence() != nullptr &&
               fixture.score.sequence() != prevSequence;
    }));
    waitInLoop(30); // let whenDone deliver publishSequence

    fixture.device.play(0.01);
    REQUIRE_FALSE(weakSound1.expired());

    waitInLoop(250);
    CHECK(weakSound1.expired());

    const int blocks = countIdleAboutToBlock(350);
    CHECK(blocks <= 2);
}

TEST_CASE("audio3: starting playback cancels pending tidyTimer_ and pausing stays idle") {
    PausedAudioFixture fixture;

    auto bank1 = std::make_shared<TrackedBank>();
    std::weak_ptr<const ghostnote::audio::SoundBank> weakBank1 = bank1;

    fixture.startAndPause(bank1);
    REQUIRE(bank1->made() == 1);
    std::weak_ptr<int> weakSound1 = bank1->token(0);
    bank1.reset();
    REQUIRE_FALSE(weakSound1.expired());

    fixture.audio.useBuiltinSound();
    REQUIRE(settle([&weakBank1] { return weakBank1.expired(); }));

    // Paused callback moves old Loaded to retired_.
    fixture.device.play(0.01);
    REQUIRE_FALSE(weakSound1.expired());

    // Resume playback before 100 ms: transportTimer_ tidies it immediately via pollTransport().
    fixture.audio.togglePlayback();
    REQUIRE(settle([&fixture] { return fixture.audio.playingSong(); }));
    CHECK(weakSound1.expired());

    // Pause again and verify zero recurring wake-ups while idle.
    fixture.audio.togglePlayback();
    REQUIRE(settle([&fixture] { return !fixture.audio.playingSong(); }));
    waitInLoop(200);

    const int blocks = countIdleAboutToBlock(350);
    CHECK(blocks <= 2);
}
