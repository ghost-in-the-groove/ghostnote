// SPDX-License-Identifier: AGPL-3.0-or-later
// Written tempo map opened from the transport BPM readout (SE-22).
#include <ghostnote/audio/output_device.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/song.hpp>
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
        (message.contains(QStringLiteral("Scroll.qml")) &&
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
