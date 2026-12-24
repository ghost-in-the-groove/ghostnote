// SPDX-License-Identifier: AGPL-3.0-or-later
// The colours of what is marked over the score (ADR-0491).
#include "score_marks.hpp"
#include "themes.hpp"
#include "track_colours.hpp"
#include "window_state.hpp"
#include <QColor>
#include <QString>
#include <QTemporaryDir>
#include <catch2/catch_test_macros.hpp>

#include <cmath>

using ghostnote::app::colourContrast;
using ghostnote::app::colourDistance;
using ghostnote::app::MarkChoices;
using ghostnote::app::MarkLook;
using ghostnote::app::PageColours;
using ghostnote::app::PageStyle;
using ghostnote::app::ScoreMark;
using ghostnote::app::ScoreMarks;
using ghostnote::app::Themes;
using ghostnote::app::WindowState;

namespace {

MarkLook look(const PageStyle& page, ScoreMark mark, const QString& choices = {}) {
    return ScoreMarks::look(MarkChoices::parse(choices), mark, page.dark, page.colours);
}

QString warning(const PageStyle& page, const QString& choices, const char* mark,
                bool measureShown = true) {
    return ScoreMarks::looks(choices, page.dark, page.colours, measureShown)
        .value(QLatin1StringView(mark))
        .value<MarkLook>()
        .warning;
}

// How far the mark's wash takes the paper.
double step(const PageStyle& page, const MarkLook& mark) {
    const double share = mark.strength / 100.0;
    const auto over = [share](int paper, int colour) {
        return static_cast<int>(paper + (colour - paper) * share + 0.5);
    };
    const QColor& paper = page.colours.paper;
    return colourDistance(paper, QColor(over(paper.red(), mark.colour.red()),
                                        over(paper.green(), mark.colour.green()),
                                        over(paper.blue(), mark.colour.blue())));
}

} // namespace

TEST_CASE("Score marks: what nobody chose follows the page", "[app][marks]") {
    const PageStyle& dark = *Themes::findPage(u"dark");
    const PageStyle& white = *Themes::findPage(u"white");
    CHECK(look(dark, ScoreMark::Measure).colour == dark.colours.ink);
    CHECK(look(dark, ScoreMark::Measure).strength == 9);
    CHECK(look(white, ScoreMark::Measure).strength == 7);
    CHECK(look(dark, ScoreMark::Caret).colour == dark.colours.accent);
    CHECK(look(dark, ScoreMark::Caret).edge == dark.colours.accentInk);
    // One of the swatches is the chosen one: the accent is their violet here.
    CHECK(look(dark, ScoreMark::Caret).id == QStringLiteral("violet"));
    CHECK(look(dark, ScoreMark::Caret).first == QStringLiteral("violet"));
    CHECK(look(*Themes::findPage(u"cream"), ScoreMark::Caret).id == QStringLiteral("accent"));
    CHECK(look(dark, ScoreMark::Caret).strength == 30);
    CHECK(look(white, ScoreMark::Caret).strength == 19);
    CHECK(look(dark, ScoreMark::Selection).colour == QColor(0x4d, 0xb5, 0xff));
    CHECK(look(white, ScoreMark::Selection).colour == QColor(0x00, 0x79, 0xc2));
    CHECK(look(dark, ScoreMark::Playback).colour == QColor(0x58, 0xde, 0xc9));
    // The number of a note that sounds: black on the dark page's teal, white
    // on the white page's.
    CHECK(look(dark, ScoreMark::Playback).text == QColor(0x11, 0x11, 0x16));
    CHECK(look(white, ScoreMark::Playback).text == QColor(0xff, 0xff, 0xff));
    for (const char* mark : {"measure", "caret", "selection", "playback"}) {
        CAPTURE(mark);
        CHECK(warning(dark, {}, mark).isEmpty());
        CHECK(warning(white, {}, mark).isEmpty());
    }
}

TEST_CASE("Score marks: a selection is never taken for a blue caret", "[app][marks]") {
    // The cream page's accent is a pen's blue.
    const PageStyle& cream = *Themes::findPage(u"cream");
    CHECK(look(cream, ScoreMark::Selection).id == QStringLiteral("violet"));
    PageStyle cyan = *Themes::findPage(u"black");
    cyan.colours.accent = cyan.colours.accentInk = QColor(0x00, 0xee, 0xff);
    CHECK(look(cyan, ScoreMark::Selection).id == QStringLiteral("violet"));
    for (const PageStyle& page : Themes::pageStyles()) {
        CAPTURE(page.id.toStdString());
        CHECK(colourDistance(look(page, ScoreMark::Selection).colour,
                             look(page, ScoreMark::Caret).colour) >= 0.09);
        for (const auto mark :
             {ScoreMark::Measure, ScoreMark::Caret, ScoreMark::Selection, ScoreMark::Playback}) {
            CHECK(colourContrast(look(page, mark).edge, page.colours.paper) >= 3.0);
        }
    }
}

TEST_CASE("Score marks: any colour stands out as much until its strength is chosen",
          "[app][marks]") {
    for (const char* id : {"dark", "white"}) {
        const PageStyle& page = *Themes::findPage(QString::fromLatin1(id));
        const QString kind = page.dark ? QStringLiteral("dark") : QStringLiteral("light");
        const double usual = step(page, look(page, ScoreMark::Selection));
        for (const char* colour : {"grey", "violet", "teal", "green", "coral", "#8a4b12"}) {
            CAPTURE(id, colour);
            const MarkLook other =
                look(page, ScoreMark::Selection,
                     kind + QStringLiteral(".selection=") + QLatin1StringView(colour));
            CHECK(std::abs(step(page, other) - usual) < 0.012);
            CHECK_FALSE(other.ownStrength);
        }
    }
    const PageStyle& dark = *Themes::findPage(u"dark");
    const MarkLook own = look(dark, ScoreMark::Selection, QStringLiteral("dark.selection=@55"));
    CHECK(own.strength == 55);
    CHECK(own.ownStrength);
    CHECK(own.colour == look(dark, ScoreMark::Selection).colour);
}

TEST_CASE("Score marks: what the reader chose, kept apart for each kind of page", "[app][marks]") {
    QString kept =
        ScoreMarks::withColour({}, QStringLiteral("caret"), true, QStringLiteral("coral"));
    kept = ScoreMarks::withStrength(kept, QStringLiteral("caret"), true, 40);
    kept =
        ScoreMarks::withColour(kept, QStringLiteral("selection"), false, QStringLiteral("#1d5a96"));
    CHECK(kept == QStringLiteral("dark.caret=coral@40;light.selection=#1d5a96"));
    CHECK(MarkChoices::parse(kept).toString() == kept);
    CHECK(ScoreMarks::chosen(kept, QStringLiteral("caret"), true));
    CHECK_FALSE(ScoreMarks::chosen(kept, QStringLiteral("caret"), false));
    CHECK(ScoreMarks::without(kept, QStringLiteral("caret"), true) ==
          QStringLiteral("light.selection=#1d5a96"));
    // What is not known changes nothing, and what cannot be read is left out.
    CHECK(ScoreMarks::withColour(kept, QStringLiteral("caret"), true, QStringLiteral("puce")) ==
          kept);
    CHECK(ScoreMarks::withColour(kept, QStringLiteral("nothing"), true, QStringLiteral("grey")) ==
          kept);
    CHECK(MarkChoices::parse(QStringLiteral("dark.caret=puce@900;=;.;dark.=grey;x.caret=grey;@;"
                                            "light.playback=teal@nine"))
              .toString() == QStringLiteral("light.playback=teal"));
    // A strength is kept between what shows and what still lets the music through.
    CHECK(ScoreMarks::withStrength({}, QStringLiteral("measure"), false, 500) ==
          QStringLiteral("light.measure=@80"));
}

TEST_CASE("Score marks: two alike and one that hardly shows are told", "[app][marks]") {
    const PageStyle& dark = *Themes::findPage(u"dark");
    CHECK_FALSE(warning(dark, QStringLiteral("dark.selection=violet"), "selection").isEmpty());
    CHECK_FALSE(warning(dark, QStringLiteral("dark.selection=violet"), "caret").isEmpty());
    CHECK_FALSE(warning(dark, QStringLiteral("dark.playback=#33323e"), "playback").isEmpty());
    // The measure has no wash where the rest is dimmed: nothing to be taken for.
    const QString grey = QStringLiteral("dark.selection=grey");
    CHECK_FALSE(warning(dark, grey, "selection").isEmpty());
    CHECK(warning(dark, grey, "selection", false).isEmpty());
}

TEST_CASE("Score marks: the swatches of a page", "[app][marks]") {
    const PageStyle& white = *Themes::findPage(u"white");
    const PageStyle& cream = *Themes::findPage(u"cream");
    CHECK(ScoreMarks::swatches(false, white.colours).size() == 7);
    // The theme's accent as well, where it is not the violet.
    const QVariantList warm = ScoreMarks::swatches(false, cream.colours);
    REQUIRE(warm.size() == 8);
    CHECK(warm.front().toMap().value(QStringLiteral("id")).toString() == QStringLiteral("accent"));
}

TEST_CASE("Score marks: the window keeps them", "[app][marks][window]") {
    const QTemporaryDir dir;
    const QString file = dir.filePath(QStringLiteral("settings.ini"));
    WindowState state;
    state.setSettingsFile(file);
    state.setRemember(true);
    CHECK(state.caretLook() == QStringLiteral("soft"));
    state.setCaretLook(QStringLiteral("glow"));
    CHECK(state.caretLook() == QStringLiteral("soft"));
    state.setCaretLook(QStringLiteral("dim"));
    REQUIRE(state.setProperty("scoreMarks", QStringLiteral("dark.caret=coral@40")));
    state.save();
    WindowState next;
    next.setSettingsFile(file);
    next.setRemember(true);
    CHECK(next.caretLook() == QStringLiteral("dim"));
    CHECK(next.property("scoreMarks").toString() == QStringLiteral("dark.caret=coral@40"));
}
