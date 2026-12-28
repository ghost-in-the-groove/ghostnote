// SPDX-License-Identifier: AGPL-3.0-or-later
// The lyric sheet (ADR-0480) as the window edits it: written, broken into
// lines, dragged and marked by ear through the document.
#include <ghostnote/audio/output_device.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/duration.hpp>
#include <ghostnote/core/lyrics.hpp>
#include <ghostnote/core/song.hpp>

#include "audio_controller.hpp"
#include "lyric_row_item.hpp"
#include "lyric_sheet_model.hpp"
#include "score_document.hpp"
#include <QClipboard>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QImage>
#include <QMouseEvent>
#include <QObject>
#include <QPainter>
#include <QPointF>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <expected>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace ghostnote;
using app::LyricRowItem;
using app::LyricSheetModel;
using app::ScoreDocument;
using Catch::Approx;

// Ready at once, and plays nothing by itself.
class NullDevice final : public audio::OutputDevice {
public:
    std::expected<void, std::string> open(const audio::OutputDeviceChoice& /*device*/) override {
        return {};
    }
    std::vector<audio::OutputDeviceInfo> outputDevices() override { return {}; }
    [[nodiscard]] std::string deviceDescription() const override { return {}; }
    [[nodiscard]] double sampleRate() const override { return 48000.0; }
    void setSource(audio::AudioSource* /*source*/) override {}
    void playTone(double /*frequencyHz*/, double /*seconds*/) noexcept override {}
    void stop() noexcept override {}
    [[nodiscard]] bool isPlaying() const noexcept override { return false; }
    [[nodiscard]] audio::BlockTiming blockTiming() const override { return {}; }
    void resetBlockTiming() noexcept override {}
};

// A guitar that plays four quarters in each of `measures` measures, two of
// them a line: a long note ends each. The first line is played `times` times.
struct Sung {
    ScoreDocument score;
    LyricSheetModel sheet;
    int cursor = -1; // the last the field was asked for

    explicit Sung(std::size_t measures = 4, int times = 1) {
        score.newSong(QStringLiteral("electric-guitar"));
        core::Song song = *score.song();
        REQUIRE(song.measureCount() >= measures);
        core::Staff& staff = song.track(0).staff(0);
        for (std::size_t m = 0; m < measures; ++m) {
            std::vector<core::Beat>& beats = staff.measure(m).voices[0].beats;
            beats.clear();
            const int notes = m % 2 == 0 ? 4 : 2;
            for (int i = 0; i < notes; ++i) {
                core::Beat beat{.duration = core::Duration(notes == 4 ? core::NoteValue::Quarter
                                                                      : core::NoteValue::Half)};
                const core::FretPosition at{.string = 1, .fret = static_cast<std::int8_t>(i)};
                beat.notes = {core::Note{.pitch = core::Pitch::fromMidi(staff.tuning()->midiAt(
                                             at.string, at.fret, staff.capo())),
                                         .position = at}};
                beats.push_back(std::move(beat));
            }
        }
        if (times > 1) {
            song.measureHeader(0).repeatStart = true;
            song.measureHeader(1).repeatTimes = static_cast<std::uint8_t>(times);
        }
        REQUIRE(score.executeEdit(std::make_unique<core::ReplaceSong>(std::move(song), "Prepare")));
        settle();
        QObject::connect(&sheet, &LyricSheetModel::fieldReset, [this](int at) {
            cursor = std::min(at, static_cast<int>(sheet.text().size())); // as the field does
        });
        sheet.setDocument(&score);
        sheet.setActive(true);
        sheet.setSpanish(true);
        sheet.setRow(0);
    }

    // Until playback plays the song as it is.
    void settle() {
        QElapsedTimer clock;
        clock.start();
        while ((score.busy() || score.sequence() == nullptr ||
                *score.sequence() != audio::Sequence(*score.song(), score.practice())) &&
               clock.elapsed() < 30000) {
            QCoreApplication::processEvents();
        }
    }
    [[nodiscard]] QString row(int index) const {
        return sheet.data(sheet.index(index), LyricSheetModel::TextRole).toString();
    }
    [[nodiscard]] std::vector<std::size_t> notes(int index) const {
        return sheet.words(index).notes;
    }
};

} // namespace

TEST_CASE("lyric sheet: a line typed is one undo step", "[app][lyrics]") {
    Sung song;
    REQUIRE(song.sheet.count() == 2);
    CHECK(song.sheet.empty());
    CHECK(song.sheet.fretted());
    for (const char* typed : {"B", "Ba", "Baj", "Baja", "Baja ", "Baja l", "Baja la"}) {
        song.sheet.type(QString::fromUtf8(typed));
        CHECK(song.sheet.text() == QString::fromUtf8(typed));
    }
    CHECK(song.row(0) == QStringLiteral("Baja la"));
    CHECK(song.notes(0) == std::vector<std::size_t>{0, 1, 2});
    CHECK(core::verseCount(song.score.song()->track(0).staff(0)) == 1);
    song.score.undo();
    CHECK(song.row(0).isEmpty());
    CHECK(song.sheet.row() == 0);
    CHECK(song.sheet.text().isEmpty());
    CHECK(song.cursor == 0);
    song.score.redo();
    CHECK(song.row(0) == QStringLiteral("Baja la"));
}

TEST_CASE("lyric sheet: a space at the end waits for the next word", "[app][lyrics]") {
    Sung song;
    song.sheet.type(QStringLiteral("Baja "));
    CHECK(song.sheet.text() == QStringLiteral("Baja "));
    CHECK(song.row(0) == QStringLiteral("Baja"));
    song.sheet.setRow(1);
    CHECK(song.sheet.text().isEmpty());
    song.sheet.setRow(0);
    CHECK(song.sheet.text() == QStringLiteral("Baja"));
}

TEST_CASE("lyric sheet: Enter breaks a line and Backspace joins it", "[app][lyrics]") {
    Sung song;
    song.sheet.type(QStringLiteral("Baja la luz"));
    song.sheet.breakLine(5, false);
    CHECK(song.row(0) == QStringLiteral("Baja"));
    CHECK(song.row(1) == QStringLiteral("la luz"));
    CHECK(song.sheet.row() == 1);
    CHECK(song.cursor == 0);
    CHECK(song.notes(1) == std::vector<std::size_t>{0, 1});
    // At the end of a line it only goes on in the next one.
    song.sheet.setRow(0);
    song.sheet.breakLine(4, false);
    CHECK(song.sheet.row() == 1);
    CHECK(song.row(1) == QStringLiteral("la luz"));

    song.sheet.joinUp();
    CHECK(song.sheet.count() == 1);
    CHECK(song.sheet.row() == 0);
    CHECK(song.sheet.text() == QStringLiteral("Baja la luz"));
    CHECK(song.cursor == 5);
    CHECK(song.notes(0) == std::vector<std::size_t>{0, 1, 6, 7});

    // Kept on its notes, the rest of the line is a line of its own.
    song.sheet.breakLine(5, true);
    CHECK(song.sheet.count() == 2);
    CHECK(song.row(1) == QStringLiteral("la luz"));
}

TEST_CASE("lyric sheet: a syllable goes to the note it is dragged to", "[app][lyrics]") {
    Sung song;
    song.sheet.type(QStringLiteral("Baja la luz"));
    CHECK(song.sheet.settled());
    QString shown = song.sheet.hint();
    QObject::connect(&song.sheet, &LyricSheetModel::hintChanged, &song.sheet,
                     [&] { shown = song.sheet.hint(); });
    song.sheet.moveSyllable(0, 2, 4);
    CHECK(shown == song.sheet.hint());
    CHECK(song.notes(0) == std::vector<std::size_t>{0, 1, 4, 5});
    CHECK_FALSE(song.sheet.settled());
    song.sheet.nudge(0, 1); // the first one
    CHECK(song.notes(0) == std::vector<std::size_t>{1, 2, 4, 5});
    CHECK(song.cursor == 0);
    song.sheet.settle();
    CHECK(song.notes(0) == std::vector<std::size_t>{0, 1, 2, 3});
    song.sheet.moveSyllable(0, 9, 0);
    song.sheet.moveSyllable(7, 0, 0);
    CHECK(song.sheet.settled());
}

TEST_CASE("lyric sheet: syllables without a note are said and placed", "[app][lyrics]") {
    Sung song;
    song.sheet.type(QStringLiteral("Baja la luz del sol sin mí"));
    CHECK(song.sheet.data(song.sheet.index(0), LyricSheetModel::LeftoverRole).toInt() == 2);
    CHECK(song.sheet.data(song.sheet.index(0), LyricSheetModel::RunsOnRole).toBool());
    song.sheet.splitNote(0);
    CHECK(song.sheet.data(song.sheet.index(0), LyricSheetModel::LeftoverRole).toInt() == 1);
    song.sheet.runOn(0);
    CHECK(song.sheet.count() == 1);
    CHECK(song.sheet.data(song.sheet.index(0), LyricSheetModel::LeftoverRole).toInt() == 0);
}

TEST_CASE("lyric sheet: pasted lyrics take a line each", "[app][lyrics]") {
    Sung song;
    QGuiApplication::clipboard()->setText(QStringLiteral("una sola"));
    CHECK_FALSE(song.sheet.pasteLines());
    QGuiApplication::clipboard()->setText(
        QStringLiteral("Baja la luz\r\nno digas nada\r\nno cabe"));
    CHECK(song.sheet.pasteLines());
    CHECK(song.row(0) == QStringLiteral("Baja la luz"));
    CHECK(song.row(1) == QStringLiteral("no digas nada"));
    CHECK(song.sheet.unplaced() == QStringList{QStringLiteral("no cabe")});
    CHECK(song.sheet.row() == 1);
    CHECK(song.cursor == 13);
    song.sheet.clear();
    CHECK(song.sheet.empty());
    CHECK(song.sheet.unplaced().isEmpty());
}

TEST_CASE("lyric sheet: lines that did not fit wait in any part, not in another song",
          "[app][lyrics]") {
    const QString text = QStringLiteral("Baja la luz\nno digas nada\nno cabe");
    Sung song;
    Sung other;
    song.sheet.pour(text);
    REQUIRE_FALSE(song.sheet.unplaced().isEmpty());
    song.sheet.setDocument(&other.score);
    CHECK(song.sheet.unplaced().isEmpty());

    // Undone, all of them are.
    Sung undone;
    undone.sheet.pour(text);
    undone.score.undo();
    CHECK(undone.sheet.empty());
    CHECK(undone.sheet.unplaced().isEmpty());

    // Another track looked at: they are still to be placed.
    other.sheet.pour(text);
    const QStringList left = other.sheet.unplaced();
    REQUIRE_FALSE(left.isEmpty());
    other.score.addTrack(QStringLiteral("electric-guitar"));
    other.score.setCaretTrack(1);
    CHECK(other.sheet.unplaced() == left);
    other.score.setCaretTrack(0);
    CHECK(other.sheet.unplaced() == left);

    // The part changes while the sheet is closed.
    Sung closed;
    closed.sheet.pour(text);
    REQUIRE(closed.sheet.unplaced() == left);
    closed.sheet.setActive(false);
    closed.score.addTrack(QStringLiteral("electric-guitar"));
    closed.score.setCaretTrack(1);
    closed.sheet.setActive(true);
    CHECK(closed.sheet.unplaced() == left);
}

TEST_CASE("lyric sheet: words that are not Spanish are not parted", "[app][lyrics]") {
    Sung song;
    song.sheet.setActive(false);
    song.sheet.setActive(true); // nobody chose the rule
    song.sheet.pour(QStringLiteral("Turn the light down\ndon't say goodnight"));
    CHECK_FALSE(song.sheet.spanish());
    CHECK(song.notes(0) == std::vector<std::size_t>{0, 1, 2, 3});
    song.sheet.setSpanish(true);
    CHECK(song.row(0) == QStringLiteral("Turn the light down"));
    CHECK(song.sheet.count() == 2);
    CHECK(song.score.undoName().isEmpty() == false);
}

TEST_CASE("lyric sheet: a verse sung makes room for the next one", "[app][lyrics]") {
    Sung song(4, 3);
    REQUIRE(song.sheet.count() == 3); // twice the first line, and the second
    CHECK(song.sheet.data(song.sheet.index(0), LyricSheetModel::PassRole).toString() ==
          QStringLiteral("time 1"));
    CHECK(song.sheet.data(song.sheet.index(1), LyricSheetModel::HeadingRole).toString() ==
          QStringLiteral("Measure 1"));
    std::vector<int> inserted;
    int resets = 0;
    QObject::connect(&song.sheet, &LyricSheetModel::rowsInserted, &song.sheet,
                     [&](const QModelIndex&, int first) { inserted.push_back(first); });
    QObject::connect(&song.sheet, &LyricSheetModel::modelReset, &song.sheet, [&] { ++resets; });
    song.sheet.type(QStringLiteral("uno"));
    CHECK(song.sheet.words(1).borrowed);
    CHECK(song.sheet.words(1).text == QStringLiteral("uno"));
    song.sheet.setRow(1);
    song.sheet.type(QStringLiteral("dos"));
    REQUIRE(song.sheet.count() == 4);
    CHECK(inserted == std::vector<int>{2});
    CHECK(resets == 0);
    CHECK(song.sheet.row() == 1);
    CHECK_FALSE(song.sheet.words(1).borrowed);
}

TEST_CASE("lyric sheet: it follows playback, repeats and all", "[app][lyrics]") {
    Sung song(4, 2);
    REQUIRE(song.sheet.count() == 3);
    const double measure = song.sheet.secondsAt(2) / 4.0;
    CHECK(song.sheet.secondsAt(0) == Approx(0.0).margin(1e-9));
    CHECK(song.sheet.secondsAt(1) == Approx(2.0 * measure));
    int played = 0;
    QObject::connect(&song.sheet, &LyricSheetModel::playedChanged, &song.sheet, [&] { ++played; });
    song.sheet.setPosition(2.3 * measure);
    CHECK(song.sheet.playedRow() == 1);
    CHECK(song.sheet.playedNote() == 1);
    CHECK(song.sheet.sounding());
    song.sheet.setPosition(2.35 * measure);
    CHECK(played == 1);
    song.sheet.setPosition(5.6 * measure);
    CHECK(song.sheet.playedRow() == 2);
    CHECK(song.sheet.playedNote() == 5);
    song.sheet.setPosition(-1.0);
    CHECK(song.sheet.playedRow() == -1);
}

TEST_CASE("lyric sheet: lyrics are marked by ear in one step", "[app][lyrics]") {
    Sung song;
    CHECK(song.sheet.startMarking() < 0.0);
    song.sheet.type(QStringLiteral("Baja la"));
    song.sheet.setRow(1);
    song.sheet.type(QStringLiteral("luz"));
    song.settle();
    const double measure = song.sheet.secondsAt(1) / 2.0;
    song.sheet.setRow(0);
    REQUIRE(song.sheet.startMarking() == Approx(0.0).margin(1e-9));
    CHECK(song.sheet.nextSyllable() == QStringLiteral("Ba"));
    song.sheet.mark(0.25 * measure + 0.04);
    CHECK(song.sheet.nextSyllable() == QStringLiteral("ja"));
    CHECK(song.notes(0).front() == 1);
    song.sheet.mark(0.75 * measure);
    song.sheet.mark(1.02 * measure);
    CHECK(song.sheet.nextSyllable() == QStringLiteral("luz"));
    song.sheet.mark(1.5 * measure); // nothing left to sing in this line
    CHECK(song.sheet.marked() == 3);
    song.sheet.mark(3.5 * measure);
    song.sheet.finishMarking();
    CHECK_FALSE(song.sheet.marking());
    CHECK(song.notes(0) == std::vector<std::size_t>{1, 3, 4});
    CHECK(song.notes(1) == std::vector<std::size_t>{5});
    song.score.undo();
    CHECK(song.notes(0) == std::vector<std::size_t>{0, 1, 2});
    CHECK(song.notes(1) == std::vector<std::size_t>{0});
}

TEST_CASE("lyric sheet: a song without a staff to sing shows no line", "[app][lyrics]") {
    ScoreDocument score;
    LyricSheetModel sheet;
    sheet.setDocument(&score);
    sheet.setActive(true);
    CHECK(sheet.count() == 0);
    CHECK(sheet.rowAtCaret() == -1);
    CHECK(sheet.text().isEmpty());
    sheet.type(QStringLiteral("la"));
    sheet.pour(QStringLiteral("la\nla"));
    sheet.breakLine(0, false);
    sheet.joinUp();
    sheet.nudge(0, 1);
    sheet.settle();
    sheet.clear();
    sheet.mark(0.0);
    sheet.finishMarking();
    CHECK(sheet.startMarking() < 0.0);
    CHECK_FALSE(sheet.hint().isEmpty());
    sheet.setDocument(nullptr);
    CHECK(sheet.count() == 0);
}

TEST_CASE("lyric rows: drawn, clicked and dragged", "[app][lyrics]") {
    Sung song;
    song.sheet.type(QStringLiteral("Baja la luz"));
    LyricRowItem item;
    item.setSheet(&song.sheet);
    item.setRow(0);
    item.setWidth(700.0);
    item.setHeight(item.implicitHeight());
    REQUIRE(item.implicitHeight() > 60.0);

    for (const auto music : {LyricRowItem::Chords, LyricRowItem::Tablature, LyricRowItem::Melody}) {
        item.setMusic(music);
        QImage image(700, static_cast<int>(item.implicitHeight()), QImage::Format_ARGB32);
        image.fill(Qt::white);
        QPainter painter(&image);
        item.paint(&painter);
        painter.end();
        QImage blank(image.size(), image.format());
        blank.fill(Qt::white);
        CHECK(image != blank);
    }

    // The cursor stands at the end of a word, or on the next note after a space.
    const QPointF second = item.syllableCentre(1);
    CHECK(item.positionAt(second.x() + 200.0, second.y()) > 4);
    CHECK(item.positionAt(-20.0, second.y()) == 0);
    CHECK(item.positionAt(690.0, second.y()) == 11);
    CHECK(item.cursorRect(0).x() == Approx(0.0));
    song.sheet.type(QStringLiteral("Baja la luz "));
    CHECK(item.cursorRect(12).x() == Approx(item.noteCentre(4).x()).margin(8.0));

    const auto send = [&item](QEvent::Type type, QPointF at) {
        QMouseEvent event(type, at, at, Qt::LeftButton,
                          type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton,
                          Qt::NoModifier);
        QCoreApplication::sendEvent(&item, &event);
    };
    std::vector<int> pressed;
    std::vector<int> note;
    std::vector<std::pair<int, int>> dropped;
    QObject::connect(&item, &LyricRowItem::pressed, &item,
                     [&](int position) { pressed.push_back(position); });
    QObject::connect(&item, &LyricRowItem::notePressed, &item, [&](int at) { note.push_back(at); });
    QObject::connect(&item, &LyricRowItem::dropped, &item,
                     [&](int syllable, int at) { dropped.emplace_back(syllable, at); });
    send(QEvent::MouseButtonPress, second);
    send(QEvent::MouseButtonRelease, second);
    REQUIRE(pressed.size() == 1);
    CHECK(pressed.front() >= 2);
    send(QEvent::MouseButtonPress, item.noteCentre(3));
    send(QEvent::MouseButtonRelease, item.noteCentre(3));
    CHECK(note == std::vector<int>{3});

    // Dragged by its middle to the fifth note.
    const QPointF from = item.syllableCentre(2);
    const double by = item.noteCentre(4).x() - item.noteCentre(2).x();
    send(QEvent::MouseButtonPress, from);
    send(QEvent::MouseMove, from + QPointF(10.0, 0.0));
    CHECK(item.dragging());
    send(QEvent::MouseMove, from + QPointF(by, 4.0));
    send(QEvent::MouseButtonRelease, from + QPointF(by, 4.0));
    CHECK_FALSE(item.dragging());
    CHECK(dropped == std::vector<std::pair<int, int>>{{2, 4}});
}

TEST_CASE("lyric sheet: an undo while the lyrics are marked by ear ends all of it",
          "[app][lyrics]") {
    Sung song;
    song.sheet.type(QStringLiteral("Baja la luz"));
    song.settle();
    AudioController playback([] { return std::make_unique<NullDevice>(); });
    playback.setDocument(&song.score);
    QQmlEngine engine;
    QQmlComponent component(&engine);
    component.loadFromModule("Ghostnote.App", "LyricSheetPane");
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());
    const std::unique_ptr<QObject> pane(component.createWithInitialProperties(
        {{QStringLiteral("document"), QVariant::fromValue(&song.score)},
         {QStringLiteral("playback"), QVariant::fromValue(&playback)},
         {QStringLiteral("width"), 900},
         {QStringLiteral("height"), 600}}));
    REQUIRE(pane != nullptr);
    const auto* lines = pane->findChild<LyricSheetModel*>(QStringLiteral("lyricSheetModel"));
    REQUIRE(lines != nullptr);
    REQUIRE(QMetaObject::invokeMethod(pane.get(), "open"));
    REQUIRE_FALSE(playback.countIn());
    const auto start = [&] {
        REQUIRE(QMetaObject::invokeMethod(pane.get(), "startMarking"));
        REQUIRE(lines->property("marking").toBool());
        REQUIRE(playback.countIn());
        QElapsedTimer clock;
        clock.start();
        while (!playback.playingSong() && clock.elapsed() < 30000) {
            QCoreApplication::processEvents();
        }
        REQUIRE(playback.playingSong());
    };

    start();
    song.score.undo();
    CHECK_FALSE(lines->property("marking").toBool());
    CHECK_FALSE(playback.countIn());
    CHECK_FALSE(playback.playingSong());

    // Later edits leave alone the count-in chosen since.
    playback.setCountIn(true);
    song.score.redo();
    CHECK(playback.countIn());
    playback.setCountIn(false);
    song.settle();

    // Ended in the sheet, the same.
    start();
    REQUIRE(QMetaObject::invokeMethod(pane.get(), "stopMarking"));
    CHECK_FALSE(lines->property("marking").toBool());
    CHECK_FALSE(playback.countIn());
    CHECK_FALSE(playback.playingSong());
}

TEST_CASE("lyric sheet: how words are split is chosen at any width", "[app][lyrics]") {
    Sung song;
    AudioController playback([] { return std::make_unique<NullDevice>(); });
    playback.setDocument(&song.score);
    QQmlEngine engine;
    QQmlComponent component(&engine);
    component.loadFromModule("Ghostnote.App", "LyricSheetPane");
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());
    const std::unique_ptr<QObject> pane(component.createWithInitialProperties(
        {{QStringLiteral("document"), QVariant::fromValue(&song.score)},
         {QStringLiteral("playback"), QVariant::fromValue(&playback)},
         {QStringLiteral("height"), 600}}));
    REQUIRE(pane != nullptr);
    const auto* lines = pane->findChild<LyricSheetModel*>(QStringLiteral("lyricSheetModel"));
    REQUIRE(lines != nullptr);
    REQUIRE(QMetaObject::invokeMethod(pane.get(), "open"));
    bool spanish = lines->property("spanish").toBool();
    for (const int width : {1200, 640}) {
        INFO(width);
        pane->setProperty("width", width);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        const auto choices = pane->findChildren<QQuickItem*>(QStringLiteral("lyricSyllables"));
        REQUIRE(choices.size() == 1);
        CHECK(choices.front()->isVisible());
        REQUIRE(
            QMetaObject::invokeMethod(choices.front(), "activated", Q_ARG(int, spanish ? 1 : 0)));
        spanish = !spanish;
        CHECK(lines->property("spanish").toBool() == spanish);
        CHECK(choices.front()->property("currentIndex").toInt() == (spanish ? 0 : 1));
    }
}

TEST_CASE("lyric sheet: lines that did not fit show only where there is music", "[app][lyrics]") {
    Sung song;
    AudioController playback([] { return std::make_unique<NullDevice>(); });
    playback.setDocument(&song.score);
    QQmlEngine engine;
    QQmlComponent component(&engine);
    component.loadFromModule("Ghostnote.App", "LyricSheetPane");
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());
    const std::unique_ptr<QObject> pane(component.createWithInitialProperties(
        {{QStringLiteral("document"), QVariant::fromValue(&song.score)},
         {QStringLiteral("playback"), QVariant::fromValue(&playback)},
         {QStringLiteral("width"), 900},
         {QStringLiteral("height"), 600}}));
    REQUIRE(pane != nullptr);
    auto* lines = pane->findChild<LyricSheetModel*>(QStringLiteral("lyricSheetModel"));
    REQUIRE(lines != nullptr);
    REQUIRE(QMetaObject::invokeMethod(pane.get(), "open"));
    const auto shows = [&](const char* name) {
        const auto* part = pane->findChild<QObject*>(QString::fromLatin1(name));
        REQUIRE(part != nullptr);
        return part->property("visible").toBool();
    };
    lines->pour(QStringLiteral("Baja la luz\nno digas nada\nno cabe"));
    REQUIRE_FALSE(lines->unplaced().isEmpty());
    CHECK(shows("lyricUnplaced"));
    CHECK_FALSE(shows("lyricNothing"));

    // A track with nothing to sing says that alone.
    song.score.addTrack(QStringLiteral("electric-guitar"));
    song.score.setCaretTrack(1);
    REQUIRE(lines->count() == 0);
    CHECK_FALSE(lines->unplaced().isEmpty());
    CHECK_FALSE(shows("lyricUnplaced"));
    CHECK(shows("lyricNothing"));
    song.score.setCaretTrack(0);
    CHECK(shows("lyricUnplaced"));
    CHECK_FALSE(shows("lyricNothing"));
}
