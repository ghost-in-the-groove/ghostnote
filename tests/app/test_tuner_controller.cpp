// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/audio/microphone_input.hpp>

#include "tuner_controller.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QString>
#include <QTemporaryDir>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <expected>
#include <memory>
#include <numbers>
#include <string>

namespace {

// An input that is not there: it opens nothing, says why, and counts how
// often it was asked.
struct MissingInput {
    int asked = 0;
    std::string reason = "no input device";

    TunerController::InputOpener opener() {
        return
            [this]()
                -> std::expected<std::unique_ptr<ghostnote::audio::MicrophoneSource>, std::string> {
                ++asked;
                return std::unexpected(reason);
            };
    }
};

struct TestInput final : ghostnote::audio::MicrophoneSource {
    TestInput(double sampleRate, bool& available) : rate(sampleRate), connected(available) {}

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
    TunerController tuner(input.opener());

    // Closed, it asks for nothing, and a retry does not open it.
    tuner.retry();
    CHECK(input.asked == 0);
    CHECK(tuner.errorMessage().isEmpty());

    tuner.setActive(true);
    CHECK(input.asked == 1);
    CHECK_FALSE(tuner.listening());
    CHECK(tuner.errorMessage() == QStringLiteral("no input device"));

    // Retried, it asks again and says the new reason.
    input.reason = "access denied";
    tuner.retry();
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
        TunerController check(input.opener());
        check.setSettingsFile(settings);
        check.setA4(432);
    }
    {
        TunerController first(input.opener());
        first.setSettingsFile(settings);
        first.setRemember(true);
        CHECK(first.a4() == 440);
        first.setA4(442);
    }
    TunerController next(input.opener());
    next.setSettingsFile(settings);
    CHECK(next.a4() == 440); // read only once it remembers
    next.setRemember(true);
    CHECK(next.remember());
    CHECK(next.a4() == 442);
}

TEST_CASE("tuner: disconnect clears the pitch and Retry uses the reconnected input's rate") {
    bool connected = true;
    double rate = 48000.0;
    int opened = 0;
    TunerController tuner(
        [&]() -> std::expected<std::unique_ptr<ghostnote::audio::MicrophoneSource>, std::string> {
            ++opened;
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
    CHECK(opened == 2);
}
