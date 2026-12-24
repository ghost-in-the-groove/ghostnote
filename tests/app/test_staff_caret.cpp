// SPDX-License-Identifier: AGPL-3.0-or-later
// Writing on the notation with the caret there (ADR-0491).
#include <ghostnote/core/song.hpp>
#include <ghostnote/notation/display_list.hpp>

#include "songs_to_edit.hpp"
#include "staff_caret.hpp"
#include <QPointF>
#include <QString>
#include <QVariant>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <vector>

using ghostnote::app::ScoreDocument;
using ghostnote::app::StaffCaret;
using ghostnote::app::testing::SongToEdit;

namespace {

struct Staff : SongToEdit {
    StaffCaret caret;

    Staff() : SongToEdit("new") {
        score.setView(ScoreDocument::View::Both);
        REQUIRE(laidOut());
        caret.setDocument(&score);
        caret.setProperty("editor", QVariant::fromValue(&editor));
        score.caretToNote(0, 0, 0, 0, 0, 1);
        REQUIRE(laidOut());
    }
    bool press(int key, const QString& text = {}, Qt::KeyboardModifiers held = Qt::NoModifier) {
        const bool taken = caret.press(key, static_cast<int>(held.toInt()), text);
        REQUIRE(laidOut());
        return taken;
    }
    [[nodiscard]] QString name() const {
        return caret.place().value(QStringLiteral("name")).toString();
    }
    [[nodiscard]] bool there() const {
        return caret.place().value(QStringLiteral("there")).toBool();
    }
    [[nodiscard]] std::vector<int> keys() const {
        std::vector<int> keys;
        const auto at = score.caret();
        const auto& beats = score.song()
                                ->track(at.track)
                                .staff(at.staff)
                                .measure(at.measure)
                                .voices[at.voice]
                                .beats;
        for (const auto& note : beats.at(at.beat).notes) {
            keys.push_back(note.pitch.midiNumber());
        }
        std::ranges::sort(keys);
        return keys;
    }
};

} // namespace

TEST_CASE("app.staff caret goes up from the first string and writes by keys") {
    Staff staff;
    CHECK_FALSE(staff.caret.active());
    CHECK_FALSE(staff.press(Qt::Key_Down)); // the strings' own
    CHECK_FALSE(staff.press(Qt::Key_Return));
    REQUIRE(staff.press(Qt::Key_Up));
    REQUIRE(staff.caret.active());
    CHECK(staff.name() == QStringLiteral("E4")); // the bottom line
    CHECK_FALSE(staff.there());
    CHECK(staff.press(Qt::Key_Up));
    CHECK(staff.name() == QStringLiteral("F4"));
    CHECK_FALSE(staff.score.modified());

    // Enter writes it, an octave under what a guitar's staff says.
    CHECK(staff.press(Qt::Key_Return));
    CHECK(staff.keys() == std::vector{53});
    CHECK(staff.there());
    // A letter writes the nearest of its name, Shift adds to the chord.
    CHECK(staff.press(Qt::Key_A, QStringLiteral("a")));
    CHECK(staff.keys() == std::vector{57});
    CHECK(staff.name() == QStringLiteral("A4"));
    CHECK(staff.press(Qt::Key_C, QStringLiteral("C"), Qt::ShiftModifier));
    CHECK(staff.keys() == std::vector{57, 60});
    CHECK(staff.name() == QStringLiteral("C5"));

    // Delete takes the note marked, and the beat's others once none is.
    CHECK(staff.press(Qt::Key_Delete));
    CHECK(staff.keys() == std::vector{57});
    REQUIRE(staff.caret.active());
    CHECK_FALSE(staff.there());

    // A digit is a fret: the tablature's.
    CHECK_FALSE(staff.press(Qt::Key_5, QStringLiteral("5")));
    CHECK_FALSE(staff.caret.active());
}

TEST_CASE("app.staff caret is put by a click and writes with a second one there") {
    Staff staff;
    const auto page = staff.score.page(0);
    const auto box = std::ranges::find(page->staves, ghostnote::notation::StaffView::Standard,
                                       &ghostnote::notation::StaffBox::view);
    REQUIRE(box != page->staves.end());
    const double x = staff.score.caretRect().center().x();
    const double middle = box->y + box->height / 2;
    CHECK_FALSE(staff.caret.write(0, x, middle)); // not marked yet
    staff.caret.mark(0, x, middle, false);
    CHECK(staff.name() == QStringLiteral("B4"));
    CHECK_FALSE(staff.caret.write(0, x, middle - 2.0)); // elsewhere
    CHECK_FALSE(staff.score.modified());
    CHECK(staff.caret.write(0, x, middle));
    REQUIRE(staff.laidOut());
    CHECK(staff.keys() == std::vector{59});
    CHECK(staff.there());
    CHECK_FALSE(staff.caret.write(0, x, middle)); // it is there already

    // On the tablature there is none.
    const QPointF string = staff.score.caretRect().center();
    staff.caret.mark(0, string.x(), string.y(), false);
    CHECK_FALSE(staff.caret.active());
}

TEST_CASE("app.staff caret: Delete and Alt with an arrow go for the note marked") {
    Staff staff;
    // A chord of A4 and C5 as the staff writes them, the C chosen by a click.
    REQUIRE(staff.press(Qt::Key_Up));
    REQUIRE(staff.press(Qt::Key_A, QStringLiteral("a")));
    REQUIRE(staff.press(Qt::Key_C, QStringLiteral("C"), Qt::ShiftModifier));
    REQUIRE(staff.keys() == std::vector{57, 60});
    const auto choose = [&](int key) {
        const auto at = staff.score.caret();
        const auto& notes =
            staff.score.song()->track(0).staff(0).measure(0).voices[0].beats[0].notes;
        for (std::size_t n = 0; n < notes.size(); ++n) {
            if (notes[n].pitch.midiNumber() == key) {
                staff.score.setRollSelection({{.track = at.track,
                                               .staff = at.staff,
                                               .measure = at.measure,
                                               .voice = at.voice,
                                               .beat = at.beat,
                                               .note = n}});
            }
        }
        REQUIRE(staff.score.hasRollSelection());
    };
    // As the view does: what the mark does not take is the document's.
    const auto takeOut = [&] {
        if (!staff.press(Qt::Key_Delete)) {
            staff.editor.deleteAtCaret();
        }
        REQUIRE(staff.laidOut());
    };
    const auto shift = [&](int key) {
        if (!staff.press(key, {}, Qt::AltModifier)) {
            staff.editor.shiftPitch(key == Qt::Key_Up ? 1 : -1);
        }
        REQUIRE(staff.laidOut());
        staff.caret.follow();
    };
    choose(60);
    CHECK(staff.press(Qt::Key_Down));
    CHECK(staff.press(Qt::Key_Down));
    REQUIRE(staff.name() == QStringLiteral("A4"));
    REQUIRE(staff.there());

    // Alt moves it, wherever the string of the caret is, and the mark with it.
    shift(Qt::Key_Down);
    shift(Qt::Key_Down);
    CHECK(staff.keys() == std::vector{55, 60});
    CHECK(staff.name() == QStringLiteral("G4"));
    takeOut();
    CHECK(staff.keys() == std::vector{60});
}

TEST_CASE("app.staff caret comes back from any distance") {
    Staff staff;
    staff.score.addTrack(QStringLiteral("eight-string-guitar"));
    staff.score.setTrack(1);
    staff.score.setView(ScoreDocument::View::Standard);
    REQUIRE(staff.laidOut());
    // The open eighth string, further under the staff than the arrows go.
    staff.score.caretToNote(1, 0, 0, 0, 0, 8);
    staff.score.typeDigit(0);
    staff.score.endTyping();
    REQUIRE(staff.laidOut());
    REQUIRE(staff.keys() == std::vector{30});
    REQUIRE(staff.press(Qt::Key_Up));
    REQUIRE(staff.name() == QStringLiteral("F2"));
    CHECK(staff.press(Qt::Key_Down));
    CHECK(staff.name() == QStringLiteral("F2"));
    CHECK(staff.press(Qt::Key_Up));
    CHECK(staff.name() == QStringLiteral("G2"));
}

TEST_CASE("app.staff caret leaves with the notation") {
    Staff staff;
    REQUIRE(staff.press(Qt::Key_Up));
    REQUIRE(staff.caret.active());
    staff.score.setView(ScoreDocument::View::Tablature);
    REQUIRE(staff.laidOut());
    CHECK_FALSE(staff.caret.active());
}
