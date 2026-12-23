// SPDX-License-Identifier: AGPL-3.0-or-later
// The notes of the score that light while they sound (ADR-0476).
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/song.hpp>

#include "notes_in_view.hpp"
#include "score_document.hpp"
#include "songs_to_edit.hpp"
#include "sounding_notes.hpp"
#include <QLineF>
#include <QPointF>
#include <QQuickItem>
#include <catch2/catch_test_macros.hpp>

using ghostnote::app::ScoreDocument;
using ghostnote::app::SoundingNotes;
using ghostnote::app::testing::settle;
using ghostnote::app::testing::SongToEdit;
using ghostnote::app::testing::ViewWithSettings;

TEST_CASE("app.score lights the notes that sound and tells only when they change",
          "[app][sounding_notes]") {
    SongToEdit song("new");
    auto& score = song.score;
    // Two quarter notes, with a rest after them.
    score.setView(ScoreDocument::View::Tablature);
    score.caretToNote(0, 0, 0, 0, 0, 3);
    score.typeDigit(5);
    score.caretToNote(0, 0, 0, 0, 1, 3);
    score.typeDigit(7);
    REQUIRE(song.laidOut());
    REQUIRE(score.sequence());
    const auto& measures = score.sequence()->measures();
    REQUIRE(!measures.empty());
    const double beat = (measures[0].end - measures[0].start) / 4.0;

    SoundingNotes notes;
    int changes = 0;
    QObject::connect(&notes, &SoundingNotes::boxesChanged, [&changes] { ++changes; });
    notes.setDocument(&score);
    notes.setPage(0);
    CHECK(notes.boxes().isEmpty());

    notes.setSeconds(0.0);
    REQUIRE(notes.boxes().size() == 1);
    CHECK(changes == 1);
    const QRectF first = notes.boxes().front();
    // The frames in between say nothing.
    notes.setSeconds(beat * 0.4);
    notes.setSeconds(beat * 0.9);
    CHECK(changes == 1);

    notes.setSeconds(beat * 1.1);
    REQUIRE(notes.boxes().size() == 1);
    CHECK(changes == 2);
    CHECK(notes.boxes().front().left() > first.right());

    notes.setSeconds(beat * 2.5);
    CHECK(notes.boxes().isEmpty());
    notes.setSeconds(0.0);
    CHECK(notes.boxes().size() == 1);
    notes.setSeconds(-1.0);
    CHECK(notes.boxes().isEmpty());

    // A track that is muted does not light.
    score.setTrackMix(0, 1.0, 0.0, true, false);
    REQUIRE(song.laidOut());
    notes.setSeconds(measures[0].end + beat);
    notes.setSeconds(0.0);
    CHECK(notes.boxes().isEmpty());
}

TEST_CASE("app.score view lights a note only while the song plays",
          "[app][sounding_notes][score_view]") {
    ViewWithSettings fx;
    fx.song.score.setView(ScoreDocument::View::Tablature);
    REQUIRE(fx.song.laidOut());
    const auto lit = [&fx]() -> QQuickItem* {
        QQuickItem* item = ViewWithSettings::child(fx.view, QStringLiteral("soundingNote"));
        return item != nullptr && item->isVisible() && item->width() > 0 ? item : nullptr;
    };
    CHECK(lit() == nullptr);
    fx.view->setProperty("cursorSeconds", 0.01);
    CHECK(lit() == nullptr); // stopped there
    fx.view->setProperty("playing", true);
    REQUIRE(settle([&] { return lit() != nullptr; }));
    // On the first note, over its number.
    const QPointF note = fx.inWindow(fx.song.score.caretRect().center());
    const QPointF centre = lit()->mapToScene({lit()->width() / 2, lit()->height() / 2});
    CHECK(QLineF(note, centre).length() < lit()->width());
    fx.view->setProperty("playing", false);
    CHECK(settle([&] { return lit() == nullptr; }));
    INFO(fx.warnings.join(QStringLiteral("\n")).toStdString());
    CHECK(fx.warnings.isEmpty());
}
