// SPDX-License-Identifier: AGPL-3.0-or-later
// Written tempo map opened from the transport BPM readout (SE-22, SE-23, SE-24).
#include <ghostnote/audio/output_device.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tempo_map.hpp>
#include <ghostnote/io/native_format.hpp>

#include "audio_controller.hpp"
#include "score_document.hpp"
#include "tempo_map_model.hpp"
#include "tempo_map_view.hpp"
#include <QAbstractItemModel>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QStringList>
#include <QTemporaryDir>
#include <QUrl>
#include <QVariantMap>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cmath>
#include <filesystem>
#include <memory>
#include <vector>

namespace {

using ghostnote::app::applyTempoDragPreview;
using ghostnote::app::buildTempoCurveSegments;
using ghostnote::app::buildTempoMapSnapshot;
using ghostnote::app::ScoreDocument;
using ghostnote::app::TempoDragPreview;
using ghostnote::app::TempoMapGraph;
using ghostnote::app::TempoMapModel;
using ghostnote::app::TempoMapPoint;
using ghostnote::app::TempoMapSnapshot;
using ghostnote::app::tempoPointDragBounds;
using ghostnote::app::TempoTransition;
using ghostnote::app::transitionShortLabel;

template <typename Done>
bool settle(Done done) {
    QElapsedTimer clock;
    clock.start();
    while (!done() && clock.elapsed() < 15000) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    return done();
}

class NullDevice final : public ghostnote::audio::OutputDevice {
public:
    std::expected<void, std::string>
    open(const ghostnote::audio::OutputDeviceChoice& /*device*/) override {
        return {};
    }
    std::vector<ghostnote::audio::OutputDeviceInfo> outputDevices() override { return {}; }
    [[nodiscard]] std::string deviceDescription() const override { return {}; }
    [[nodiscard]] double sampleRate() const override { return 48000.0; }
    void setSource(ghostnote::audio::AudioSource* /*source*/) override {}
    void playTone(double /*frequencyHz*/, double /*seconds*/) noexcept override {}
    void stop() noexcept override {}
    [[nodiscard]] bool isPlaying() const noexcept override { return false; }
    [[nodiscard]] ghostnote::audio::BlockTiming blockTiming() const override { return {}; }
    void resetBlockTiming() noexcept override {}
};

QVariant roleValue(const QAbstractItemModel& model, int row, int role) {
    return model.data(model.index(row, 0), role);
}

QQuickItem* findVisibleVisualChild(QQuickItem* parent, const QString& objectName) {
    if (!parent) {
        return nullptr;
    }
    for (QQuickItem* child : parent->childItems()) {
        if (child->objectName() == objectName && child->isVisible()) {
            return child;
        }
        if (QQuickItem* nested = findVisibleVisualChild(child, objectName)) {
            return nested;
        }
    }
    return nullptr;
}

void clickItem(QQuickWindow& window, QQuickItem& item, const QPointF& point) {
    const auto at = item.mapToScene(point);
    for (const auto type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
        QMouseEvent mouse(type, at, window.mapToGlobal(at), Qt::LeftButton,
                          type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton,
                          Qt::NoModifier);
        QCoreApplication::sendEvent(&window, &mouse);
        QCoreApplication::processEvents();
    }
}

void historyKey(QQuickWindow& window, int key) {
    QKeyEvent press(QEvent::KeyPress, key, Qt::ControlModifier);
    QKeyEvent release(QEvent::KeyRelease, key, Qt::ControlModifier);
    QCoreApplication::sendEvent(&window, &press);
    QCoreApplication::sendEvent(&window, &release);
    QCoreApplication::processEvents();
}

QStringList& capturedWarnings() {
    static QStringList warnings;
    return warnings;
}

QtMessageHandler& previousHandler() {
    static QtMessageHandler handler = nullptr;
    return handler;
}

void collectWarnings(QtMsgType type, const QMessageLogContext& context, const QString& message) {
    // The headless test runner omits Material qtquickcontrols2.conf and system font dirs.
    // Qt's own render loop says so when a window goes away as its last animation ends.
    const bool runnerEnvWarning =
        message.startsWith(QStringLiteral("QFontDatabase: Cannot find font directory")) ||
        message.startsWith(QStringLiteral("Populating font family aliases took")) ||
        message.startsWith(QStringLiteral("OpenThemeData() failed")) ||
        message.startsWith(QStringLiteral("QUnifiedTimer::stopAnimationDriver")) ||
        ((message.contains(QStringLiteral("Scroll.qml")) ||
          message.contains(QStringLiteral("Picker.qml"))) &&
         message.contains(QStringLiteral("does not support customization")));
    if (!runnerEnvWarning &&
        (type == QtWarningMsg || type == QtCriticalMsg || type == QtFatalMsg)) {
        capturedWarnings().append(message);
    }
    if (previousHandler() != nullptr) {
        previousHandler()(type, context, message);
    }
}

} // namespace

TEST_CASE("Tempo map: written BPM, practice speed and effective BPM stay distinct", "[app]") {
    ScoreDocument document;
    document.newSong(QStringLiteral("electric-guitar"));
    REQUIRE(settle([&] { return !document.busy() && document.sequence() != nullptr; }));

    document.setTempo(120);
    document.setSpeed(75);
    REQUIRE(settle([&] { return !document.busy(); }));

    TempoMapModel model;
    model.setDocument(&document);
    model.setActive(true);

    REQUIRE(model.rowCount() == 1);
    CHECK(model.currentWrittenBpm() == Catch::Approx(120.0));
    CHECK(model.currentWrittenBpmText() == QStringLiteral("120"));
    CHECK(model.practiceSpeed() == 75);
    CHECK(model.currentEffectiveBpm() == Catch::Approx(90.0));
    CHECK(model.currentEffectiveBpmText() == QStringLiteral("90"));
    CHECK(roleValue(model, 0, TempoMapModel::WrittenBpmRole).toDouble() == Catch::Approx(120.0));
    CHECK(roleValue(model, 0, TempoMapModel::EffectiveBpmRole).toDouble() == Catch::Approx(90.0));
    CHECK(roleValue(model, 0, TempoMapModel::EffectiveBpmTextRole).toString() ==
          QStringLiteral("90"));

    document.setSpeed(100);
    CHECK(model.currentWrittenBpm() == Catch::Approx(120.0));
    CHECK(model.currentEffectiveBpm() == Catch::Approx(120.0));
    CHECK(model.currentEffectiveBpmText() == QStringLiteral("120"));

    document.setSpeed(50);
    CHECK(model.currentWrittenBpm() == Catch::Approx(120.0));
    CHECK(model.practiceSpeed() == 50);
    CHECK(model.currentEffectiveBpm() == Catch::Approx(60.0));
    CHECK(roleValue(model, 0, TempoMapModel::EffectiveBpmTextRole).toString() ==
          QStringLiteral("60"));
}

TEST_CASE("Tempo map: agrees with tempoAt across steps, accelerando, ritardando and final hold",
          "[app]") {
    ScoreDocument document;
    document.newSong(QStringLiteral("electric-guitar"));
    REQUIRE(settle([&] { return !document.busy(); }));

    REQUIRE(document.measureCount() == 8);
    document.setTempo(120);
    document.setTempoFrom(2, 140);
    document.setTempoGradual(2, true); // 140 -> 160 accelerando
    document.setTempoFrom(4, 160);
    document.setTempoGradual(4, true); // 160 -> 96 ritardando
    document.setTempoFrom(6, 96);
    document.setTempoGradual(6, true); // final point still holds
    REQUIRE(settle([&] { return !document.busy(); }));

    TempoMapModel model;
    model.setDocument(&document);
    model.setActive(true);

    REQUIRE(model.rowCount() == 4);
    CHECK(roleValue(model, 0, TempoMapModel::MeasureNumberRole).toInt() == 1);
    CHECK(roleValue(model, 0, TempoMapModel::WrittenBpmRole).toDouble() == Catch::Approx(120.0));
    CHECK(roleValue(model, 0, TempoMapModel::TransitionRole).toString() == QStringLiteral("hold"));

    CHECK(roleValue(model, 1, TempoMapModel::MeasureNumberRole).toInt() == 3);
    CHECK(roleValue(model, 1, TempoMapModel::WrittenBpmRole).toDouble() == Catch::Approx(140.0));
    CHECK(roleValue(model, 1, TempoMapModel::TransitionRole).toString() ==
          QStringLiteral("accelerando"));

    CHECK(roleValue(model, 2, TempoMapModel::MeasureNumberRole).toInt() == 5);
    CHECK(roleValue(model, 2, TempoMapModel::WrittenBpmRole).toDouble() == Catch::Approx(160.0));
    CHECK(roleValue(model, 2, TempoMapModel::TransitionRole).toString() ==
          QStringLiteral("ritardando"));

    CHECK(roleValue(model, 3, TempoMapModel::MeasureNumberRole).toInt() == 7);
    CHECK(roleValue(model, 3, TempoMapModel::WrittenBpmRole).toDouble() == Catch::Approx(96.0));
    CHECK(roleValue(model, 3, TempoMapModel::TransitionRole).toString() == QStringLiteral("hold"));

    for (int m = 0; m < document.measureCount(); ++m) {
        model.setCurrentMeasure(m);
        const QVariantMap card = document.tempoAt(m);
        CHECK(model.currentWrittenBpm() ==
              Catch::Approx(card.value(QStringLiteral("bpm")).toDouble()));
        CHECK(model.currentBeatDenominator() == card.value(QStringLiteral("beat")).toInt());
        CHECK(model.currentBeatDotted() == card.value(QStringLiteral("dotted")).toBool());
        const int active = model.activePointIndex();
        REQUIRE(active >= 0);
        for (int row = 0; row < model.rowCount(); ++row) {
            CHECK(roleValue(model, row, TempoMapModel::IsCurrentRole).toBool() == (row == active));
        }
    }
}

TEST_CASE(
    "Tempo map: preserves imported beat units, fractional BPM, mid-measure offsets and repeats",
    "[app]") {
    using namespace ghostnote::core;

    Song song;
    song.addTrack(Track::fromPreset(*findInstrumentPreset("electric-guitar")));
    song.appendMeasures(6); // 6 measures
    song.setStartTempo(Tempo(84.0, Duration(NoteValue::Quarter, 1)));
    song.measureHeader(0).tempoChanges.push_back(
        TempoChange{.offset = Fraction{},
                    .tempo = Tempo(84.0, Duration(NoteValue::Quarter, 1)),
                    .gradual = true});
    song.measureHeader(2).tempoChanges.push_back(
        TempoChange{.offset = Fraction(1, 2),
                    .tempo = Tempo(112.5, Duration(NoteValue::Eighth, 0)),
                    .gradual = true});
    // Eighth = 112.5 is slower in whole notes/s than dotted quarter = 84?
    // dotted quarter = 84 -> 84 * 0.375 / 60 = 0.525 wholes/s.
    // eighth = 112.5 -> 112.5 * 0.125 / 60 = 0.234375 wholes/s (ritardando!).
    song.measureHeader(4).tempoChanges.push_back(
        TempoChange{.offset = Fraction{},
                    .tempo = Tempo(120.0, Duration(NoteValue::Quarter, 0)),
                    .gradual = false});

    // Repeat measures 1..3 twice (0-based 1..3).
    song.measureHeader(1).repeatStart = true;
    song.measureHeader(3).repeatTimes = 2;

    const TempoMapSnapshot snapshot = buildTempoMapSnapshot(song);
    CHECK(snapshot.measureCount == 6);
    CHECK(snapshot.hasRepeats);
    REQUIRE(snapshot.points.size() == 3);

    CHECK(snapshot.points[0].measure == 0);
    CHECK(snapshot.points[0].first);
    CHECK(snapshot.points[0].beatDenominator == 4);
    CHECK(snapshot.points[0].dotted);
    CHECK(snapshot.points[0].bpm == Catch::Approx(84.0));
    CHECK(snapshot.points[0].transition == TempoTransition::Ritardando);
    CHECK(snapshot.points[0].playCount == 1);

    CHECK(snapshot.points[1].measure == 2);
    CHECK(snapshot.points[1].offset == Fraction(1, 2));
    CHECK(snapshot.points[1].beatDenominator == 8);
    CHECK_FALSE(snapshot.points[1].dotted);
    CHECK(snapshot.points[1].bpm == Catch::Approx(112.5));
    CHECK(snapshot.points[1].transition == TempoTransition::Accelerando);
    CHECK(snapshot.points[1].playCount == 2);

    CHECK(snapshot.points[2].measure == 4);
    CHECK(snapshot.points[2].playCount == 1);
    CHECK(snapshot.points[2].transition == TempoTransition::Hold);

    // Verify through ScoreDocument opening a saved .ghost file too.
    QTemporaryDir temp;
    REQUIRE(temp.isValid());
    const std::filesystem::path file =
        std::filesystem::path(temp.path().toStdWString()) / L"imported-tempo.ghost";
    ghostnote::io::saveNative(song, file);

    ScoreDocument document;
    document.open(QUrl::fromLocalFile(QString::fromStdWString(file.wstring())));
    REQUIRE(settle(
        [&] { return document.status() == ScoreDocument::Status::Ready && !document.busy(); }));

    TempoMapModel model;
    model.setDocument(&document);
    model.setActive(true);
    REQUIRE(model.rowCount() == 3);
    CHECK(model.hasRepeats());
    CHECK(roleValue(model, 0, TempoMapModel::BeatDottedRole).toBool());
    CHECK(roleValue(model, 1, TempoMapModel::PositionLabelRole).toString() ==
          QStringLiteral("3 + 1/2"));
    CHECK(roleValue(model, 1, TempoMapModel::WrittenBpmTextRole).toString() ==
          QStringLiteral("112.5"));
    CHECK(roleValue(model, 1, TempoMapModel::PlayCountRole).toInt() == 2);
    CHECK(roleValue(model, 2, TempoMapModel::PlayCountRole).toInt() == 1);
}

TEST_CASE("Tempo map: stays idle when inactive and refreshes when opened", "[app]") {
    ScoreDocument document;
    document.newSong(QStringLiteral("electric-guitar"));
    REQUIRE(settle([&] { return !document.busy(); }));

    TempoMapModel model;
    model.setDocument(&document);
    CHECK_FALSE(model.active());
    CHECK(model.rowCount() == 0);

    document.setTempoFrom(2, 145);
    REQUIRE(settle([&] { return !document.busy(); }));
    CHECK(model.rowCount() == 0);
    CHECK(model.revision() == 0);

    model.setActive(true);
    CHECK(model.rowCount() == 2);
    CHECK(model.revision() == 1);
}

TEST_CASE("Tempo map: BPM readout opens popover, draws curve and jumps to selected row", "[app]") {
    capturedWarnings().clear();
    previousHandler() = qInstallMessageHandler(collectWarnings);
    struct HandlerGuard {
        ~HandlerGuard() { qInstallMessageHandler(previousHandler()); }
    } guard;

    ScoreDocument document;
    AudioController playback([] { return std::make_unique<NullDevice>(); });
    document.newSong(QStringLiteral("electric-guitar"));
    playback.setDocument(&document);
    REQUIRE(settle([&] { return !document.busy() && document.sequence() != nullptr; }));

    document.setTempo(120);
    document.setTempoFrom(2, 160);
    document.setSpeed(75);
    REQUIRE(settle([&] { return !document.busy() && document.sequence() != nullptr; }));

    QQmlEngine engine;
    QQmlComponent component(&engine);
    component.setData(R"(
        import QtQuick
        import QtQuick.Controls
        import Ghostnote.App

        ApplicationWindow {
            id: win
            width: 1120
            height: 720
            visible: true

            required property ScoreDocument document
            required property AudioController playback

            CommandBar {
                id: bar
                objectName: "commandBar"
                width: win.width
                document: win.document
                playback: win.playback
                hasScore: true
            }
        }
    )",
                      QUrl());
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());

    std::unique_ptr<QObject> rootObj(component.createWithInitialProperties(
        {{QStringLiteral("document"), QVariant::fromValue(&document)},
         {QStringLiteral("playback"), QVariant::fromValue(&playback)}}));
    auto* window = qobject_cast<QQuickWindow*>(rootObj.get());
    REQUIRE(window);
    QCoreApplication::processEvents();

    auto* readout = window->findChild<QQuickItem*>(QStringLiteral("tempoReadout"));
    REQUIRE(readout);
    auto* percent = window->findChild<QQuickItem*>(QStringLiteral("practiceSpeedLabel"));
    auto* button = window->findChild<QQuickItem*>(QStringLiteral("speedButton"));
    REQUIRE(percent);
    REQUIRE(button);
    for (const int value : {100, 75}) {
        document.setSpeed(value);
        QCoreApplication::processEvents();
        const auto centre = percent->mapToItem(button, QPointF(percent->width() / 2, 0));
        CHECK(std::abs(centre.x() - button->width() / 2) <= 1.);
    }
    CHECK(readout->property("interactive").toBool());
    CHECK(readout->property("value").toInt() == 90);
    REQUIRE(settle([&] { return !document.busy(); }));

    // A speed preset is audible only after activation. Previewing it never
    // rebuilds the sequence or changes the speed the transport displays.
    REQUIRE(QMetaObject::invokeMethod(button, "clicked"));
    auto* popup = window->findChild<QObject*>(QStringLiteral("speedPopup"));
    REQUIRE(popup);
    REQUIRE(settle([&] { return popup->property("opened").toBool(); }));
    auto* preview = popup->findChild<QQuickItem*>(QStringLiteral("speedPreview"));
    REQUIRE(preview);
    const auto jobs = document.sequenceWork();
    CHECK(preview->property("tempo").toInt() == 90);
    REQUIRE(popup->setProperty("hoveredSpeed", 50));
    CHECK(preview->property("tempo").toInt() == 60);
    CHECK(document.speed() == 75);
    CHECK(document.sequenceWork() == jobs);
    playback.setTrainer(true);
    CHECK(preview->property("training").toBool());
    CHECK(preview->property("passes").toInt() == playback.trainerPasses());
    playback.setTrainer(false);
    REQUIRE(QMetaObject::invokeMethod(popup, "close"));
    REQUIRE(settle([&] { return !popup->property("visible").toBool(); }));
    CHECK(popup->property("hoveredSpeed").toInt() == 0);

    REQUIRE(QMetaObject::invokeMethod(readout, "clicked"));

    QObject* popover = nullptr;
    REQUIRE(settle([&] {
        for (QObject* candidate :
             window->findChildren<QObject*>(QStringLiteral("tempoMapPopover"))) {
            if (candidate->property("opened").toBool()) {
                popover = candidate;
                return true;
            }
        }
        return false;
    }));
    REQUIRE(popover != nullptr);

    auto* model = popover->findChild<TempoMapModel*>(QStringLiteral("tempoMapModel"));
    REQUIRE(model);
    CHECK(model->currentWrittenBpmText() == QStringLiteral("120"));
    CHECK(model->practiceSpeed() == 75);
    CHECK(model->currentEffectiveBpmText() == QStringLiteral("90"));
    REQUIRE(model->rowCount() == 2);

    auto* graph = popover->findChild<TempoMapGraph*>(QStringLiteral("tempoMapGraph"));
    REQUIRE(graph);
    CHECK(graph->measureAtX(0.0) == 0);
    CHECK(graph->measureAtX(graph->width()) == document.measureCount() - 1);

    CHECK(popover->findChild<QObject*>(QStringLiteral("tempoMapAuditionButton")) == nullptr);
    CHECK(popover->findChild<QObject*>(QStringLiteral("tempoMapEditor")) == nullptr);
    CHECK(popover->findChild<QObject*>(QStringLiteral("tempoMapFit")) != nullptr);
    CHECK(popover->findChild<QObject*>(QStringLiteral("tempoMapShowList")) != nullptr);

    REQUIRE(graph->height() > 100.);
    REQUIRE(graph->width() > 500.);
    auto* speed = popover->findChild<QQuickItem*>(QStringLiteral("tempoMapSpeed"));
    REQUIRE(speed);
    const auto width = readout->width();
    speed->setProperty("text", QStringLiteral("50"));
    CHECK(popover->property("proposedReading").toString() == QStringLiteral("60"));
    CHECK(model->currentEffectiveBpmText() == QStringLiteral("90"));
    CHECK(document.speed() == 75);
    speed->setProperty("text", QStringLiteral("81"));
    REQUIRE(QMetaObject::invokeMethod(speed, "editingFinished"));
    REQUIRE(settle([&] { return document.speed() == 81 && !document.busy(); }));
    CHECK(readout->width() == width);
    auto* undoSpeed = popover->findChild<QQuickItem*>(QStringLiteral("tempoMapUndo"));
    REQUIRE(undoSpeed);
    REQUIRE(QMetaObject::invokeMethod(undoSpeed, "clicked"));
    REQUIRE(settle([&] { return document.speed() == 75 && !document.busy(); }));
    CHECK(speed->property("text").toString() == QStringLiteral("75"));
    CHECK(readout->width() == width);

    const auto target = 40. + (graph->width() - 52.) * 3. / document.measureCount();
    clickItem(*window, *graph, QPointF(target, graph->height() - 12.));
    CHECK(playback.position() == Catch::Approx(document.measureStart(3)).margin(.03));
    CHECK(model->rowCount() == 2);
    clickItem(*window, *graph, QPointF(target, 80.));
    REQUIRE(settle([&] { return model->rowCount() == 3; }));
    historyKey(*window, Qt::Key_Z);
    REQUIRE(settle([&] { return model->rowCount() == 2; }));
    historyKey(*window, Qt::Key_Y);
    REQUIRE(settle([&] { return model->rowCount() == 3; }));
    historyKey(*window, Qt::Key_Z);
    REQUIRE(settle([&] { return model->rowCount() == 2 && !document.busy(); }));

    // Jump to measure 3 (row 1, 0-based measure 2) through the popover action.
    REQUIRE(QMetaObject::invokeMethod(popover, "jumpToMeasure", Q_ARG(int, 2)));
    CHECK(document.caretMeasure() == 2);
    CHECK(playback.position() == Catch::Approx(document.measureStart(2)));

    // Closing updates the readout's active state cleanly.
    REQUIRE(QMetaObject::invokeMethod(popover, "close"));
    REQUIRE(settle([&] { return !popover->property("opened").toBool(); }));
    CHECK_FALSE(readout->property("active").toBool());
    INFO(capturedWarnings().join(QStringLiteral("\n")).toStdString());
    CHECK(capturedWarnings().isEmpty());
}

TEST_CASE("Tempo map: edits first point, beat unit, occupied choice, removal, undo and save/reopen",
          "[app]") {
    using ghostnote::app::parseMeasureNumberInput;
    using ghostnote::app::parseTempoBpmInput;

    CHECK_FALSE(parseTempoBpmInput(QStringLiteral("")).has_value());
    CHECK_FALSE(parseTempoBpmInput(QStringLiteral("abc")).has_value());
    CHECK_FALSE(parseTempoBpmInput(QStringLiteral("9.9")).has_value());
    CHECK_FALSE(parseTempoBpmInput(QStringLiteral("1000")).has_value());
    REQUIRE(parseTempoBpmInput(QStringLiteral(" 112,5 ")).has_value());
    CHECK(*parseTempoBpmInput(QStringLiteral(" 112,5 ")) == Catch::Approx(112.5));
    CHECK_FALSE(parseMeasureNumberInput(QStringLiteral("0")).has_value());
    CHECK_FALSE(parseMeasureNumberInput(QStringLiteral("2a")).has_value());
    REQUIRE(parseMeasureNumberInput(QStringLiteral(" 4 ")).has_value());
    CHECK(*parseMeasureNumberInput(QStringLiteral(" 4 ")) == 4);

    ScoreDocument document;
    document.newSong(QStringLiteral("electric-guitar"));
    REQUIRE(settle([&] { return !document.busy(); }));

    TempoMapModel model;
    model.setDocument(&document);
    model.setActive(true);
    REQUIRE(model.rowCount() == 1);

    // Invalid input does not change the song or push an undo step.
    const QVariantMap badBpm = model.addPoint(QStringLiteral("3"), QStringLiteral("0"), 4, false);
    CHECK_FALSE(badBpm.value(QStringLiteral("ok")).toBool());
    CHECK(badBpm.value(QStringLiteral("status")).toString() == QStringLiteral("invalid-bpm"));
    CHECK_FALSE(document.canUndo());
    CHECK(model.rowCount() == 1);

    const QVariantMap badMeasure =
        model.addPoint(QStringLiteral("99"), QStringLiteral("110"), 4, false);
    CHECK_FALSE(badMeasure.value(QStringLiteral("ok")).toBool());
    CHECK(badMeasure.value(QStringLiteral("status")).toString() ==
          QStringLiteral("invalid-measure"));
    CHECK_FALSE(document.canUndo());

    // Edit the first point: change beat unit to dotted quarter and BPM to 90.
    const QVariantMap editFirst =
        model.updatePoint(0, QStringLiteral("1"), QStringLiteral("90"), 4, true, false);
    REQUIRE(editFirst.value(QStringLiteral("ok")).toBool());
    REQUIRE(editFirst.value(QStringLiteral("changed")).toBool());
    CHECK(model.currentWrittenBpm() == Catch::Approx(90.0));
    CHECK(model.currentBeatDenominator() == 4);
    CHECK(model.currentBeatDotted());
    // Syncs with ScoreDocument / MeasurePopup readout and printed layout.
    CHECK(document.tempo() == 90);
    const QVariantMap popupM0 = document.tempoAt(0);
    CHECK(popupM0.value(QStringLiteral("bpm")).toInt() == 90);
    CHECK(popupM0.value(QStringLiteral("beat")).toInt() == 4);
    CHECK(popupM0.value(QStringLiteral("dotted")).toBool());

    // Initial point cannot be removed.
    const QVariantMap removeFirst = model.removePoint(0);
    CHECK_FALSE(removeFirst.value(QStringLiteral("ok")).toBool());
    CHECK(removeFirst.value(QStringLiteral("status")).toString() ==
          QStringLiteral("cannot-remove-initial"));
    CHECK(model.rowCount() == 1);

    // Add interior points at measures 3 and 5.
    REQUIRE(model.addPoint(QStringLiteral("3"), QStringLiteral("132.5"), 8, false, true)
                .value(QStringLiteral("ok"))
                .toBool());
    REQUIRE(model.addPoint(QStringLiteral("5"), QStringLiteral("144"), 4, false, false)
                .value(QStringLiteral("ok"))
                .toBool());
    REQUIRE(model.rowCount() == 3);

    // Attempting to add onto occupied measure 3 asks first, leaving map intact until confirmed.
    const QVariantMap occupied =
        model.addPoint(QStringLiteral("3"), QStringLiteral("160"), 4, false, false, false);
    CHECK_FALSE(occupied.value(QStringLiteral("ok")).toBool());
    CHECK(occupied.value(QStringLiteral("occupied")).toBool());
    CHECK(occupied.value(QStringLiteral("existingMeasure")).toInt() == 3);
    CHECK(roleValue(model, 1, TempoMapModel::WrittenBpmRole).toDouble() == Catch::Approx(132.5));

    // Confirm replacement on measure 3 cleanly, then undo restores 132.5 BPM dotted-less eighth.
    const QVariantMap replaced =
        model.addPoint(QStringLiteral("3"), QStringLiteral("160"), 4, false, false, true);
    REQUIRE(replaced.value(QStringLiteral("ok")).toBool());
    CHECK(roleValue(model, 1, TempoMapModel::WrittenBpmRole).toDouble() == Catch::Approx(160.0));
    document.undo();
    CHECK(roleValue(model, 1, TempoMapModel::WrittenBpmRole).toDouble() == Catch::Approx(132.5));

    // Remove interior point (row 1 = measure 3), verify MeasurePopup sync, undo restores it.
    REQUIRE(model.removePoint(1).value(QStringLiteral("ok")).toBool());
    REQUIRE(model.rowCount() == 2);
    CHECK_FALSE(document.tempoAt(2).value(QStringLiteral("own")).toBool());
    document.undo();
    REQUIRE(model.rowCount() == 3);
    CHECK(document.tempoAt(2).value(QStringLiteral("own")).toBool());
    CHECK(document.tempoAt(2).value(QStringLiteral("gradual")).toBool());

    // Verify Measure 5 state in MeasurePopup, settle layout/pages, then save & reopen.
    REQUIRE(settle([&] { return !document.busy() && document.pageCount() > 0; }));
    CHECK(document.tempoAt(4).value(QStringLiteral("bpm")).toInt() == 144);
    CHECK(document.tempoAt(4).value(QStringLiteral("own")).toBool());

    QTemporaryDir temp;
    REQUIRE(temp.isValid());
    const std::filesystem::path file =
        std::filesystem::path(temp.path().toStdWString()) / L"edited-tempo-map.ghost";
    REQUIRE(document.editedSong() != nullptr);
    const std::vector<double> expectedStarts =
        ghostnote::core::TempoMap(*document.editedSong()).measureStarts(*document.editedSong());
    ghostnote::io::saveNative(*document.editedSong(), file);

    ScoreDocument reopened;
    reopened.open(QUrl::fromLocalFile(QString::fromStdWString(file.wstring())));
    REQUIRE(settle(
        [&] { return reopened.status() == ScoreDocument::Status::Ready && !reopened.busy(); }));

    TempoMapModel reopenedModel;
    reopenedModel.setDocument(&reopened);
    reopenedModel.setActive(true);
    REQUIRE(reopenedModel.rowCount() == 3);
    CHECK(roleValue(reopenedModel, 0, TempoMapModel::WrittenBpmRole).toDouble() ==
          Catch::Approx(90.0));
    CHECK(roleValue(reopenedModel, 0, TempoMapModel::BeatDottedRole).toBool());
    CHECK(roleValue(reopenedModel, 1, TempoMapModel::MeasureNumberRole).toInt() == 3);
    CHECK(roleValue(reopenedModel, 1, TempoMapModel::WrittenBpmRole).toDouble() ==
          Catch::Approx(132.5));
    CHECK(roleValue(reopenedModel, 1, TempoMapModel::BeatDenominatorRole).toInt() == 8);
    CHECK(roleValue(reopenedModel, 1, TempoMapModel::GradualRole).toBool());
    CHECK(roleValue(reopenedModel, 2, TempoMapModel::MeasureNumberRole).toInt() == 5);
    CHECK(roleValue(reopenedModel, 2, TempoMapModel::WrittenBpmRole).toDouble() ==
          Catch::Approx(144.0));

    REQUIRE(reopened.editedSong() != nullptr);
    const std::vector<double> actualStarts =
        ghostnote::core::TempoMap(*reopened.editedSong()).measureStarts(*reopened.editedSong());
    REQUIRE(actualStarts.size() == expectedStarts.size());
    for (std::size_t i = 0; i < expectedStarts.size(); ++i) {
        CHECK(actualStarts[i] == Catch::Approx(expectedStarts[i]));
    }
}

TEST_CASE("Tempo map: a tempo with more decimals than shown stays when something else changes",
          "[app]") {
    ScoreDocument document;
    document.newSong(QStringLiteral("electric-guitar"));
    REQUIRE(settle([&] { return !document.busy(); }));
    TempoMapModel model;
    model.setDocument(&document);
    model.setActive(true);
    REQUIRE(model.addPoint(QStringLiteral("3"), QStringLiteral("90"), 4, false)
                .value(QStringLiteral("ok"))
                .toBool());
    REQUIRE(model.movePoint(0, 0, 133.3333).value(QStringLiteral("ok")).toBool());
    const auto exact = [&] {
        return model.snapshot().points.front().bpm == Catch::Approx(133.3333).epsilon(1e-9);
    };
    REQUIRE(exact());

    REQUIRE(model.setPointGradual(0, true).value(QStringLiteral("ok")).toBool());
    CHECK(exact());
    // The table hands back the text it shows.
    const QString shown = ghostnote::app::formatTempoBpm(model.snapshot().points.front().bpm);
    REQUIRE(model.updatePoint(0, QStringLiteral("1"), shown, 8, false, true)
                .value(QStringLiteral("ok"))
                .toBool());
    CHECK(exact());
    REQUIRE(model.updatePoint(0, QStringLiteral("1"), QStringLiteral("133"), 8, false, true)
                .value(QStringLiteral("ok"))
                .toBool());
    CHECK(model.snapshot().points.front().bpm == Catch::Approx(133.0));
}

TEST_CASE("Tempo map: popover UI adds, validates, handles conflicts, edits and removes points",
          "[app]") {
    capturedWarnings().clear();
    previousHandler() = qInstallMessageHandler(collectWarnings);
    struct HandlerGuard {
        ~HandlerGuard() { qInstallMessageHandler(previousHandler()); }
    } guard;

    ScoreDocument document;
    AudioController playback([] { return std::make_unique<NullDevice>(); });
    document.newSong(QStringLiteral("electric-guitar"));
    playback.setDocument(&document);
    REQUIRE(settle([&] { return !document.busy() && document.sequence() != nullptr; }));
    document.setTempo(120);
    document.setTempoFrom(3, 150);
    REQUIRE(settle([&] { return !document.busy() && document.sequence() != nullptr; }));

    QQmlEngine engine;
    QQmlComponent component(&engine);
    component.setData(R"(
        import QtQuick
        import QtQuick.Controls
        import Ghostnote.App

        ApplicationWindow {
            id: win
            width: 1120
            height: 760
            visible: true

            required property ScoreDocument document
            required property AudioController playback

            CommandBar {
                id: bar
                width: win.width
                document: win.document
                playback: win.playback
                hasScore: true
            }
        }
    )",
                      QUrl());
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());

    std::unique_ptr<QObject> rootObj(component.createWithInitialProperties(
        {{QStringLiteral("document"), QVariant::fromValue(&document)},
         {QStringLiteral("playback"), QVariant::fromValue(&playback)}}));
    auto* window = qobject_cast<QQuickWindow*>(rootObj.get());
    REQUIRE(window);
    QCoreApplication::processEvents();

    auto* readout = window->findChild<QQuickItem*>(QStringLiteral("tempoReadout"));
    REQUIRE(readout);
    REQUIRE(QMetaObject::invokeMethod(readout, "clicked"));

    QObject* popover = nullptr;
    REQUIRE(settle([&] {
        for (QObject* candidate :
             window->findChildren<QObject*>(QStringLiteral("tempoMapPopover"))) {
            if (candidate->property("opened").toBool()) {
                popover = candidate;
                return true;
            }
        }
        return false;
    }));
    REQUIRE(popover != nullptr);

    auto* model = popover->findChild<TempoMapModel*>(QStringLiteral("tempoMapModel"));
    REQUIRE(model);
    REQUIRE(model->rowCount() == 2);
    auto* graph = popover->findChild<TempoMapGraph*>(QStringLiteral("tempoMapGraph"));
    auto* show = popover->findChild<QQuickItem*>(QStringLiteral("tempoMapShowList"));
    REQUIRE(graph);
    REQUIRE(show);
    auto* list = popover->findChild<QQuickItem*>(QStringLiteral("tempoMapTable"));
    REQUIRE(list);
    CHECK_FALSE(list->isVisible());
    REQUIRE(QMetaObject::invokeMethod(show, "clicked"));
    REQUIRE(settle([&] {
        return list->isVisible() &&
               findVisibleVisualChild(list, QStringLiteral("tempoMapBpmField"));
    }));
    auto* field = findVisibleVisualChild(list, QStringLiteral("tempoMapBpmField"));
    field->setProperty("text", QStringLiteral("bad"));
    REQUIRE(QMetaObject::invokeMethod(field, "editingFinished"));
    auto* error = popover->findChild<QQuickItem*>(QStringLiteral("tempoMapError"));
    REQUIRE(error);
    CHECK(error->isVisible());
    CHECK(document.tempo() == 120);
    const auto occupied = graph->pointPosition(1);
    CHECK_FALSE(graph->addPointAtPosition(occupied.x(), occupied.y()).value("ok").toBool());
    CHECK(model->rowCount() == 2);
    auto* picker = findVisibleVisualChild(list, QStringLiteral("tempoMapBeatPicker"));
    REQUIRE(picker);
    REQUIRE(QMetaObject::invokeMethod(picker, "activated",
                                      Q_ARG(int, model->beatUnitOptionIndex(8, false))));
    REQUIRE(settle([&] { return document.tempoAt(0).value("beat").toInt() == 8; }));
    REQUIRE(settle([&] {
        field = findVisibleVisualChild(list, QStringLiteral("tempoMapBpmField"));
        return field != nullptr;
    }));
    field->setProperty("text", QStringLiteral("108"));
    REQUIRE(QMetaObject::invokeMethod(field, "editingFinished"));
    REQUIRE(settle([&] { return document.tempo() == 108; }));
    const auto x = 40. + (graph->width() - 52.) * 5. / document.measureCount();
    REQUIRE(graph->addPointAtPosition(x, 80.).value("ok").toBool());
    REQUIRE(settle([&] { return model->rowCount() == 3; }));

    // 4. Remove interior point (row 1) via the delegate's delete button.
    auto* table = popover->findChild<QQuickItem*>(QStringLiteral("tempoMapTable"));
    REQUIRE(table);
    auto* tableContent = table->property("contentItem").value<QQuickItem*>();
    REQUIRE(tableContent);
    QMetaObject::invokeMethod(table, "forceLayout");
    QQuickItem* visibleRemove = nullptr;
    REQUIRE(settle([&] {
        visibleRemove = findVisibleVisualChild(tableContent, QStringLiteral("tempoMapRemoveRow"));
        return visibleRemove != nullptr;
    }));
    REQUIRE(visibleRemove != nullptr);
    QMetaObject::invokeMethod(visibleRemove, "clicked");
    QCoreApplication::processEvents();
    CHECK(model->rowCount() == 2);

    REQUIRE(QMetaObject::invokeMethod(popover, "close"));
    REQUIRE(settle([&] { return !popover->property("opened").toBool(); }));
    INFO(capturedWarnings().join(QStringLiteral("\n")).toStdString());
    CHECK(capturedWarnings().isEmpty());
}

TEST_CASE("Tempo map: 80 -> 120 -> 90 BPM compares graph, table, step vs ramp, repeat, endpoint "
          "edit and playback Sequence",
          "[app]") {
    ScoreDocument document;
    document.newSong(QStringLiteral("electric-guitar"));
    REQUIRE(settle([&] { return !document.busy(); }));

    // Ensure 6 written measures in 4/4 (1 whole note per measure).
    while (document.measureCount() > 6) {
        document.caretToMeasure(document.measureCount() - 1);
        document.removeMeasure();
    }
    REQUIRE(document.measureCount() == 6);

    TempoMapModel model;
    model.setDocument(&document);
    model.setActive(true);

    // Measure 1 = 80 BPM gradual, Measure 3 = 120 BPM gradual, Measure 5 = 90 BPM gradual (final).
    REQUIRE(model.updatePoint(0, QStringLiteral("1"), QStringLiteral("80"), 4, false, true)
                .value(QStringLiteral("ok"))
                .toBool());
    REQUIRE(model.addPoint(QStringLiteral("3"), QStringLiteral("120"), 4, false, true)
                .value(QStringLiteral("ok"))
                .toBool());
    REQUIRE(model.addPoint(QStringLiteral("5"), QStringLiteral("90"), 4, false, true)
                .value(QStringLiteral("ok"))
                .toBool());

    REQUIRE(model.rowCount() == 3);
    CHECK(roleValue(model, 0, TempoMapModel::TransitionRole).toString() ==
          QStringLiteral("accelerando"));
    CHECK(roleValue(model, 1, TempoMapModel::TransitionRole).toString() ==
          QStringLiteral("ritardando"));
    // Final point holds until another point exists, even when gradual is armed.
    CHECK(roleValue(model, 2, TempoMapModel::GradualRole).toBool());
    CHECK(roleValue(model, 2, TempoMapModel::TransitionRole).toString() == QStringLiteral("hold"));
    CHECK(model.isFinalPoint(2));

    const auto segments = buildTempoCurveSegments(model.snapshot());
    REQUIRE(segments.size() == 3);
    CHECK(segments[0].transition == TempoTransition::Accelerando);
    CHECK(segments[0].gradual);
    CHECK(segments[0].startBpm == Catch::Approx(80.0));
    CHECK(segments[0].endBpm == Catch::Approx(120.0));
    CHECK(segments[1].transition == TempoTransition::Ritardando);
    CHECK(segments[1].gradual);
    CHECK(segments[1].startBpm == Catch::Approx(120.0));
    CHECK(segments[1].endBpm == Catch::Approx(90.0));
    CHECK(segments[2].transition == TempoTransition::Hold);
    CHECK_FALSE(segments[2].gradual);
    CHECK(segments[2].startBpm == Catch::Approx(90.0));
    CHECK(segments[2].endBpm == Catch::Approx(90.0));
    CHECK(transitionShortLabel(segments[0].transition) == QStringLiteral("accel."));
    CHECK(transitionShortLabel(segments[1].transition) == QStringLiteral("rit."));
    CHECK(transitionShortLabel(segments[2].transition).isEmpty());

    // Exact closed-form ADR-0082 timings across 4/4 measures:
    // m1..m2 (2 wholes, 80 -> 120): 2 / ((120 - 80)/240) * ln(120/80) = 12 * ln(1.5)
    // m3..m4 (2 wholes, 120 -> 90): 2 / ((90 - 120)/240) * ln(90/120) = 16 * ln(4/3)
    // m5..m6 (2 wholes, hold 90): 2 / (90 / 240) = 16 / 3
    const double expectedRampUp = 12.0 * std::log(1.5);
    const double expectedRampDown = 16.0 * std::log(4.0 / 3.0);
    const double expectedTailHold = 16.0 / 3.0;

    REQUIRE(document.editedSong() != nullptr);
    const ghostnote::core::TempoMap rampMap(*document.editedSong());
    const std::vector<double> starts = rampMap.measureStarts(*document.editedSong());
    REQUIRE(starts.size() == 7);
    CHECK(starts[2] - starts[0] == Catch::Approx(expectedRampUp));
    CHECK(starts[4] - starts[2] == Catch::Approx(expectedRampDown));
    CHECK(starts[6] - starts[4] == Catch::Approx(expectedTailHold));

    REQUIRE(settle([&] { return !document.busy() && document.sequence() != nullptr; }));
    ghostnote::app::TempoClock clock;
    const auto middle = document.sequence()->measures()[1].start;
    CHECK(clock.writtenBpm(&document, middle) == Catch::Approx(100.));
    TempoMapGraph plot;
    plot.setModel(&model);
    CHECK(plot.measureGuide(1).value("bpm").toDouble() == Catch::Approx(100.));
    CHECK_FALSE(plot.measureGuide(1).value("occupied").toBool());
    CHECK(plot.measureGuide(2).value("occupied").toBool());
    const ghostnote::audio::Sequence rampSeq(*document.editedSong());
    REQUIRE(rampSeq.measures().size() == 6);
    CHECK(rampSeq.measures()[2].start - rampSeq.measures()[0].start ==
          Catch::Approx(expectedRampUp));
    CHECK(rampSeq.measures()[4].start - rampSeq.measures()[2].start ==
          Catch::Approx(expectedRampDown));
    CHECK(rampSeq.duration() ==
          Catch::Approx(expectedRampUp + expectedRampDown + expectedTailHold));

    // Step comparison: toggling m1 and m3 to Hold gives exact step durations (6.0 s and 4.0 s).
    REQUIRE(model.setPointGradual(0, false).value(QStringLiteral("ok")).toBool());
    REQUIRE(model.setPointGradual(1, false).value(QStringLiteral("ok")).toBool());
    const auto stepSegs = buildTempoCurveSegments(model.snapshot());
    CHECK_FALSE(stepSegs[0].gradual);
    CHECK_FALSE(stepSegs[1].gradual);
    const ghostnote::audio::Sequence stepSeq(*document.editedSong());
    REQUIRE(stepSeq.measures().size() == 6);
    CHECK(stepSeq.measures()[2].start - stepSeq.measures()[0].start == Catch::Approx(6.0));
    CHECK(stepSeq.measures()[4].start - stepSeq.measures()[2].start == Catch::Approx(4.0));
    CHECK(stepSeq.duration() == Catch::Approx(6.0 + 4.0 + expectedTailHold));

    // Restore gradual transitions on m1 and m3.
    REQUIRE(model.setPointGradual(0, true).value(QStringLiteral("ok")).toBool());
    REQUIRE(model.setPointGradual(1, true).value(QStringLiteral("ok")).toBool());

    // Edit endpoint m5 from 90 to 150 BPM -> m3 flips from ritardando to accelerando, undo restores
    // it.
    REQUIRE(model.movePoint(2, 4, 150.0).value(QStringLiteral("ok")).toBool());
    CHECK(roleValue(model, 1, TempoMapModel::TransitionRole).toString() ==
          QStringLiteral("accelerando"));
    const double expectedFlipUp = 16.0 * std::log(1.25);
    const ghostnote::audio::Sequence editedSeq(*document.editedSong());
    REQUIRE(editedSeq.measures().size() == 6);
    CHECK(editedSeq.measures()[4].start - editedSeq.measures()[2].start ==
          Catch::Approx(expectedFlipUp));
    document.undo();
    CHECK(roleValue(model, 1, TempoMapModel::TransitionRole).toString() ==
          QStringLiteral("ritardando"));

    // Repeat over m3..m4 plays the ritardando ramp twice and shows x2 playCount.
    document.setRepeats(2, {{QStringLiteral("start"), true}});
    document.setRepeats(3, {{QStringLiteral("times"), 2}});
    CHECK(model.hasRepeats());
    CHECK(roleValue(model, 1, TempoMapModel::PlayCountRole).toInt() == 2);
    const ghostnote::audio::Sequence repeatSeq(*document.editedSong());
    CHECK(repeatSeq.duration() ==
          Catch::Approx(expectedRampUp + 2.0 * expectedRampDown + expectedTailHold));

    // Adding a point at measure 6 automatically activates m5's armed gradual flag!
    REQUIRE(model.addPointAt(5, 72.0, false).value(QStringLiteral("ok")).toBool());
    REQUIRE(model.rowCount() == 4);
    CHECK(roleValue(model, 2, TempoMapModel::TransitionRole).toString() ==
          QStringLiteral("ritardando"));
    CHECK(roleValue(model, 3, TempoMapModel::TransitionRole).toString() == QStringLiteral("hold"));
}

TEST_CASE("Tempo map: a point dragged up or down keeps its place in the song", "[app]") {
    using namespace ghostnote::core;

    // Two changes in the second measure, and one in the first beside the start.
    Song song;
    song.addTrack(Track::fromPreset(*findInstrumentPreset("electric-guitar")));
    song.appendMeasures(6);
    const auto change = [&](std::size_t measure, Fraction offset, double bpm) {
        song.measureHeader(measure).tempoChanges.push_back(
            TempoChange{.offset = offset,
                        .tempo = Tempo(bpm, Duration(NoteValue::Quarter, 0)),
                        .gradual = false});
    };
    change(0, Fraction{}, 100.0);
    change(0, Fraction(1, 2), 110.0);
    change(2, Fraction{}, 90.0);
    change(2, Fraction(1, 2), 140.0);
    change(5, Fraction{}, 120.0);
    QTemporaryDir temp;
    REQUIRE(temp.isValid());
    const std::filesystem::path file =
        std::filesystem::path(temp.path().toStdWString()) / L"two-in-a-measure.ghost";
    ghostnote::io::saveNative(song, file);
    ScoreDocument document;
    document.open(QUrl::fromLocalFile(QString::fromStdWString(file.wstring())));
    REQUIRE(settle(
        [&] { return document.status() == ScoreDocument::Status::Ready && !document.busy(); }));

    TempoMapModel model;
    model.setDocument(&document);
    model.setActive(true);
    REQUIRE(model.rowCount() == 5);
    TempoMapGraph graph;
    graph.setModel(&model);
    graph.setWidth(460.0);
    graph.setHeight(136.0);

    // Taken left of its middle, on it and right of it, by a hand that goes
    // two pixels aside.
    for (int row = 1; row < 5; ++row) {
        for (const double taken : {-6.0, 0.0, 6.0}) {
            for (const double aside : {-2.0, 2.0}) {
                INFO("row " << row << ", taken at " << taken << ", " << aside << " aside");
                const TempoMapPoint before = model.snapshot().points[static_cast<std::size_t>(row)];
                const QPointF at = graph.pointPosition(row);
                REQUIRE(graph.beginDrag(row, at.x() + taken));
                graph.updateDrag(at.x() + taken + aside, at.y() - 9.0);
                CHECK(graph.previewMeasure() == before.measure);
                CHECK(graph.pointPosition(row).x() == Catch::Approx(at.x()));
                REQUIRE(graph.commitDrag().value(QStringLiteral("ok")).toBool());
                const TempoMapPoint& after = model.snapshot().points[static_cast<std::size_t>(row)];
                CHECK(after.measure == before.measure);
                CHECK(after.offset == before.offset);
                CHECK(after.bpm != before.bpm);
                document.undo();
            }
        }
    }

    // The second of the third measure goes to the fourth, and no farther than
    // the change after it lets it.
    const QPointF at = graph.pointPosition(3);
    const double measureWidth = (graph.pointPosition(4).x() - graph.pointPosition(2).x()) / 3.0;
    REQUIRE(graph.beginDrag(3, at.x()));
    graph.updateDrag(at.x() + measureWidth * 0.4, at.y());
    CHECK(graph.previewMeasure() == 3);
    graph.updateDrag(at.x() + measureWidth * 3.0, at.y());
    CHECK(graph.previewMeasure() == 4);
    graph.updateDrag(at.x(), at.y());
    CHECK(graph.previewMeasure() == 2);
    graph.cancelDrag();
}

TEST_CASE("Tempo map: graph drag previews without rebuilding song, commits one undo step, and "
          "a single click adds a point at the nearest measure",
          "[app]") {
    ScoreDocument document;
    document.newSong(QStringLiteral("electric-guitar"));
    REQUIRE(settle([&] { return !document.busy(); }));
    REQUIRE(document.measureCount() == 8);

    TempoMapModel model;
    model.setDocument(&document);
    model.setActive(true);
    REQUIRE(model.addPoint(QStringLiteral("3"), QStringLiteral("100"), 4, false, true)
                .value(QStringLiteral("ok"))
                .toBool());
    REQUIRE(model.addPoint(QStringLiteral("7"), QStringLiteral("140"), 4, false, false)
                .value(QStringLiteral("ok"))
                .toBool());

    // Bounds keep measure 1 fixed at [0, 0] and constrain interior point between [1, 5].
    const auto firstBounds = tempoPointDragBounds(model.snapshot(), 0);
    CHECK(firstBounds.minMeasure == 0);
    CHECK(firstBounds.maxMeasure == 0);
    const auto midBounds = tempoPointDragBounds(model.snapshot(), 1);
    CHECK(midBounds.minMeasure == 1);
    CHECK(midBounds.maxMeasure == 5);

    TempoMapGraph graph;
    graph.setModel(&model);
    graph.setWidth(460.0);
    graph.setHeight(136.0);

    int songChangedCount = 0;
    int mapChangedCount = 0;
    QObject::connect(&document, &ScoreDocument::songChanged, &document,
                     [&] { ++songChangedCount; });
    QObject::connect(&model, &TempoMapModel::mapChanged, &model, [&] { ++mapChangedCount; });

    const QPointF p1 = graph.pointPosition(1);
    REQUIRE(p1.x() > 40.0);
    CHECK(graph.pointIndexAt(p1.x(), p1.y()) == 1);

    // Drag horizontally and vertically through 10 pointer samples with zero song rebuilds.
    REQUIRE(graph.beginDrag(1, p1.x()));
    CHECK(graph.previewActive());
    for (int step = 1; step <= 10; ++step) {
        graph.updateDrag(p1.x() + step * 8.0, p1.y() - step * 3.0);
    }
    CHECK(songChangedCount == 0);
    CHECK(mapChangedCount == 0);
    CHECK(graph.previewMeasure() >= 2);
    CHECK(graph.previewMeasure() <= 5);
    CHECK(graph.previewBpm() > 100.0);
    CHECK_FALSE(graph.previewLabel().isEmpty());

    // Cancel leaves song completely untouched.
    graph.cancelDrag();
    CHECK_FALSE(graph.previewActive());
    CHECK(songChangedCount == 0);
    CHECK(roleValue(model, 1, TempoMapModel::MeasureNumberRole).toInt() == 3);
    CHECK(roleValue(model, 1, TempoMapModel::WrittenBpmRole).toDouble() == Catch::Approx(100.0));

    // Commit a drag to measure ~5 (index 4) and higher BPM -> exactly ONE undo step!
    REQUIRE(graph.beginDrag(1, p1.x()));
    graph.updateDrag(260.0, 22.0);
    const int expectedMeasure = graph.previewMeasure();
    const double expectedBpm = graph.previewBpm();
    const QVariantMap committed = graph.commitDrag();
    REQUIRE(committed.value(QStringLiteral("ok")).toBool());
    CHECK_FALSE(graph.previewActive());
    CHECK(songChangedCount == 1);
    CHECK(roleValue(model, 1, TempoMapModel::MeasureIndexRole).toInt() == expectedMeasure);
    CHECK(roleValue(model, 1, TempoMapModel::WrittenBpmRole).toDouble() ==
          Catch::Approx(expectedBpm));

    document.undo();
    CHECK(roleValue(model, 1, TempoMapModel::MeasureNumberRole).toInt() == 3);
    CHECK(roleValue(model, 1, TempoMapModel::WrittenBpmRole).toDouble() == Catch::Approx(100.0));

    // Adding a point at a plot pixel position creates 1 undoable point.
    // Six is free. The nearest measure to x=340 is seven, already occupied.
    CHECK(graph.guideAt(340., 40.).value("occupied").toBool());
    const QVariantMap added = graph.addPointAtPosition(295.0, 40.0);
    REQUIRE(added.value(QStringLiteral("ok")).toBool());
    REQUIRE(model.rowCount() == 4);
    document.undo();
    REQUIRE(model.rowCount() == 3);
}

TEST_CASE("Tempo map: inline transitions, zoom, undo and the shared play button", "[app]") {
    capturedWarnings().clear();
    previousHandler() = qInstallMessageHandler(collectWarnings);
    struct HandlerGuard {
        ~HandlerGuard() { qInstallMessageHandler(previousHandler()); }
    } guard;

    ScoreDocument document;
    AudioController playback([] { return std::make_unique<NullDevice>(); });
    document.newSong(QStringLiteral("electric-guitar"));
    playback.setDocument(&document);
    REQUIRE(settle([&] { return !document.busy() && document.sequence() != nullptr; }));
    document.setTempo(80);
    document.setTempoFrom(2, 120);
    REQUIRE(settle([&] { return !document.busy() && document.sequence() != nullptr; }));

    QQmlEngine engine;
    QQmlComponent component(&engine);
    component.setData(R"(
        import QtQuick
        import QtQuick.Controls
        import Ghostnote.App

        ApplicationWindow {
            id: win
            width: 1120
            height: 760
            visible: true

            required property ScoreDocument document
            required property AudioController playback

            CommandBar {
                id: bar
                width: win.width
                document: win.document
                playback: win.playback
                hasScore: true
            }
        }
    )",
                      QUrl());
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());

    std::unique_ptr<QObject> rootObj(component.createWithInitialProperties(
        {{QStringLiteral("document"), QVariant::fromValue(&document)},
         {QStringLiteral("playback"), QVariant::fromValue(&playback)}}));
    auto* window = qobject_cast<QQuickWindow*>(rootObj.get());
    REQUIRE(window);
    QCoreApplication::processEvents();

    auto* readout = window->findChild<QQuickItem*>(QStringLiteral("tempoReadout"));
    REQUIRE(readout);
    REQUIRE(QMetaObject::invokeMethod(readout, "clicked"));

    QObject* popover = nullptr;
    REQUIRE(settle([&] {
        for (QObject* candidate :
             window->findChildren<QObject*>(QStringLiteral("tempoMapPopover"))) {
            if (candidate->property("opened").toBool()) {
                popover = candidate;
                return true;
            }
        }
        return false;
    }));
    REQUIRE(popover != nullptr);

    auto* model = popover->findChild<TempoMapModel*>(QStringLiteral("tempoMapModel"));
    REQUIRE(model);
    auto* graph = popover->findChild<TempoMapGraph*>(QStringLiteral("tempoMapGraph"));
    REQUIRE(graph);
    const double full = graph->pointPosition(1).x() - 40.;
    REQUIRE(graph->setProperty("viewSpan", 0.5));
    CHECK(graph->pointPosition(1).x() - 40. == Catch::Approx(2 * full));
    REQUIRE(graph->setProperty("viewStart", 0.5));
    CHECK(graph->measureAtX(40.) == model->measureCount() / 2);
    REQUIRE(graph->setProperty("viewStart", 0.));
    REQUIRE(graph->setProperty("viewSpan", 1.));
    CHECK(graph->secondsAtX(40. + full) == Catch::Approx(document.measureStart(2)));
    CHECK(graph->secondsAtX(44. + full, true) == Catch::Approx(document.measureStart(2)));
    CHECK(graph->secondsAtX(44. + full) > document.measureStart(2));
    auto* show = popover->findChild<QQuickItem*>(QStringLiteral("tempoMapShowList"));
    REQUIRE(show);
    REQUIRE(QMetaObject::invokeMethod(show, "clicked"));
    auto* table = popover->findChild<QQuickItem*>(QStringLiteral("tempoMapTable"));
    REQUIRE(table);
    REQUIRE(settle([&] {
        return findVisibleVisualChild(table, QStringLiteral("tempoMapTransition")) != nullptr;
    }));
    auto* transition = findVisibleVisualChild(table, QStringLiteral("tempoMapTransition"));
    REQUIRE(QMetaObject::invokeMethod(transition, "activated", Q_ARG(int, 1)));
    REQUIRE(settle([&] { return roleValue(*model, 0, TempoMapModel::GradualRole).toBool(); }));
    auto* undo = popover->findChild<QQuickItem*>(QStringLiteral("tempoMapUndo"));
    auto* redo = popover->findChild<QQuickItem*>(QStringLiteral("tempoMapRedo"));
    REQUIRE(undo);
    REQUIRE(redo);
    REQUIRE(QMetaObject::invokeMethod(undo, "clicked"));
    REQUIRE(settle([&] { return !roleValue(*model, 0, TempoMapModel::GradualRole).toBool(); }));
    REQUIRE(QMetaObject::invokeMethod(redo, "clicked"));
    REQUIRE(settle([&] { return roleValue(*model, 0, TempoMapModel::GradualRole).toBool(); }));
    CHECK(roleValue(*model, 1, TempoMapModel::TransitionRole).toString() == QStringLiteral("hold"));
    auto* play = window->findChild<QQuickItem*>(QStringLiteral("playButton"));
    REQUIRE(play);
    clickItem(*window, *play, play->boundingRect().center());
    REQUIRE(settle([&] { return playback.playingSong(); }));
    CHECK(popover->property("opened").toBool());
    clickItem(*window, *play, play->boundingRect().center());
    REQUIRE(settle([&] { return !playback.playingSong(); }));

    REQUIRE(QMetaObject::invokeMethod(popover, "close"));
    REQUIRE(settle([&] { return !popover->property("opened").toBool(); }));
    INFO(capturedWarnings().join(QStringLiteral("\n")).toStdString());
    CHECK(capturedWarnings().isEmpty());
}
