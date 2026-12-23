// SPDX-License-Identifier: AGPL-3.0-or-later
// Written and played measures: the line of played measures and what it
// answers, without a window; and in the window, with a repeat, the song string
// numbering sections and loop handles as the score does, and an A-B loop that
// goes back over the repeat saved as the written measures it plays.
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/song.hpp>

#include "audio_controller.hpp"
#include "played_measures.hpp"
#include "score_document.hpp"
#include "songs_to_edit.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QMetaObject>
#include <QObject>
#include <QQmlApplicationEngine>
#include <QQmlError>
#include <QQmlExtensionPlugin>
#include <QQuickItem>
#include <QQuickWindow>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>
#include <QVariant>
#include <QVariantList>
#include <QVariantMap>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <memory>
#include <string>
#include <utility>
#include <vector>

Q_IMPORT_QML_PLUGIN(Ghostnote_AppPlugin)

namespace {

using ghostnote::app::PlayedMeasures;
using ghostnote::app::ScoreDocument;
using ghostnote::app::testing::SongToEdit;
using ghostnote::audio::Sequence;
using ghostnote::core::Song;

// `measures` measures of 4/4 at quarter = 120, two seconds each.
Song songOf(std::size_t measures) {
    using ghostnote::core::Instrument;
    using ghostnote::core::InstrumentKind;
    using ghostnote::core::Staff;
    using ghostnote::core::Track;
    Song song;
    song.addTrack(
        Track("Piano", Instrument{.name = "Piano", .kind = InstrumentKind::Keyboard}, {Staff{}}));
    song.appendMeasures(measures);
    return song;
}

// The written measure of each played one.
std::vector<int> written(const PlayedMeasures& line) {
    std::vector<int> out;
    for (int played = 0; played < line.count(); ++played) {
        out.push_back(line.writtenMeasureOf(played));
    }
    return out;
}

std::vector<double> numbers(const QVariantList& list) {
    std::vector<double> out;
    for (const QVariant& item : list) {
        out.push_back(item.toDouble());
    }
    return out;
}

template <typename Done>
bool settle(Done done, int timeoutMs = 30000) {
    QElapsedTimer clock;
    clock.start();
    while (!done() && clock.elapsed() < timeoutMs) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    return done();
}

QQuickItem* findItem(QQuickItem* root, const QString& objectName) {
    if (root == nullptr) {
        return nullptr;
    }
    if (root->objectName() == objectName) {
        return root;
    }
    for (QQuickItem* child : root->childItems()) {
        if (QQuickItem* found = findItem(child, objectName)) {
            return found;
        }
    }
    return nullptr;
}

// The main window on a new song of eight measures of two seconds each.
struct MainWindow {
    QTemporaryDir dir;
    QQmlApplicationEngine engine;
    QStringList warnings;
    QQuickWindow* window = nullptr;
    ScoreDocument* score = nullptr;

    MainWindow() {
        QObject::connect(&engine, &QQmlEngine::warnings, &engine,
                         [this](const QList<QQmlError>& list) {
                             for (const QQmlError& error : list) {
                                 // The runner's native style says so of the
                                 // app's scroll bars and pickers.
                                 if (!error.description().contains(
                                         QStringLiteral("does not support customization"))) {
                                     warnings.append(error.toString());
                                 }
                             }
                         });
        engine.setInitialProperties({
            {QStringLiteral("rememberSettings"), false},
            {QStringLiteral("windowStateFile"), dir.filePath(QStringLiteral("window.ini"))},
            {QStringLiteral("recoveryFolder"), dir.filePath(QStringLiteral("recovery"))},
        });
        engine.loadFromModule("Ghostnote.App", "Main");
        REQUIRE_FALSE(engine.rootObjects().isEmpty());
        window = qobject_cast<QQuickWindow*>(engine.rootObjects().front());
        REQUIRE(window != nullptr);
        auto* documents = window->findChild<QObject*>(QStringLiteral("documents"));
        REQUIRE(QMetaObject::invokeMethod(documents, "newSong",
                                          Q_ARG(QString, QStringLiteral("electric-guitar"))));
        score = window->property("score").value<ScoreDocument*>();
        REQUIRE(settle([&] { return score && score->pageCount() > 0 && !score->busy(); }));
        REQUIRE(score->measureCount() == 8);
    }

    // Measures 1 to 4 played twice: 1 2 3 4 1 2 3 4 5 6 7 8.
    void repeatFirstFour() {
        score->setRepeats(0, {{QStringLiteral("start"), true}});
        score->setRepeats(3, {{QStringLiteral("times"), 2}});
        REQUIRE(settle([&] { return !score->busy() && score->duration() == Catch::Approx(24.0); }));
    }

    QQuickItem* songString() {
        auto* item = window->findChild<QQuickItem*>(QStringLiteral("songString"));
        REQUIRE(item != nullptr);
        return item;
    }

    // The A-B loop from measure 4 to measure 2 of the second time through.
    void loopBackOverTheRepeat() {
        auto* audio = window->findChild<AudioController*>();
        REQUIRE(audio != nullptr);
        audio->setLoop(6.0, 12.0);
        REQUIRE(audio->looping());
        QCoreApplication::processEvents();
    }
};

} // namespace

TEST_CASE("played measures: a song without repeats plays its written measures",
          "[app][playedmeasures]") {
    const Sequence sequence(songOf(4));
    const PlayedMeasures line(sequence.measures());
    CHECK(line.count() == 4);
    CHECK(line.holds(sequence.measures()));
    CHECK(written(line) == std::vector{0, 1, 2, 3});
    CHECK(line.writtenMeasureOf(4) == -1);
    CHECK(line.writtenMeasureOf(-1) == -1);

    CHECK(line.playedMeasureAt(-1.0) == 0);
    CHECK(line.playedMeasureAt(1.9) == 0);
    CHECK(line.playedMeasureAt(1.9995) == 1); // a millisecond early
    CHECK(line.playedMeasureAt(100.0) == 3);
    CHECK(line.startOf(2) == Catch::Approx(4.0));
    CHECK(line.endOf(9) == Catch::Approx(8.0));

    CHECK(numbers(line.playedMeasuresIn(2.0, 6.0)) == std::vector{1.0, 2.0});
    CHECK(numbers(line.writtenMeasuresIn(2.0, 6.0)) == std::vector{1.0, 2.0});
    CHECK(numbers(line.playedMeasuresIn(2.5, 2.6)) == std::vector{1.0, 1.0});

    // Dragged ends: the nearest edge, the earlier start and the later end of
    // two as near.
    CHECK(line.nearestStart(4.9, 3) == 2);
    CHECK(line.nearestStart(7.0, 1) == 1);
    CHECK(line.nearestStart(3.0, 3) == 1);
    CHECK(line.nearestEnd(4.9, 0) == 1);
    CHECK(line.nearestEnd(5.0, 0) == 2);
    CHECK(line.nearestEnd(0.0, 2) == 2);

    CHECK(line.stepFrom(2.5, false) == Catch::Approx(2.0));
    CHECK(line.stepFrom(2.0, false) == Catch::Approx(0.0));
    CHECK(line.stepFrom(0.0, false) == Catch::Approx(0.0));
    CHECK(line.stepFrom(2.5, true) == Catch::Approx(4.0));
    CHECK(line.stepFrom(7.0, true) == Catch::Approx(8.0));
    CHECK(numbers(line.startsEvery(2)) == std::vector{0.0, 4.0});
}

TEST_CASE("played measures: a repeat plays written measures twice", "[app][playedmeasures]") {
    // |: 1 2 3 4 :| 5
    Song song = songOf(5);
    song.measureHeader(0).repeatStart = true;
    song.measureHeader(3).repeatTimes = 2;
    const Sequence sequence(song);
    const PlayedMeasures line(sequence.measures());
    CHECK(written(line) == std::vector{0, 1, 2, 3, 0, 1, 2, 3, 4});

    // From measure 4 to measure 2 of the second time: it plays 4, 1 and 2,
    // which only measures 1 to 4 hold, and those play it all.
    CHECK(numbers(line.playedMeasuresIn(6.0, 12.0)) == std::vector{3.0, 5.0});
    CHECK(numbers(line.writtenMeasuresIn(6.0, 12.0)) == std::vector{0.0, 3.0});
    const auto passage = sequence.passage(0, 3);
    REQUIRE(passage.has_value());
    CHECK(passage->first == Catch::Approx(0.0));
    CHECK(passage->second == Catch::Approx(8.0));

    // Within the second time through, the written measures are the same ones.
    CHECK(numbers(line.writtenMeasuresIn(10.0, 14.0)) == std::vector{1.0, 2.0});
}

TEST_CASE("played measures: a volta leaves its first ending out the second time",
          "[app][playedmeasures]") {
    // |: 1 2 [1. 3 :|] [2. 4] 5
    Song song = songOf(5);
    song.measureHeader(0).repeatStart = true;
    song.measureHeader(2).alternateEndings = 1;
    song.measureHeader(2).repeatTimes = 2;
    song.measureHeader(3).alternateEndings = 2;
    const Sequence sequence(song);
    const PlayedMeasures line(sequence.measures());
    CHECK(written(line) == std::vector{0, 1, 2, 0, 1, 3, 4});

    // From the first ending into the second.
    CHECK(numbers(line.writtenMeasuresIn(4.0, 12.0)) == std::vector{0.0, 3.0});
    const auto passage = sequence.passage(0, 3);
    REQUIRE(passage.has_value());
    CHECK(passage->second == Catch::Approx(12.0));
}

TEST_CASE("played measures: none before a song is sequenced", "[app][playedmeasures]") {
    const PlayedMeasures line;
    CHECK(line.count() == 0);
    CHECK(line.holds({}));
    CHECK(line.playedMeasureAt(1.0) == -1);
    CHECK(line.writtenMeasureOf(0) == -1);
    CHECK(line.startOf(0) == 0.0);
    CHECK(line.endOf(0) == 0.0);
    CHECK(line.playedMeasuresIn(0.0, 1.0).isEmpty());
    CHECK(line.writtenMeasuresIn(0.0, 1.0).isEmpty());
    CHECK(line.nearestStart(0.0, 0) == -1);
    CHECK(line.nearestEnd(0.0, 0) == -1);
    CHECK(line.stepFrom(1.0, true) == 0.0);
    CHECK(line.startsEvery(1).isEmpty());
}

TEST_CASE("played measures: the document's change with the times, not with the notes",
          "[app][playedmeasures]") {
    SongToEdit song("new");
    ScoreDocument& score = song.score;
    int changes = 0;
    QObject::connect(&score, &ScoreDocument::playedMeasuresChanged, [&changes] { ++changes; });
    CHECK(score.playedMeasures().count() == 8);

    score.typeDigit(3);
    REQUIRE(song.laidOut());
    CHECK(changes == 0);

    score.setTempoFrom(0, 60);
    REQUIRE(song.laidOut());
    CHECK(changes == 1);
    CHECK(score.playedMeasures().startOf(1) == Catch::Approx(4.0));
}

TEST_CASE("played measures: the song string numbers measures as the score does",
          "[app][playedmeasures]") {
    MainWindow main;
    // Named before the repeat: the string hears of sections with a new
    // sequence, which the repeat makes.
    main.score->setSection(4, QStringLiteral("Chorus"));
    main.repeatFirstFour();
    QQuickItem* string = main.songString();
    string->setProperty("labels", true);
    string->setProperty("numbers", true);
    main.loopBackOverTheRepeat();

    // Measure 5 is the ninth played.
    REQUIRE(settle([&] { return findItem(string, QStringLiteral("sectionName0")) != nullptr; }));
    QQuickItem* name = findItem(string, QStringLiteral("sectionName0"));
    CHECK(name->property("text").toString().toStdString() == "5 · Chorus");

    QQuickItem* start = findItem(string, QStringLiteral("loopStartHandle"));
    QQuickItem* end = findItem(string, QStringLiteral("loopEndHandle"));
    REQUIRE(start != nullptr);
    REQUIRE(end != nullptr);
    CHECK(start->property("label").toString().toStdString() == "Loop start, measure 4");
    CHECK(end->property("label").toString().toStdString() == "Loop end, measure 2");

    INFO(main.warnings.join(QStringLiteral("; ")).toStdString());
    CHECK(main.warnings.isEmpty());
}

TEST_CASE("played measures: each pass of a repeat names the section that plays",
          "[app][playedmeasures]") {
    Song song = songOf(8);
    song.measureHeader(2).section = "Verse";
    song.measureHeader(0).repeatStart = true;
    song.measureHeader(3).repeatTimes = 2;
    song.measureHeader(6).section = "Outro";
    const Sequence sequence(song);
    std::vector<std::pair<std::string, double>> marks;
    for (const QVariant& item : ghostnote::app::sectionsAsPlayed(song, sequence.measures())) {
        const QVariantMap mark = item.toMap();
        marks.emplace_back(mark.value(QStringLiteral("name")).toString().toStdString(),
                           mark.value(QStringLiteral("seconds")).toDouble());
    }
    // 1 2 3 4 1 2 3 4 5 6 7 8: the second time starts before the first section.
    CHECK(marks == std::vector<std::pair<std::string, double>>{
                       {"Verse", 4.0}, {"", 8.0}, {"Verse", 12.0}, {"Outro", 20.0}});
}

TEST_CASE("played measures: the song line hears of a section renamed", "[app][playedmeasures]") {
    SongToEdit song("new");
    ScoreDocument& score = song.score;
    const auto name = [&] {
        const QVariantList marks = score.playedSectionMarks();
        return marks.isEmpty() ? QString()
                               : marks.front().toMap().value(QStringLiteral("name")).toString();
    };
    score.setSection(0, QStringLiteral("Verse"));
    REQUIRE(song.laidOut());
    CHECK(name() == QStringLiteral("Verse"));
    score.setSection(0, QStringLiteral("Intro"));
    REQUIRE(song.laidOut());
    CHECK(name() == QStringLiteral("Intro"));
}

TEST_CASE("played measures: a loop back over a repeat is saved with every measure it plays",
          "[app][playedmeasures]") {
    MainWindow main;
    main.repeatFirstFour();
    main.loopBackOverTheRepeat();

    REQUIRE(QMetaObject::invokeMethod(main.window, "askLoopName"));
    QObject* dialog = nullptr;
    REQUIRE(settle([&] {
        dialog = main.window->findChild<QObject*>(QStringLiteral("saveLoopDialog"));
        return dialog != nullptr;
    }));
    // It plays measures 4, 1 and 2: the written range holding them all.
    CHECK(dialog->property("first").toInt() == 0);
    CHECK(dialog->property("last").toInt() == 3);
    const QVariantList span = main.score->loopSpan(0, 3);
    REQUIRE(span.size() == 2);
    CHECK(span[0].toDouble() == Catch::Approx(0.0));
    CHECK(span[1].toDouble() == Catch::Approx(8.0));

    INFO(main.warnings.join(QStringLiteral("; ")).toStdString());
    CHECK(main.warnings.isEmpty());
}
