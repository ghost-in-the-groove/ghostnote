// SPDX-License-Identifier: AGPL-3.0-or-later
// The side panel's state over an open score: the note it is on, what that has,
// and the edits its buttons make.
#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/entry.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/notation/display_list.hpp>
#include <ghostnote/notation/tried_marks.hpp>

#include "panel_sample.hpp"
#include "songs_to_edit.hpp"
#include "symbol_catalogue.hpp"
#include "symbol_panel.hpp"
#include <QChar>
#include <QCoreApplication>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTranslator>
#include <QVariantList>
#include <QVariantMap>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/generators/catch_generators_range.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>
#include <string_view>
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
    // What the command palette lists as `id`, empty when it does not.
    [[nodiscard]] QVariantMap command(const char* id) const {
        const QVariantList all = panel.commands();
        const auto found = std::ranges::find_if(all, [id](const QVariant& each) {
            return each.toMap().value(QStringLiteral("id")).toString() == QString::fromUtf8(id);
        });
        return found == all.end() ? QVariantMap{} : found->toMap();
    }
    [[nodiscard]] bool isOn(const char* id) const {
        return command(id).value(QStringLiteral("on")).toBool();
    }
    [[nodiscard]] QString refusalOf(const char* id) const {
        return command(id).value(QStringLiteral("refusal")).toString();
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

TEST_CASE("symbol panel: the notes a bend goes to are named in the key") {
    Panel test;
    REQUIRE(test.panel.pitchAt(0) == test.panel.note());
    CHECK(test.panel.pitchAt(1).contains(QChar(0x266F)));

    test.song.score.setKeySignature(-2, false);
    REQUIRE(test.song.laidOut());
    CHECK(test.panel.pitchAt(0) == test.panel.note());
    CHECK(test.panel.pitchAt(1).contains(QChar(0x266D)));
    CHECK(test.panel.pitchAt(200).isEmpty());
}

TEST_CASE("symbol panel: a move of the caret is looked at once") {
    Panel test;
    int read = 0;
    int told = 0;
    QObject::connect(&test.panel, &SymbolPanel::refreshed, [&read] { ++read; });
    QObject::connect(&test.song.editor, &CaretEditor::caretChanged, [&told] { ++told; });
    test.song.score.moveCaret(ScoreDocument::CaretMove::StringUp);
    CHECK(read == 1);
    CHECK(told == 1);
    // Choosing measures moves nothing, and is told as well.
    test.song.score.selectAll();
    CHECK(read == 2);
    CHECK(told == 2);
    test.song.score.clearSelection();
    CHECK(read == 3);
    CHECK(told == 3);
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

    // One of them has it: it is not lit, and the rest take it before any loses it.
    score.setRollSelection({{.beat = 0}, {.beat = 1}});
    CHECK(mute.form().isEmpty());
    test.panel.apply(QStringLiteral("palm-mute"), QStringLiteral("on"));
    CHECK(muted() == QStringLiteral("xx-"));
    score.clearRollSelection();

    // Measures selected are the notes in them, and stay selected.
    score.selectAll();
    test.panel.apply(QStringLiteral("palm-mute"), QStringLiteral("on"));
    CHECK(muted() == QStringLiteral("xxx"));
    CHECK(mute.form() == QStringLiteral("on"));
    test.panel.apply(QStringLiteral("palm-mute"), QStringLiteral("on"));
    CHECK(muted() == QStringLiteral("---"));
    CHECK(score.hasSelection());
}

TEST_CASE("symbol panel: a palm mute has part of the palm, or opens over the notes chosen") {
    Panel test;
    ScoreDocument& score = test.song.score;
    for (const int fret : {7, 8}) {
        score.moveCaret(ScoreDocument::CaretMove::NextBeat);
        score.typeDigit(fret);
    }
    score.caretToMeasure(0);
    REQUIRE(test.song.laidOut());
    const QString palm = QStringLiteral("palm-mute");
    const auto palms = [&score] {
        std::vector<int> all;
        for (const ghostnote::core::Beat& beat :
             score.editedSong()->track(0).staff(0).measure(0).voices[0].beats) {
            for (const ghostnote::core::Note& note : beat.notes) {
                all.push_back(note.effects.palmMute.percent);
            }
        }
        return all;
    };
    test.panel.apply(palm, QStringLiteral("50"));
    CHECK(palms() == std::vector{50, 0, 0});
    CHECK(test.at("palm-mute").form() == QStringLiteral("50"));

    // One note has nothing to open over.
    QStringList refused;
    QObject::connect(&score, &ScoreDocument::editFailed,
                     [&refused](const QString& text) { refused += text; });
    test.panel.apply(palm, QStringLiteral("opening"));
    CHECK(refused.size() == 1);
    CHECK(palms() == std::vector{50, 0, 0});

    score.setRollSelection({{.beat = 0}, {.beat = 1}, {.beat = 2}});
    test.panel.apply(palm, QStringLiteral("opening"));
    CHECK(palms() == std::vector{100, 50, 0});
    test.panel.apply(palm, QStringLiteral("closing"));
    CHECK(palms() == std::vector{0, 50, 100});
    score.undo();
    score.undo();
    CHECK(palms() == std::vector{50, 0, 0});
}

TEST_CASE("symbol panel: with notes chosen it refuses only what none of them can have") {
    Panel test;
    ScoreDocument& score = test.song.score;
    score.moveCaret(ScoreDocument::CaretMove::NextBeat);
    score.typeDigit(7);
    score.caretToMeasure(0);
    REQUIRE(test.song.laidOut());
    // Nothing comes before the first note of the song.
    PanelSymbolState& legato = test.at("legato");
    REQUIRE(legato.symbol() == Symbol::Legato);
    const QString form = legato.shown();
    const QString why = legato.refusal();
    CHECK_FALSE(why.isEmpty());
    CHECK(test.panel.refusal(QStringLiteral("legato"), form) == why);

    score.setRollSelection({{.beat = 0}, {.beat = 1}});
    CHECK(legato.refusal().isEmpty());
    CHECK(test.panel.refusal(QStringLiteral("legato"), legato.shown()).isEmpty());
    test.panel.apply(QStringLiteral("legato"), legato.shown());
    const auto& beats = score.editedSong()->track(0).staff(0).measure(0).voices[0].beats;
    CHECK_FALSE(beats[0].notes[0].effects.legatoFromPrevious);
    CHECK(beats[1].notes[0].effects.legatoFromPrevious);
    score.undo();

    score.setRollSelection({{.beat = 0}});
    CHECK(legato.refusal() == why);
}

TEST_CASE("symbol panel: a mark of the beats goes on every beat with a note chosen") {
    Panel test;
    ScoreDocument& score = test.song.score;
    SymbolPanel& panel = test.panel;
    for (const int fret : {6, 6}) {
        score.moveCaret(ScoreDocument::CaretMove::NextBeat);
        score.typeDigit(fret);
    }
    score.caretToMeasure(0);
    REQUIRE(test.song.laidOut());
    QStringList said;
    QStringList refused;
    QObject::connect(&panel, &SymbolPanel::said, [&said](const QString& text) { said += text; });
    QObject::connect(&score, &ScoreDocument::editFailed,
                     [&refused](const QString& text) { refused += text; });
    const auto marks = [&score](const auto& has) {
        QString all;
        for (const ghostnote::core::Beat& beat :
             score.editedSong()->track(0).staff(0).measure(0).voices[0].beats) {
            all += has(beat.effects) ? u'x' : u'-';
        }
        return all;
    };
    using ghostnote::core::BeatEffects;
    const auto stroke = [](const BeatEffects& beat) {
        return beat.pickStroke != ghostnote::core::PickStroke::None;
    };
    const auto wedge = [](const BeatEffects& beat) {
        return beat.hairpin != ghostnote::core::Hairpin::None;
    };
    const auto slur = [](const BeatEffects& beat) {
        return beat.slur;
    };
    const auto click = [&panel](const char* id) {
        panel.apply(QString::fromUtf8(id), panel.symbol(QString::fromUtf8(id))->shown());
    };

    // The first has it alone: the others take it before any loses it.
    click("pick-stroke");
    REQUIRE(marks(stroke) == QStringLiteral("x--"));
    score.setRollSelection({{.beat = 0}, {.beat = 1}, {.beat = 2}});
    said.clear();
    click("pick-stroke");
    CHECK(marks(stroke) == QStringLiteral("xxx"));
    CHECK(said.size() == 1);
    click("pick-stroke");
    CHECK(marks(stroke) == QStringLiteral("---"));
    score.undo();
    score.undo();
    CHECK(marks(stroke) == QStringLiteral("x--"));
    score.setRollSelection({{.beat = 0}, {.beat = 1}, {.beat = 2}});

    click("crescendo");
    CHECK(marks(wedge) == QStringLiteral("xxx"));
    // Every form of it, from the button that takes it off.
    panel.remove(QStringLiteral("crescendo"));
    CHECK(marks(wedge) == QStringLiteral("---"));
    // Nothing follows the last note: a slur ends on it, and says no more.
    click("slur");
    CHECK(marks(slur) == QStringLiteral("xx-"));
    CHECK(refused.isEmpty());

    // Fret 6 has no natural harmonic: left out, and told when no note takes it.
    said.clear();
    panel.apply(QStringLiteral("harmonic"), QStringLiteral("natural"));
    CHECK(said.size() == 1);
    CHECK(refused.isEmpty());
    score.setRollSelection({{.beat = 1}, {.beat = 2}});
    said.clear();
    panel.apply(QStringLiteral("harmonic"), QStringLiteral("natural"));
    CHECK(said.isEmpty());
    CHECK(refused.size() == 1);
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
    CHECK(SymbolPanel::players().contains(test.panel.player()));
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

TEST_CASE("symbol panel: with notes chosen, each that would take a symbol shows it first") {
    Panel test;
    ScoreDocument& score = test.song.score;
    test.panel.apply(QStringLiteral("palm-mute"), QStringLiteral("on"));
    for (const int fret : {7, 8}) {
        score.moveCaret(ScoreDocument::CaretMove::NextBeat);
        score.typeDigit(fret);
    }
    score.caretToMeasure(2);
    score.typeDigit(9);
    score.caretToMeasure(0);
    // The caret is on the note that has it already.
    score.setRollSelection({{.beat = 0}, {.beat = 1}, {.measure = 2}});
    REQUIRE(test.song.laidOut());

    test.panel.tryOut(QStringLiteral("palm-mute"), QStringLiteral("on"));
    REQUIRE(test.song.laidOut());
    CHECK(score.tryingOut());
    const auto marked = [&score](std::size_t measure) {
        for (int p = 0; p < score.pageCount(); ++p) {
            const auto page = score.page(p);
            const auto tried = [measure](const auto& item) {
                return item.voice == ghostnote::notation::kTriedVoice && item.measure == measure;
            };
            if (std::ranges::any_of(page->texts, tried) ||
                std::ranges::any_of(page->lines, tried)) {
                return true;
            }
        }
        return false;
    };
    CHECK(marked(0));
    CHECK(marked(2));
}

TEST_CASE("symbol panel: what a guitar cannot play is said, not passed over") {
    Panel test;
    ScoreDocument& score = test.song.score;
    score.moveCaret(ScoreDocument::CaretMove::StringDown);
    score.typeDigit(7);
    REQUIRE(test.song.laidOut());
    QStringList refused;
    QObject::connect(&score, &ScoreDocument::editFailed,
                     [&refused](const QString& text) { refused += text; });
    const ghostnote::core::Song before = *score.song();
    for (const auto& [id, form] : {std::pair{"pizzicato", "pizzicato"},
                                   std::pair{"pizzicato", "arco"}, std::pair{"tremolo", "buzz"}}) {
        CAPTURE(id, form);
        refused.clear();
        test.panel.apply(QString::fromUtf8(id), QString::fromUtf8(form));
        CHECK(refused.size() == 1);
        CHECK(*score.song() == before);
    }
}

TEST_CASE("symbol panel: its commands are the forms and the amounts of the catalogue") {
    constexpr std::array kPresets{"electric-guitar", "electric-bass", "piano",   "violin",
                                  "flute",           "voice",         "drum-kit"};
    const std::size_t at = GENERATE(range(std::size_t{0}, std::size_t{7}));
    const auto player = static_cast<SymbolPlayer>(at);
    INFO(kPresets[at]);
    Panel test;
    test.song.score.newSong(QString::fromUtf8(kPresets[at]));
    REQUIRE(test.song.laidOut());

    // Less what the menus open a dialog for.
    const auto listed = [](Symbol symbol) {
        constexpr std::array kDialogs{Symbol::Text, Symbol::Lyrics, Symbol::Chord, Symbol::Measure,
                                      Symbol::Section};
        return std::ranges::find(kDialogs, symbol) == kDialogs.end();
    };
    QStringList expected;
    const auto expect = [&](Symbol symbol) {
        const SymbolEntry entry = symbolEntry(symbol, player);
        const QString id = QString::fromUtf8(entry.id) + u'.';
        for (const SymbolForm& form : entry.forms) {
            if (std::string_view(form.id) != "custom") {
                expected.append(id + QString::fromUtf8(form.id));
            }
        }
        for (const int amount : entry.amounts) {
            expected.append(id + QString::number(amount));
        }
    };
    for (const SymbolGroup& group : symbolSet(player).groups) {
        for (const Symbol symbol : group.symbols) {
            if (listed(symbol)) {
                expect(symbol);
            }
        }
    }
    for (const Symbol symbol : symbolSet(player).rare) {
        expect(symbol);
    }
    const qsizetype offered = expected.size();
    for (std::size_t i = 0; i < kSymbolCount; ++i) {
        const auto symbol = static_cast<Symbol>(i);
        if (listed(symbol) && !hasSymbol(player, symbol)) {
            expected.append(QString::fromUtf8(symbolEntry(symbol, player).id));
        }
    }

    const QVariantList all = test.panel.commands();
    QStringList ids;
    QStringList names;
    for (const QVariant& each : all) {
        const QVariantMap command = each.toMap();
        const QString name = command.value(QStringLiteral("name")).toString();
        INFO(name.toStdString());
        CHECK_FALSE(name.isEmpty());
        CHECK_FALSE(names.contains(name));
        // One of another player's says whose it is.
        if (ids.size() >= offered) {
            CHECK(command.value(QStringLiteral("refusal"))
                      .toString()
                      .startsWith(QStringLiteral("It is for: ")));
        } else {
            CHECK_FALSE(command.value(QStringLiteral("group")).toString().isEmpty());
        }
        names.append(name);
        ids.append(command.value(QStringLiteral("id")).toString());
    }
    CHECK(ids == expected);
}

TEST_CASE("symbol panel: a command says its key, whether it is on and why it cannot be") {
    Panel test;
    const auto keys = [&test](const char* id) {
        return test.command(id).value(QStringLiteral("keys")).toString();
    };
    CHECK(keys("palm-mute.on") == QStringLiteral("P"));
    CHECK(keys("slide.shift") == QStringLiteral("S"));
    CHECK(keys("slide.legato").isEmpty());

    // One note, the first of the song.
    CHECK_FALSE(test.refusalOf("strum.down").isEmpty());
    CHECK_FALSE(test.refusalOf("tie.on").isEmpty());
    CHECK(test.refusalOf("harmonic.natural").isEmpty());
    CHECK_FALSE(test.isOn("palm-mute.on"));
    test.panel.apply(QStringLiteral("palm-mute"), QStringLiteral("on"));
    CHECK(test.isOn("palm-mute.on"));
    CHECK(test.refusalOf("palm-mute.on").isEmpty());

    // What the measure has, too.
    CHECK_FALSE(test.isOn("repeat-start.on"));
    test.panel.apply(QStringLiteral("repeat-start"), QStringLiteral("on"));
    CHECK(test.isOn("repeat-start.on"));

    // A mark a file brought to a player who does not have it can be taken off.
    CHECK(test.command("pedal.down").isEmpty());
    test.panel.apply(QStringLiteral("pedal"), QStringLiteral("down"));
    CHECK(test.isOn("pedal.down"));
    CHECK(test.refusalOf("pedal.down").isEmpty());
}

TEST_CASE("symbol panel: a command is on when every note chosen has it") {
    Panel test;
    ScoreDocument& score = test.song.score;
    SymbolPanel& panel = test.panel;
    panel.apply(QStringLiteral("palm-mute"), QStringLiteral("on"));
    panel.apply(QStringLiteral("bend"), QStringLiteral("bend"), 100);
    score.moveCaret(ScoreDocument::CaretMove::NextBeat);
    score.typeDigit(6);
    panel.apply(QStringLiteral("bend"), QStringLiteral("release"), 300);
    CHECK_FALSE(test.refusalOf("harmonic.natural").isEmpty()); // none at fret 6
    CHECK(test.isOn("bend.release"));
    CHECK(test.isOn("bend.300"));

    score.setRollSelection({{.beat = 0}, {.beat = 1}});
    CHECK(test.refusalOf("harmonic.natural").isEmpty()); // the other takes it
    CHECK_FALSE(test.isOn("palm-mute.on"));
    CHECK_FALSE(test.isOn("bend.bend"));
    CHECK_FALSE(test.isOn("bend.release"));
    CHECK_FALSE(test.isOn("bend.300"));
    panel.apply(QStringLiteral("palm-mute"), QStringLiteral("on"));
    CHECK(test.isOn("palm-mute.on"));

    // An amount alone goes on the bend each one has.
    panel.apply(QStringLiteral("bend"), QString(), 200, true);
    const auto bendOf = [&score](std::size_t beat) {
        return ghostnote::core::bendAtCaret(*score.editedSong(), {.beat = beat});
    };
    CHECK(ghostnote::core::bendForm(bendOf(0)) == ghostnote::core::BendForm::Bend);
    CHECK(ghostnote::core::bendForm(bendOf(1)) == ghostnote::core::BendForm::BendRelease);
    CHECK(bendOf(0).maxCents() == 200);
    CHECK(bendOf(1).maxCents() == 200);
}

TEST_CASE("symbol panel: a bend and a dive go as far as the last one did") {
    Panel test;
    SymbolPanel& panel = test.panel;
    const auto apply = [&panel](const char* id, const char* form, int amount = 0) {
        panel.apply(QString::fromUtf8(id), QString::fromUtf8(form), amount, amount > 0);
    };
    const auto is = [&test](const char* id, const char* form, int amount) {
        const PanelSymbolState& symbol = test.at(id);
        return symbol.form() == QString::fromUtf8(form) && symbol.amount() == amount;
    };

    apply("bend", "bend");
    CHECK(is("bend", "bend", 200)); // a full step until another is chosen
    apply("bend", "bend");
    CHECK(test.at("bend").form().isEmpty());
    // An amount with no bend makes one, and is the next one's.
    apply("bend", "", 300);
    CHECK(is("bend", "bend", 300));
    const QString undo = test.song.score.undoName();
    apply("bend", "", 300);
    CHECK(is("bend", "bend", 300)); // again it stays
    CHECK(test.song.score.undoName() == undo);
    panel.remove(QStringLiteral("bend"));
    apply("bend", "release");
    CHECK(is("bend", "release", 300));
    // With a bend, a form keeps its amount and an amount keeps its form.
    apply("bend", "", 100);
    CHECK(is("bend", "release", 100));
    apply("bend", "prebend");
    CHECK(is("bend", "prebend", 100));

    apply("whammy", "", 400);
    CHECK(is("whammy", "dive", 400));
    apply("whammy", "dive");
    CHECK(test.at("whammy").form().isEmpty());
    apply("whammy", "dip");
    CHECK(is("whammy", "dip", 400));

    // Only what goes some way has an amount.
    apply("palm-mute", "", 100);
    CHECK(test.at("palm-mute").form().isEmpty());
}

TEST_CASE("symbol panel: a command in Spanish is found by its English words and its letters") {
    QTranslator spanish;
    REQUIRE(spanish.load(QStringLiteral(GHOSTNOTE_APP_SPANISH_QM)));
    REQUIRE(QCoreApplication::installTranslator(&spanish));
    const Panel test;
    const auto wordsOf = [&test](const char* id) {
        return test.command(id).value(QStringLiteral("words")).toString();
    };
    CHECK(test.command("dead-note.on").value(QStringLiteral("name")).toString() !=
          QStringLiteral("Dead note"));
    CHECK(wordsOf("dead-note.on").contains(QStringLiteral("Dead note")));
    CHECK(wordsOf("palm-mute.on").contains(QStringLiteral("P.M.")));
    CHECK(wordsOf("bend.100").contains(QStringLiteral("1/2")));
}
