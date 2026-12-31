// SPDX-License-Identifier: AGPL-3.0-or-later
// Writing on the notation with the caret there (ADR-0491, ADR-0503).
#include <ghostnote/core/song.hpp>
#include <ghostnote/notation/display_list.hpp>

#include "songs_to_edit.hpp"
#include "staff_caret.hpp"
#include <QPointF>
#include <QString>
#include <QVariant>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <utility>
#include <vector>

using ghostnote::app::ScoreDocument;
using ghostnote::app::StaffCaret;
using ghostnote::app::WritingAids;
using ghostnote::app::testing::SongToEdit;

namespace {

struct Staff : SongToEdit {
    StaffCaret caret;

    Staff() : SongToEdit("new") {
        score.setView(ScoreDocument::View::Both);
        REQUIRE(laidOut());
        caret.setDocument(&score);
        caret.setProperty("editor", QVariant::fromValue(&editor));
        help([](WritingAids& aids) { aids.advance = false; });
        score.caretToNote(0, 0, 0, 0, 0, 1);
        REQUIRE(laidOut());
    }
    template <typename Change>
    void help(Change change) {
        WritingAids aids = caret.aids();
        change(aids);
        caret.setAids(aids);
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
    /// Where the notes of beat `beat` are on the neck: string and fret.
    [[nodiscard]] std::vector<std::pair<int, int>> neck(std::size_t beat = 0) const {
        std::vector<std::pair<int, int>> places;
        for (const auto& note :
             score.song()->track(0).staff(0).measure(0).voices[0].beats.at(beat).notes) {
            places.emplace_back(int{note.position->string}, int{note.position->fret});
        }
        return places;
    }
    /// The number shown before writing: string and fret, none for 0.
    [[nodiscard]] std::pair<int, int> planned(const QString& kind = QStringLiteral("new")) const {
        for (const QVariant& each : caret.numbers()) {
            const QVariantMap number = each.toMap();
            if (number.value(QStringLiteral("kind")) == kind) {
                return {number.value(QStringLiteral("string")).toInt(),
                        number.value(QStringLiteral("fret")).toInt()};
            }
        }
        return {0, 0};
    }
    [[nodiscard]] QString level() const {
        return caret.notice().value(QStringLiteral("level")).toString();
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
}

TEST_CASE("app.staff caret goes on after writing, and Shift adds to the chord left") {
    Staff staff;
    staff.help([](WritingAids& aids) { aids.advance = true; });
    REQUIRE(staff.press(Qt::Key_Up));
    REQUIRE(staff.press(Qt::Key_A, QStringLiteral("a")));
    CHECK(staff.score.caret().beat == 1);
    CHECK(staff.caret.active());
    CHECK(staff.name() == QStringLiteral("A4")); // the next is written from there
    CHECK_FALSE(staff.there());
    REQUIRE(staff.press(Qt::Key_C, QStringLiteral("C"), Qt::ShiftModifier));
    CHECK(staff.score.caret().beat == 1);
    CHECK(staff.neck(0).size() == 2);
    REQUIRE(staff.press(Qt::Key_D, QStringLiteral("d")));
    CHECK(staff.score.caret().beat == 2);
    CHECK(staff.neck(1).size() == 1);
}

TEST_CASE("app.staff caret: Shift adds to the chord of its beat once the staff was left") {
    Staff staff;
    staff.help([](WritingAids& aids) { aids.advance = true; });
    REQUIRE(staff.press(Qt::Key_Up));
    REQUIRE(staff.press(Qt::Key_A, QStringLiteral("a")));
    REQUIRE(staff.score.caret().beat == 1);
    const auto enter = [&](ScoreDocument& score) {
        score.caretToNote(0, 0, 0, 0, 1, 1);
        REQUIRE(staff.press(Qt::Key_Up));
    };

    SECTION("by going away and back") {
        staff.caret.leave();
        staff.score.caretToNote(0, 0, 1, 0, 0, 1);
        enter(staff.score);
        REQUIRE(staff.press(Qt::Key_C, QStringLiteral("C"), Qt::ShiftModifier));
        CHECK(staff.neck(0).size() == 1);
        CHECK(staff.neck(1).size() == 1);
    }
    SECTION("by going to another song") {
        SongToEdit other("new");
        other.score.setView(ScoreDocument::View::Both);
        REQUIRE(other.laidOut());
        // One note, to have a second beat.
        other.score.caretToNote(0, 0, 0, 0, 0, 1);
        other.score.typeDigit(3);
        REQUIRE(other.laidOut());
        staff.caret.setDocument(&other.score);
        staff.caret.setProperty("editor", QVariant::fromValue(&other.editor));
        enter(other.score);
        REQUIRE(staff.press(Qt::Key_C, QStringLiteral("C"), Qt::ShiftModifier));
        const auto& beats = other.score.song()->track(0).staff(0).measure(0).voices[0].beats;
        CHECK(beats.at(0).notes.size() == 1);
        REQUIRE(beats.size() > 1);
        CHECK(beats.at(1).notes.size() == 1);
    }
}

TEST_CASE("app.staff caret: a letter writes over a note of its line, and inserts before it") {
    Staff staff;
    REQUIRE(staff.press(Qt::Key_Up));
    REQUIRE(staff.press(Qt::Key_F, QStringLiteral("f")));
    REQUIRE(staff.keys() == std::vector{53});
    staff.editor.shiftPitch(1); // F♯
    REQUIRE(staff.laidOut());
    REQUIRE(staff.keys() == std::vector{54});

    SECTION("the key's own accidental comes back, in one step") {
        REQUIRE(staff.press(Qt::Key_F, QStringLiteral("f")));
        CHECK(staff.keys() == std::vector{53});
        staff.score.undo();
        CHECK(staff.keys() == std::vector{54});
    }
    SECTION("the note it is already changes nothing, and the caret goes on") {
        REQUIRE(staff.press(Qt::Key_F, QStringLiteral("f")));
        const QString last = staff.score.undoName();
        staff.help([](WritingAids& aids) { aids.advance = true; });
        REQUIRE(staff.press(Qt::Key_F, QStringLiteral("f")));
        CHECK(staff.score.caret().beat == 1);
        staff.score.undo();
        CHECK(staff.neck(0) == std::vector{std::pair{4, 4}});
        CHECK(last == staff.score.redoName());
    }
    SECTION("inserting, the same letter is one note more") {
        staff.score.setInsertMode(true);
        const auto beats = [&] {
            return staff.score.song()->track(0).staff(0).measure(0).voices[0].beats.size();
        };
        const std::size_t before = beats();
        REQUIRE(staff.press(Qt::Key_F, QStringLiteral("f")));
        CHECK(beats() == before + 1);
        CHECK(staff.neck(0).size() == 1);
        CHECK(staff.neck(1) == std::vector{std::pair{4, 4}});
    }
}

TEST_CASE("app.staff caret says a chord changed only when a letter takes its place") {
    Staff staff;
    QStringList said;
    QObject::connect(&staff.caret, &StaffCaret::took, &staff.caret,
                     [&](const QString& message) { said.append(message); });
    REQUIRE(staff.press(Qt::Key_Up));
    REQUIRE(staff.press(Qt::Key_E, QStringLiteral("e")));
    REQUIRE(staff.press(Qt::Key_G, QStringLiteral("G"), Qt::ShiftModifier));
    REQUIRE(staff.neck(0).size() == 2);
    said.clear();

    staff.score.setInsertMode(true);
    REQUIRE(staff.press(Qt::Key_D, QStringLiteral("d")));
    CHECK(staff.neck(1).size() == 2); // the chord, whole, after the new note
    CHECK(said.isEmpty());

    staff.score.setInsertMode(false);
    staff.score.caretToNote(0, 0, 0, 0, 1, 1);
    REQUIRE(staff.press(Qt::Key_D, QStringLiteral("d")));
    CHECK(staff.neck(1).size() == 1);
    CHECK(said.size() == 1);
}

TEST_CASE("app.staff caret shows the string before writing, and a digit picks it") {
    Staff staff;
    REQUIRE(staff.press(Qt::Key_Up)); // E4 on the staff, which sounds E3
    CHECK(staff.planned() == std::pair{4, 2});
    CHECK_FALSE(staff.caret.keys().isEmpty());
    CHECK_FALSE(staff.score.modified());

    REQUIRE(staff.press(Qt::Key_5, QStringLiteral("5")));
    CHECK(staff.caret.active()); // no digit leaves the staff
    CHECK(staff.planned() == std::pair{5, 7});
    REQUIRE(staff.press(Qt::Key_1, QStringLiteral("1")));
    CHECK(staff.level() == QStringLiteral("refused")); // under its open string
    CHECK(staff.planned() == std::pair{5, 7});
    REQUIRE(staff.press(Qt::Key_9, QStringLiteral("9")));
    CHECK(staff.level() == QStringLiteral("refused")); // there is no ninth
    REQUIRE(staff.press(Qt::Key_0, QStringLiteral("0")));
    CHECK(staff.planned() == std::pair{4, 2});
    CHECK_FALSE(staff.score.modified());

    // Control goes up the neck, and Enter writes there.
    REQUIRE(staff.press(Qt::Key_Down, {}, Qt::ControlModifier));
    REQUIRE(staff.press(Qt::Key_Down, {}, Qt::ControlModifier));
    CHECK(staff.planned() == std::pair{6, 12});
    REQUIRE(staff.press(Qt::Key_Return));
    CHECK(staff.neck() == std::vector{std::pair{6, 12}});
    CHECK(staff.caret.numbers().isEmpty());
    CHECK(staff.caret.keys().isEmpty()); // written: nothing to tell
    CHECK(staff.caret.twin().width() > 0.0);

    // The note written goes to the string asked for, sounding the same.
    REQUIRE(staff.press(Qt::Key_4, QStringLiteral("4")));
    CHECK(staff.neck() == std::vector{std::pair{4, 2}});
    REQUIRE(staff.press(Qt::Key_Down, {}, Qt::ControlModifier));
    CHECK(staff.neck() == std::vector{std::pair{5, 7}});
    CHECK(staff.name() == QStringLiteral("E4"));
}

TEST_CASE("app.staff caret takes a string pointed at on the tablature") {
    Staff staff;
    REQUIRE(staff.press(Qt::Key_Up));
    const auto page = staff.score.page(0);
    const auto tab = std::ranges::find(page->staves, ghostnote::notation::StaffView::Tablature,
                                       &ghostnote::notation::StaffBox::view);
    REQUIRE(tab != page->staves.end());
    const double x = staff.caret.place().value(QStringLiteral("x")).toDouble();
    const double gap = tab->height / static_cast<double>(tab->lines - 1);
    CHECK(staff.caret.over(0, x, tab->y + 4 * gap));
    CHECK(staff.planned(QStringLiteral("offered")) == std::pair{5, 7});
    CHECK_FALSE(staff.caret.over(0, x, tab->y)); // it does not have the note
    REQUIRE(staff.caret.pick(0, x, tab->y + 4 * gap));
    REQUIRE(staff.laidOut());
    CHECK(staff.caret.onString());
    CHECK(staff.score.caret().string == 5);
    CHECK_FALSE(staff.score.modified());
    staff.help([](WritingAids& aids) { aids.mouse = true; });
    REQUIRE(staff.caret.write(0, x, tab->y + 4 * gap));
    REQUIRE(staff.laidOut());
    CHECK(staff.neck() == std::vector{std::pair{5, 7}});
    CHECK_FALSE(staff.caret.onString()); // back on the staff
    CHECK(staff.caret.active());
}

TEST_CASE("app.staff caret keeps the room over the tablature, down to the lowest string") {
    Staff staff;
    const auto page = staff.score.page(0);
    const auto notation = std::ranges::find(page->staves, ghostnote::notation::StaffView::Standard,
                                            &ghostnote::notation::StaffBox::view);
    const auto tab = std::ranges::find(page->staves, ghostnote::notation::StaffView::Tablature,
                                       &ghostnote::notation::StaffBox::view);
    REQUIRE(notation != page->staves.end());
    REQUIRE(tab != page->staves.end());
    const double x = staff.score.caretRect().center().x();
    const double under = tab->y - 1.2; // nearer the tablature than the staff
    REQUIRE(under - notation->y - notation->height > 1.2);
    CHECK(staff.score.notePlaceAt(0, x, under).isEmpty());
    REQUIRE(staff.press(Qt::Key_Up));
    REQUIRE(staff.caret.holdsGap());
    CHECK_FALSE(staff.score.notePlaceAt(0, x, under, true).isEmpty());

    for (int step = 0; step < 40 && staff.caret.active(); ++step) {
        REQUIRE(staff.press(Qt::Key_Down));
        if (staff.caret.active()) {
            CHECK(staff.planned().first > 0); // every one can be written
        }
    }
    CHECK_FALSE(staff.caret.active()); // past the open sixth: the tablature
    CHECK(staff.score.caret().string == 1);
}

TEST_CASE("app.staff caret chooses the notes of a chord with Shift and the arrows") {
    Staff staff;
    REQUIRE(staff.press(Qt::Key_Up));
    REQUIRE(staff.press(Qt::Key_A, QStringLiteral("a")));
    REQUIRE(staff.press(Qt::Key_C, QStringLiteral("C"), Qt::ShiftModifier));
    REQUIRE(staff.press(Qt::Key_E, QStringLiteral("E"), Qt::ShiftModifier));
    REQUIRE(staff.keys() == std::vector{57, 60, 64});
    REQUIRE(staff.press(Qt::Key_Down, {}, Qt::ShiftModifier));
    CHECK(staff.score.rollSelectionCount() == 2);
    REQUIRE(staff.press(Qt::Key_Down, {}, Qt::ShiftModifier));
    CHECK(staff.score.rollSelectionCount() == 3);
    REQUIRE(staff.press(Qt::Key_Up, {}, Qt::ShiftModifier));
    CHECK(staff.score.rollSelectionCount() == 2);
    CHECK(staff.name() == QStringLiteral("C5"));
}

TEST_CASE("app.staff caret joins or changes a chord as the settings say") {
    Staff staff;
    REQUIRE(staff.press(Qt::Key_Up));
    REQUIRE(staff.press(Qt::Key_A, QStringLiteral("a")));
    REQUIRE(staff.press(Qt::Key_C, QStringLiteral("C"), Qt::ShiftModifier));
    // Enter joins the chord, a letter takes its place and says what was lost.
    REQUIRE(staff.press(Qt::Key_Up));
    REQUIRE(staff.press(Qt::Key_Up));
    REQUIRE(staff.press(Qt::Key_Return));
    CHECK(staff.keys() == std::vector{57, 60, 64});
    QString said;
    QObject::connect(&staff.caret, &StaffCaret::took, [&](const QString& what) { said = what; });
    REQUIRE(staff.press(Qt::Key_D, QStringLiteral("d")));
    CHECK(staff.keys() == std::vector{62});
    CHECK_FALSE(said.isEmpty());

    staff.help([](WritingAids& aids) { aids.chord = QStringLiteral("join"); });
    REQUIRE(staff.press(Qt::Key_G, QStringLiteral("g")));
    CHECK(staff.keys().size() == 2);
}

TEST_CASE("app.staff caret shows and holds back less when it is asked to") {
    Staff staff;
    staff.help([](WritingAids& aids) {
        aids.preview = false;
        aids.keys = false;
        aids.notices = QStringLiteral("none");
    });
    REQUIRE(staff.press(Qt::Key_Up));
    CHECK(staff.caret.numbers().isEmpty());
    CHECK(staff.caret.keys().isEmpty());
    REQUIRE(staff.press(Qt::Key_5, QStringLiteral("5")));
    CHECK(staff.planned() == std::pair{5, 7}); // the string asked for shows
    REQUIRE(staff.press(Qt::Key_1, QStringLiteral("1")));
    CHECK(staff.caret.notice().isEmpty());

    // A digit as a fret, on the string the note would have.
    staff.press(Qt::Key_0, QStringLiteral("0"));
    staff.help([](WritingAids& aids) { aids.digits = QStringLiteral("fret"); });
    REQUIRE(staff.press(Qt::Key_3, QStringLiteral("3")));
    CHECK(staff.neck() == std::vector{std::pair{4, 3}});
    CHECK(staff.caret.active());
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
    // The mouse writes nothing until the player asks for it.
    CHECK_FALSE(staff.caret.write(0, x, middle));
    CHECK_FALSE(staff.score.modified());
    staff.help([](WritingAids& aids) { aids.mouse = true; });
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
