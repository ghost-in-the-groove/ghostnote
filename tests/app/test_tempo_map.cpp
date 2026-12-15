// SPDX-License-Identifier: AGPL-3.0-or-later
// Written tempo map opened from the transport BPM readout (SE-22).
#include <ghostnote/audio/output_device.hpp>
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
#include <filesystem>
#include <memory>
#include <vector>

namespace {

using ghostnote::app::buildTempoMapSnapshot;
using ghostnote::app::ScoreDocument;
using ghostnote::app::TempoMapGraph;
using ghostnote::app::TempoMapModel;
using ghostnote::app::TempoMapSnapshot;
using ghostnote::app::TempoTransition;

template <typename Done>
bool settle(Done done) {
    QElapsedTimer clock;
    clock.start();
    while (!done() && clock.elapsed() < 5000) {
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
    const bool runnerEnvWarning =
        message.startsWith(QStringLiteral("QFontDatabase: Cannot find font directory")) ||
        message.startsWith(QStringLiteral("Populating font family aliases took")) ||
        message.startsWith(QStringLiteral("OpenThemeData() failed")) ||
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
    CHECK(readout->property("interactive").toBool());
    CHECK(readout->property("value").toInt() == 90);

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
    auto* addButton = popover->findChild<QQuickItem*>(QStringLiteral("tempoMapAddButton"));
    auto* editor = popover->findChild<QQuickItem*>(QStringLiteral("tempoMapEditor"));
    auto* measureField = popover->findChild<QQuickItem*>(QStringLiteral("tempoMapMeasureField"));
    auto* beatPicker = popover->findChild<QQuickItem*>(QStringLiteral("tempoMapBeatPicker"));
    auto* bpmField = popover->findChild<QQuickItem*>(QStringLiteral("tempoMapBpmField"));
    auto* applyButton = popover->findChild<QQuickItem*>(QStringLiteral("tempoMapApplyButton"));
    auto* errorLabel = popover->findChild<QQuickItem*>(QStringLiteral("tempoMapError"));
    auto* conflictBanner = popover->findChild<QQuickItem*>(QStringLiteral("tempoMapConflict"));
    auto* keepButton =
        popover->findChild<QQuickItem*>(QStringLiteral("tempoMapConflictCancelButton"));
    auto* replaceButton = popover->findChild<QQuickItem*>(QStringLiteral("tempoMapReplaceButton"));
    REQUIRE(model);
    REQUIRE(addButton);
    REQUIRE(editor);
    REQUIRE(measureField);
    REQUIRE(beatPicker);
    REQUIRE(bpmField);
    REQUIRE(applyButton);
    REQUIRE(errorLabel);
    REQUIRE(conflictBanner);
    REQUIRE(keepButton);
    REQUIRE(replaceButton);
    REQUIRE(model->rowCount() == 2);

    // 1. Open Add editor, enter invalid BPM, check error shown and map unchanged.
    QMetaObject::invokeMethod(addButton, "clicked");
    QCoreApplication::processEvents();
    CHECK(editor->property("visible").toBool());
    measureField->setProperty("text",
                              QStringLiteral("4")); // 1-based measure 4 == index 3 (occupied)
    bpmField->setProperty("text", QStringLiteral("bad"));
    QMetaObject::invokeMethod(applyButton, "clicked");
    QCoreApplication::processEvents();
    CHECK(errorLabel->property("visible").toBool());
    CHECK_FALSE(conflictBanner->property("visible").toBool());
    CHECK(model->rowCount() == 2);

    // 2. Enter valid BPM on already occupied measure 4 -> conflict banner offers Replace / Keep.
    bpmField->setProperty("text", QStringLiteral("165"));
    QMetaObject::invokeMethod(applyButton, "clicked");
    QCoreApplication::processEvents();
    CHECK(conflictBanner->property("visible").toBool());
    CHECK(roleValue(*model, 1, TempoMapModel::WrittenBpmRole).toDouble() == Catch::Approx(150.0));

    // Keep existing dismisses conflict, then change measure to 6 and add cleanly.
    QMetaObject::invokeMethod(keepButton, "clicked");
    QCoreApplication::processEvents();
    CHECK_FALSE(conflictBanner->property("visible").toBool());
    measureField->setProperty("text", QStringLiteral("6"));
    QMetaObject::invokeMethod(applyButton, "clicked");
    QCoreApplication::processEvents();
    REQUIRE(model->rowCount() == 3);
    CHECK(document.tempoAt(5).value(QStringLiteral("bpm")).toInt() == 165);

    // 3. Edit first point via popover: Measure field locks, beat unit changes to eighth note.
    QMetaObject::invokeMethod(popover, "openEditRow", Q_ARG(int, 0), Q_ARG(int, 1), Q_ARG(int, 4),
                              Q_ARG(bool, false), Q_ARG(QString, QStringLiteral("120")),
                              Q_ARG(bool, false), Q_ARG(bool, true));
    QCoreApplication::processEvents();
    CHECK(measureField->property("readOnly").toBool());
    const int eighthIdx = model->beatUnitOptionIndex(8, false);
    REQUIRE(eighthIdx >= 0);
    beatPicker->setProperty("currentIndex", eighthIdx);
    bpmField->setProperty("text", QStringLiteral("108"));
    QMetaObject::invokeMethod(applyButton, "clicked");
    QCoreApplication::processEvents();
    CHECK(document.tempo() == 108);
    CHECK(document.tempoAt(0).value(QStringLiteral("beat")).toInt() == 8);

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
