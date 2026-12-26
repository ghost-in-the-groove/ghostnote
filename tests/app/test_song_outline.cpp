// SPDX-License-Identifier: AGPL-3.0-or-later
// The outline the song panel lists (ADR-0499): its rows follow the song and the
// caret, and an edit that changes none of them says nothing.
#include "song_outline.hpp"
#include "songs_to_edit.hpp"
#include <QStringList>
#include <catch2/catch_test_macros.hpp>

namespace {

using ghostnote::app::SongOutlineModel;
using ghostnote::app::testing::SongToEdit;

/// Each row as "measure-last name [changes]", with the measures 0-based.
QStringList rowsOf(const SongOutlineModel& outline) {
    QStringList rows;
    for (int row = 0; row < outline.count(); ++row) {
        const QModelIndex at = outline.index(row);
        rows.append(QStringLiteral("%1-%2 %3 [%4]")
                        .arg(outline.data(at, SongOutlineModel::MeasureRole).toInt())
                        .arg(outline.data(at, SongOutlineModel::LastRole).toInt())
                        .arg(outline.data(at, SongOutlineModel::NameRole).toString(),
                             outline.data(at, SongOutlineModel::ChangesRole).toString()));
    }
    return rows;
}

} // namespace

TEST_CASE("Song outline model: sections and changes as the panel lists them",
          "[app][song-outline]") {
    SongToEdit edited("new");
    ghostnote::app::ScoreDocument& score = edited.score;
    score.setMeasureCount(12);
    SongOutlineModel outline;
    outline.setDocument(&score);
    CHECK(outline.count() == 0);
    CHECK(outline.here() == -1);
    CHECK(outline.tempoUntil() == 0);

    score.setSection(0, QStringLiteral("Intro"));
    score.setSection(4, QStringLiteral("Solo"));
    score.setTempoFrom(4, 126);
    score.setKeySignatureFrom(4, 0, true);
    score.setTimeSignatureFrom(8, 3, 4);
    CHECK(rowsOf(outline) == QStringList{QStringLiteral("0-3 Intro []"),
                                         QStringLiteral("4-11 Solo [♩ = 126 · A minor]"),
                                         QStringLiteral("8-8  [3/4]")});
    CHECK(outline.sections() == 2);
    CHECK(outline.tempoUntil() == 5);
    CHECK(outline.keyUntil() == 5);
    CHECK(outline.timeUntil() == 9);

    // The caret's row.
    score.caretToMeasure(0);
    CHECK(outline.here() == 0);
    CHECK(outline.startsHere());
    score.caretToMeasure(9);
    CHECK(outline.here() == 2);
    CHECK_FALSE(outline.startsHere());

    // Another title changes none of it.
    int said = 0;
    int inserted = 0;
    int resets = 0;
    QObject::connect(&outline, &SongOutlineModel::rowsChanged, &outline, [&] { ++said; });
    QObject::connect(&outline, &SongOutlineModel::dataChanged, &outline, [&] { ++said; });
    QObject::connect(&outline, &SongOutlineModel::rowsInserted, &outline, [&] { ++inserted; });
    QObject::connect(&outline, &SongOutlineModel::modelReset, &outline, [&] { ++resets; });
    score.setSongTitle(QStringLiteral("Low tide"));
    CHECK(said == 0);

    // A new section in the middle leaves the rows round it where they are.
    score.setSection(2, QStringLiteral("Riff"));
    CHECK(outline.count() == 4);
    CHECK(inserted == 1);
    CHECK(resets == 0);
    score.undo();
    CHECK(outline.count() == 3);
}

TEST_CASE("Song outline model: a section being named has a row before it is one",
          "[app][song-outline]") {
    SongToEdit edited("new");
    ghostnote::app::ScoreDocument& score = edited.score;
    score.setMeasureCount(8);
    SongOutlineModel outline;
    outline.setDocument(&score);
    outline.setNaming(4);
    CHECK(rowsOf(outline) == QStringList{QStringLiteral("4-4  []")});
    CHECK(outline.sections() == 1);
    outline.setNaming(-1);
    CHECK(outline.count() == 0);
    CHECK(outline.sections() == 0);

    // Named, it stays when the naming ends; a song in its place ends it.
    outline.setNaming(4);
    score.setSection(4, QStringLiteral("Verse"));
    outline.setNaming(-1);
    CHECK(rowsOf(outline) == QStringList{QStringLiteral("4-7 Verse []")});
    outline.setNaming(0);
    score.newSong(QStringLiteral("electric-guitar"));
    REQUIRE(edited.laidOut());
    CHECK(outline.naming() == -1);
    CHECK(outline.count() == 0);
}

TEST_CASE("Song outline model: keys are named with the signs of music", "[app][song-outline]") {
    CHECK(SongOutlineModel::keyName(0, false) == QStringLiteral("C major"));
    CHECK(SongOutlineModel::keyName(3, true) == QStringLiteral("F♯ minor"));
    CHECK(SongOutlineModel::keyName(-2, false) == QStringLiteral("B♭ major"));
}
