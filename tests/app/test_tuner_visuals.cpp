// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/audio/microphone_input.hpp>

#include "tuner_controller.hpp"
#include "tuner_wire.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QImage>
#include <QPainter>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSet>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <memory>
#include <numbers>

TEST_CASE("tuner keeps its top inset and identifies instruments in the picker", "[app][tuner]") {
    QQmlEngine engine;
    QQuickWindow window;
    QQmlComponent component(&engine);
    component.loadFromModule("Ghostnote.App", "TunerPane");
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());
    std::unique_ptr<QObject> object(component.create());
    auto* pane = qobject_cast<QQuickItem*>(object.get());
    REQUIRE(pane);
    pane->setParentItem(window.contentItem());
    pane->setSize(QSizeF(280, 800));
    REQUIRE(pane->setProperty("made", true)); // Keep the device closed.
    QElapsedTimer clock;
    clock.start();
    while (!pane->property("panelReady").toBool() && clock.elapsed() < 3000) {
        QCoreApplication::processEvents();
    }
    auto* parts = pane->findChild<QQuickItem*>(QStringLiteral("tunerParts"));
    REQUIRE(parts);
    CHECK(parts->y() <= 12);
    pane->setHeight(1000);
    QCoreApplication::processEvents();
    CHECK(parts->y() <= 12);

    auto* tuner = pane->findChild<TunerController*>();
    auto* settings = pane->findChild<QObject*>(QStringLiteral("tunerSettings"));
    REQUIRE(tuner);
    REQUIRE(settings);
    REQUIRE(tuner->tuningIcons().size() == tuner->tuningLabels().size());
    QSet<QString> paths;
    for (const auto& notes : {QStringLiteral("E2 A2 D3 G3 B3 E4"), QStringLiteral("G4 C4 E4 A4"),
                              QStringLiteral("G4 D3 G3 B3 D4"), QStringLiteral("G3 D4 A4 E5"),
                              QStringLiteral("E1 A1 D2 G2")}) {
        tuner->showTuning(notes, QStringLiteral("Track"));
        const auto path = settings->property("instrumentIcon").toString();
        CHECK_FALSE(path.isEmpty());
        CHECK_FALSE(paths.contains(path));
        paths.insert(path);
    }
}

namespace {
// Deliver a quiet note in blocks shorter than a period. A peak earlier in
// the block must not hold the string at full displacement.
class ShortReads final : public ghostnote::audio::MicrophoneSource {
public:
    std::expected<void, std::string> open() override { return {}; }
    void close() override {}
    bool isOpen() const noexcept override { return true; }
    std::string deviceDescription() const override { return "Short reads"; }
    double sampleRate() const override { return 48000; }
    float takePeak() noexcept override { return 1.0F; }

    std::size_t read(std::span<float> out) noexcept override {
        const auto count = std::min({out.size(), std::size_t{96}, std::size_t{16384} - frame_});
        for (auto& sample : out.first(count)) {
            const double phase =
                2 * std::numbers::pi * 110.0 * static_cast<double>(frame_++) / sampleRate();
            sample = static_cast<float>(std::sin(phase) * 0.05 + std::sin(2 * phase) * 0.02);
        }
        return count;
    }

private:
    std::size_t frame_ = 0;
};

// Sample the centre line of the painted string, including subpixel coverage.
double ordinate(const QImage& image, int x) {
    double sum = 0, weight = 0;
    for (int y = 0; y < image.height(); ++y) {
        const double alpha = qAlpha(image.pixel(x, y));
        sum += (y + 0.5) * alpha;
        weight += alpha;
    }
    REQUIRE(weight > 0);
    return sum / weight;
}

QImage pluck(double hz, double speed) {
    TunerWire wire;
    wire.setSize(QSizeF(400, 100));
    wire.setProperty("ink", QColor(Qt::white));
    wire.strike(hz);
    for (int i = 0; i < 5; ++i) {
        REQUIRE(wire.advance(nullptr, 0.0125, speed, true, 0));
    }
    QImage frame(400, 100, QImage::Format_ARGB32_Premultiplied);
    frame.fill(Qt::transparent);
    QPainter painter(&frame);
    wire.paint(&painter);
    painter.end();
    return frame;
}
} // namespace

TEST_CASE("tuner string has fixed supports, a travelling contour and pitch-scaled speed",
          "[app][tuner]") {
    const auto normal = pluck(320, 1);
    // In 1/16 s, 320 Hz advances half a visual cycle at full speed. Halving
    // either speed or pitch puts the fundamental near a zero crossing.
    CHECK(std::abs(ordinate(normal, 1) - 50) < 1);
    CHECK(std::abs(ordinate(normal, 398) - 50) < 1);
    // The projected centre is y=70. Allow one pixel for raster coverage.
    CHECK(std::abs(ordinate(normal, 200) - 70) < 1);
    CHECK(ordinate(normal, 155) < 35);
    CHECK(std::abs(ordinate(pluck(320, 0.5), 200) - 50) < 10);
    CHECK(std::abs(ordinate(pluck(160, 1), 200) - 50) < 10);
}

TEST_CASE("tuner vibration follows recent input across short reads and releases during pitch hold",
          "[app][tuner]") {
    double strongest = 0;
    TunerController tuner([] { return std::make_unique<ShortReads>(); });
    QObject::connect(&tuner, &TunerController::vibrationChanged,
                     [&] { strongest = std::max(strongest, tuner.vibration()); });
    tuner.setActive(true);
    QElapsedTimer clock;
    clock.start();
    while ((strongest == 0 || tuner.vibration() > 0) && clock.elapsed() < 3000) {
        QCoreApplication::processEvents();
    }
    REQUIRE(tuner.hasReading());
    CHECK(tuner.level() == 1.0);
    CHECK(strongest > 0.35);
    CHECK(strongest < 0.45);
    CHECK(tuner.partials()[1] > 0.1);
    CHECK(tuner.vibration() == 0.0);
    tuner.setActive(false);
}
