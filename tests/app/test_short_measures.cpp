// SPDX-License-Identifier: AGPL-3.0-or-later
// The voices of the tracks shown that do not fill their measure: counted and
// listed from the layout, the caret taken to one, and filled with rests as one
// undo step (ADR-0021).
#include <ghostnote/core/song.hpp>
#include <ghostnote/io/native_format.hpp>

#include "score_document.hpp"
#include "songs_to_edit.hpp"
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>
#include <catch2/catch_test_macros.hpp>

#include <filesystem>

namespace {

using ghostnote::app::ScoreDocument;
using ghostnote::app::testing::SongToEdit;

} // namespace

TEST_CASE("short measures: counted, listed and the caret taken to one") {
    SongToEdit song("new");
    CHECK(song.score.measureIssueCount() == 0); // empty measures are measure rests
    CHECK(song.score.measureIssueList().isEmpty());

    song.score.setInputValue(4);
    song.score.typeDigit(5); // a quarter at the start of measure 1
    REQUIRE(song.laidOut());
    REQUIRE(song.score.measureIssueCount() == 1);
    const QStringList lines = song.score.measureIssueList();
    REQUIRE(lines.size() == 1);
    CHECK(lines.front().startsWith(QStringLiteral("Measure 1, ")));
    CHECK(lines.front().endsWith(QStringLiteral(": 3/4 short")));

    // Its gap is marked on the page, from after the quarter to the barline.
    REQUIRE(song.score.caretPage() >= 0);
    const QVariantList gaps = song.score.gapMarks(song.score.caretPage());
    REQUIRE(gaps.size() == 1);
    const QVariantMap gap = gaps.front().toMap();
    CHECK(gap.value(QStringLiteral("polyphonic")) == QVariant(false));
    CHECK(gap.value(QStringLiteral("remaining")).toString() == QStringLiteral("3/4"));
    CHECK(gap.value(QStringLiteral("measure")).toInt() == 0);
    CHECK(gap.value(QStringLiteral("track")).toInt() == 0);
    CHECK(gap.value(QStringLiteral("staff")).toInt() == 0);
    CHECK(gap.value(QStringLiteral("voice")).toInt() == 1); // counted from 1, as the window does
    CHECK(gap.value(QStringLiteral("width")).toDouble() > 0.0);
    CHECK(gap.value(QStringLiteral("height")).toDouble() > 0.0);
    CHECK(song.score.gapMarks(-1).isEmpty());
    CHECK(song.score.gapMarks(song.score.pageCount()).isEmpty());

    // Elsewhere, then back to it: after its last beat, where typing goes on.
    song.score.caretToMeasure(2);
    REQUIRE(song.score.caret().measure == 2);
    song.score.showMeasureIssue(0);
    const ghostnote::core::Caret there = song.score.caret();
    CHECK((there.measure == 0 && there.staff == 0 && there.voice == 0 && there.beat == 1));
    song.score.showMeasureIssue(1); // no such issue: nothing moves
    CHECK(song.score.caret() == there);

    // An edit that changes no length finds the same list, even in the measure
    // it replaced: the interface hears nothing.
    int moved = 0;
    QObject::connect(&song.score, &ScoreDocument::measureIssuesChanged, [&moved] { ++moved; });
    song.score.caretToMeasure(0);
    song.score.changeRoom(1); // measure 1 replaced, no length changed
    REQUIRE(song.laidOut());
    CHECK(moved == 0);
    CHECK(song.score.measureIssueCount() == 1);
}

TEST_CASE("short measures: filled with rests as one undo step, the selection or the caret's") {
    SongToEdit song("new");
    song.score.setInputValue(4);
    song.score.typeDigit(5); // measure 1: a quarter
    REQUIRE(song.laidOut());
    song.score.caretToMeasure(1);
    song.score.setInputValue(2);
    song.score.typeDigit(7); // measure 2: a half
    REQUIRE(song.laidOut());
    REQUIRE(song.score.measureIssueCount() == 2);

    // The caret's measure alone.
    song.score.fillWithRests();
    REQUIRE(song.laidOut());
    CHECK(song.score.measureIssueCount() == 1);
    CHECK(song.score.undoName() == QStringLiteral("Fill with rests"));
    CHECK(song.score.measureIssueList().front().startsWith(QStringLiteral("Measure 1, ")));

    // The selection: both measures, one undo step.
    song.score.undo();
    REQUIRE(song.laidOut());
    REQUIRE(song.score.measureIssueCount() == 2);
    song.score.caretToMeasure(0);
    song.score.extendSelection(1);
    song.score.fillWithRests();
    REQUIRE(song.laidOut());
    CHECK(song.score.measureIssueCount() == 0);
    CHECK(song.score.gapMarks(song.score.caretPage()).isEmpty()); // no gap left to mark
    song.score.undo();                                            // one step takes both back
    REQUIRE(song.laidOut());
    CHECK(song.score.measureIssueCount() == 2);

    // Nothing short at the caret: nothing is done.
    song.score.clearSelection();
    song.score.caretToMeasure(3);
    const auto before = song.score.song();
    song.score.fillWithRests();
    CHECK(song.score.song() == before);
}

TEST_CASE("short measures: a gap no rests write is said") {
    // An eighth of a 5:3 tuplet, which only a file brings: no rests add up to
    // the 7/40 left before the next beat.
    SongToEdit song("new");
    ghostnote::core::Song odd = *song.score.song();
    odd.track(0).staff(0).measure(0).voices[0].beats = {ghostnote::core::Beat{
        .duration = ghostnote::core::Duration(ghostnote::core::NoteValue::Eighth, 0,
                                              ghostnote::core::Tuplet(5, 3))}};
    const QTemporaryDir dir;
    const QString file = dir.filePath(QStringLiteral("odd.ghost"));
    ghostnote::io::saveNative(odd, std::filesystem::path(file.toStdU16String()));
    song.score.open(QUrl::fromLocalFile(file));
    REQUIRE(song.laidOut());
    REQUIRE(song.score.measureIssueCount() == 1);

    QStringList said;
    QObject::connect(&song.score, &ScoreDocument::notice,
                     [&said](const QString& message) { said.append(message); });
    song.score.caretToMeasure(0);
    const auto before = song.score.song();
    song.score.fillWithRests();
    CHECK(song.score.song() == before);
    REQUIRE(said.size() == 1);
    CHECK(said.front().startsWith(QLatin1Char('1')));
}

TEST_CASE("short measures: only voices used in the marked measure count") {
    SongToEdit song("new");
    song.score.setInputValue(4);
    song.score.typeDigit(5);
    song.score.setCaretVoice(2);
    song.score.typeDigit(3);
    REQUIRE(song.laidOut());
    const auto gaps = song.score.gapMarks(song.score.caretPage());
    REQUIRE(gaps.size() == 2);
    for (const auto& gap : gaps) {
        CHECK(gap.toMap().value(QStringLiteral("polyphonic")).toBool());
    }
}

TEST_CASE("A marker fills one voice and final Write advance undoes both changes", "[app][gap]") {
    SongToEdit song("new");
    auto& score = song.score;
    score.caretToMeasure(7);
    score.setInputValue(4);
    score.typeDigit(5);
    REQUIRE(song.laidOut());
    score.showMeasureIssue(0);
    REQUIRE_FALSE(score.fillGap(0, 0, 7, 2));
    REQUIRE(score.fillGap(0, 0, 7, 1));
    REQUIRE(song.laidOut());
    CHECK(score.measureIssueCount() == 0);
    score.undo();
    REQUIRE(song.laidOut());
    score.showMeasureIssue(0);
    REQUIRE_FALSE(score.advanceGapPreview(true).isEmpty());
    REQUIRE(score.fillAndAdvance(true));
    REQUIRE(song.laidOut());
    CHECK(score.measureIssueCount() == 0);
    CHECK(score.measureCount() == 9);
    score.undo();
    REQUIRE(song.laidOut());
    CHECK(score.measureCount() == 8);
    CHECK(score.measureIssueCount() == 1);
}
