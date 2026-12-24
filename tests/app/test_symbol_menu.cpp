// SPDX-License-Identifier: AGPL-3.0-or-later
// The menu of a guitar's symbol (ADR-0476): what a right click on a mark finds,
// what it changes on the note, and what in every symbol of its kind.
#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/entry.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/notation/display_list.hpp>

#include "caret_editor.hpp"
#include "note_symbols.hpp"
#include "notes_in_view.hpp"
#include "score_document.hpp"
#include "songs_to_edit.hpp"
#include "symbols_on.hpp"
#include "window_state.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPointF>
#include <QPointer>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlError>
#include <QQuickItem>
#include <QQuickWindow>
#include <QRectF>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <memory>
#include <optional>
#include <utility>

namespace {

using ghostnote::app::NoteSymbols;
using ghostnote::app::ScoreDocument;
using ghostnote::app::WindowState;
using ghostnote::app::testing::putSymbol;
using ghostnote::app::testing::settle;
using ghostnote::app::testing::SongToEdit;
using ghostnote::app::testing::ViewWithSettings;
using ghostnote::app::testing::writeNotes;
using ghostnote::core::BeatEffects;
using ghostnote::core::beatEffectsAt;
using ghostnote::core::BendForm;
using ghostnote::core::Caret;
using ghostnote::core::NoteEffect;
using ghostnote::core::NoteEffects;
using ghostnote::core::noteEffectsAt;
using ghostnote::core::setBeatEffect;
using ghostnote::core::SlideIn;
using ghostnote::core::SlideOut;
using ghostnote::core::Strum;
using ghostnote::core::StrumStyle;
using ghostnote::core::Vibrato;
using ghostnote::notation::DisplayList;
using ghostnote::notation::Role;

// A point on what page 0 draws with `role`.
std::optional<QPointF> inkOf(const ScoreDocument& score, Role role) {
    const auto page = score.page(0);
    REQUIRE(page);
    for (const auto& text : page->texts) {
        if (text.role == role) {
            return QPointF(text.origin.x, text.origin.y - 0.3);
        }
    }
    for (const auto& line : page->lines) {
        if (line.role == role) {
            return QPointF((line.from.x + line.to.x) / 2.0, (line.from.y + line.to.y) / 2.0);
        }
    }
    for (const auto& curve : page->curves) {
        if (curve.role == role) {
            return QPointF((curve.from.x + curve.to.x) / 2.0,
                           (curve.control1.y + curve.from.y) / 2.0);
        }
    }
    for (const auto& glyph : page->glyphs) {
        if (glyph.role == role) {
            return QPointF(glyph.origin.x + 0.2, glyph.origin.y);
        }
    }
    return std::nullopt;
}

QVariantMap form(const NoteSymbols& symbols, int group) {
    return symbols.forms().value(group).toMap();
}

QVariantMap choice(const NoteSymbols& symbols, int group, int index) {
    return form(symbols, group).value(QStringLiteral("choices")).toList().value(index).toMap();
}

bool isOn(const NoteSymbols& symbols, int group, int index) {
    return choice(symbols, group, index).value(QStringLiteral("on")).toBool();
}

/// A choice of the menu: its group and its place there.
struct At {
    int group = 0;
    int index = 0;
};

std::optional<At> named(const NoteSymbols& symbols, const char* name) {
    const QVariantList groups = symbols.forms();
    for (int g = 0; g < static_cast<int>(groups.size()); ++g) {
        const QVariantList choices = groups[g].toMap().value(QStringLiteral("choices")).toList();
        for (int i = 0; i < static_cast<int>(choices.size()); ++i) {
            if (choices[i].toMap().value(QStringLiteral("name")).toString() ==
                QString::fromUtf8(name)) {
                return At{.group = g, .index = i};
            }
        }
    }
    return std::nullopt;
}

bool on(const NoteSymbols& symbols, const char* name) {
    const std::optional<At> at = named(symbols, name);
    INFO(name);
    REQUIRE(at);
    return isOn(symbols, at->group, at->index);
}

QString refused(const NoteSymbols& symbols, const char* name) {
    const std::optional<At> at = named(symbols, name);
    INFO(name);
    REQUIRE(at);
    return choice(symbols, at->group, at->index).value(QStringLiteral("refusal")).toString();
}

void choose(NoteSymbols& symbols, const char* name) {
    const std::optional<At> at = named(symbols, name);
    INFO(name);
    REQUIRE(at);
    symbols.choose(at->group, at->index);
}

NoteEffects noteAtBeat(const ScoreDocument& score, std::size_t beat) {
    return noteEffectsAt(*score.editedSong(), {.beat = beat, .string = 3});
}

} // namespace

TEST_CASE("Symbol menu: what it says of the note and changes on it", "[app][symbols]") {
    SongToEdit song("new");
    writeNotes(song.score);
    NoteSymbols symbols;
    symbols.setDocument(&song.score);
    CHECK(symbols.symbols().isEmpty());
    CHECK(symbols.symbol().isEmpty());
    CHECK(symbols.title().isEmpty());
    CHECK(symbols.forms().isEmpty());
    symbols.choose(0, 0); // nothing to change
    symbols.remove();

    song.editor.setVibrato(1);
    putSymbol(song.score, "bend", "release", 200);
    const auto bend = [&song] {
        return ghostnote::core::bendAtCaret(*song.score.editedSong(), song.score.caret());
    };
    CHECK(symbols.symbols() == QStringList{QStringLiteral("vibrato"), QStringLiteral("bend")});
    CHECK(symbols.symbol() == QStringLiteral("vibrato"));
    CHECK(symbols.title() == QStringLiteral("Vibrato"));
    CHECK(symbols.measure() == 1);
    CHECK(symbols.passage() == 0);
    CHECK(isOn(symbols, 0, 0));
    symbols.choose(0, 1);
    CHECK(song.editor.caretVibrato() == 2);
    CHECK(symbols.title() == QStringLiteral("Wide vibrato"));
    CHECK(isOn(symbols, 0, 1));

    // The amount of a bend, its shape kept.
    symbols.setSymbol(QStringLiteral("bend"));
    CHECK(symbols.symbol() == QStringLiteral("bend"));
    CHECK(choice(symbols, 0, 2).value(QStringLiteral("name")).toString() == QStringLiteral("1"));
    CHECK(isOn(symbols, 0, 2));
    CHECK(on(symbols, "Bend and release"));
    symbols.choose(0, 0);
    CHECK(bend().maxCents() == 50);
    CHECK(ghostnote::core::bendForm(bend()) == BendForm::BendRelease);
    symbols.remove();
    CHECK(bend().isEmpty());
    CHECK(symbols.symbol() == QStringLiteral("vibrato")); // the one left
    song.score.undo();
    CHECK(bend().maxCents() == 50);
    CHECK(symbols.symbol() == QStringLiteral("bend"));

    // More than one accent may be on; one that is on goes off.
    song.score.caretToNote(0, 0, 0, 0, 1, 3);
    song.editor.toggleEffect(static_cast<int>(NoteEffect::Accent));
    CHECK(form(symbols, 0).value(QStringLiteral("many")).toBool());
    symbols.choose(0, 2);
    CHECK(isOn(symbols, 0, 0));
    CHECK(isOn(symbols, 0, 2));
    symbols.choose(0, 0);
    CHECK_FALSE(isOn(symbols, 0, 0));
    CHECK(isOn(symbols, 0, 2));

    // A hammer-on and a pull-off are told apart by the fret before.
    song.editor.toggleEffect(static_cast<int>(NoteEffect::Legato));
    symbols.setSymbol(QStringLiteral("legato"));
    CHECK(symbols.title() == QStringLiteral("Hammer-on"));
    song.score.caretToNote(0, 0, 0, 0, 2, 3);
    song.editor.toggleEffect(static_cast<int>(NoteEffect::Legato));
    CHECK(symbols.title() == QStringLiteral("Pull-off"));
    CHECK(symbols.forms().isEmpty());

    // A palm mute is one passage: it goes whole.
    for (int beat = 1; beat < 4; ++beat) {
        song.score.caretToNote(0, 0, 0, 0, beat, 3);
        song.editor.toggleEffect(static_cast<int>(NoteEffect::PalmMute));
    }
    symbols.setSymbol(QStringLiteral("palm-mute"));
    CHECK(symbols.passage() == 3);
    symbols.remove();
    CHECK(symbols.passage() == 0);
    song.score.caretToNote(0, 0, 0, 0, 1, 3);
    CHECK_FALSE(symbols.symbols().contains(QStringLiteral("palm-mute")));
}

TEST_CASE("Symbol menu: a vibrato with the bar is slight or wide, not so many steps deep",
          "[app][symbols]") {
    SongToEdit song("new");
    writeNotes(song.score);
    const auto vibrato = [&song] {
        return beatEffectsAt(*song.score.editedSong(), song.score.session().caret()).barVibrato;
    };
    song.score.enter(setBeatEffect(*song.score.editedSong(), song.score.session().caret(),
                                   &BeatEffects::barVibrato, Vibrato::Slight));
    REQUIRE(vibrato() == Vibrato::Slight);
    NoteSymbols symbols;
    symbols.setDocument(&song.score);
    CHECK(symbols.symbol() == QStringLiteral("whammy"));
    CHECK(symbols.title() == QStringLiteral("Vibrato with the bar"));
    CHECK(on(symbols, "Slight whammy bar vibrato"));
    choose(symbols, "Whammy bar vibrato");
    CHECK(vibrato() == Vibrato::Wide);
    CHECK(on(symbols, "Whammy bar vibrato"));
    symbols.remove();
    CHECK(vibrato() == Vibrato::None);
}

TEST_CASE("Symbol menu: a change goes on every note chosen, as one step", "[app][symbols]") {
    SongToEdit song("new");
    writeNotes(song.score);
    for (const int beat : {0, 1}) {
        song.score.caretToNote(0, 0, 0, 0, beat, 3);
        putSymbol(song.score, "vibrato", "slight");
    }
    song.score.selectRollNote(0, 0, 0, 0, 0, 0);
    song.score.selectRollNote(0, 0, 0, 0, 1, 0, false, true);
    REQUIRE(song.score.rollSelectionCount() == 2);
    NoteSymbols symbols;
    symbols.setDocument(&song.score);

    choose(symbols, "Wide vibrato");
    CHECK(noteAtBeat(song.score, 0).vibrato == Vibrato::Wide);
    CHECK(noteAtBeat(song.score, 1).vibrato == Vibrato::Wide);
    CHECK(on(symbols, "Wide vibrato"));
    song.score.undo();
    CHECK(noteAtBeat(song.score, 0).vibrato == Vibrato::Slight);
    CHECK(noteAtBeat(song.score, 1).vibrato == Vibrato::Slight);

    // On only when every one has it, and a click gives it to the others.
    song.score.clearRollSelection();
    song.score.caretToNote(0, 0, 0, 0, 0, 3);
    choose(symbols, "Wide vibrato");
    song.score.selectRollNote(0, 0, 0, 0, 1, 0);
    song.score.selectRollNote(0, 0, 0, 0, 0, 0, false, true);
    CHECK_FALSE(on(symbols, "Wide vibrato"));
    CHECK_FALSE(on(symbols, "Slight vibrato"));
    choose(symbols, "Wide vibrato");
    CHECK(noteAtBeat(song.score, 1).vibrato == Vibrato::Wide);

    song.score.selectRollNote(0, 0, 0, 0, 0, 0);
    song.score.selectRollNote(0, 0, 0, 0, 1, 0, false, true);
    symbols.remove();
    CHECK(noteAtBeat(song.score, 0).vibrato == Vibrato::None);
    CHECK(noteAtBeat(song.score, 1).vibrato == Vibrato::None);
    song.score.undo();
    CHECK(noteAtBeat(song.score, 0).vibrato == Vibrato::Wide);
    CHECK(noteAtBeat(song.score, 1).vibrato == Vibrato::Wide);
}

TEST_CASE("Symbol menu: what the note cannot have says why and changes nothing", "[app][symbols]") {
    SongToEdit song("new");
    writeNotes(song.score);
    NoteSymbols symbols;
    symbols.setDocument(&song.score);

    SECTION("a slide out downwards from an open string") {
        song.score.typeDigit(0);
        putSymbol(song.score, "slide-out", "up");
        CHECK(on(symbols, "Slide out upwards"));
        CHECK(refused(symbols, "Slide out upwards").isEmpty());
        CHECK_FALSE(refused(symbols, "Slide out downwards").isEmpty());
        choose(symbols, "Slide out downwards");
        CHECK(noteAtBeat(song.score, 0).slideOut == SlideOut::Upwards);
    }
    SECTION("a slide into an open string from below") {
        song.score.typeDigit(0);
        putSymbol(song.score, "slide-in", "above");
        CHECK_FALSE(refused(symbols, "Slide in from below").isEmpty());
        choose(symbols, "Slide in from below");
        CHECK(noteAtBeat(song.score, 0).slideIn == SlideIn::FromAbove);
    }
    SECTION("tapping on an open string") {
        song.score.typeDigit(0);
        putSymbol(song.score, "slap");
        CHECK_FALSE(refused(symbols, "Tapping").isEmpty());
        choose(symbols, "Tapping");
        CHECK(on(symbols, "Slap"));
    }
    SECTION("tremolo picking on a note too short for two strokes") {
        song.score.shorterDuration();
        putSymbol(song.score, "tremolo", "16");
        CHECK_FALSE(refused(symbols, "Tremolo picking in eighths").isEmpty());
        choose(symbols, "Tremolo picking in eighths");
        CHECK(on(symbols, "Tremolo picking in sixteenths"));
    }
}

TEST_CASE("Symbol menu: the forms the catalogue has, and no other", "[app][symbols]") {
    SongToEdit song("new");
    writeNotes(song.score);
    NoteSymbols symbols;
    symbols.setDocument(&song.score);
    const auto beat = [&song] {
        return beatEffectsAt(*song.score.editedSong(), song.score.session().caret());
    };

    SECTION("staccatissimo is one of the accents") {
        putSymbol(song.score, "staccatissimo");
        CHECK(symbols.symbol() == QStringLiteral("articulation"));
        CHECK(on(symbols, "Staccatissimo"));
        choose(symbols, "Staccatissimo");
        CHECK_FALSE(noteAtBeat(song.score, 0).staccatissimo);
    }
    SECTION("a rasgueado goes down or up") {
        // A second note on the beat makes the chord a strum needs.
        song.score.caretToNote(0, 0, 0, 0, 0, 2);
        song.score.typeDigit(5);
        putSymbol(song.score, "rasgueado", "up");
        CHECK(beat().strum == Strum::Up);
        CHECK(on(symbols, "Rasgueado up"));
        choose(symbols, "Rasgueado down");
        CHECK(beat().strum == Strum::Down);
        CHECK(beat().strumStyle == StrumStyle::Rasgueado);
        choose(symbols, "Strum down");
        CHECK(beat().strumStyle == StrumStyle::Brush);
    }
    SECTION("how far a trill goes") {
        putSymbol(song.score, "trill");
        choose(symbols, "1½");
        CHECK(noteAtBeat(song.score, 0).trill.semitones == 3);
        CHECK(on(symbols, "1½"));
    }
    SECTION("a natural harmonic is chosen by its key") {
        putSymbol(song.score, "harmonic", "pinch");
        CHECK(on(symbols, "Pinch harmonic"));
        CHECK_FALSE(named(symbols, "Natural harmonic"));
    }
}

TEST_CASE("Symbol menu: a click on a mark finds the note it is written for", "[app][symbols]") {
    SongToEdit song("new");
    writeNotes(song.score);
    song.score.caretToNote(0, 0, 0, 0, 2, 3);
    putSymbol(song.score, "bend", "bend", 200);
    song.score.caretToNote(0, 0, 0, 0, 0, 3);
    REQUIRE(song.laidOut());

    const std::optional<QPointF> bend = inkOf(song.score, Role::Bend);
    REQUIRE(bend);
    const QVariantMap found = song.score.pickGuitarSymbol(0, bend->x(), bend->y());
    CHECK(found.value(QStringLiteral("kind")).toString() == QStringLiteral("bend"));
    CHECK(found.value(QStringLiteral("rect")).toRectF().adjusted(-1, -1, 1, 1).contains(*bend));
    CHECK(song.score.session().caret() == Caret{.beat = 2, .string = 3});

    song.score.caretToNote(0, 0, 0, 0, 0, 3);
    CHECK(song.score.pickGuitarSymbol(0, 0.2, 0.2).isEmpty());
    CHECK(song.score.pickGuitarSymbol(7, bend->x(), bend->y()).isEmpty());
    CHECK(song.score.session().caret() == Caret{.string = 3}); // where it was
}

TEST_CASE("Symbol menu: opens on the mark, on this note above and on every one below",
          "[app][symbols][score_view]") {
    ViewWithSettings fx;
    const std::optional<QPointF> wave = inkOf(fx.song.score, Role::Vibrato);
    REQUIRE(wave);
    fx.rightClick(*wave);
    REQUIRE(settle([&] { return fx.popup("symbolMenu") != nullptr; }));
    CHECK(fx.popup("measurePopup") == nullptr);
    CHECK(fx.song.score.session().caret() == Caret{.beat = 2, .string = 3});
    const auto text = [&](const char* name) {
        QQuickItem* item = fx.inMenu(QLatin1String(name));
        REQUIRE(item != nullptr);
        return item->property("text").toString();
    };
    CHECK(text("symbolMenuTitle") == QStringLiteral("Vibrato"));
    CHECK(text("symbolMenuAll") == QStringLiteral("All vibratos"));
    CHECK(fx.inMenu(QStringLiteral("symbolMenuPassage"))->isVisible() == false);

    // The note: an edit of the song.
    fx.click(QStringLiteral("symbolMenuForm-0-1"));
    CHECK(fx.song.editor.caretVibrato() == 2);
    CHECK(text("symbolMenuTitle") == QStringLiteral("Wide vibrato"));
    CHECK(fx.state.symbolDrawings().isEmpty());

    // Every one: a preference, the song untouched.
    fx.song.score.undo();
    REQUIRE(fx.song.laidOut());
    fx.click(QStringLiteral("symbolDrawing-vibrato-above"));
    CHECK(fx.state.symbolDrawings() == QStringLiteral("vibrato=above"));
    fx.click(QStringLiteral("symbolColour-vibrato-blue"));
    CHECK(fx.state.symbolColours() == QStringLiteral("vibrato=blue"));
    CHECK(fx.song.editor.caretVibrato() == 1);
    fx.click(QStringLiteral("symbolMenuReset"));
    CHECK(fx.state.symbolDrawings().isEmpty());
    CHECK(fx.state.symbolColours().isEmpty());

    fx.click(QStringLiteral("symbolMenuSettings"));
    CHECK(fx.host->property("asked").toString() == QStringLiteral("vibrato"));
    CHECK(settle([&] { return fx.gone("symbolMenu"); }));

    // By the keyboard, on the caret's note; taking the last symbol off closes it.
    fx.press(Qt::Key_F10, Qt::ShiftModifier);
    REQUIRE(settle([&] { return fx.popup("symbolMenu") != nullptr; }));
    fx.click(QStringLiteral("symbolMenuRemove"));
    CHECK(fx.song.editor.caretVibrato() == 0);
    CHECK(settle([&] { return fx.gone("symbolMenu"); }));

    // Anywhere else the menu is the measure's, by the keys too.
    fx.press(Qt::Key_Menu);
    REQUIRE(settle([&] { return fx.popup("measurePopup") != nullptr; }));
    CHECK(fx.popup("symbolMenu") == nullptr);
    CHECK(fx.warnings.join(QLatin1Char('\n')).toStdString().empty());
}

TEST_CASE("Symbol menu: closed, it makes no choices", "[app][symbols][score_view]") {
    ViewWithSettings fx;
    const std::optional<QPointF> wave = inkOf(fx.song.score, Role::Vibrato);
    REQUIRE(wave);
    fx.rightClick(*wave);
    REQUIRE(settle([&] { return fx.popup("symbolMenu") != nullptr; }));
    auto* menu = fx.view->findChild<QObject*>(QStringLiteral("symbolMenu"));
    REQUIRE(menu != nullptr);
    const auto chip = [menu] {
        return ViewWithSettings::child(menu->property("contentItem").value<QQuickItem*>(),
                                       QStringLiteral("symbolMenuForm-0-1"));
    };
    const QPointer<QQuickItem> wide = chip();
    REQUIRE(wide);
    CHECK_FALSE(wide->property("on").toBool());

    REQUIRE(QMetaObject::invokeMethod(menu, "close"));
    REQUIRE(settle([&] { return fx.gone("symbolMenu"); }));
    fx.song.editor.setVibrato(2); // an edit under the closed menu
    QCoreApplication::processEvents();
    REQUIRE(wide); // kept for the next opening
    CHECK_FALSE(wide->property("on").toBool());

    fx.press(Qt::Key_F10, Qt::ShiftModifier);
    REQUIRE(settle([&] { return fx.popup("symbolMenu") != nullptr; }));
    CHECK(wide == chip());
    CHECK(settle([&] { return wide->property("on").toBool(); }));
}
