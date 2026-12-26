// SPDX-License-Identifier: AGPL-3.0-or-later
// The layout adjustments at the caret (ADR-0152), as the Layout menu makes
// them: room before the caret's column, a looser or tighter measure, the
// break before the caret's measure, the system breaks locked as the pages
// show them, and the adjustments of a range counted and cleared. Each is one
// undo step, in the measure layouts of the staves shown: the track's when one
// track is shown, the song's when every track is.
#include <ghostnote/core/measure_layout.hpp>
#include <ghostnote/core/song.hpp>

#include "score_document.hpp"
#include "songs_to_edit.hpp"
#include <QRectF>
#include <QString>
#include <QVariantList>
#include <QVariantMap>
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <optional>

namespace {

using ghostnote::app::ScoreDocument;
using ghostnote::app::testing::SongToEdit;
using ghostnote::core::Break;
using ghostnote::core::LayoutScope;
using ghostnote::core::MeasureLayout;

// The layout of measure `measure` in `scope`, as the song holds it.
MeasureLayout layoutOf(const ScoreDocument& score, LayoutScope scope, std::size_t measure) {
    return score.song()->measureLayout(scope, measure);
}

// The first measure of each system of the pages shown.
std::vector<std::size_t> systemStarts(const ScoreDocument& score) {
    std::vector<std::size_t> starts;
    for (int p = 0; p < score.pageCount(); ++p) {
        for (const ghostnote::notation::SystemBox& system : score.page(p)->systems) {
            starts.push_back(system.firstMeasure);
        }
    }
    return starts;
}

int count(const QVariantMap& counts, const char* kind) {
    return counts.value(QString::fromLatin1(kind)).toInt();
}

} // namespace

TEST_CASE("layout adjustments: room before the caret's column, a quarter staff space a step") {
    SongToEdit song("new");
    song.score.typeDigit(5);
    REQUIRE(song.laidOut());
    CHECK(song.score.caretRoom() == 0);

    song.score.changeRoom(1);
    REQUIRE(song.laidOut());
    CHECK(song.score.caretRoom() == 1);
    CHECK(song.score.undoName() == QStringLiteral("Set room"));
    song.score.changeRoom(1);
    song.score.changeRoom(-3);
    REQUIRE(song.laidOut());
    CHECK(song.score.caretRoom() == -1);
    // Never past the least or the most room a beat takes.
    for (int i = 0; i < 12; ++i) {
        song.score.changeRoom(-1);
    }
    REQUIRE(song.laidOut());
    CHECK(song.score.caretRoom() == ghostnote::core::Beat::kMinRoom);

    song.score.removeRoom();
    REQUIRE(song.laidOut());
    CHECK(song.score.caretRoom() == 0);
    CHECK(song.score.undoName() == QStringLiteral("Remove room"));
    song.score.undo();
    REQUIRE(song.laidOut());
    CHECK(song.score.caretRoom() == ghostnote::core::Beat::kMinRoom);
}

TEST_CASE("layout adjustments: the caret's measure, or the selected ones, looser or tighter") {
    SongToEdit song("new");
    const LayoutScope track = LayoutScope::ofTrack(0); // one track shown
    song.score.changeMeasureSpacing(10);
    REQUIRE(song.laidOut());
    CHECK(song.score.caretSpacing() == 110);
    CHECK(layoutOf(song.score, track, 0).spacing == 110);
    CHECK(song.score.undoName() == QStringLiteral("Change measure spacing"));

    song.score.extendSelection(2); // measures 1 to 3
    song.score.changeMeasureSpacing(-10);
    REQUIRE(song.laidOut());
    CHECK(layoutOf(song.score, track, 0).spacing == 100);
    CHECK(layoutOf(song.score, track, 1).spacing == 90);
    CHECK(layoutOf(song.score, track, 2).spacing == 90);
    CHECK(layoutOf(song.score, track, 3).spacing == 100);

    song.score.clearSelection();
    for (int i = 0; i < 20; ++i) {
        song.score.changeMeasureSpacing(10);
    }
    REQUIRE(song.laidOut());
    CHECK(song.score.caretSpacing() == MeasureLayout::kMaxSpacing);
    song.score.resetMeasureSpacing();
    REQUIRE(song.laidOut());
    CHECK(song.score.caretSpacing() == 100);
}

TEST_CASE("layout adjustments: the caret's measure starts a system or a page, or keeps") {
    SongToEdit song("new");
    const LayoutScope track = LayoutScope::ofTrack(0);
    // The first measure starts the song: nothing to break.
    song.score.setCaretBreak(static_cast<int>(Break::System));
    REQUIRE(song.laidOut());
    CHECK_FALSE(song.score.modified());

    song.score.caretToMeasure(2);
    song.score.setCaretBreak(static_cast<int>(Break::System));
    REQUIRE(song.laidOut());
    CHECK(song.score.caretBreak() == static_cast<int>(Break::System));
    CHECK(layoutOf(song.score, track, 2).breakBefore == Break::System);
    const std::vector<std::size_t> starts = systemStarts(song.score);
    CHECK(std::ranges::find(starts, std::size_t{2}) != starts.end());

    song.score.setCaretBreak(static_cast<int>(Break::Page));
    REQUIRE(song.laidOut());
    CHECK(song.score.pageCount() == 2);
    song.score.setCaretBreak(static_cast<int>(Break::Keep));
    song.score.setCaretBreak(static_cast<int>(Break::Auto));
    REQUIRE(song.laidOut());
    CHECK(layoutOf(song.score, track, 2).breakBefore == Break::Auto);
    CHECK(song.score.pageCount() == 1);
    // Four undo steps.
    for (int i = 0; i < 4; ++i) {
        song.score.undo();
    }
    REQUIRE(song.laidOut());
    CHECK(song.unchanged());
}

TEST_CASE("layout adjustments: locking keeps the systems shown; unlocking lets them go") {
    SongToEdit song("new");
    song.score.setMeasureCount(40);
    REQUIRE(song.laidOut());
    const std::vector<std::size_t> starts = systemStarts(song.score);
    REQUIRE(starts.size() > 2);

    song.score.lockBreaks();
    REQUIRE(song.laidOut());
    CHECK(song.score.undoName() == QStringLiteral("Lock system breaks"));
    const LayoutScope track = LayoutScope::ofTrack(0);
    CHECK(layoutOf(song.score, track, starts[1]).breakBefore == Break::System);
    CHECK(layoutOf(song.score, track, starts[1] + 1).breakBefore == Break::Keep);
    CHECK(systemStarts(song.score) == starts);

    song.score.unlockBreaks();
    REQUIRE(song.laidOut());
    CHECK(song.score.undoName() == QStringLiteral("Unlock system breaks"));
    CHECK(layoutOf(song.score, track, starts[1]).breakBefore == Break::Auto);
    CHECK(systemStarts(song.score) == starts);

    // The selected measures alone.
    song.score.caretToMeasure(static_cast<int>(starts[1]));
    song.score.extendSelection(1);
    song.score.lockBreaks();
    REQUIRE(song.laidOut());
    CHECK(layoutOf(song.score, track, starts[1]).breakBefore == Break::System);
    CHECK(layoutOf(song.score, track, starts[2]).breakBefore == Break::Auto);
}

TEST_CASE("layout adjustments: counted and cleared in the selection or every measure") {
    SongToEdit song("new");
    song.score.typeDigit(3);
    song.score.changeRoom(2);
    song.score.caretToMeasure(1);
    song.score.changeMeasureSpacing(20);
    song.score.caretToMeasure(3);
    song.score.setCaretBreak(static_cast<int>(Break::System));
    REQUIRE(song.laidOut());

    const QVariantMap all = song.score.layoutAdjustmentCount(false);
    CHECK(count(all, "room") == 1);
    CHECK(count(all, "spacing") == 1);
    CHECK(count(all, "breaks") == 1);
    CHECK(count(all, "total") == 3);
    // The selection: measures 1 and 2.
    song.score.caretToMeasure(1);
    song.score.extendSelection(1);
    const QVariantMap selected = song.score.layoutAdjustmentCount(true);
    CHECK(count(selected, "total") == 1);
    CHECK(count(selected, "spacing") == 1);

    song.score.clearLayoutAdjustments(true);
    REQUIRE(song.laidOut());
    CHECK(count(song.score.layoutAdjustmentCount(false), "total") == 2);
    CHECK(song.score.undoName() == QStringLiteral("Clear layout adjustments"));
    song.score.clearLayoutAdjustments(false);
    REQUIRE(song.laidOut());
    CHECK(count(song.score.layoutAdjustmentCount(false), "total") == 0);
    song.score.undo();
    song.score.undo();
    REQUIRE(song.laidOut());
    CHECK(count(song.score.layoutAdjustmentCount(false), "total") == 3);
}

TEST_CASE("layout adjustments: every track shown adjusts the song's measures") {
    SongToEdit song("band.gp");
    song.score.setTrack(ScoreDocument::kAllTracks);
    REQUIRE(song.laidOut());
    song.score.changeMeasureSpacing(10);
    REQUIRE(song.laidOut());
    CHECK(layoutOf(song.score, LayoutScope::song(), 0).spacing == 110);
    CHECK(layoutOf(song.score, LayoutScope::ofTrack(0), 0).spacing == 100);
    CHECK(song.score.caretSpacing() == 110);

    song.score.setTrack(0);
    REQUIRE(song.laidOut());
    CHECK(song.score.caretSpacing() == 100);
}

TEST_CASE("layout adjustments: the marks of a page say where they are, nothing laid out") {
    SongToEdit song("new");
    song.score.typeDigit(5);
    REQUIRE(song.laidOut());
    CHECK(song.score.layoutMarks(0).isEmpty());
    CHECK(song.score.layoutMarks(-1).isEmpty());
    CHECK(song.score.layoutMarks(song.score.pageCount()).isEmpty());

    song.score.changeRoom(2);
    song.score.changeMeasureSpacing(20);
    song.score.caretToMeasure(1);
    song.score.setCaretBreak(static_cast<int>(ScoreDocument::Break::System));
    REQUIRE(song.laidOut());
    const QVariantList marks = song.score.layoutMarks(0);
    REQUIRE(marks.size() == 3);
    const QVariantMap room = marks[0].toMap();
    const QVariantMap spacing = marks[1].toMap();
    const QVariantMap system = marks[2].toMap();
    CHECK(room.value(QStringLiteral("kind")).toString() == QStringLiteral("room"));
    CHECK(room.value(QStringLiteral("measure")).toInt() == 0);
    CHECK(room.value(QStringLiteral("value")).toInt() == 2);
    CHECK(spacing.value(QStringLiteral("kind")).toString() == QStringLiteral("spacing"));
    CHECK(spacing.value(QStringLiteral("value")).toInt() == 120);
    CHECK(system.value(QStringLiteral("kind")).toString() == QStringLiteral("systemBreak"));
    CHECK(system.value(QStringLiteral("measure")).toInt() == 1);
    // At the start of measure 1, which starts the second system, as its box says.
    const QRectF box = song.score.measureBox(0, 1);
    CHECK(system.value(QStringLiteral("x")).toDouble() == box.x());
    CHECK(system.value(QStringLiteral("y")).toDouble() < box.y());

    // Reading them lays nothing out.
    const auto asked = song.score.layoutWork().asked;
    static_cast<void>(song.score.layoutMarks(0));
    CHECK(song.score.layoutWork().asked == asked);
}

TEST_CASE("layout adjustments: the caret's measure has a grip per column and one at its barline") {
    SongToEdit song("new");
    song.score.typeDigit(5);
    song.score.moveCaret(ScoreDocument::CaretMove::NextBeat);
    song.score.typeDigit(7);
    REQUIRE(song.laidOut());
    const QVariantList grips = song.score.caretGrips();
    REQUIRE(grips.size() >= 3);
    const QVariantMap first = grips.front().toMap();
    const QVariantMap second = grips[1].toMap();
    const QVariantMap barline = grips.back().toMap();
    CHECK(first.value(QStringLiteral("kind")).toString() == QStringLiteral("room"));
    CHECK(first.value(QStringLiteral("column")).toInt() == 0);
    CHECK(second.value(QStringLiteral("column")).toInt() == 1);
    CHECK(first.value(QStringLiteral("x")).toDouble() <
          second.value(QStringLiteral("x")).toDouble());
    CHECK(barline.value(QStringLiteral("kind")).toString() == QStringLiteral("spacing"));
    CHECK(barline.value(QStringLiteral("value")).toInt() == 100);
    const QRectF box = song.score.measureBox(song.score.caretPage(), 0);
    CHECK(barline.value(QStringLiteral("x")).toDouble() == box.x() + box.width());
    CHECK(barline.value(QStringLiteral("left")).toDouble() == box.x());

    // A column's room, whichever beat holds it.
    song.score.setColumnRoom(0, 6);
    REQUIRE(song.laidOut());
    CHECK(song.score.caretGrips().front().toMap().value(QStringLiteral("value")).toInt() == 6);
    CHECK(song.score.undoName() == QStringLiteral("Set room"));
    song.score.setMeasureSpacing(130);
    REQUIRE(song.laidOut());
    CHECK(song.score.caretSpacing() == 130);
    CHECK(song.score.caretGrips().back().toMap().value(QStringLiteral("value")).toInt() == 130);
}

TEST_CASE("layout adjustments: a preview shows a change without making it, then one undo step") {
    SongToEdit song("new");
    song.score.typeDigit(5);
    REQUIRE(song.laidOut());
    const QString before = song.score.undoName();
    const ghostnote::core::Song edited = *song.score.song();
    const auto asked = song.score.layoutWork().asked;

    // Eight steps of a drag: the song is not edited, the pages show the room.
    for (int quarters = 1; quarters <= 8; ++quarters) {
        song.score.previewRoom(0, quarters);
    }
    song.score.previewRoom(0, 8); // the same value again asks for nothing
    REQUIRE(song.laidOut());
    CHECK(song.score.previewing());
    CHECK(*song.score.song() == edited);
    CHECK(song.score.undoName() == before);
    CHECK(song.score.layoutWork().asked == asked + 8);
    const QVariantList marks = song.score.layoutMarks(song.score.caretPage());
    REQUIRE(marks.size() == 1);
    CHECK(marks.front().toMap().value(QStringLiteral("value")).toInt() == 8);
    CHECK(song.score.caretGrips().front().toMap().value(QStringLiteral("value")).toInt() == 8);

    // Released: one undo step, laid out once more.
    song.score.commitPreview();
    REQUIRE(song.laidOut());
    CHECK_FALSE(song.score.previewing());
    CHECK(song.score.undoName() == QStringLiteral("Set room"));
    CHECK(song.score.caretRoom() == 8);
    CHECK(song.score.layoutWork().asked == asked + 9);
    song.score.undo();
    REQUIRE(song.laidOut());
    CHECK(*song.score.song() == edited);

    // Escape: the song as it was, laid out again.
    song.score.previewSpacing(150);
    REQUIRE(song.laidOut());
    CHECK(song.score.layoutMarks(song.score.caretPage()).size() == 1);
    song.score.cancelPreview();
    REQUIRE(song.laidOut());
    CHECK_FALSE(song.score.previewing());
    CHECK(*song.score.song() == edited);
    CHECK(song.score.layoutMarks(song.score.caretPage()).isEmpty());

    // A preview of the value the song has commits nothing.
    song.score.previewSpacing(120);
    song.score.previewSpacing(100);
    song.score.commitPreview();
    REQUIRE(song.laidOut());
    CHECK(*song.score.song() == edited);
    CHECK(song.score.layoutMarks(song.score.caretPage()).isEmpty());
}

TEST_CASE("layout adjustments: a preview ends with any edit under it") {
    SongToEdit song("new");
    ScoreDocument& score = song.score;

    // The measure it is of goes: letting go changes nothing.
    const int last = score.measureCount() - 1;
    score.caretToMeasure(last);
    score.previewSpacingAt(last, 150);
    score.removeMeasure();
    CHECK_FALSE(score.previewing());
    const QString removed = score.undoName();
    score.commitPreview();
    REQUIRE(song.laidOut());
    CHECK(score.undoName() == removed);

    // One before it goes: another measure has its number.
    score.caretToMeasure(0);
    score.previewSpacingAt(1, 150);
    score.removeMeasure();
    score.commitPreview();
    REQUIRE(song.laidOut());
    CHECK(score.spacingAt(1) == MeasureLayout::kDefaultSpacing);

    // An edit that lays nothing out by itself: the pages are the song's again.
    score.previewSpacing(150);
    REQUIRE(song.laidOut());
    REQUIRE(score.layoutMarks(score.caretPage()).size() == 1);
    score.setTrackMix(0, 0.5, 0.0, false, false);
    CHECK_FALSE(score.previewing());
    REQUIRE(song.laidOut());
    CHECK(score.layoutMarks(score.caretPage()).isEmpty());
}

TEST_CASE("layout adjustments: a width tried moves the caret's box and not the caret") {
    SongToEdit song("new");
    ScoreDocument& score = song.score;
    score.caretToMeasure(1);
    REQUIRE(song.laidOut());
    int moved = 0;
    int placed = 0;
    int place = 0;
    QObject::connect(&score, &ScoreDocument::caretChanged, &score, [&] { ++moved; });
    QObject::connect(&score, &ScoreDocument::caretPlaced, &score, [&] { ++placed; });
    QObject::connect(&score, &ScoreDocument::editPlaceChanged, &score, [&] { ++place; });

    const QRectF before = score.caretRect();
    score.previewSpacingAt(0, 180);
    REQUIRE(song.laidOut());
    CHECK(score.caretRect().x() > before.x());
    CHECK(placed > 0);
    CHECK(moved == 0);
    CHECK(place == 0);

    // Kept, or given up, everyone hears.
    score.commitPreview();
    REQUIRE(song.laidOut());
    CHECK(moved > 0);
    CHECK(place > 0);
}

TEST_CASE("layout adjustments: room tried in a measure is not made in the one the caret goes to") {
    SongToEdit song("new");
    ScoreDocument& score = song.score;
    score.typeDigit(5);
    score.caretToMeasure(1);
    score.typeDigit(5);
    score.caretToMeasure(0);
    REQUIRE(song.laidOut());
    const ghostnote::core::Song edited = *score.song();
    score.previewRoom(0, 8);
    REQUIRE(score.previewing());
    score.caretToMeasure(1);
    CHECK_FALSE(score.previewing());
    score.commitPreview();
    REQUIRE(song.laidOut());
    CHECK(*score.song() == edited);
}
