// SPDX-License-Identifier: AGPL-3.0-or-later
// What a note one clicks offers beside it (ADR-0476): its techniques in a bar,
// and the handles of its symbols to drag.
#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/entry.hpp>

#include "caret_editor.hpp"
#include "note_handles.hpp"
#include "notes_in_view.hpp"
#include "score_document.hpp"
#include "songs_to_edit.hpp"
#include "symbols_on.hpp"
#include <QPointF>
#include <QQuickItem>
#include <QString>
#include <QVariantList>
#include <QVariantMap>
#include <catch2/catch_test_macros.hpp>

namespace {

using ghostnote::app::NoteHandles;
using ghostnote::app::testing::putSymbol;
using ghostnote::app::testing::settle;
using ghostnote::app::testing::SongToEdit;
using ghostnote::app::testing::takeSymbol;
using ghostnote::app::testing::ViewWithSettings;
using ghostnote::app::testing::writeNotes;
using ghostnote::core::BendForm;
using ghostnote::core::NoteEffect;

constexpr int kPalmMute = static_cast<int>(NoteEffect::PalmMute);

QPointF placeOf(const NoteHandles& note, int handle) {
    const QVariantMap at = note.handles().value(handle).toMap();
    return {at.value(QStringLiteral("x")).toDouble(), at.value(QStringLiteral("y")).toDouble()};
}

QString kindOf(const NoteHandles& note, int handle) {
    return note.handles().value(handle).toMap().value(QStringLiteral("kind")).toString();
}

QString labelOf(const QVariantMap& told) {
    return told.value(QStringLiteral("label")).toString();
}

} // namespace

TEST_CASE("Note techniques: a note is held until the caret leaves it", "[app][symbols]") {
    SongToEdit song("new");
    writeNotes(song.score);
    NoteHandles note;
    note.setDocument(&song.score);
    CHECK_FALSE(note.held());
    note.hold();
    CHECK(note.held());
    CHECK(note.handles().isEmpty()); // no symbol yet
    song.score.caretToNote(0, 0, 0, 0, 1, 3);
    CHECK_FALSE(note.held());
    note.hold();
    note.release();
    CHECK_FALSE(note.held());
    // A string without a note, and a note taken away.
    song.score.caretToNote(0, 0, 0, 0, 1, 5);
    note.hold();
    CHECK_FALSE(note.held());
    song.score.caretToNote(0, 0, 0, 0, 1, 3);
    note.hold();
    REQUIRE(note.held());
    song.editor.deleteAtCaret();
    CHECK_FALSE(note.held());
}

TEST_CASE("Note techniques: a mark of the beat is a symbol of the note too", "[app][symbols]") {
    SongToEdit song("new");
    writeNotes(song.score);
    NoteHandles note;
    note.setDocument(&song.score);
    CHECK_FALSE(note.marked());
    note.hold();
    REQUIRE(note.held());
    CHECK_FALSE(note.marked());
    putSymbol(song.score, "fade", "in");
    CHECK(song.editor.caretEffects() == 0);
    CHECK(note.marked());
    REQUIRE(song.laidOut());
    CHECK(note.marked());
    song.score.undo();
    CHECK_FALSE(note.marked());
}

TEST_CASE("Note techniques: a drag says what it does and does it in one step", "[app][symbols]") {
    SongToEdit song("new");
    writeNotes(song.score);
    NoteHandles note;
    note.setDocument(&song.score);

    putSymbol(song.score, "bend", "release", 200);
    const auto bend = [&song] {
        return ghostnote::core::bendAtCaret(*song.score.editedSong(), song.score.caret());
    };
    REQUIRE(song.laidOut());
    note.hold();
    REQUIRE(note.handles().size() == 1);
    CHECK(kindOf(note, 0) == QStringLiteral("bend"));
    const QPointF top = placeOf(note, 0);
    CHECK(labelOf(note.drag(0, top - QPointF(0, 0.8), false)) == QStringLiteral("Bend 1½"));
    CHECK(bend().maxCents() == 200); // only said so far
    note.drag(0, top + QPointF(0, 0.8), true);
    CHECK(bend().maxCents() == 100);
    CHECK(ghostnote::core::bendForm(bend()) == BendForm::BendRelease);
    song.score.undo();
    CHECK(bend().maxCents() == 200);
    CHECK(note.drag(4, top, false).isEmpty());

    // A vibrato, wider and then none.
    takeSymbol(song.score, "bend");
    song.editor.setVibrato(1);
    REQUIRE(song.laidOut());
    note.hold();
    REQUIRE(note.handles().size() == 1);
    CHECK(kindOf(note, 0) == QStringLiteral("vibrato"));
    note.drag(0, placeOf(note, 0) - QPointF(0, 1.5), true);
    CHECK(song.editor.caretVibrato() == 2);
    REQUIRE(song.laidOut());
    CHECK(labelOf(note.drag(0, placeOf(note, 0) + QPointF(0, 9), false)) ==
          QStringLiteral("No vibrato"));
    note.drag(0, placeOf(note, 0) + QPointF(0, 9), true);
    CHECK(song.editor.caretVibrato() == 0);
    REQUIRE(song.laidOut());
    CHECK(note.held());
    CHECK(note.handles().isEmpty());

    // A palm mute, along the notes: as far as the fourth, and back to one.
    song.editor.toggleEffect(kPalmMute);
    REQUIRE(song.laidOut());
    note.hold();
    REQUIRE(kindOf(note, 0) == QStringLiteral("palm-mute"));
    const auto muted = [&song](int beat) {
        return ghostnote::core::noteEffectsAt(*song.score.editedSong(),
                                              {.beat = static_cast<std::size_t>(beat), .string = 3})
            .palmMute;
    };
    const auto columns = song.score.page(0)->columns;
    REQUIRE(columns.size() >= 4);
    note.drag(0, QPointF(columns[3].x + 0.5, 0), true);
    CHECK((muted(0) && muted(1) && muted(2) && muted(3)));
    REQUIRE(song.laidOut());
    note.drag(0, QPointF(columns[0].x + 0.5, 0), true);
    CHECK(muted(0));
    CHECK_FALSE((muted(1) || muted(2) || muted(3)));
}

TEST_CASE("Note techniques: a click on a note shows them beside it", "[app][symbols][score_view]") {
    ViewWithSettings fx;
    auto& score = fx.song.score;
    auto& editor = fx.song.editor;
    const auto shown = [&fx](const char* name) -> QQuickItem* {
        QQuickItem* item = ViewWithSettings::child(fx.view, QString::fromLatin1(name));
        return item != nullptr && item->isVisible() ? item : nullptr;
    };
    CHECK(shown("noteTechniques") == nullptr);

    // The third note, with its vibrato: its bar and the vibrato's handle.
    const auto columns = score.page(0)->columns;
    REQUIRE(columns.size() >= 3);
    score.caretToNote(0, 0, 0, 0, 2, 3);
    const QPointF note = score.caretRect().center();
    score.caretToNote(0, 0, 0, 0, 0, 3);
    fx.click(note, Qt::LeftButton);
    REQUIRE(settle([&] { return shown("noteTechniques") != nullptr; }));
    CHECK(score.caret().beat == 2);
    REQUIRE(shown("noteHandle-vibrato") != nullptr);
    CHECK(shown("noteHandle-bend") == nullptr);

    // A button is the effect's key.
    QQuickItem* palmMute = shown("noteTechnique-5");
    REQUIRE(palmMute != nullptr);
    CHECK_FALSE(palmMute->property("on").toBool());
    REQUIRE(QMetaObject::invokeMethod(palmMute, "click"));
    CHECK((editor.caretEffects() & (1 << kPalmMute)) != 0);
    REQUIRE(settle([&] { return !score.busy() && shown("noteHandle-palm-mute") != nullptr; }));
    CHECK(shown("noteTechniques") != nullptr);

    // Dragging the vibrato's end up makes it wide.
    QQuickItem* handle = shown("noteHandle-vibrato");
    REQUIRE(handle != nullptr);
    const QPointF from = handle->mapToScene({handle->width() / 2, handle->height() / 2});
    const double space =
        fx.view->property("unit").toDouble() * fx.view->property("shownZoom").toDouble();
    fx.mouse(QEvent::MouseButtonPress, from, Qt::LeftButton);
    fx.mouse(QEvent::MouseMove, from - QPointF(0, space), Qt::LeftButton);
    fx.mouse(QEvent::MouseMove, from - QPointF(0, 1.4 * space), Qt::LeftButton);
    CHECK(shown("noteTechniques") == nullptr); // out of the way meanwhile
    CHECK(editor.caretVibrato() == 1);
    fx.mouse(QEvent::MouseButtonRelease, from - QPointF(0, 1.4 * space), Qt::LeftButton);
    CHECK(editor.caretVibrato() == 2);

    // A click on it that drags nothing is for the note it lies over, even when
    // the hand shakes, and it changes nothing.
    REQUIRE(settle([&] { return !score.busy(); }));
    score.caretToNote(0, 0, 0, 0, 3, 3);
    const QPointF next = fx.inWindow(score.caretRect().center());
    score.caretToNote(0, 0, 0, 0, 2, 3);
    fx.stamp += 2000; // no double click with the one before
    fx.click(score.caretRect().center(), Qt::LeftButton);
    REQUIRE(settle([&] { return shown("noteHandle-vibrato") != nullptr; }));
    handle = shown("noteHandle-vibrato");
    REQUIRE(score.caret().beat == 2);
    // The handle over the next note, as on a measure with little room.
    handle->setX(handle->parentItem()->mapFromScene(next).x() - handle->width() / 2);
    handle->setY(handle->parentItem()->mapFromScene(next).y() - handle->height() / 2);
    fx.mouse(QEvent::MouseButtonPress, next, Qt::LeftButton);
    fx.mouse(QEvent::MouseMove, next + QPointF(1, 1), Qt::LeftButton);
    fx.mouse(QEvent::MouseButtonRelease, next + QPointF(1, 1), Qt::LeftButton);
    CHECK(settle([&] { return score.caret().beat == 3; }));
    fx.stamp += 2000;
    score.caretToNote(0, 0, 0, 0, 2, 3);
    CHECK(editor.caretVibrato() == 2);

    // Escape puts them away, and so does turning them off.
    REQUIRE(settle([&] { return !score.busy(); }));
    fx.press(Qt::Key_Escape);
    CHECK(shown("noteTechniques") == nullptr);
    // The staff is lower than before, under its "P.M.".
    fx.click(score.caretRect().center(), Qt::LeftButton);
    REQUIRE(settle([&] { return shown("noteTechniques") != nullptr; }));
    fx.view->setProperty("noteTechniques", false);
    CHECK(shown("noteTechniques") == nullptr);

    INFO(fx.warnings.join(QStringLiteral("\n")).toStdString());
    CHECK(fx.warnings.isEmpty());
}
