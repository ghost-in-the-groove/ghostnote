// SPDX-License-Identifier: AGPL-3.0-or-later
// The side panel's state over an open score: the note it is on, what that has,
// and the edits its buttons make.
#include <ghostnote/core/song.hpp>
#include <ghostnote/notation/display_list.hpp>
#include <ghostnote/notation/tried_marks.hpp>

#include "panel_sample.hpp"
#include "songs_to_edit.hpp"
#include "symbol_panel.hpp"
#include <QObject>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <optional>
#include <utility>

using namespace ghostnote::app;
using ghostnote::app::testing::SongToEdit;

namespace {

struct Panel {
    SongToEdit song{"new"};
    SymbolPanel panel;

    Panel() {
        panel.setDocument(&song.score);
        panel.setEditor(&song.editor);
        song.score.typeDigit(5);
        REQUIRE(song.laidOut());
    }
    PanelSymbolState& at(const char* id) {
        PanelSymbolState* symbol = panel.symbol(QString::fromUtf8(id));
        REQUIRE(symbol != nullptr);
        return *symbol;
    }
};

} // namespace

TEST_CASE("symbol panel: the note, what it has and the edits follow the caret") {
    Panel test;
    SymbolPanel& panel = test.panel;
    CHECK(panel.player() == QStringLiteral("guitar"));
    CHECK(panel.hasCaret());
    CHECK_FALSE(panel.note().isEmpty());
    CHECK(panel.place().contains(QStringLiteral("5")));

    int said = 0;
    QObject::connect(&panel, &SymbolPanel::said, [&said] { ++said; });
    PanelSymbolState& bend = test.at("bend");
    CHECK(bend.form().isEmpty());
    panel.apply(QStringLiteral("bend"), QStringLiteral("bend"), 300);
    REQUIRE(test.song.laidOut());
    CHECK(bend.form() == QStringLiteral("bend"));
    CHECK(bend.amount() == 300);
    CHECK(bend.title().endsWith(QStringLiteral("1½")));
    CHECK(said == 1);
    CHECK(panel.present().contains(QVariant::fromValue(&bend)));
    CHECK_FALSE(panel.presentGroups().isEmpty());

    // The amount again leaves it; the same form asked for from its card takes
    // it off.
    panel.apply(QStringLiteral("bend"), QStringLiteral("bend"), 300, true);
    CHECK(bend.form() == QStringLiteral("bend"));
    panel.apply(QStringLiteral("bend"), QStringLiteral("bend"));
    REQUIRE(test.song.laidOut());
    CHECK(bend.form().isEmpty());

    // One step back each.
    test.song.score.undo();
    REQUIRE(test.song.laidOut());
    CHECK(bend.form() == QStringLiteral("bend"));
    CHECK(bend.amount() == 300);
}

TEST_CASE("symbol panel: with notes chosen it is about them, not the caret") {
    Panel test;
    ScoreDocument& score = test.song.score;
    test.panel.apply(QStringLiteral("palm-mute"), QStringLiteral("on"));
    for (const int fret : {7, 8}) {
        score.moveCaret(ScoreDocument::CaretMove::NextBeat);
        score.typeDigit(fret);
    }
    score.caretToMeasure(0);
    REQUIRE(test.song.laidOut());
    PanelSymbolState& mute = test.at("palm-mute");
    CHECK(mute.form() == QStringLiteral("on"));
    const auto muted = [&score] {
        QString all;
        for (const ghostnote::core::Beat& beat :
             score.editedSong()->track(0).staff(0).measure(0).voices[0].beats) {
            for (const ghostnote::core::Note& note : beat.notes) {
                all += note.effects.palmMute ? u'x' : u'-';
            }
        }
        return all;
    };
    REQUIRE(muted() == QStringLiteral("x--"));

    // The two not muted, with the caret left on the one that is.
    score.setRollSelection({{.beat = 1}, {.beat = 2}});
    CHECK(mute.form().isEmpty());
    CHECK(test.panel.place().contains(QStringLiteral("7")));
    test.panel.apply(QStringLiteral("palm-mute"), QStringLiteral("on"));
    CHECK(muted() == QStringLiteral("xxx"));
    CHECK(mute.form() == QStringLiteral("on"));
    test.panel.apply(QStringLiteral("palm-mute"), QStringLiteral("on"));
    CHECK(muted() == QStringLiteral("x--"));

    // One of them has it: the rest take it before any loses it.
    score.setRollSelection({{.beat = 0}, {.beat = 1}});
    test.panel.apply(QStringLiteral("palm-mute"), QStringLiteral("on"));
    CHECK(muted() == QStringLiteral("xx-"));
    score.clearRollSelection();
}

TEST_CASE("symbol panel: what a click replaces is one undo step") {
    Panel test;
    test.song.score.typeDigit(7);
    test.panel.apply(QStringLiteral("vibrato"), QStringLiteral("wide"));
    REQUIRE(test.song.laidOut());
    CHECK(test.at("vibrato").form() == QStringLiteral("wide"));
    CHECK(test.panel.replaced(QStringLiteral("vibrato"), QStringLiteral("slight")).size() > 0);
    test.panel.apply(QStringLiteral("vibrato"), QStringLiteral("slight"));
    REQUIRE(test.song.laidOut());
    CHECK(test.at("vibrato").form() == QStringLiteral("slight"));
    test.song.score.undo();
    REQUIRE(test.song.laidOut());
    CHECK(test.at("vibrato").form() == QStringLiteral("wide"));
}

TEST_CASE("symbol panel: the instrument decides what is offered") {
    Panel test;
    int changed = 0;
    QObject::connect(&test.panel, &SymbolPanel::playerChanged, [&changed] { ++changed; });
    test.song.score.newSong(QStringLiteral("drum-kit"));
    REQUIRE(test.song.laidOut());
    CHECK(changed == 1);
    CHECK(test.panel.player() == QStringLiteral("drums"));
    for (const QVariant& group : test.panel.groups()) {
        for (const QVariant& symbol : group.toMap().value(QStringLiteral("symbols")).toList()) {
            CHECK(symbol.value<PanelSymbolState*>()->id() != QStringLiteral("bend"));
        }
    }
    CHECK_FALSE(test.panel.foreign(QStringLiteral("bend")).isEmpty());
}

TEST_CASE("symbol panel: pinned symbols come first and the view is one of three") {
    Panel test;
    test.panel.togglePinned(QStringLiteral("trill"));
    REQUIRE_FALSE(test.panel.quick().isEmpty());
    CHECK(test.panel.quick().front().value<PanelSymbolState*>()->id() == QStringLiteral("trill"));
    test.panel.togglePinned(QStringLiteral("trill"));
    CHECK(test.panel.pinned().isEmpty());
    test.panel.setView(QStringLiteral("all"));
    CHECK(test.panel.view() == QStringLiteral("all"));
    test.panel.setView(QStringLiteral("nothing"));
    CHECK(test.panel.view() == QStringLiteral("all"));
}

TEST_CASE("symbol panel: every form with a sample has a picture with its sign on it") {
    REQUIRE(ScoreDocument::musicFont() != nullptr);
    for (const SymbolPlayer player :
         {SymbolPlayer::Guitar, SymbolPlayer::Bass, SymbolPlayer::Keys, SymbolPlayer::Drums}) {
        for (const SymbolGroup& group : symbolSet(player).groups) {
            for (const Symbol symbol : group.symbols) {
                const SymbolEntry entry = symbolEntry(symbol, player);
                if (!hasSample(symbol)) {
                    continue;
                }
                for (const SymbolForm& form : entry.forms) {
                    INFO(entry.id << " " << form.id);
                    const PanelSample sample = panelSample(symbol, form.id, entry.amount, player,
                                                           *ScoreDocument::musicFont());
                    CHECK(sample.width > 0);
                    CHECK(sample.height > 0);
                    const auto& marks = sample.marks;
                    CHECK(marks.glyphs.size() + marks.lines.size() + marks.beams.size() +
                              marks.texts.size() + marks.curves.size() + marks.polygons.size() >
                          0);
                }
            }
        }
    }
}

TEST_CASE("symbol panel: a symbol is heard on notes of its own, or on the caret's") {
    using namespace ghostnote;
    // Its drawing's notes, with the track's own sound.
    const core::Instrument steel{
        .name = "Steel", .kind = core::InstrumentKind::Fretted, .midiProgram = 27};
    const Phrase bend = panelPhrase(Symbol::Bend, "bend", 100, SymbolPlayer::Guitar, steel);
    REQUIRE(bend.song);
    CHECK(bend.song->track(0).instrument().midiProgram == 27);
    CHECK(bend.from < bend.to);
    CHECK_FALSE(bend.counted);
    const auto& drawn = bend.song->track(0).staff(0).measure(1).voices[0].beats;
    REQUIRE_FALSE(drawn.empty());
    CHECK_FALSE(drawn.front().notes.front().effects.bend.isEmpty());

    // A bass plays its own two octaves lower.
    const auto keyOf = [](const Phrase& phrase) {
        return phrase.song->track(0)
            .staff(0)
            .measure(1)
            .voices[0]
            .beats[0]
            .notes[0]
            .pitch.midiNumber();
    };
    CHECK(keyOf(panelPhrase(Symbol::Bend, "bend", 100, SymbolPlayer::Bass, steel)) ==
          keyOf(bend) - 24);

    // The caret's beat alone, from the click before it when it is counted.
    Panel test;
    const core::Song& song = *test.song.score.editedSong();
    const core::Caret caret = test.song.score.caret();
    const std::optional<Phrase> beat = beatPhrase(song, caret, false);
    REQUIRE(beat.has_value());
    CHECK(keyOf(*beat) ==
          song.track(0).staff(0).measure(0).voices[0].beats[0].notes[0].pitch.midiNumber());
    const std::optional<Phrase> counted = beatPhrase(song, caret, true);
    REQUIRE(counted.has_value());
    CHECK(counted->counted);
    CHECK(counted->from < beat->from);

    // Nothing to hear without something that plays.
    CHECK_FALSE(test.panel.canHear(QStringLiteral("bend")));
}

namespace {

// How many marks the pages show only tried, and in how many pages.
int triedMarks(const ScoreDocument& score) {
    int count = 0;
    for (int p = 0; p < score.pageCount(); ++p) {
        const auto page = score.page(p);
        const auto tried = [](const auto& item) {
            return item.voice == ghostnote::notation::kTriedVoice;
        };
        count += static_cast<int>(
            std::ranges::count_if(page->glyphs, tried) + std::ranges::count_if(page->texts, tried) +
            std::ranges::count_if(page->lines, tried) + std::ranges::count_if(page->curves, tried) +
            std::ranges::count_if(page->polygons, tried));
    }
    return count;
}

} // namespace

TEST_CASE("symbol panel: a symbol shows on the score before it is put on, and leaves no trace") {
    Panel test;
    ScoreDocument& score = test.song.score;
    SymbolPanel& panel = test.panel;
    const ghostnote::core::Song edited = *score.song();
    const auto page = *score.page(0);
    const QString undo = score.undoName();

    panel.tryOut(QStringLiteral("vibrato"), QStringLiteral("wide"));
    REQUIRE(test.song.laidOut());
    CHECK(score.tryingOut());
    CHECK(triedMarks(score) > 0);
    CHECK(score.caretHandles().empty()); // nothing to take hold of yet
    CHECK(*score.song() == edited);
    CHECK(score.undoName() == undo);
    CHECK(test.at("vibrato").form().isEmpty());

    // Another in its place, and none of the first left.
    panel.tryOut(QStringLiteral("staccato"), test.at("staccato").shown());
    REQUIRE(test.song.laidOut());
    const auto shown = score.page(0);
    CHECK(triedMarks(score) > 0);
    CHECK(std::ranges::none_of(shown->glyphs, [](const auto& item) {
        return item.role == ghostnote::notation::Role::Vibrato;
    }));

    panel.endTryOut();
    REQUIRE(test.song.laidOut());
    CHECK_FALSE(score.tryingOut());
    CHECK(*score.page(0) == page);
    CHECK(*score.song() == edited);
    CHECK(score.undoName() == undo);
}

TEST_CASE("symbol panel: what is shown before it is put on goes with an edit or the caret") {
    Panel test;
    ScoreDocument& score = test.song.score;
    SymbolPanel& panel = test.panel;

    // A click puts on what was shown: the song's now.
    panel.tryOut(QStringLiteral("vibrato"), QStringLiteral("wide"));
    REQUIRE(test.song.laidOut());
    panel.apply(QStringLiteral("vibrato"), QStringLiteral("wide"));
    REQUIRE(test.song.laidOut());
    CHECK_FALSE(score.tryingOut());
    CHECK(triedMarks(score) == 0);
    CHECK(test.at("vibrato").form() == QStringLiteral("wide"));

    // Nothing for what is on, cannot go there, opens something or breaks lines.
    for (const auto& [id, form] : {std::pair{"vibrato", "wide"}, std::pair{"nothing", ""},
                                   std::pair{"section", ""}, std::pair{"system-break", "break"}}) {
        CAPTURE(id);
        panel.tryOut(QString::fromUtf8(id), QString::fromUtf8(form));
        CHECK_FALSE(score.tryingOut());
    }

    // Moving the caret ends it.
    panel.tryOut(QStringLiteral("vibrato"), QStringLiteral("slight"));
    REQUIRE(test.song.laidOut());
    REQUIRE(score.tryingOut());
    score.moveCaret(ScoreDocument::CaretMove::StringDown);
    REQUIRE(test.song.laidOut());
    CHECK_FALSE(score.tryingOut());
    CHECK(triedMarks(score) == 0);

    // Not another panel over the same score, as the command palette's.
    score.moveCaret(ScoreDocument::CaretMove::StringUp);
    SymbolPanel other;
    other.setDocument(&score);
    panel.tryOut(QStringLiteral("vibrato"), QStringLiteral("slight"));
    REQUIRE(test.song.laidOut());
    CHECK(score.tryingOut());
    CHECK(triedMarks(score) > 0);
}
