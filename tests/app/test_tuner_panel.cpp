// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/audio/microphone_input.hpp>

#include "tuner_controller.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QMouseEvent>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QVariant>
#include <QWheelEvent>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <memory>
#include <numbers>

namespace {

QPointF centre(QQuickItem* item) {
    return item->mapToScene(item->boundingRect().center());
}

void click(QQuickWindow& window, QQuickItem* item, Qt::MouseButton button) {
    const auto pt = centre(item);
    QMouseEvent down(QEvent::MouseButtonPress, pt, pt, QPointF(), button, button, Qt::NoModifier);
    QMouseEvent up(QEvent::MouseButtonRelease, pt, pt, QPointF(), button, Qt::NoButton,
                   Qt::NoModifier);
    QCoreApplication::sendEvent(&window, &down);
    QCoreApplication::sendEvent(&window, &up);
    QCoreApplication::processEvents();
}

QQuickItem* named(QQuickItem* item, const QString& name) {
    if (item->objectName() == name) {
        return item;
    }
    for (QQuickItem* child : item->childItems()) {
        if (auto* found = named(child, name)) {
            return found;
        }
    }
    return nullptr;
}

// How far the middle between the outermost pegs is from the head's.
double pegsOffCentre(QQuickItem* head, int strings) {
    double left = 1e9;
    double right = -1e9;
    for (int string = 0; string < strings; ++string) {
        auto* peg = named(head, QStringLiteral("tunerPeg%1").arg(string));
        REQUIRE(peg);
        left = std::min(left, centre(peg).x());
        right = std::max(right, centre(peg).x());
    }
    return std::abs((left + right) / 2 - centre(head).x());
}

// Enough samples to establish the pitch, then no more device traffic.
class PluckedString final : public ghostnote::audio::MicrophoneSource {
public:
    std::expected<void, std::string> open() override { return {}; }
    void close() override {}
    bool isOpen() const noexcept override { return true; }
    std::string deviceDescription() const override { return "Test input"; }
    double sampleRate() const override { return 48000; }
    float takePeak() noexcept override { return 0.5F; }

    std::size_t read(std::span<float> out) noexcept override {
        const auto count = std::min(out.size(), std::size_t{16384} - frame_);
        for (auto& sample : out.first(count)) {
            const double phase =
                2 * std::numbers::pi * 109.2 * static_cast<double>(frame_++) / sampleRate();
            sample = static_cast<float>(std::sin(phase) * 0.5 + std::sin(2 * phase) * 0.2);
        }
        return count;
    }

private:
    std::size_t frame_ = 0;
};

} // namespace

TEST_CASE("tuner locks a reference string and follows concert pitch", "[app][tuner]") {
    TunerController tuner;
    REQUIRE(tuner.selectedString() == -1);
    tuner.setSelectedString(1);
    CHECK(tuner.targetHz() == 110.0);
    tuner.setA4(432);
    CHECK(tuner.targetHz() == 108.0);
    tuner.setSelectedString(7);
    CHECK(tuner.selectedString() == 1);
    tuner.setTuning(0);
    CHECK(tuner.selectedString() == -1);
    CHECK(tuner.targetHz() == 432.0);
}

TEST_CASE("tuner note edits stay local and preserve reentrant string order", "[app][tuner]") {
    TunerController tuner;
    tuner.showTuning(QStringLiteral("G4 C4 E4 A4"), QStringLiteral("Uke"));
    const auto original = tuner.stringNames();
    REQUIRE(original.size() == 4);
    tuner.setSelectedString(0);
    auto notes = original;
    notes[0] = QStringLiteral("G♭4");
    REQUIRE(tuner.setStringNotes(notes));
    CHECK(tuner.customized());
    CHECK(tuner.stringNames() == notes);
    CHECK(tuner.targetHz() > 369.0);
    CHECK(tuner.targetHz() < 370.0);
    notes[1] = QStringLiteral("X9");
    CHECK_FALSE(tuner.setStringNotes(notes));
    CHECK(tuner.stringNames()[1] == original[1]);
    CHECK_FALSE(tuner.setStringNotes({}));
    tuner.setTuning(tuner.tuning());
    CHECK_FALSE(tuner.customized());
    CHECK(tuner.stringNames() == original);
}

TEST_CASE("tuner dial made out of sight draws its scale as it shows", "[app][tuner]") {
    QQmlEngine engine;
    QQuickWindow window;
    window.resize(400, 220);
    window.setColor(Qt::black);
    QQmlComponent component(&engine);
    component.loadFromModule("Ghostnote.App", "TunerDial");
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());
    // Nothing but the scale: no numbers, needle nor note.
    std::unique_ptr<QObject> object(
        component.createWithInitialProperties({{QStringLiteral("visible"), false},
                                               {QStringLiteral("marks"), false},
                                               {QStringLiteral("reading"), false},
                                               {QStringLiteral("name"), QString()},
                                               {QStringLiteral("octave"), QString()}}));
    auto* dial = qobject_cast<QQuickItem*>(object.get());
    REQUIRE(dial);
    dial->setParentItem(window.contentItem());
    dial->setSize(QSizeF(400, 180));
    window.show();
    const auto drawn = [&window] {
        const QImage image = window.grabWindow().convertToFormat(QImage::Format_RGB32);
        int lit = 0;
        for (int y = 0; y < image.height(); ++y) {
            for (int x = 0; x < image.width(); ++x) {
                lit += qGray(image.pixel(x, y)) > 24 ? 1 : 0;
            }
        }
        return lit;
    };
    QCoreApplication::processEvents();
    CHECK(drawn() == 0);
    dial->setVisible(true);
    QElapsedTimer clock;
    clock.start();
    while (drawn() < 500 && clock.elapsed() < 3000) {
        QCoreApplication::processEvents();
    }
    CHECK(drawn() >= 500);
    auto* waiting = dial->findChild<QQuickItem*>(QStringLiteral("tunerWaiting"));
    REQUIRE(waiting);
    CHECK_FALSE(waiting->isVisible());
    dial->setProperty("waiting", QStringLiteral("Play a note"));
    CHECK(waiting->isVisible());
    dial->setProperty("name", QStringLiteral("A"));
    CHECK_FALSE(waiting->isVisible());
}

TEST_CASE("tuner panel tracks input harmonics and applies visual preferences", "[app][tuner]") {
    QStringList warnings;
    QQmlEngine engine;
    QObject::connect(&engine, &QQmlEngine::warnings, [&](const QList<QQmlError>& messages) {
        for (const auto& error : messages) {
            // The test runner can use the native style without the app's controls configuration.
            if (!error.description().contains(
                    QStringLiteral("The current style does not support customization"))) {
                warnings << error.toString();
            }
        }
    });
    QQuickWindow window;
    window.resize(380, 704);
    QQmlComponent component(&engine);
    component.loadFromModule("Ghostnote.App", "TunerPane");
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());
    std::unique_ptr<QObject> object(component.create());
    auto* pane = qobject_cast<QQuickItem*>(object.get());
    REQUIRE(pane);
    pane->setParentItem(window.contentItem());
    pane->setSize(window.size());
    auto* tuner = pane->findChild<TunerController*>();
    REQUIRE(tuner);
    tuner->setInputMaker([] { return std::make_unique<PluckedString>(); });
    REQUIRE(pane->setProperty("opened", true));
    QElapsedTimer clock;
    clock.start();
    while (!tuner->stable() && clock.elapsed() < 3000) {
        QCoreApplication::processEvents();
    }
    REQUIRE(tuner->stable());
    CHECK(tuner->partials()[0] > 0.75);
    CHECK(tuner->partials()[1] > 0.10);
    CHECK(pane->property("current").toInt() == 1);
    CHECK(pane->property("readingState").toString() == QStringLiteral("flat"));
    tuner->setSelectedString(0);
    CHECK(pane->property("readingState").toString() == QStringLiteral("sharp"));
    CHECK(pane->property("shownName").toString() == QStringLiteral("E"));
    tuner->setSelectedString(-1);
    auto* gear = pane->findChild<QQuickItem*>(QStringLiteral("tunerGear"));
    auto* settings = pane->findChild<QObject*>(QStringLiteral("tunerSettings"));
    auto* dial = pane->findChild<QQuickItem*>(QStringLiteral("tunerDial"));
    auto* head = pane->findChild<QQuickItem*>(QStringLiteral("tunerStrings"));
    auto* scope = pane->findChild<QQuickItem*>(QStringLiteral("tunerScope"));
    REQUIRE(gear);
    REQUIRE(settings);
    REQUIRE(dial);
    REQUIRE(head);
    REQUIRE(scope);
    CHECK(settings->property("speed").toInt() == 30);
    window.show();
    QCoreApplication::processEvents();
    CHECK(pegsOffCentre(head, 6) < 1.0);
    auto* reference = pane->findChild<QQuickItem*>(QStringLiteral("tunerReference"));
    REQUIRE(reference);
    QWheelEvent wheel(centre(reference), centre(reference), QPoint(), QPoint(0, 120), Qt::NoButton,
                      Qt::NoModifier, Qt::NoScrollPhase, false);
    QCoreApplication::sendEvent(&window, &wheel);
    CHECK(tuner->a4() == 441);
    tuner->setA4(440);
    auto* automatic = pane->findChild<QQuickItem*>(QStringLiteral("tunerAuto"));
    REQUIRE(automatic);
    click(window, automatic, Qt::LeftButton);
    CHECK(tuner->selectedString() == 1);
    click(window, automatic, Qt::LeftButton);
    CHECK(tuner->selectedString() == -1);
    for (auto* item : {dial, head, scope}) {
        click(window, item, Qt::RightButton);
        CHECK(settings->property("visible").toBool());
        CHECK(settings->property("page").toInt() == (item == dial ? 1 : item == head ? 2 : 3));
        REQUIRE(QMetaObject::invokeMethod(settings, "close"));
        QCoreApplication::processEvents();
    }
    REQUIRE(QMetaObject::invokeMethod(gear, "clicked"));
    REQUIRE(settings->property("visible").toBool());
    REQUIRE(settings->setProperty("draftDial", 2));
    REQUIRE(settings->setProperty("draftHead", 3));
    REQUIRE(settings->setProperty("draftWire", false));
    REQUIRE(QMetaObject::invokeMethod(settings, "apply"));
    CHECK(dial->property("style").toInt() == 2);
    CHECK(head->property("design").toInt() == 3);
    CHECK_FALSE(scope->isVisible());
    tuner->showTuning(QStringLiteral("G4 C4 E4 A4"), QStringLiteral("Uke"));
    CHECK(head->property("design").toInt() == 0);
    QCoreApplication::processEvents();
    CHECK(pegsOffCentre(head, 4) < 1.0);
    tuner->setTuning(1);
    CHECK(head->property("design").toInt() == 3);
    REQUIRE(pane->setProperty("opened", false));
    CHECK_FALSE(tuner->active());
    INFO(warnings.join(QStringLiteral(" | ")).toStdString());
    CHECK(warnings.isEmpty());
}
