// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/audio/microphone_input.hpp>

#include "tuner_controller.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlIncubator>
#include <QQuickItem>
#include <QQuickWindow>
#include <QString>
#include <QTemporaryDir>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <expected>
#include <future>
#include <memory>
#include <numbers>
#include <string>
#include <thread>

namespace {

// An input that is not there: it opens nothing, says why, and counts how
// often it was asked. The tuner asks on a worker.
struct MissingInput {
    std::atomic<int> asked = 0;
    std::string reason = "no input device"; // changed only while no job runs

    struct Source final : ghostnote::audio::MicrophoneSource {
        explicit Source(MissingInput& input) : missing(input) {}

        std::expected<void, std::string> open() override {
            ++missing.asked;
            return std::unexpected(missing.reason);
        }
        void close() override {}
        bool isOpen() const noexcept override { return false; }
        std::string deviceDescription() const override { return {}; }
        double sampleRate() const override { return 0.0; }
        float takePeak() noexcept override { return 0.0f; }
        std::size_t read(std::span<float> /*out*/) noexcept override { return 0; }

        MissingInput& missing;
    };

    TunerController::InputMaker maker() {
        return [this] {
            return std::make_unique<Source>(*this);
        };
    }
};

struct TestInput final : ghostnote::audio::MicrophoneSource {
    TestInput(double sampleRate, bool& available) : rate(sampleRate), connected(available) {}

    std::expected<void, std::string> open() override {
        if (!connected) {
            return std::unexpected(std::string("unplugged"));
        }
        return {};
    }
    void close() override {}
    bool isOpen() const noexcept override { return connected; }
    std::string deviceDescription() const override { return "Test input"; }
    double sampleRate() const override { return rate; }
    float takePeak() noexcept override { return 0.5f; }

    std::size_t read(std::span<float> out) noexcept override {
        if (!connected) {
            return 0;
        }
        const auto count = std::min(out.size(), std::size_t{16384} - frame);
        for (auto& sample : out.first(count)) {
            const double phase =
                2.0 * std::numbers::pi * 440.0 * static_cast<double>(frame++) / rate;
            sample = static_cast<float>(std::sin(phase) * 0.5);
        }
        return count;
    }

    double rate;
    bool& connected;
    std::size_t frame = 0;
};

bool waitFor(const std::function<bool()>& ready) {
    QElapsedTimer clock;
    clock.start();
    while (!ready() && clock.elapsed() < 2000) {
        QCoreApplication::processEvents();
    }
    return ready();
}

} // namespace

TEST_CASE("tuner: an input that does not open says why, and is asked again on retry") {
    MissingInput input;
    TunerController tuner(input.maker());

    // Closed, it asks for nothing, and a retry does not open it.
    tuner.retry();
    CHECK(input.asked == 0);
    CHECK(tuner.errorMessage().isEmpty());

    tuner.setActive(true);
    REQUIRE(waitFor([&] { return !tuner.opening(); }));
    CHECK(input.asked == 1);
    CHECK_FALSE(tuner.listening());
    CHECK(tuner.errorMessage() == QStringLiteral("no input device"));

    // Retried, it asks again and says the new reason.
    input.reason = "access denied";
    tuner.retry();
    REQUIRE(waitFor([&] { return !tuner.opening(); }));
    CHECK(input.asked == 2);
    CHECK_FALSE(tuner.listening());
    CHECK(tuner.errorMessage() == QStringLiteral("access denied"));

    tuner.setActive(false);
    tuner.retry();
    CHECK(input.asked == 2);
}

TEST_CASE("tuner: the reference A4 is remembered for the next start only when asked") {
    const QTemporaryDir dir;
    const QString settings = dir.filePath(QStringLiteral("settings.ini"));
    MissingInput input;
    {
        // Checks and screenshots leave the person's A4 alone.
        TunerController check(input.maker());
        check.setSettingsFile(settings);
        check.setA4(432);
    }
    {
        TunerController first(input.maker());
        first.setSettingsFile(settings);
        first.setRemember(true);
        CHECK(first.a4() == 440);
        first.setA4(442);
    }
    TunerController next(input.maker());
    next.setSettingsFile(settings);
    CHECK(next.a4() == 440); // read only once it remembers
    next.setRemember(true);
    CHECK(next.remember());
    CHECK(next.a4() == 442);
}

TEST_CASE("tuner: disconnect clears the pitch and Retry uses the reconnected input's rate") {
    bool connected = true;
    double rate = 48000.0;
    int made = 0;
    TunerController tuner([&] {
        ++made;
        return std::make_unique<TestInput>(rate, connected);
    });
    tuner.setActive(true);
    REQUIRE(waitFor([&] { return tuner.hasReading(); }));
    CHECK(tuner.noteName() == QStringLiteral("A"));

    connected = false;
    REQUIRE(waitFor([&] { return !tuner.listening(); }));
    CHECK_FALSE(tuner.hasReading());
    CHECK_FALSE(tuner.errorMessage().isEmpty());

    connected = true;
    rate = 44100.0;
    tuner.retry();
    REQUIRE(waitFor([&] { return tuner.hasReading(); }));
    CHECK(tuner.noteName() == QStringLiteral("A"));
    CHECK(std::abs(tuner.frequency() - 440.0) < 2.0);
    CHECK(tuner.errorMessage().isEmpty());
    CHECK(made == 2); // a lost input is made anew, so the devices are scanned again
}

namespace {

// An input whose device takes as long as the test likes to open, on the
// thread the tuner opens it on.
struct SlowInput final : ghostnote::audio::MicrophoneSource {
    SlowInput(std::shared_future<void> release, std::atomic<int>& left)
        : gate(std::move(release)), alive(left) {
        ++alive;
    }
    ~SlowInput() override { --alive; }
    SlowInput(const SlowInput&) = delete;
    SlowInput& operator=(const SlowInput&) = delete;
    SlowInput(SlowInput&&) = delete;
    SlowInput& operator=(SlowInput&&) = delete;

    std::expected<void, std::string> open() override {
        openedOn = std::this_thread::get_id();
        gate.wait();
        isListening = true;
        ++opens;
        return {};
    }
    void close() override {
        closedOn = std::this_thread::get_id();
        isListening = false;
        ++closes;
    }
    bool isOpen() const noexcept override { return isListening; }
    std::string deviceDescription() const override { return "Slow input"; }
    double sampleRate() const override { return 48000.0; }
    float takePeak() noexcept override { return 0.0f; }
    std::size_t read(std::span<float> /*out*/) noexcept override { return 0; }

    std::shared_future<void> gate;
    std::atomic<int>& alive;
    std::atomic<std::thread::id> openedOn;
    std::atomic<std::thread::id> closedOn;
    std::atomic<bool> isListening = false;
    std::atomic<int> opens = 0;
    std::atomic<int> closes = 0;
};

} // namespace

TEST_CASE("tuner: the input opens and closes on a worker, so showing it waits for nothing") {
    std::promise<void> release;
    std::atomic<int> alive = 0;
    int made = 0;
    SlowInput* input = nullptr;
    auto tuner = std::make_unique<TunerController>([&] {
        ++made;
        auto slow = std::make_unique<SlowInput>(release.get_future().share(), alive);
        input = slow.get();
        return slow;
    });

    // Shown, it says it opens the input and returns while the device has
    // not opened yet.
    tuner->setActive(true);
    CHECK(tuner->opening());
    CHECK_FALSE(tuner->listening());
    CHECK(tuner->errorMessage().isEmpty());

    SECTION("the tuning and reference chosen during startup survive the open") {
        tuner->setTuning(1);
        tuner->setA4(442);
        release.set_value();
        REQUIRE(waitFor([&] { return tuner->listening(); }));
        CHECK(tuner->tuning() == 1);
        CHECK(tuner->a4() == 442);
    }

    SECTION("it listens once the device has opened") {
        release.set_value();
        REQUIRE(waitFor([&] { return tuner->listening(); }));
        CHECK_FALSE(tuner->opening());
        CHECK(input->openedOn.load() != std::this_thread::get_id());
        CHECK(tuner->deviceDescription() == QStringLiteral("Slow input"));

        // Closed, it stops listening at once and the device closes on a worker.
        tuner->setActive(false);
        CHECK_FALSE(tuner->listening());
        REQUIRE(waitFor([&] { return input->closes == 1; }));
        CHECK(input->closedOn.load() != std::this_thread::get_id());
        CHECK(tuner->deviceDescription().isEmpty());
    }

    SECTION("closed while the device opens, it closes it once it has opened") {
        tuner->setActive(false);
        release.set_value();
        REQUIRE(waitFor([&] { return !tuner->opening() && input->closes == 1; }));
        CHECK_FALSE(tuner->listening());
        CHECK_FALSE(input->isListening);
        CHECK(tuner->errorMessage().isEmpty());
    }

    SECTION("closed and shown again while the device opens, it listens once") {
        tuner->setActive(false);
        tuner->setActive(true);
        CHECK(tuner->opening());
        release.set_value();
        REQUIRE(waitFor([&] { return tuner->listening(); }));
        CHECK_FALSE(tuner->opening());

        // Lost later, it says so and waits for Retry rather than opening a
        // new input by itself.
        input->isListening = false;
        REQUIRE(waitFor([&] { return !tuner->listening() && alive == 0; }));
        CHECK_FALSE(tuner->errorMessage().isEmpty());
        CHECK_FALSE(tuner->opening());
        CHECK(made == 1);
    }

    SECTION("destroyed while the device opens, it waits for it") {
        // A plain thread joined by hand: Apple's libc++ has no std::jthread.
        std::thread later([&] {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            release.set_value();
        });
        QElapsedTimer clock;
        clock.start();
        tuner.reset(); // returns once the job has: it uses the input
        later.join();
        CHECK(clock.elapsed() >= 40);
        CHECK(alive == 0);
    }
}

TEST_CASE("tuner: the panel can close during first load without starting the microphone") {
    QQmlIncubationController incubation;
    QQmlEngine engine;
    engine.setIncubationController(&incubation);
    QQuickWindow window;
    QQmlComponent component(&engine);
    component.loadFromModule("Ghostnote.App", "TunerPane");
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());
    std::unique_ptr<QObject> object(component.create());
    auto* pane = qobject_cast<QQuickItem*>(object.get());
    REQUIRE(pane);
    pane->setParentItem(window.contentItem());
    pane->setSize(QSizeF(320, 600));
    auto* tuner = pane->findChild<TunerController*>();
    auto* pending = pane->findChild<QQuickItem*>(QStringLiteral("tunerPending"));
    REQUIRE(tuner);
    REQUIRE(pending);
    REQUIRE(pane->setProperty("opened", true));
    CHECK(pending->isVisible());
    CHECK_FALSE(tuner->active());
    CHECK(incubation.incubatingObjectCount() > 0);
    REQUIRE(pane->setProperty("opened", false));
    incubation.incubateFor(5000);
    QCoreApplication::processEvents();
    CHECK(pane->property("panelReady").toBool());
    CHECK_FALSE(pending->isVisible());
    CHECK_FALSE(tuner->active());
    CHECK_FALSE(tuner->opening());
    // Reopening uses the same controls. A close before the queued start
    // must cancel the request even when loading already finished.
    REQUIRE(pane->setProperty("opened", true));
    CHECK_FALSE(pending->isVisible());
    REQUIRE(pane->setProperty("opened", false));
    QCoreApplication::processEvents();
    CHECK_FALSE(tuner->active());
}
