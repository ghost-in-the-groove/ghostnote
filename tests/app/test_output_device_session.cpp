// SPDX-License-Identifier: AGPL-3.0-or-later
// OutputDeviceSession (ADR-0304): serialized open/list worker jobs, choice
// superseding, disconnect recovery, queued tone playback, and exception
// settling through a fake OutputDevice seam without ScoreDocument or QTimer.
#include <ghostnote/audio/output_device.hpp>

#include "output_device_session.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QObject>
#include <QStringList>
#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <chrono>
#include <expected>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

using ghostnote::app::OutputDeviceSession;
using ghostnote::audio::AudioSource;
using ghostnote::audio::BlockTiming;
using ghostnote::audio::OutputDevice;
using ghostnote::audio::OutputDeviceChoice;
using ghostnote::audio::OutputDeviceInfo;

template <typename Done>
bool settle(Done done) {
    QElapsedTimer clock;
    clock.start();
    while (!done() && clock.elapsed() < 15000) {
        QCoreApplication::processEvents();
    }
    return done();
}

class FakeOutputDevice final : public OutputDevice {
public:
    std::atomic<bool> holdOpen{false};
    std::atomic<bool> openingNow{false};
    std::atomic<bool> throwOnOpen{false};
    std::atomic<bool> throwOnList{false};
    std::string failWith;
    double openedRate = 48000.0;
    std::vector<OutputDeviceInfo> devices;
    BlockTiming timingToReport{.count = 4, .sampleRate = 48000.0, .blockSize = 256};

    std::vector<OutputDeviceChoice> opened() const {
        const std::scoped_lock lock(mutex_);
        return opened_;
    }
    [[nodiscard]] int listings() const noexcept { return listings_.load(); }
    [[nodiscard]] int tones() const noexcept { return tones_.load(); }
    [[nodiscard]] double lastToneHz() const noexcept { return lastToneHz_.load(); }
    [[nodiscard]] bool overlaps() const noexcept { return overlapped_.load(); }
    [[nodiscard]] const AudioSource* source() const noexcept { return source_.load(); }
    void dropRate() noexcept { rate_.store(0.0); }

    std::expected<void, std::string> open(const OutputDeviceChoice& device) override {
        if (inWorker_.exchange(true)) {
            overlapped_.store(true);
        }
        openingNow.store(true);
        while (holdOpen.load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        openingNow.store(false);
        inWorker_.store(false);
        if (throwOnOpen.load()) {
            throw std::runtime_error("open crashed");
        }
        {
            const std::scoped_lock lock(mutex_);
            opened_.push_back(device);
        }
        if (!failWith.empty()) {
            open_.store(false);
            rate_.store(0.0);
            description_.clear();
            return std::unexpected(failWith);
        }
        open_.store(true);
        rate_.store(openedRate);
        description_ = device.name.empty() ? "Default @ 48000 Hz" : device.name + " @ 48000 Hz";
        return {};
    }

    std::vector<OutputDeviceInfo> outputDevices() override {
        if (inWorker_.exchange(true)) {
            overlapped_.store(true);
        }
        inWorker_.store(false);
        if (throwOnList.load()) {
            throw std::runtime_error("list crashed");
        }
        ++listings_;
        return devices;
    }

    [[nodiscard]] std::string deviceDescription() const override { return description_; }
    [[nodiscard]] double sampleRate() const override { return open_.load() ? rate_.load() : 0.0; }
    void setSource(AudioSource* source) override { source_.store(source); }
    void playTone(double frequencyHz, double) noexcept override {
        lastToneHz_.store(frequencyHz);
        ++tones_;
        playing_.store(true);
    }
    void stop() noexcept override { playing_.store(false); }
    [[nodiscard]] bool isPlaying() const noexcept override { return playing_.load(); }
    [[nodiscard]] BlockTiming blockTiming() const override { return timingToReport; }
    void resetBlockTiming() noexcept override {}

private:
    mutable std::mutex mutex_;
    std::vector<OutputDeviceChoice> opened_;
    std::string description_;
    std::atomic<bool> inWorker_{false};
    std::atomic<bool> overlapped_{false};
    std::atomic<bool> open_{false};
    std::atomic<double> rate_{0.0};
    std::atomic<int> listings_{0};
    std::atomic<int> tones_{0};
    std::atomic<double> lastToneHz_{0.0};
    std::atomic<bool> playing_{false};
    std::atomic<AudioSource*> source_{nullptr};
};

} // namespace

TEST_CASE("output device session: made ahead, it opens and lists nothing and is the one used") {
    int made = 0;
    FakeOutputDevice* device = nullptr;
    OutputDeviceSession session([&] {
        auto fake = std::make_unique<FakeOutputDevice>();
        device = fake.get();
        ++made;
        return fake;
    });
    CHECK(session.prepare());
    CHECK_FALSE(session.prepare());
    REQUIRE(device != nullptr);
    CHECK_FALSE(session.isBusy());
    CHECK_FALSE(session.isReady());
    CHECK(device->sampleRate() == 0.0);
    CHECK(device->listings() == 0);

    session.open();
    REQUIRE(settle([&] { return session.isReady(); }));
    CHECK(made == 1);
}

TEST_CASE("output device session: serializes open and list even across direct openingChanged") {
    FakeOutputDevice* device = nullptr;
    OutputDeviceSession session([&] {
        auto made = std::make_unique<FakeOutputDevice>();
        device = made.get();
        device->holdOpen.store(true);
        device->devices = {{.type = "ALSA", .name = "USB DAC", .isDefault = true}};
        return made;
    });

    bool requestedListInSignal = false;
    QObject::connect(&session, &OutputDeviceSession::openingChanged, [&] {
        if (session.isOpening() && !requestedListInSignal) {
            requestedListInSignal = true;
            session.listOutputs();
        }
    });

    QStringList settled;
    QObject::connect(&session, &OutputDeviceSession::openSettled,
                     [&](const QString& error) { settled.append(error); });

    session.open();
    REQUIRE(requestedListInSignal);
    CHECK(session.isBusy());
    CHECK(session.isOpening());
    CHECK(session.isListing());
    CHECK(session.blockTiming().count == 0);
    REQUIRE(settle([&] { return device != nullptr && device->openingNow.load(); }));
    CHECK(device->listings() == 0);

    device->holdOpen.store(false);
    REQUIRE(settle([&] { return !session.isBusy() && !session.isListing(); }));
    CHECK_FALSE(device->overlaps());
    CHECK(device->listings() == 1);
    CHECK(session.isReady());
    CHECK(session.outputs().size() == 1);
    CHECK(session.blockTiming().count == 4);
    REQUIRE(settled.size() == 1);
    CHECK(settled.front().isEmpty());
}

TEST_CASE("output device session: newer choice supersedes in-flight open and defers tone") {
    FakeOutputDevice* device = nullptr;
    OutputDeviceSession session([&] {
        auto made = std::make_unique<FakeOutputDevice>();
        device = made.get();
        device->holdOpen.store(true);
        return made;
    });

    int settledCount = 0;
    int tonesStarted = 0;
    QObject::connect(&session, &OutputDeviceSession::openSettled,
                     [&](const QString&) { ++settledCount; });
    QObject::connect(&session, &OutputDeviceSession::toneStarted, [&] { ++tonesStarted; });

    CHECK_FALSE(session.playTone(440.0, 1.0));
    REQUIRE(settle([&] { return device != nullptr && device->openingNow.load(); }));

    CHECK(session.setChoice(QStringLiteral("ALSA"), QStringLiteral("Headphones")));
    device->holdOpen.store(false);
    REQUIRE(settle([&] { return settledCount == 1 && !session.isBusy(); }));

    REQUIRE(device->opened().size() == 2);
    CHECK(device->opened()[0].isDefault());
    CHECK(device->opened()[1].name == "Headphones");
    CHECK(tonesStarted == 1);
    CHECK(device->tones() == 1);
    CHECK(device->lastToneHz() == 440.0);
    CHECK(session.description() == QStringLiteral("Headphones @ 48000 Hz"));
}

TEST_CASE("output device session: a size of buffer stays with the device chosen next") {
    const FakeOutputDevice* fake = nullptr;
    OutputDeviceSession session([&] {
        auto made = std::make_unique<FakeOutputDevice>();
        fake = made.get();
        return made;
    });

    // Nothing is open yet: the size is kept for when it is.
    CHECK(session.setBufferFrames(256));
    CHECK_FALSE(session.setBufferFrames(256));
    CHECK(fake == nullptr);

    session.open();
    REQUIRE(settle([&] { return session.isReady(); }));
    CHECK(session.setChoice(QStringLiteral("ALSA"), QStringLiteral("Headphones")));
    REQUIRE(settle([&] { return fake->opened().size() == 2 && session.isReady(); }));
    CHECK(session.setBufferFrames(-1));
    REQUIRE(settle([&] { return fake->opened().size() == 3 && session.isReady(); }));

    const std::vector<OutputDeviceChoice> opened = fake->opened();
    CHECK(opened[0].bufferFrames == 256);
    CHECK(opened[1].name == "Headphones");
    CHECK(opened[1].bufferFrames == 256);
    CHECK(opened[2].name == "Headphones");
    CHECK(opened[2].bufferFrames == 0);
}

TEST_CASE("output device session: worker exceptions settle busy state and drain queued work") {
    FakeOutputDevice* device = nullptr;
    OutputDeviceSession session([&] {
        auto made = std::make_unique<FakeOutputDevice>();
        device = made.get();
        device->holdOpen.store(true);
        device->throwOnOpen.store(true);
        device->devices = {{.type = "CoreAudio", .name = "Built-in", .isDefault = true}};
        return made;
    });

    QStringList openErrors;
    QStringList listErrors;
    QObject::connect(&session, &OutputDeviceSession::openSettled,
                     [&](const QString& error) { openErrors.append(error); });
    QObject::connect(&session, &OutputDeviceSession::listFailed,
                     [&](const QString& error) { listErrors.append(error); });

    device = nullptr;
    session.open();
    REQUIRE(device != nullptr);
    session.listOutputs();
    device->holdOpen.store(false);

    REQUIRE(settle([&] { return !session.isBusy() && !session.isListing(); }));
    CHECK_FALSE(session.isOpen());
    REQUIRE(openErrors.size() == 1);
    CHECK(openErrors.front() == QStringLiteral("open crashed"));
    CHECK(listErrors.isEmpty());
    CHECK(session.outputs().size() == 1);

    device->throwOnList.store(true);
    session.listOutputs();
    REQUIRE(settle([&] { return !session.isBusy() && !session.isListing(); }));
    REQUIRE(listErrors.size() == 1);
    CHECK(listErrors.front() == QStringLiteral("list crashed"));
}

TEST_CASE("output device session: disconnect clears description, cancels tone, and allows reopen") {
    FakeOutputDevice* device = nullptr;
    OutputDeviceSession session([&] {
        auto made = std::make_unique<FakeOutputDevice>();
        device = made.get();
        return made;
    });

    int disconnects = 0;
    int tonesStarted = 0;
    QObject::connect(&session, &OutputDeviceSession::disconnected, [&] { ++disconnects; });
    QObject::connect(&session, &OutputDeviceSession::toneStarted, [&] { ++tonesStarted; });

    session.open();
    REQUIRE(settle([&] { return session.isReady(); }));
    CHECK_FALSE(session.description().isEmpty());

    device->dropRate();
    CHECK(session.checkDisconnected());
    CHECK(disconnects == 1);
    CHECK_FALSE(session.isOpen());
    CHECK_FALSE(session.isReady());
    CHECK(session.description().isEmpty());
    CHECK(session.sampleRate() == 0.0);

    // A playTone while disconnected queues open and starts once reopened.
    CHECK_FALSE(session.playTone(880.0, 0.5));
    REQUIRE(settle([&] { return session.isReady() && tonesStarted == 1; }));
    CHECK(device->tones() == 1);
    CHECK(device->lastToneHz() == 880.0);

    // An open failure cancels any queued tone.
    device->dropRate();
    CHECK(session.checkDisconnected());
    device->failWith = "unplugged";
    CHECK_FALSE(session.playTone(220.0, 0.5));
    REQUIRE(settle([&] { return !session.isBusy(); }));
    CHECK(tonesStarted == 1);
    CHECK(device->tones() == 1);
}
