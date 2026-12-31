// SPDX-License-Identifier: AGPL-3.0-or-later
// Editing through the document as the keys and menus of the app do it
// (ADR-0021, ADR-0027, ADR-0032): where the caret goes, what the input
// duration follows, what a selection covers and what copy, paste and undo do
// to them.
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/duration.hpp>
#include <ghostnote/core/entry.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/measure.hpp>
#include <ghostnote/core/piano_roll.hpp>
#include <ghostnote/core/pitch.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tuning.hpp>
#include <ghostnote/io/native_format.hpp>
#include <ghostnote/notation/caret.hpp>
#include <ghostnote/notation/display_list.hpp>

#include "caret_editor.hpp"
#include "document_set.hpp"
#include "page_bands.hpp"
#include "score_document.hpp"
#include "settle.hpp"
#include "songs_to_edit.hpp"
#include "symbols_on.hpp"
#include "track_draft.hpp"
#include "track_numbers.hpp"
#include <QCoreApplication>
#include <QList>
#include <QObject>
#include <QRectF>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/generators/catch_generators_range.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace {

// Plays one note of the first track's first voice as `timing` says.
void timeNote(ghostnote::app::ScoreDocument& score, ghostnote::core::RollNoteRef note,
              ghostnote::core::NoteTiming timing) {
    const std::pair update{note, timing};
    score.applyRollTimings({&update, 1}, QStringLiteral("Change note timing"));
}

using ghostnote::app::CaretEditor;
using ghostnote::app::ScoreDocument;
using ghostnote::app::TrackDraft;
using ghostnote::app::testing::kSongsToEdit;
using ghostnote::app::testing::putSymbol;
using ghostnote::app::testing::settle;
using ghostnote::app::testing::SongToEdit;
using ghostnote::core::Beat;
using ghostnote::core::Caret;
using ghostnote::core::NoteValue;
using ghostnote::core::Pitch;
using ghostnote::core::SpellingPreference;
using ghostnote::core::Tuning;
using Move = ScoreDocument::CaretMove;

// A new song of eight empty measures on `preset`, the caret on its first beat.
struct Editing {
    ScoreDocument score;
    CaretEditor editor; // what is at the caret
    QStringList failures;
    QStringList notices;

    explicit Editing(const char* preset = "electric-guitar") {
        editor.setDocument(&score);
        score.newSong(QString::fromLatin1(preset));
        QObject::connect(&score, &ScoreDocument::editFailed,
                         [this](const QString& message) { failures.append(message); });
        QObject::connect(&score, &ScoreDocument::notice,
                         [this](const QString& message) { notices.append(message); });
    }

    // The beats of the first voice of a measure of the first track.
    [[nodiscard]] const std::vector<Beat>& beats(std::size_t measure, std::size_t voice = 0,
                                                 std::size_t track = 0) const {
        return score.song()->track(track).staff(0).measure(measure).voices.at(voice).beats;
    }
    [[nodiscard]] std::size_t measures() const { return score.song()->measureCount(); }

    void move(Move move, int times = 1) {
        for (int i = 0; i < times; ++i) {
            score.moveCaret(move);
        }
    }
    // Types a one-digit fret and lets the moment for a second digit pass.
    void fret(int digit) {
        score.typeDigit(digit);
        score.moveCaret(Move::StringDown);
        score.moveCaret(Move::StringUp);
    }
};

} // namespace

// ---- The caret and typing --------------------------------------------------

TEST_CASE("editing: a fret typed on the free slot adds a beat of the input duration") {
    Editing editing;
    REQUIRE(editing.beats(0).empty());
    CHECK(editing.score.inputValue() == 4);

    editing.fret(3);
    REQUIRE(editing.beats(0).size() == 1);
    CHECK(editing.beats(0)[0].duration.value() == NoteValue::Quarter);
    CHECK(editing.score.caret() == Caret{});
    CHECK(editing.editor.fretAtCaret() == 3);

    // The free slot after it takes the next one.
    editing.move(Move::NextBeat);
    CHECK(editing.score.caret().beat == 1);
    editing.score.setInputValue(8);
    editing.fret(5);
    REQUIRE(editing.beats(0).size() == 2);
    CHECK(editing.beats(0)[1].duration.value() == NoteValue::Eighth);
}

TEST_CASE("editing: the caret goes to a measure's first beat, and stays in the song") {
    Editing editing;
    editing.fret(3);
    editing.move(Move::NextBeat);
    editing.fret(5);
    editing.move(Move::StringDown);
    REQUIRE(editing.score.caret().string == 2);

    // What "go to measure 5" does: the first beat, on the same string.
    editing.score.caretToMeasure(4);
    CHECK(editing.score.caret() == Caret{.measure = 4, .string = 2});
    editing.score.caretToMeasure(0);
    CHECK(editing.score.caret() == Caret{.string = 2});
    // A measure past the end is the last; none before the first.
    editing.score.caretToMeasure(100);
    CHECK(editing.score.caretMeasure() == static_cast<int>(editing.measures()) - 1);
    editing.score.caretToMeasure(-1);
    CHECK(editing.score.caretMeasure() == static_cast<int>(editing.measures()) - 1);
}

TEST_CASE("editing: the input duration follows the beat the caret moves to") {
    Editing editing;
    editing.score.setInputValue(8);
    editing.fret(3);
    editing.move(Move::NextBeat);
    editing.score.setInputValue(2);
    editing.score.toggleDot();
    editing.fret(5);

    editing.move(Move::PreviousBeat);
    CHECK(editing.score.inputValue() == 8);
    CHECK_FALSE(editing.score.inputDotted());
    editing.move(Move::NextBeat);
    CHECK(editing.score.inputValue() == 2);
    CHECK(editing.score.inputDotted());
    // The free slot has no duration to follow: the input stays.
    editing.move(Move::NextBeat);
    CHECK(editing.score.caret().beat == 2);
    CHECK(editing.score.inputValue() == 2);
    CHECK(editing.score.inputDotted());
}

TEST_CASE("editing: the caret's band holds its box, and stays when the string changes") {
    Editing editing;
    REQUIRE(settle([&editing] { return editing.score.caretPage() == 0; }));
    const QRectF box = editing.score.caretRect();
    const QRectF band = editing.score.caretColumn();
    REQUIRE(box.isValid());
    // Notation over tablature: the band runs over both, the box sits on a string.
    CHECK(band.left() == box.left());
    CHECK(band.width() == box.width());
    CHECK(band.top() < box.top());
    CHECK(band.bottom() > box.bottom());
    CHECK(band.height() > 3 * box.height());

    editing.move(Move::StringDown);
    CHECK(editing.score.caretRect().top() > box.top());
    CHECK(editing.score.caretColumn() == band);

    // Notation alone: the box spans the staff, and the band is the box.
    editing.score.setView(ScoreDocument::View::Standard);
    REQUIRE(settle([&editing] { return !editing.score.busy(); }));
    CHECK(editing.score.caretColumn() == editing.score.caretRect());
}

TEST_CASE("editing: the page holds the staff, not the string, when an edit moves a note") {
    Editing editing;
    ScoreDocument& score = editing.score;
    const auto laidOut = [&score] {
        return settle([&score] { return !score.busy(); });
    };
    score.addTrack(QStringLiteral("piano"));
    score.setTrack(0);
    score.setTrack(ScoreDocument::kAllTracks);
    REQUIRE(laidOut());
    REQUIRE(score.caretTrack() == 0);
    score.caretToMeasure(0);
    editing.fret(3);
    REQUIRE(laidOut());
    REQUIRE(score.caretPage() == 0);
    const auto staffTop = [&score](std::size_t track) {
        const auto staff = ghostnote::notation::caretStaff(*score.page(0), Caret{.track = track});
        REQUIRE(staff);
        return staff->y;
    };
    int holds = 0;
    double held = 0.0;
    QObject::connect(&score, &ScoreDocument::caretHeld, [&](double spaces, int) {
        ++holds;
        held += spaces;
    });

    // The caret follows the note to the next string: the page goes as far as
    // the staff did, not as far as the caret.
    const double before = staffTop(0);
    const double box = score.caretRect().top();
    editing.editor.moveToString(false);
    REQUIRE(laidOut());
    REQUIRE(score.caretRect().top() > box);
    CHECK(holds > 0);
    CHECK_THAT(held, Catch::Matchers::WithinAbs(staffTop(0) - before, 1e-6));

    // The same when an edit takes the caret to another track of the system.
    const double pianoBefore = staffTop(1);
    holds = 0;
    held = 0.0;
    score.addRollNoteAt(1, 0, 0, 0, 0, 1, 60, 4);
    REQUIRE(laidOut());
    REQUIRE(score.caretTrack() == 1);
    CHECK(holds > 0);
    CHECK_THAT(held, Catch::Matchers::WithinAbs(staffTop(1) - pianoBefore, 1e-6));
}

TEST_CASE("editing: an input duration given on a beat is given to the beat, as one undo step") {
    Editing editing;
    editing.fret(3);
    editing.score.setInputValue(2);
    CHECK(editing.beats(0)[0].duration.value() == NoteValue::Half);
    editing.score.toggleDot();
    CHECK(editing.beats(0)[0].duration.dots() == 1);
    editing.score.toggleDot();
    CHECK(editing.beats(0)[0].duration.dots() == 0);
    editing.score.setInputTuplet(3);
    CHECK(editing.score.inputTuplet() == 3);
    CHECK(editing.beats(0)[0].duration.tuplet().actual() == 3);
    // The same tuplet again takes it off.
    editing.score.setInputTuplet(3);
    CHECK(editing.score.inputTuplet() == 0);
    CHECK(editing.beats(0)[0].duration.tuplet().isNone());

    editing.score.longerDuration();
    CHECK(editing.score.inputValue() == 1);
    editing.score.longerDuration(); // none longer
    CHECK(editing.score.inputValue() == 1);
    editing.score.shorterDuration();
    editing.score.shorterDuration();
    CHECK(editing.score.inputValue() == 4);
    CHECK(editing.beats(0)[0].duration.value() == NoteValue::Quarter);

    // A value typing does not offer changes nothing.
    editing.score.setInputValue(3);
    CHECK(editing.score.inputValue() == 4);
    CHECK(editing.failures.isEmpty());
}

TEST_CASE("editing: the roll steps a triplet by its note value") {
    Editing editing;
    editing.score.setInputValue(8);
    editing.score.setInputTuplet(3);
    editing.fret(3);
    editing.move(Move::NextBeat);
    editing.fret(5);
    editing.move(Move::NextBeat);
    editing.fret(7);
    REQUIRE(editing.beats(0).size() == 3);
    editing.score.selectRollNote(0, 0, 0, 0, 0, 0);
    REQUIRE(editing.score.rollSelectionCount() == 1);
    const QVariantMap preview = editing.score.selectedNotePreview();
    CHECK(preview.value(QStringLiteral("lengthDown")).toString() == QStringLiteral("1/24"));
    CHECK(preview.value(QStringLiteral("lengthUp")).toString() == QStringLiteral("1/6"));
    // The next note is in the way: nothing grows, and the length drawn stays.
    editing.score.resizeRollSelectionBy(1);
    CHECK(editing.beats(0)[0].duration ==
          ghostnote::core::Duration(NoteValue::Eighth, 0, ghostnote::core::Tuplet{3, 2}));
    CHECK(editing.score.rollLastDuration() ==
          ghostnote::core::Duration(NoteValue::Eighth, 0, ghostnote::core::Tuplet{3, 2}));
    editing.score.resizeRollSelectionBy(-1);
    CHECK(editing.beats(0)[0].duration ==
          ghostnote::core::Duration(NoteValue::Sixteenth, 0, ghostnote::core::Tuplet{3, 2}));
    CHECK(editing.failures.isEmpty());
}

TEST_CASE("editing: a grid step does not lengthen a note shorter than a 64th") {
    Editing editing;
    editing.score.setInputValue(64);
    editing.score.setInputTuplet(3);
    editing.fret(3);
    editing.score.selectRollNote(0, 0, 0, 0, 0, 0);
    editing.score.resizeRollSelectionBy(-1, 1, 16);
    CHECK(editing.beats(0)[0].duration ==
          ghostnote::core::Duration(NoteValue::SixtyFourth, 0, ghostnote::core::Tuplet{3, 2}));
    CHECK(editing.failures.isEmpty());
}

TEST_CASE("editing: delete takes the note, then the rest; insert puts a rest before the beat") {
    Editing editing;
    editing.fret(3);
    editing.editor.deleteAtCaret();
    REQUIRE(editing.beats(0).size() == 1);
    CHECK(editing.beats(0)[0].isRest());
    editing.editor.deleteAtCaret();
    CHECK(editing.beats(0).empty());

    editing.fret(3);
    editing.score.setInputValue(8);
    CHECK(editing.beats(0)[0].duration.value() == NoteValue::Eighth);
    editing.score.setInputValue(2);
    editing.editor.insertRest();
    REQUIRE(editing.beats(0).size() == 2);
    CHECK(editing.beats(0)[0].isRest());
    CHECK(editing.beats(0)[0].duration.value() == NoteValue::Half);
    CHECK(editing.score.caret().beat == 0);
    editing.editor.deleteBeat();
    REQUIRE(editing.beats(0).size() == 1);
    CHECK(editing.editor.fretAtCaret() == 3);
}

TEST_CASE("editing: the voice typing goes into") {
    Editing editing;
    editing.fret(3);
    editing.score.setCaretVoice(2);
    CHECK(editing.score.caretVoice() == 2);
    CHECK(editing.score.caret().voice == 1);
    editing.fret(5);
    CHECK(editing.beats(0, 1).size() == 1);
    CHECK(editing.beats(0, 0).size() == 1);
    editing.score.setCaretVoice(5); // there are four
    CHECK(editing.score.caretVoice() == 2);
    editing.score.setCaretVoice(0);
    CHECK(editing.score.caretVoice() == 2);
}

TEST_CASE("editing: a measure inserted after the caret's takes the caret, one before leaves it") {
    Editing editing;
    editing.fret(3);
    editing.score.insertMeasure(true);
    CHECK(editing.measures() == 9);
    CHECK(editing.score.caret().measure == 1);
    CHECK(editing.beats(0).size() == 1);
    CHECK(editing.beats(1).empty());

    editing.move(Move::PreviousMeasure);
    REQUIRE(editing.score.caret().measure == 0);
    editing.score.insertMeasure(false);
    CHECK(editing.measures() == 10);
    CHECK(editing.score.caret().measure == 0);
    CHECK(editing.beats(0).empty());
    CHECK(editing.beats(1).size() == 1);
}

TEST_CASE("editing: where a selection started follows its measure when one is inserted") {
    // Measures 2 and 3 selected from either end; the caret goes to the new one.
    struct Case {
        bool backwards;
        bool after;
        int first;
        int last;
    };
    for (const Case& each : {Case{true, false, 1, 3}, Case{true, true, 2, 3},
                             Case{false, false, 1, 2}, Case{false, true, 1, 3}}) {
        CAPTURE(each.backwards, each.after);
        Editing editing;
        editing.move(Move::NextMeasure, each.backwards ? 2 : 1);
        editing.score.extendSelection(each.backwards ? -1 : 1);
        editing.score.insertMeasure(each.after);
        CHECK(editing.score.selectionFirst() == each.first);
        CHECK(editing.score.selectionLast() == each.last);
        // Undone, the caret is on the measure after it, so on its own again
        // when it was inserted before.
        editing.score.undo();
        if (!each.after) {
            CHECK(editing.score.selectionFirst() == 1);
            CHECK(editing.score.selectionLast() == 2);
        }
    }
}

TEST_CASE("editing: the caret and the selection stay inside the song when measures go") {
    Editing editing;
    editing.move(Move::NextMeasure, 7);
    REQUIRE(editing.score.caret().measure == 7);
    editing.score.removeMeasure();
    CHECK(editing.measures() == 7);
    CHECK(editing.score.caret().measure == 6);
    editing.score.undo();
    CHECK(editing.measures() == 8);
    CHECK(editing.score.caret().measure == 6);

    // The selection started at the last measure, which goes.
    editing.score.selectAll();
    REQUIRE(editing.score.selectionLast() == 7);
    editing.score.setMeasureCount(4);
    CHECK(editing.score.selectionFirst() == 0);
    CHECK(editing.score.selectionLast() == 3);

    // The last measure stays: a song has one at least.
    editing.score.clearSelection();
    editing.score.setMeasureCount(1);
    editing.score.removeMeasure();
    CHECK(editing.measures() == 1);
}

TEST_CASE("editing: a track takes another name, as one undo step") {
    Editing editing;
    const QString preset = editing.score.trackNames().at(0);
    editing.score.setTrackName(0, QStringLiteral("  Lead guitar "));
    CHECK(editing.score.trackNames().at(0) == QStringLiteral("Lead guitar"));
    CHECK(editing.score.undoName() == QStringLiteral("Rename track"));
    // The name it has, a track the song lacks: nothing to undo.
    editing.score.undo();
    CHECK(editing.score.trackNames().at(0) == preset);
    CHECK_FALSE(editing.score.modified());
    editing.score.setTrackName(0, preset);
    editing.score.setTrackName(3, QStringLiteral("Nobody"));
    editing.score.setTrackName(-1, QStringLiteral("Nobody"));
    CHECK_FALSE(editing.score.modified());
    // Without a name the song has none, and the lists call the track by its number.
    editing.score.setTrackName(0, QString());
    CHECK(editing.score.song()->track(0).name().empty());
    CHECK(editing.score.trackNames().at(0) == QStringLiteral("Track 1"));
}

TEST_CASE("editing: a track takes another colour, as one undo step") {
    Editing editing;
    const QColor first = editing.score.trackColours().at(0);
    CHECK(first == QColor(0x1f, 0x9e, 0x93)); // the first the added tracks take
    editing.score.setTrackColour(0, QColor(0xe6, 0xa0, 0x28));
    CHECK(editing.score.trackColours().at(0) == QColor(0xe6, 0xa0, 0x28));
    CHECK(editing.score.undoName() == QStringLiteral("Change track colour"));
    editing.score.undo();
    CHECK(editing.score.trackColours().at(0) == first);
    CHECK_FALSE(editing.score.modified());
    // The colour it has, an invalid one, a track the song lacks: nothing.
    editing.score.setTrackColour(0, first);
    editing.score.setTrackColour(0, QColor());
    editing.score.setTrackColour(3, QColor(Qt::red));
    editing.score.setTrackColour(-1, QColor(Qt::red));
    CHECK_FALSE(editing.score.modified());
}

TEST_CASE("editing: a track is plucked in another style, as one undo step (ADR-0495)") {
    Editing editing;
    ScoreDocument& score = editing.score;
    const auto style = [&score] {
        return score.tracks().front().toMap().value(QStringLiteral("playingStyle")).toString();
    };
    const QStringList offered =
        score.tracks().front().toMap().value(QStringLiteral("playingStyles")).toStringList();
    REQUIRE(offered.size() > 1);
    CHECK(style() == offered.front());
    score.setPlayingStyle(0, QStringLiteral("pick-down"));
    CHECK(style() == QStringLiteral("pick-down"));
    CHECK(score.undoName() == QStringLiteral("Change playing style"));
    // The usual one of the instrument is kept as such, and follows it.
    score.setPlayingStyle(0, offered.front());
    CHECK(score.song()->track(0).playingStyle() == ghostnote::core::PlayingStyle::Auto);
    score.undo();
    score.undo();
    CHECK_FALSE(score.modified());
    // The style it has, one the guitar is not played in, no style, no track.
    score.setPlayingStyle(0, offered.front());
    score.setPlayingStyle(0, QStringLiteral("clawhammer"));
    score.setPlayingStyle(0, QStringLiteral("fast"));
    score.setPlayingStyle(3, QStringLiteral("pick-down"));
    score.setPlayingStyle(-1, QStringLiteral("pick-down"));
    CHECK_FALSE(score.modified());
}

TEST_CASE("editing: a track's repeated notes vary until it is turned off (ADR-0495)") {
    Editing editing;
    ScoreDocument& score = editing.score;
    const auto varied = [&score] {
        return score.tracks().front().toMap().value(QStringLiteral("variedTakes")).toBool();
    };
    CHECK(varied());
    score.setVariedTakes(0, true);
    score.setVariedTakes(3, false);
    score.setVariedTakes(-1, false);
    CHECK_FALSE(score.modified());
    score.setVariedTakes(0, false);
    CHECK_FALSE(varied());
    CHECK(score.undoName() == QStringLiteral("Change repeated notes"));
    score.undo();
    CHECK(varied());
    CHECK_FALSE(score.modified());
}

TEST_CASE("editing: a track plays takes of its own once turned on (ADR-0495)") {
    Editing editing;
    ScoreDocument& score = editing.score;
    const auto doubled = [&score] {
        return score.tracks().front().toMap().value(QStringLiteral("doubled")).toBool();
    };
    CHECK_FALSE(doubled());
    score.setDoubled(0, false);
    score.setDoubled(3, true);
    score.setDoubled(-1, true);
    CHECK_FALSE(score.modified());
    score.setDoubled(0, true);
    CHECK(doubled());
    CHECK(score.undoName() == QStringLiteral("Change doubled track"));
    score.undo();
    CHECK_FALSE(doubled());
    CHECK_FALSE(score.modified());
}

TEST_CASE("editing: a track goes to mono and back, and keeps it as its fader moves (ADR-0020)") {
    Editing editing;
    ScoreDocument& score = editing.score;
    const auto mono = [&score] {
        return score.tracks().front().toMap().value(QStringLiteral("mono")).toBool();
    };
    CHECK_FALSE(mono());
    score.setMono(0, false);
    score.setMono(3, true);
    score.setMono(-1, true);
    CHECK_FALSE(score.modified());
    score.setMono(0, true);
    CHECK(mono());
    score.setTrackMix(0, 0.5, 0.25, false, false);
    CHECK(mono());
    score.undo();
    score.undo();
    CHECK_FALSE(mono());
    CHECK_FALSE(score.modified());
}

TEST_CASE("editing: a track's human touch and smart articulations are off until turned on "
          "(ADR-0513, ADR-0514)") {
    Editing editing;
    ScoreDocument& score = editing.score;
    const auto row = [&score](const char* key) {
        return score.tracks().front().toMap().value(QLatin1String(key)).toBool();
    };
    CHECK_FALSE(row("humanTouch"));
    CHECK_FALSE(row("smartArticulations"));
    CHECK(row("choosesArticulations"));
    CHECK(row("hasPlayer"));
    score.setHumanTouch(0, false);
    score.setHumanTouch(3, true);
    score.setHumanTouch(-1, true);
    score.setSmartArticulations(0, false);
    score.setSmartArticulations(3, true);
    score.setSmartArticulations(-1, true);
    CHECK_FALSE(score.modified());
    score.setHumanTouch(0, true);
    CHECK(row("humanTouch"));
    CHECK(score.undoName() == QStringLiteral("Change human touch"));
    score.setSmartArticulations(0, true);
    CHECK(row("smartArticulations"));
    CHECK(score.undoName() == QStringLiteral("Change smart articulations"));
    score.undo();
    score.undo();
    CHECK_FALSE(row("humanTouch"));
    CHECK_FALSE(row("smartArticulations"));
    CHECK_FALSE(score.modified());

    // Nobody plays a sound effect.
    Editing keys("piano");
    const auto played = [&keys] {
        return keys.score.tracks().front().toMap().value(QStringLiteral("hasPlayer")).toBool();
    };
    CHECK(played());
    keys.score.setTrackProgram(0, 124);
    CHECK_FALSE(played());
}

TEST_CASE("editing: a track plays another sound, as one undo step") {
    Editing editing;
    const auto row = [&editing](int track) {
        return editing.score.tracks().at(track).toMap();
    };
    REQUIRE(row(0).value(QStringLiteral("program")).toInt() == 27);
    CHECK(row(0).value(QStringLiteral("sound")).toString() ==
          QStringLiteral("Electric Guitar (clean)"));
    const QVariantList families = editing.score.generalMidiSounds();
    REQUIRE(families.size() == 16);
    CHECK(families.at(3).toMap().value(QStringLiteral("name")).toString() ==
          QStringLiteral("Guitar"));

    editing.score.setTrackProgram(0, 29);
    CHECK(row(0).value(QStringLiteral("program")).toInt() == 29);
    CHECK(row(0).value(QStringLiteral("sound")).toString() == QStringLiteral("Overdriven Guitar"));
    CHECK(editing.score.undoName() == QStringLiteral("Change sound"));
    // The notes and the strings stay.
    CHECK(row(0).value(QStringLiteral("fretted")).toBool());
    editing.score.undo();
    CHECK(row(0).value(QStringLiteral("program")).toInt() == 27);
    CHECK_FALSE(editing.score.modified());

    // The sound it has, a program out of range, a track the song lacks:
    // nothing to undo.
    editing.score.setTrackProgram(0, 27);
    editing.score.setTrackProgram(0, 128);
    editing.score.setTrackProgram(0, -1);
    editing.score.setTrackProgram(4, 3);
    editing.score.setTrackProgram(-1, 3);
    CHECK_FALSE(editing.score.modified());
    CHECK(editing.failures.isEmpty());

    // A drum track plays the kit, and says so.
    editing.score.addTrack(QStringLiteral("drum-kit"));
    const auto drums = static_cast<int>(editing.score.tracks().size()) - 1;
    CHECK(row(drums).value(QStringLiteral("program")).toInt() == -1);
    CHECK(row(drums).value(QStringLiteral("sound")).toString().isEmpty());
    editing.score.setTrackProgram(drums, 3);
    CHECK(editing.failures.size() == 1);
    CHECK(editing.score.undoName() == QStringLiteral("Add track"));
}

TEST_CASE("editing: the caret stays on the track shown") {
    Editing editing;
    editing.score.addTrack(QStringLiteral("electric-bass"));
    REQUIRE(editing.score.song()->trackCount() == 2);
    CHECK(editing.score.track() == 1);
    CHECK(editing.score.caret().track == 1);
    editing.fret(3);
    CHECK(editing.beats(0, 0, 1).size() == 1);
    CHECK(editing.beats(0, 0, 0).empty());

    editing.score.setTrack(0);
    CHECK(editing.score.caret().track == 0);
    // With every track shown, the caret stays on the one it was on.
    editing.score.setTrack(ScoreDocument::kAllTracks);
    CHECK(editing.score.caret().track == 0);

    // The track shown goes: the one before it is shown, and has the caret.
    editing.score.setTrack(1);
    editing.score.removeTrack(1);
    CHECK(editing.score.track() == 0);
    CHECK(editing.score.caret().track == 0);
}

// ---- Indices that follow the tracks and measures an edit moves (ADR-0400) ---

namespace {

// Three tracks named A, B and C, the caret on A.
void nameThreeTracks(Editing& editing) {
    editing.score.addTrack(QStringLiteral("electric-bass"));
    editing.score.addTrack(QStringLiteral("electric-guitar"));
    REQUIRE(editing.score.song()->trackCount() == 3);
    editing.score.setTrackName(0, QStringLiteral("A"));
    editing.score.setTrackName(1, QStringLiteral("B"));
    editing.score.setTrackName(2, QStringLiteral("C"));
    editing.score.setTrack(0);
}

[[nodiscard]] std::string trackName(const Editing& editing, int track) {
    return editing.score.song()->track(static_cast<std::size_t>(track)).name();
}

// The frets in the first voice of a measure of a track, in order.
[[nodiscard]] std::vector<int> frets(const Editing& editing, std::size_t measure,
                                     std::size_t track = 0) {
    std::vector<int> found;
    for (const Beat& beat : editing.beats(measure, 0, track)) {
        for (const ghostnote::core::Note& note : beat.notes) {
            if (note.position) {
                found.push_back(note.position->fret);
            }
        }
    }
    return found;
}

} // namespace

TEST_CASE("editing: removing a track before the one shown keeps that one shown") {
    Editing editing;
    nameThreeTracks(editing);
    editing.score.setTrack(1);
    REQUIRE(trackName(editing, editing.score.track()) == "B");

    editing.score.removeTrack(0);
    CHECK(trackName(editing, editing.score.track()) == "B");
    CHECK(editing.score.caret().track == static_cast<std::size_t>(editing.score.track()));

    // Undo puts A back before it, and B stays shown; redo takes A away again.
    editing.score.undo();
    CHECK(editing.score.track() == 1);
    CHECK(trackName(editing, editing.score.track()) == "B");
    CHECK(editing.score.caret().track == 1);
    editing.score.redo();
    CHECK(editing.score.track() == 0);
    CHECK(trackName(editing, editing.score.track()) == "B");
    CHECK(editing.score.caret().track == 0);
}

TEST_CASE("editing: undoing the removal of the track shown shows it again") {
    Editing editing;
    nameThreeTracks(editing);
    editing.score.setTrack(1);
    editing.score.removeTrack(1);
    CHECK(trackName(editing, editing.score.track()) == "C");

    editing.score.undo();
    CHECK(trackName(editing, editing.score.track()) == "B");
    CHECK(editing.score.caret().track == 1);
    editing.score.redo();
    CHECK(trackName(editing, editing.score.track()) == "C");
}

TEST_CASE("editing: the hidden tracks stay hidden when a track before them goes") {
    Editing editing;
    nameThreeTracks(editing);
    editing.score.setTrack(ScoreDocument::kAllTracks);
    editing.score.setTrackVisible(2, false);
    REQUIRE_FALSE(editing.score.trackVisible(2));

    editing.score.removeTrack(0);
    REQUIRE(trackName(editing, 1) == "C");
    CHECK(editing.score.trackVisible(0));
    CHECK_FALSE(editing.score.trackVisible(1));

    editing.score.undo();
    CHECK(editing.score.trackVisible(0));
    CHECK(editing.score.trackVisible(1));
    CHECK_FALSE(editing.score.trackVisible(2));
    editing.score.redo();
    CHECK(editing.score.trackVisible(0));
    CHECK_FALSE(editing.score.trackVisible(1));
}

TEST_CASE("editing: each track shows as notation, tablature or both of its own (ADR-0418)") {
    using View = ScoreDocument::View;
    Editing editing;
    nameThreeTracks(editing); // a guitar, a bass and a guitar, all with tablature
    ScoreDocument& score = editing.score;
    score.setTrack(ScoreDocument::kAllTracks);
    REQUIRE(score.trackView(0) == View::Both);
    CHECK(score.view() == View::Both);
    CHECK_FALSE(score.mixedViews());

    // One track as tablature: the others keep theirs, and the views differ.
    int changes = 0;
    QObject::connect(&score, &ScoreDocument::viewChanged, [&changes] { ++changes; });
    score.setTrackView(1, View::Tablature);
    CHECK(changes == 1);
    CHECK(score.trackView(0) == View::Both);
    CHECK(score.trackView(1) == View::Tablature);
    CHECK(score.trackView(2) == View::Both);
    CHECK(score.mixedViews());
    score.setTrackView(1, View::Tablature); // no change, no signal
    score.setTrackView(7, View::Standard);  // no such track
    CHECK(changes == 1);
    CHECK(score.trackView(7) == View::Both);

    // Each view follows its track when a track before it goes, and comes
    // back with the undo.
    score.removeTrack(0);
    CHECK(score.trackView(0) == View::Tablature);
    CHECK(score.trackView(1) == View::Both);
    score.undo();
    REQUIRE(trackName(editing, 1) == "B");
    CHECK(score.trackView(1) == View::Tablature);
    CHECK(score.trackView(0) == View::Both); // put back as it showed

    // A track added shows as a new song's would.
    score.addTrack(QStringLiteral("electric-guitar"));
    CHECK(score.trackView(3) == View::Both);

    // The View menu's choice sets every track.
    score.setView(View::Standard);
    for (int track = 0; track < 4; ++track) {
        CHECK(score.trackView(track) == View::Standard);
    }
    CHECK(score.view() == View::Standard);
    CHECK_FALSE(score.mixedViews());
}

TEST_CASE("editing: a track removed and brought back by undo shows as it did (ADR-0418)") {
    using View = ScoreDocument::View;
    using TabRhythm = ScoreDocument::TabRhythm;
    Editing editing;
    nameThreeTracks(editing);
    ScoreDocument& score = editing.score;
    score.setTrack(ScoreDocument::kAllTracks);
    score.setTrackView(1, View::Tablature);
    score.setTrackTabRhythm(1, TabRhythm::TabRhythmHide);
    score.setTrackVisible(1, false);

    score.removeTrack(1);
    REQUIRE(trackName(editing, 1) == "C");
    CHECK(score.trackView(1) == View::Both);
    CHECK(score.trackVisible(1));

    int views = 0;
    int rhythms = 0;
    QObject::connect(&score, &ScoreDocument::viewChanged, [&views] { ++views; });
    QObject::connect(&score, &ScoreDocument::tabRhythmChanged, [&rhythms] { ++rhythms; });
    score.undo();
    REQUIRE(trackName(editing, 1) == "B");
    CHECK(views == 1);
    CHECK(rhythms == 1);
    CHECK(score.trackView(1) == View::Tablature);
    CHECK(score.trackTabRhythm(1) == TabRhythm::TabRhythmHide);
    CHECK_FALSE(score.trackVisible(1));
    CHECK(score.trackVisible(0));
    CHECK(score.trackVisible(2));

    // Again, after a redo took it away once more.
    score.redo();
    CHECK(score.trackVisible(1));
    score.undo();
    CHECK(score.trackView(1) == View::Tablature);
    CHECK_FALSE(score.trackVisible(1));
}

TEST_CASE("editing: a track has its number again when a step of several edits is undone") {
    using ghostnote::core::IndexMove;
    ghostnote::app::TrackNumbers numbers;
    numbers.open(3, 4);
    const std::uint64_t second = numbers.of(1);
    const std::uint64_t third = numbers.of(2);
    // A chat's reply changes notes (5), removes a track (6) and adds one at the
    // end (7): one step, from 4 to 7.
    numbers.follow({}, 3, 5, 0);
    numbers.follow(IndexMove::removed(1, 1), 2, 6, 0);
    numbers.follow(IndexMove::inserted(2, 1), 3, 7, 0);
    CHECK(numbers.of(1) == third);
    CHECK_FALSE(numbers.at(second).has_value());
    const std::uint64_t added = numbers.of(2);

    numbers.follow(IndexMove::unknown(), 3, 4, 0);
    CHECK(numbers.at(second) == 1);
    CHECK(numbers.at(third) == 2);
    numbers.follow(IndexMove::unknown(), 3, 7, 0);
    CHECK(numbers.at(third) == 1);
    CHECK(numbers.at(added) == 2);

    // Undone and followed by another edit, the states between are gone.
    numbers.follow(IndexMove::unknown(), 3, 4, 0);
    numbers.follow({}, 3, 8, 0);
    numbers.follow(IndexMove::removed(0, 1), 2, 9, 0);
    CHECK(numbers.at(second) == 0);
    numbers.follow(IndexMove::inserted(0, 1), 3, 8, 0);
    CHECK(numbers.at(second) == 1);
}

TEST_CASE("editing: a track added with a view keeps the one chosen since through undo and redo") {
    using View = ScoreDocument::View;
    Editing editing;
    ScoreDocument& score = editing.score;
    TrackDraft draft;
    draft.setDocument(&score);
    draft.choose(QStringLiteral("electric-guitar"));
    draft.setView(static_cast<int>(View::Tablature));
    REQUIRE(draft.add() == 1);
    REQUIRE(score.trackView(1) == View::Tablature);
    score.setTrackView(1, View::Standard);

    score.undo();
    REQUIRE(score.song()->trackCount() == 1);
    score.redo();
    REQUIRE(score.song()->trackCount() == 2);
    CHECK(score.trackView(1) == View::Standard);
}

TEST_CASE("editing: a hidden track left alone shows, and hides again when the other is back") {
    Editing editing;
    ScoreDocument& score = editing.score;
    score.addTrack(QStringLiteral("electric-bass"));
    score.setTrack(ScoreDocument::kAllTracks);
    score.setTrackVisible(0, false);

    score.removeTrack(1);
    CHECK(score.trackVisible(0)); // the only track of the song
    score.undo();
    CHECK_FALSE(score.trackVisible(0));
    CHECK(score.trackVisible(1));

    // A new track beside it, after it was shown for want of another, leaves it shown.
    score.redo();
    score.addTrack(QStringLiteral("electric-guitar"));
    CHECK(score.trackVisible(0));
    CHECK(score.trackVisible(1));
}

TEST_CASE("editing: another song opens its tracks as new ones, whatever the one before hid") {
    using View = ScoreDocument::View;
    Editing editing;
    ScoreDocument& score = editing.score;
    score.addTrack(QStringLiteral("electric-bass"));
    score.setTrack(ScoreDocument::kAllTracks);
    score.setTrackView(0, View::Tablature);
    score.setTrackVisible(1, false);

    score.newSong(QStringLiteral("electric-guitar"));
    score.addTrack(QStringLiteral("electric-bass"));
    score.setTrack(ScoreDocument::kAllTracks);
    CHECK(score.trackView(0) == View::Both);
    CHECK(score.trackVisible(1));
}

TEST_CASE("editing: a track without tablature does not make the views differ (ADR-0418)") {
    using View = ScoreDocument::View;
    Editing editing;
    editing.score.addTrack(QStringLiteral("piano"));
    REQUIRE(editing.score.song()->trackCount() == 2);
    ScoreDocument& score = editing.score;
    // The piano opens as notation, the guitar as both.
    CHECK(score.trackView(0) == View::Both);
    CHECK(score.trackView(1) == View::Standard);
    CHECK_FALSE(score.mixedViews());
    CHECK(score.view() == View::Both);
}

TEST_CASE("editing: notes selected in the roll stay the same notes when a track before them goes") {
    Editing editing;
    nameThreeTracks(editing);
    editing.score.setTrack(1);
    editing.fret(5);
    editing.score.setTrack(2);
    editing.fret(7);
    editing.score.setTrack(ScoreDocument::kAllTracks);
    editing.score.setCaretTrack(2);
    editing.score.selectRollNote(2, 0, 0, 0, 0, 0, false, false);
    REQUIRE(editing.score.rollSelectionCount() == 1);

    editing.score.removeTrack(0);
    REQUIRE(editing.score.rollSelectionCount() == 1);
    CHECK(editing.score.rollSelection().front().track == 1);
    CHECK(editing.score.caret().track == 1);
    // Delete takes away C's note, not B's.
    editing.score.removeRollSelection();
    CHECK(frets(editing, 0, 0) == std::vector{5});
    CHECK(frets(editing, 0, 1).empty());
}

TEST_CASE("editing: removing a measure keeps the roll's selection on the notes it named") {
    Editing editing;
    editing.fret(1);
    editing.score.caretToMeasure(1);
    editing.fret(2);
    editing.score.caretToMeasure(2);
    editing.fret(3);
    // The note clicked last, in the first measure, takes the caret there.
    editing.score.selectRollNote(0, 0, 2, 0, 0, 0, false, false);
    editing.score.selectRollNote(0, 0, 0, 0, 0, 0, false, true);
    REQUIRE(editing.score.rollSelectionCount() == 2);
    REQUIRE(editing.score.caret().measure == 0);

    // The note in the measure removed goes from the selection; the other
    // moves with its measure.
    editing.score.removeMeasure();
    REQUIRE(frets(editing, 0) == std::vector{2});
    REQUIRE(frets(editing, 1) == std::vector{3});
    REQUIRE(editing.score.rollSelectionCount() == 1);
    CHECK(editing.score.rollSelection().front().measure == 1);

    // Delete takes away the note selected, not the one now where it was.
    editing.score.removeRollSelection();
    CHECK(frets(editing, 0) == std::vector{2});
    CHECK(frets(editing, 1).empty());
}

TEST_CASE("editing: undoing the removal of the caret's measure puts the caret back on it") {
    Editing editing;
    editing.score.caretToMeasure(3);
    editing.fret(4);
    editing.score.removeMeasure();
    CHECK(editing.score.caret().measure == 3);

    editing.score.undo();
    REQUIRE(frets(editing, 3) == std::vector{4});
    CHECK(editing.score.caret().measure == 3);
}

TEST_CASE("editing: the caret stays in its measure when undo puts back a measure before it") {
    Editing editing;
    editing.score.caretToMeasure(5);
    editing.fret(6);
    editing.score.caretToMeasure(2);
    editing.score.removeMeasure();
    REQUIRE(frets(editing, 4) == std::vector{6});
    editing.score.caretToMeasure(4);

    editing.score.undo();
    REQUIRE(frets(editing, 5) == std::vector{6});
    CHECK(editing.score.caret().measure == 5);
    editing.score.redo();
    CHECK(editing.score.caret().measure == 4);
}

TEST_CASE("editing: undo and redo keep the caret on a beat the song has") {
    Editing editing;
    editing.fret(3);
    editing.move(Move::NextBeat);
    editing.fret(5);
    REQUIRE(editing.score.caret().beat == 1);
    editing.score.undo();
    CHECK(editing.beats(0).size() == 1);
    CHECK(editing.score.caret().beat == 1); // the free slot
    editing.score.undo();
    CHECK(editing.beats(0).empty());
    CHECK(editing.score.caret().beat == 0);
    CHECK_FALSE(editing.score.modified());
    editing.score.redo();
    editing.score.redo();
    CHECK(editing.beats(0).size() == 2);
    CHECK_FALSE(editing.score.canRedo());
}

// ---- The selection ---------------------------------------------------------

TEST_CASE("editing: a selection runs from where it started to the caret's measure") {
    Editing editing;
    editing.move(Move::NextMeasure, 2);
    CHECK_FALSE(editing.score.hasSelection());
    CHECK(editing.score.selectionFirst() == -1);

    editing.score.extendSelection(2);
    CHECK(editing.score.hasSelection());
    CHECK(editing.score.selectionFirst() == 2);
    CHECK(editing.score.selectionLast() == 4);
    CHECK(editing.score.caret().measure == 4);
    // Back past where it started: it turns round.
    editing.score.extendSelection(-3);
    CHECK(editing.score.selectionFirst() == 1);
    CHECK(editing.score.selectionLast() == 2);
    // It stops at the ends of the song.
    editing.score.extendSelection(-10);
    CHECK(editing.score.selectionFirst() == 0);
    editing.score.extendSelection(100);
    CHECK(editing.score.selectionLast() == 7);
    editing.score.extendSelection(0);
    CHECK(editing.score.selectionLast() == 7);

    editing.score.selectAll();
    CHECK(editing.score.selectionFirst() == 0);
    CHECK(editing.score.selectionLast() == 7);
    CHECK(editing.score.caret().measure == 0);
}

TEST_CASE("editing: moving the caret ends the selection, another voice keeps it") {
    Editing editing;
    editing.score.extendSelection(2);
    editing.score.setCaretVoice(2);
    CHECK(editing.score.hasSelection());
    editing.move(Move::NextBeat);
    CHECK_FALSE(editing.score.hasSelection());

    editing.score.extendSelection(1);
    editing.score.clearSelection();
    CHECK_FALSE(editing.score.hasSelection());
    editing.score.clearSelection(); // none to clear
    CHECK_FALSE(editing.score.hasSelection());
}

TEST_CASE("editing: another song starts without a selection, at its first beat") {
    Editing editing;
    editing.move(Move::NextMeasure, 3);
    editing.score.setInputValue(8);
    editing.score.selectAll();
    editing.score.newSong(QStringLiteral("electric-bass"));
    CHECK_FALSE(editing.score.hasSelection());
    CHECK(editing.score.caret() == Caret{});
    CHECK(editing.score.inputValue() == 4);
}

TEST_CASE("editing: a shorter song opened over another does not keep its selection") {
    Editing editing;
    editing.score.selectAll(); // it started at the eighth measure
    editing.score.open(QUrl::fromLocalFile(QStringLiteral(GHOSTNOTE_CORPUS_DIR "/gp/melody.gp3")));
    REQUIRE(settle([&editing] {
        return editing.score.status() == ScoreDocument::Status::Ready && editing.measures() < 8;
    }));
    CHECK_FALSE(editing.score.hasSelection());
    CHECK(editing.score.caret().measure == 0);
    // Copy takes the caret's measure, which the song has.
    editing.score.copy();
    CHECK(editing.notices == QStringList{QStringLiteral("Copied measure 1.")});
}

// ---- Copy, paste and transpose ---------------------------------------------

TEST_CASE("editing: copy takes the caret's measure, and paste puts it at the caret's") {
    Editing editing;
    editing.fret(3);
    CHECK_FALSE(editing.score.canPaste());
    editing.score.copy();
    CHECK(editing.score.canPaste());
    CHECK(editing.notices == QStringList{QStringLiteral("Copied measure 1.")});

    editing.move(Move::NextMeasure, 2);
    editing.score.paste(false);
    CHECK(editing.beats(2) == editing.beats(0));
    CHECK(editing.measures() == 8);
    // What was pasted is selected, the caret on its last measure.
    CHECK(editing.score.selectionFirst() == 2);
    CHECK(editing.score.selectionLast() == 2);
    CHECK(editing.score.caret().measure == 2);
    editing.score.undo();
    CHECK(editing.beats(2).empty());

    // Inserted, it goes into new measures before the caret's.
    editing.score.clearSelection();
    editing.score.paste(true);
    CHECK(editing.measures() == 9);
    CHECK(editing.beats(2) == editing.beats(0));
    CHECK(editing.beats(3).empty());
}

TEST_CASE("editing: copy takes the selection, and paste goes over the selection's first measure") {
    Editing editing;
    editing.fret(3);
    editing.move(Move::NextMeasure);
    editing.fret(5);
    editing.move(Move::PreviousMeasure);
    editing.score.extendSelection(1);
    editing.score.copy();
    CHECK(editing.notices == QStringList{QStringLiteral("Copied measures 1-2.")});

    editing.move(Move::NextMeasure, 4);
    REQUIRE(editing.score.caret().measure == 5);
    editing.score.extendSelection(-1); // measures 5 and 6, the caret on the first
    editing.score.paste(false);
    CHECK(editing.beats(4) == editing.beats(0));
    CHECK(editing.beats(5) == editing.beats(1));
    CHECK(editing.score.selectionFirst() == 4);
    CHECK(editing.score.selectionLast() == 5);
    CHECK(editing.score.caret().measure == 5);

    // Past the end, a paste over adds the measures it needs.
    editing.score.clearSelection();
    editing.move(Move::NextMeasure, 2);
    REQUIRE(editing.score.caret().measure == 7);
    editing.score.paste(false);
    CHECK(editing.measures() == 9);
    CHECK(editing.beats(8) == editing.beats(1));
}

TEST_CASE("editing: a paste that cannot be says why and leaves the song and the selection") {
    Editing editing;
    editing.score.paste(false);
    CHECK(editing.failures == QStringList{QStringLiteral("Copy some measures first.")});
    CHECK_FALSE(editing.score.modified());

    // A guitar's measure does not go to the drums.
    editing.fret(3);
    editing.score.copy();
    editing.score.addTrack(QStringLiteral("drum-kit"));
    REQUIRE(editing.score.caret().track == 1);
    editing.failures.clear();
    const auto before = editing.score.song();
    editing.score.paste(false);
    CHECK(editing.failures == QStringList{QStringLiteral("Those measures do not fit this track.")});
    CHECK(editing.score.song() == before);
    CHECK_FALSE(editing.score.hasSelection());
}

TEST_CASE("editing: a paste with a note no string there can play says which note") {
    Editing editing;
    editing.move(Move::StringUp, 6); // the highest string
    editing.score.typeDigit(1);
    editing.score.typeDigit(9); // higher than a bass reaches
    editing.score.copy();
    editing.score.addTrack(QStringLiteral("electric-bass"));

    editing.score.paste(false);
    REQUIRE(editing.failures.size() == 1);
    CHECK(
        editing.failures.front().startsWith(QStringLiteral("Measure 1: no free string can play")));
    CHECK(editing.beats(0, 0, 1).empty());
}

TEST_CASE("editing: transposing moves the notes of the selection, or of the caret's measure") {
    Editing editing;
    editing.fret(3);
    editing.move(Move::NextMeasure);
    editing.fret(5);
    const int first = editing.beats(0)[0].notes[0].pitch.midiNumber();
    const int second = editing.beats(1)[0].notes[0].pitch.midiNumber();

    editing.score.transposeSelection(2); // the caret's measure, the second
    CHECK(editing.beats(0)[0].notes[0].pitch.midiNumber() == first);
    CHECK(editing.beats(1)[0].notes[0].pitch.midiNumber() == second + 2);
    editing.score.selectAll();
    editing.score.transposeSelection(-1);
    CHECK(editing.beats(0)[0].notes[0].pitch.midiNumber() == first - 1);
    CHECK(editing.beats(1)[0].notes[0].pitch.midiNumber() == second + 1);
    CHECK(editing.score.hasSelection());

    editing.score.transposeSelection(0);
    editing.score.transposeSelection(-60); // below the lowest string
    CHECK(editing.failures ==
          QStringList{QStringLiteral("A note would leave the range or the neck.")});
    CHECK(editing.beats(0)[0].notes[0].pitch.midiNumber() == first - 1);
}

TEST_CASE("editing: selected measures of the tracks in view leave a hidden track as it was") {
    Editing editing;
    ScoreDocument& score = editing.score;
    score.addTrack(QStringLiteral("acoustic-guitar"));
    score.addTrack(QStringLiteral("electric-bass"));
    score.setTrack(ScoreDocument::kAllTracks);
    for (int track = 0; track < 3; ++track) {
        for (int measure = 0; measure < 2; ++measure) {
            score.caretToNote(track, 0, measure, 0, 0, 1);
            editing.fret(3 + track + measure);
        }
    }
    const std::vector<Beat> first = editing.beats(0, 0, 2);
    const std::vector<Beat> second = editing.beats(1, 0, 2);
    REQUIRE(first.size() == 1);
    // Closing the eye of the caret's track takes the caret to another, whose
    // measures are not the only ones for that.
    score.setTrackVisible(2, false);
    REQUIRE(score.caret().track == 1);
    const auto key = [&editing](std::size_t track, std::size_t measure) {
        return editing.beats(measure, 0, track).at(0).notes.at(0).pitch.midiNumber();
    };
    const int guitar = key(0, 0);
    const int acoustic = key(1, 1);

    score.selectAll();
    score.transposeSelection(1);
    CHECK(key(0, 0) == guitar + 1);
    CHECK(key(1, 1) == acoustic + 1);
    CHECK(editing.beats(0, 0, 2) == first);
    CHECK(editing.beats(1, 0, 2) == second);
    score.undo();

    editing.editor.deleteAtCaret();
    CHECK(std::ranges::all_of(editing.beats(0), &Beat::isRest));
    CHECK(std::ranges::all_of(editing.beats(1, 0, 1), &Beat::isRest));
    CHECK(editing.beats(0, 0, 2) == first);
    CHECK(editing.beats(1, 0, 2) == second);
    score.undo();

    score.clearSelection();
    score.caretToMeasure(0);
    score.copy();
    score.caretToMeasure(1);
    score.paste(false);
    CHECK(editing.beats(1) == editing.beats(0));
    CHECK(editing.beats(1, 0, 1) == editing.beats(0, 0, 1));
    CHECK(editing.beats(1, 0, 2) == second);

    // A new measure is every track's.
    score.paste(true);
    CHECK(editing.beats(1, 0, 2) == first);
    CHECK(editing.beats(2, 0, 2) == second);
    CHECK(editing.failures.isEmpty());
}

TEST_CASE("editing: transposing measures of drums alone says why and changes nothing") {
    Editing editing("drum-kit");
    const auto before = editing.score.song();
    editing.score.selectAll();
    editing.score.transposeSelection(1);
    CHECK(editing.failures == QStringList{ScoreDocument::drumPitchText()});
    CHECK(editing.score.song() == before);
    CHECK_FALSE(editing.score.canUndo());

    // An octave over rests moves nothing either, and that needs no words.
    Editing rests;
    rests.score.selectAll();
    rests.score.transposeSelection(12);
    CHECK(rests.failures.isEmpty());
    CHECK_FALSE(rests.score.canUndo());
}

// ---- Marks on the pages ----------------------------------------------------

TEST_CASE("editing: measure spans are a rectangle a system, over the measures asked for") {
    using Catch::Matchers::WithinAbs;
    Editing editing;
    ScoreDocument& score = editing.score;
    score.setMeasureCount(40);
    REQUIRE(
        settle([&] { return !score.busy() && score.pageCount() > 0 && editing.measures() == 40; }));
    const auto page = score.page(0);
    REQUIRE(page);
    REQUIRE(page->systems.size() >= 2);
    const int second = static_cast<int>(page->systems[1].firstMeasure);
    // From the second measure of the first system to the second of the next.
    const int from = static_cast<int>(page->systems[0].firstMeasure) + 1;
    const int to = second + 1;
    const QVariantList spans = score.measureSpans(0, from, to);
    REQUIRE(spans.size() == 2);
    const QRectF first = spans[0].toRectF();
    const QRectF next = spans[1].toRectF();
    CHECK_THAT(first.left(), WithinAbs(score.measureBox(0, from).left(), 1e-9));
    CHECK_THAT(first.right(), WithinAbs(score.measureBox(0, second - 1).right(), 1e-9));
    CHECK_THAT(first.top(), WithinAbs(score.measureBox(0, from).top(), 1e-9));
    CHECK_THAT(first.height(), WithinAbs(score.measureBox(0, from).height(), 1e-9));
    CHECK_THAT(next.left(), WithinAbs(score.measureBox(0, second).left(), 1e-9));
    CHECK_THAT(next.right(), WithinAbs(score.measureBox(0, to).right(), 1e-9));
    CHECK(next.top() > first.top());
    // One measure; none for a range the wrong way round or a page not there.
    CHECK(score.measureSpans(0, from, from).size() == 1);
    CHECK(score.measureSpans(0, to, from).isEmpty());
    CHECK(score.measureSpans(99, 0, 3).isEmpty());
}

TEST_CASE("editing: a page's bands are cut once and kept while shown, others let go") {
    using ghostnote::app::PageBands;
    Editing editing;
    ScoreDocument& score = editing.score;
    score.setMeasureCount(500);
    REQUIRE(settle(
        [&] { return !score.busy() && score.pageCount() >= 5 && editing.measures() == 500; }));
    // A band of the first and the last page shown: their cuts are held.
    const auto first = score.bands(0);
    REQUIRE(first);
    CHECK(first->page == score.page(0));
    CHECK(first->bands.size() >= first->page->systems.size());
    CHECK(score.bands(0) == first);
    const QList<qreal> edges = score.bandEdges(0);
    REQUIRE(edges.size() == static_cast<qsizetype>(2 * first->bands.size()));
    for (qsizetype e = 1; e < edges.size(); ++e) {
        CHECK(edges[e - 1] <= edges[e]);
    }
    const int last = score.pageCount() - 1;
    const auto lastCut = score.bands(last);
    REQUIRE(lastCut);
    CHECK(score.bands(99) == nullptr);

    // A cut no band holds yet stays while other pages are cut, as the pages
    // of one layout are, so each is cut once; it goes once the events turn.
    const std::weak_ptr<const PageBands> second = score.bands(1);
    CHECK_FALSE(second.expired());
    (void)score.bands(2);
    CHECK_FALSE(second.expired());
    CHECK(score.bands(1) == second.lock());
    CHECK(settle([&] { return second.expired(); }));
    CHECK(score.bands(0) == first);

    // An edit on the last page: it is cut again, the first page left as it
    // was keeps its cut, and the cut of the second, left as it was but no
    // longer held, goes with the layout. Held across a turn of the events,
    // so that only the layout's call can let it go.
    auto held = score.bands(1);
    QCoreApplication::processEvents();
    const std::weak_ptr<const PageBands> third = held;
    const auto secondPage = held->page;
    held.reset();
    REQUIRE_FALSE(third.expired());
    const auto before = score.page(last);
    editing.move(Move::NextMeasure, 499);
    REQUIRE(score.caret().measure == 499);
    editing.fret(3);
    REQUIRE(settle([&] { return !score.busy() && score.page(last) != before; }));
    REQUIRE(score.page(1) == secondPage);
    CHECK(settle([&] { return third.expired(); }));
    const auto again = score.bands(last);
    REQUIRE(again);
    CHECK(again != lastCut);
    CHECK(again->page == score.page(last));
    REQUIRE(score.page(0) == first->page);
    CHECK(score.bands(0) == first);
}

TEST_CASE("editing: the song's tempo keeps the beat it counts in") {
    // ADR-0042: in 6/8 counted in dotted quarters, the song pane's tempo and
    // the first measure's set the dotted quarters a minute.
    using ghostnote::core::Tempo;
    const ghostnote::core::Duration dottedQuarter(NoteValue::Quarter, 1);
    ghostnote::core::Song song;
    song.appendMeasures(2);
    song.addTrack(
        ghostnote::core::Track::fromPreset(*ghostnote::core::findInstrumentPreset("piano")));
    song.setStartTempo(Tempo(60, dottedQuarter));
    const QTemporaryDir folder;
    REQUIRE(folder.isValid());
    const QString file = folder.filePath(QStringLiteral("dotted.ghost"));
    ghostnote::io::saveNative(song, std::filesystem::path(file.toStdU16String()));

    ScoreDocument score;
    score.open(QUrl::fromLocalFile(file));
    REQUIRE(
        settle([&] { return score.status() == ScoreDocument::Status::Ready && !score.busy(); }));
    score.setTempo(80);
    CHECK(score.song()->startTempo() == Tempo(80, dottedQuarter));
    score.setTempoFrom(0, 70);
    CHECK(score.song()->startTempo() == Tempo(70, dottedQuarter));
    CHECK(score.undoName() == QStringLiteral("Change tempo"));
}

TEST_CASE("editing: the song's tempo is the one its first measure plays") {
    // ADR-0042: a change written at the very start of the first measure, as
    // Guitar Pro files have, replaces the song's own tempo. The song pane
    // shows that one, and the tempo it shows is no edit; a new one is the
    // song's, with no change written over it.
    using ghostnote::core::Tempo;
    ghostnote::core::Song song;
    song.appendMeasures(2);
    song.addTrack(
        ghostnote::core::Track::fromPreset(*ghostnote::core::findInstrumentPreset("piano")));
    song.measureHeader(0).tempoChanges = {
        ghostnote::core::TempoChange{.offset = {}, .tempo = Tempo(90)}};
    const QTemporaryDir folder;
    REQUIRE(folder.isValid());
    const QString file = folder.filePath(QStringLiteral("changed-at-start.ghost"));
    ghostnote::io::saveNative(song, std::filesystem::path(file.toStdU16String()));

    ScoreDocument score;
    score.open(QUrl::fromLocalFile(file));
    REQUIRE(
        settle([&] { return score.status() == ScoreDocument::Status::Ready && !score.busy(); }));
    CHECK(score.tempo() == 90);
    score.setTempo(90);
    CHECK_FALSE(score.canUndo());
    score.setTempo(100);
    CHECK(score.song()->tempoAt(0) == Tempo(100));
    CHECK(score.song()->startTempo() == Tempo(100));
    CHECK(score.song()->measureHeader(0).tempoChanges.empty());
    CHECK(score.tempo() == 100);
    CHECK(score.undoName() == QStringLiteral("Change tempo"));
}

// ---- The song's and the measures' edits, on each song the window opens ------

TEST_CASE("editing: metadata keeps the staves visible during and after layout") {
    ghostnote::app::DocumentSet songs;
    songs.newSong(QStringLiteral("electric-guitar"));
    ScoreDocument& score = *songs.current();
    score.setContinuous(GENERATE(false, true));
    score.typeDigit(3);
    score.addTrack(QStringLiteral("electric-bass"));
    score.showAllTracks();
    REQUIRE(settle([&] { return !score.busy() && score.pageCount() > 0; }));
    auto expected = *score.song();
    const auto sequences = score.sequenceWork().asked;
    const auto checkStaves = [&] {
        const auto page = score.page(0);
        REQUIRE(page);
        for (int track : {0, 1}) {
            CHECK(score.trackVisible(track));
            CHECK(std::ranges::any_of(page->staves, [track](const auto& staff) {
                return staff.track == static_cast<std::size_t>(track);
            }));
        }
        CHECK(score.sequenceWork().asked == sequences);
    };
    checkStaves();
    const auto original = score.page(0);
    expected.info().title = "First line\nSecond line";
    score.setSongTitle(QString::fromStdString(expected.info().title));
    CHECK(score.page(0) == original);
    checkStaves();
    REQUIRE(settle([&] { return !score.busy(); }));
    checkStaves();
    expected.info().artist = "Artist";
    score.setArtist(QStringLiteral("Artist"));
    expected.info().subtitle = "Live";
    score.setCredit(static_cast<int>(ghostnote::core::Credit::Subtitle), QStringLiteral("Live"));
    score.setSongTitle({});
    score.undo();
    checkStaves();
    songs.newSong(QStringLiteral("piano"));
    REQUIRE(songs.current() != &score);
    REQUIRE(settle([&] { return !score.busy(); }));
    songs.setCurrentIndex(0);
    REQUIRE(songs.current() == &score);
    checkStaves();
    CHECK(*score.song() == expected);
    // The title stays a single field in the song, with a display item for each printed line.
    for (const auto& text : {std::string("First line"), std::string("Second line"),
                             expected.info().artist, expected.info().subtitle}) {
        CHECK(std::ranges::any_of(score.page(0)->texts,
                                  [&](const auto& item) { return item.text == text; }));
    }

    const QTemporaryDir folder;
    REQUIRE(folder.isValid());
    const auto path = folder.filePath(QStringLiteral("credits.ghost"));
    score.save(QUrl::fromLocalFile(path));
    REQUIRE(settle([&] { return !score.saving(); }));
    const auto reopened = ghostnote::io::loadNative(std::filesystem::path(path.toStdU16String()));
    REQUIRE(reopened);
    CHECK(*reopened == expected);
}

TEST_CASE("editing: a credit, a track and a time signature are each one edit, undone and redone") {
    using ghostnote::core::Credit;
    const char* source = GENERATE(from_range(kSongsToEdit));
    INFO(source);
    SongToEdit song(source);
    ScoreDocument& score = song.score;

    // A line of the credits (ADR-0059): drawn, but not heard (ADR-0111).
    const std::uint64_t sequences = score.sequenceWork().asked;
    score.setCredit(static_cast<int>(Credit::Subtitle), QStringLiteral("Smoke credits"));
    CHECK(score.sequenceWork().asked == sequences);
    REQUIRE(song.laidOut());
    const QStringList credits = score.credits();
    REQUIRE(credits.size() == static_cast<int>(Credit::Notes) + 1);
    CHECK(credits.at(static_cast<int>(Credit::Subtitle)) == QStringLiteral("Smoke credits"));
    CHECK(score.undoName() == ScoreDocument::tr("Edit song info"));
    score.undo();
    REQUIRE(song.laidOut());

    // A track added is shown.
    const qsizetype tracks = score.trackNames().size();
    score.addTrack(QStringLiteral("electric-bass"));
    REQUIRE(song.laidOut());
    CHECK(score.trackNames().size() == tracks + 1);
    CHECK(score.track() == tracks);

    // Playback follows the time signature.
    const double duration = score.duration();
    score.setTimeSignature(5, 8);
    REQUIRE(song.laidOut());
    CHECK(score.timeNumerator() == 5);
    CHECK(score.timeDenominator() == 8);
    CHECK(score.duration() != duration);

    score.undo();
    REQUIRE(song.laidOut());
    score.undo();
    REQUIRE(song.laidOut());
    CHECK(score.trackNames().size() == tracks);
    CHECK(score.timeNumerator() != 5);
    CHECK_FALSE(score.canUndo());
    CHECK(score.canRedo());
    score.redo();
    REQUIRE(song.laidOut());
    CHECK(score.trackNames().size() == tracks + 1);
    score.undo();
    REQUIRE(song.laidOut());
    CHECK(song.unchanged());
}

TEST_CASE("editing: a measure inserted after the caret takes signatures of its own, then goes") {
    const char* source = GENERATE(from_range(kSongsToEdit));
    INFO(source);
    SongToEdit song(source);
    ScoreDocument& score = song.score;
    const int measures = score.measureCount();
    const int numerator = score.timeNumerator();

    score.insertMeasure(true);
    REQUIRE(song.laidOut());
    CHECK(score.measureCount() == measures + 1);
    CHECK(score.caretMeasure() == 1);
    score.setTimeSignatureFrom(score.caretMeasure(), 3, 4);
    score.setKeySignatureFrom(score.caretMeasure(), 2, false);
    REQUIRE(song.laidOut());
    CHECK(score.caretTimeNumerator() == 3);
    CHECK(score.caretTimeDenominator() == 4);
    CHECK(score.caretKeyFifths() == 2);
    CHECK(score.timeNumerator() == numerator); // the first measure's

    score.removeMeasure();
    REQUIRE(song.laidOut());
    CHECK(score.measureCount() == measures);
    REQUIRE(song.undoAll());
    CHECK(song.unchanged());
}

TEST_CASE("editing: a segno and a jump on a measure are an undo step each") {
    const char* source = GENERATE(from_range(kSongsToEdit));
    INFO(source);
    SongToEdit song(source);
    ScoreDocument& score = song.score;

    // From the measure popup (ADR-0049).
    score.setNavigation(0, {{QStringLiteral("segno"), true}});
    CHECK(score.navigationAt(0).value(QStringLiteral("segno")).toBool());
    CHECK(score.undoName() == ScoreDocument::tr("Change navigation marks"));
    REQUIRE(song.laidOut());

    // A D.S. al Coda beside it.
    score.setNavigation(0, {{QStringLiteral("jump"), 2}, {QStringLiteral("jumpThen"), 2}});
    const QVariantMap marks = score.navigationAt(0);
    CHECK(marks.value(QStringLiteral("jump")).toInt() == 2);
    CHECK(marks.value(QStringLiteral("jumpThen")).toInt() == 2);
    CHECK(marks.value(QStringLiteral("segno")).toBool());
    score.undo();
    score.undo();
    REQUIRE(song.laidOut());
    CHECK_FALSE(score.navigationAt(0).value(QStringLiteral("segno")).toBool());
    CHECK(score.navigationAt(0).value(QStringLiteral("jump")).toInt() == 0);
    CHECK(song.unchanged());
}

TEST_CASE("editing: a repeat, its endings and a double barline are an undo step each") {
    const char* source = GENERATE(from_range(kSongsToEdit));
    INFO(source);
    SongToEdit song(source);
    ScoreDocument& score = song.score;

    // The first measure's start barline toggled, its end repeat played a
    // different number of times (ADR-0016).
    const QVariantMap before = score.repeatsAt(0);
    const bool start = !before.value(QStringLiteral("start")).toBool();
    const int times = before.value(QStringLiteral("times")).toInt() == 3 ? 4 : 3;
    score.setRepeats(0, {{QStringLiteral("start"), start}, {QStringLiteral("times"), times}});
    CHECK(score.repeatsAt(0).value(QStringLiteral("start")).toBool() == start);
    CHECK(score.repeatsAt(0).value(QStringLiteral("times")).toInt() == times);
    CHECK(score.undoName() == ScoreDocument::tr("Change repeats"));
    REQUIRE(song.laidOut());

    // Other endings, beside the repeat.
    const QVariantList first{1, 2};
    const QVariantList endings =
        before.value(QStringLiteral("endings")).toList() == first ? QVariantList{2, 3} : first;
    score.setRepeats(0, {{QStringLiteral("endings"), endings}});
    CHECK(score.repeatsAt(0).value(QStringLiteral("endings")).toList() == endings);
    CHECK(score.repeatsAt(0).value(QStringLiteral("times")).toInt() == times);

    // The double barline (ADR-0103) toggles on its own.
    const bool doubleBar = !score.repeatsAt(0).value(QStringLiteral("doubleBar")).toBool();
    score.setRepeats(0, {{QStringLiteral("doubleBar"), doubleBar}});
    CHECK(score.repeatsAt(0).value(QStringLiteral("doubleBar")).toBool() == doubleBar);
    CHECK(score.repeatsAt(0).value(QStringLiteral("endings")).toList() == endings);
    CHECK(score.undoName() == ScoreDocument::tr("Change barline"));
    score.undo();
    score.undo();
    score.undo();
    REQUIRE(song.laidOut());
    CHECK(score.repeatsAt(0) == before);
    CHECK(song.unchanged());
}

TEST_CASE("editing: a section is named trimmed, and the song string marks where it starts") {
    const char* source = GENERATE(from_range(kSongsToEdit));
    INFO(source);
    SongToEdit song(source);
    ScoreDocument& score = song.score;

    // From the measure popup (ADR-0062).
    const QString before = score.sectionAt(0);
    const QString name =
        before == QStringLiteral("Chorus") ? QStringLiteral("Verse") : QStringLiteral("Chorus");
    score.setSection(0, QStringLiteral("  ") + name + QStringLiteral(" "));
    CHECK(score.sectionAt(0) == name);
    CHECK(score.undoName() == ScoreDocument::tr("Change section"));
    REQUIRE(song.laidOut());
    // Where it first plays: at the start.
    const QVariantList marks = score.sectionMarks();
    REQUIRE_FALSE(marks.isEmpty());
    CHECK(marks.front().toMap().value(QStringLiteral("name")).toString() == name);
    CHECK(marks.front().toMap().value(QStringLiteral("seconds"), -1.0).toDouble() == 0.0);
    score.undo();
    REQUIRE(song.laidOut());
    CHECK(score.sectionAt(0) == before);
    CHECK(song.unchanged());
}

TEST_CASE("editing: a new measure repeats the one before, and taking the sign away writes it out") {
    const char* source = GENERATE(from_range(kSongsToEdit));
    INFO(source);
    SongToEdit song(source);
    ScoreDocument& score = song.score;
    CaretEditor& editor = song.editor;

    // From the measure popup (ADR-0102).
    score.insertMeasure(true);
    editor.setMeasureRepeat(1);
    CHECK(editor.caretRepeat() == 1);
    CHECK(score.undoName() == ScoreDocument::tr("Repeat measure"));
    editor.setMeasureRepeat(0);
    CHECK(editor.caretRepeat() == 0);
    CHECK(score.undoName() == ScoreDocument::tr("Write out measure repeat"));
    REQUIRE(song.laidOut());
    score.undo();
    score.undo();
    score.undo();
    REQUIRE(song.laidOut());
    CHECK(song.unchanged());
}

TEST_CASE("editing: a tempo and a triplet feel from the second measure leave the first's") {
    const char* source = GENERATE(from_range(kSongsToEdit));
    INFO(source);
    SongToEdit song(source);
    ScoreDocument& score = song.score;
    REQUIRE(score.measureCount() >= 2);

    // From the measure popup (ADR-0042).
    const QVariantMap first = score.tempoAt(0);
    score.setTempoFrom(1, 90);
    CHECK(score.tempoAt(1).value(QStringLiteral("bpm")).toInt() == 90);
    CHECK(score.tempoAt(1).value(QStringLiteral("own")).toBool());
    CHECK(score.undoName() == ScoreDocument::tr("Change tempo"));
    CHECK(score.tempoAt(0) == first);
    // Gradual to the next change (ADR-0082), keeping its tempo.
    score.setTempoGradual(1, true);
    CHECK(score.tempoAt(1).value(QStringLiteral("gradual")).toBool());
    CHECK(score.tempoAt(1).value(QStringLiteral("bpm")).toInt() == 90);
    CHECK(score.undoName() == ScoreDocument::tr("Change tempo"));
    REQUIRE(song.laidOut());

    // Taken away again.
    score.setTempoFrom(1, 0);
    CHECK_FALSE(score.tempoAt(1).value(QStringLiteral("own")).toBool());
    // The triplet feel (ADR-0104) from the second measure on.
    const int feelBefore = score.tripletFeelAt(0);
    const int feel = score.tripletFeelAt(1) == 1 ? 3 : 1;
    score.setTripletFeelFrom(1, feel);
    CHECK(score.tripletFeelAt(1) == feel);
    CHECK(score.tripletFeelAt(0) == feelBefore);
    CHECK(score.undoName() == ScoreDocument::tr("Change triplet feel"));
    REQUIRE(song.undoAll());
    CHECK(song.unchanged());
}

TEST_CASE("editing: the first measure can be gradual, and a tempo keeps its decimals") {
    const char* source = GENERATE(from_range(kSongsToEdit));
    INFO(source);
    SongToEdit song(source);
    ScoreDocument& score = song.score;

    score.setTempoGradual(0, true);
    CHECK(score.tempoAt(0).value(QStringLiteral("gradual")).toBool());
    score.setTempoFrom(1, 92.5);
    CHECK(score.undoName() == ScoreDocument::tr("Change tempo"));
    // The window shows 93; asking for 93 is a change from 92.5.
    score.setTempoFrom(1, 93);
    score.undo();
    score.setTempoFrom(1, 93);
    REQUIRE(song.undoAll());
    CHECK(song.unchanged());
}

TEST_CASE("editing: a capo a fret higher keeps the frets, and taking it off keeps the sound") {
    const char* source = GENERATE(from_range(kSongsToEdit));
    INFO(source);
    SongToEdit song(source);
    ScoreDocument& score = song.score;

    // The first track's tuning from the song panel (ADR-0046).
    const QVariantMap before = score.trackTuning(0);
    REQUIRE(before.value(QStringLiteral("fretted")).toBool());
    const QString notes = before.value(QStringLiteral("notes")).toString();
    const int capo = before.value(QStringLiteral("capo")).toInt() + 1;
    score.setTrackTuning(0, notes, capo, true);
    CHECK(score.trackTuning(0).value(QStringLiteral("notes")).toString() == notes);
    CHECK(score.trackTuning(0).value(QStringLiteral("capo")).toInt() == capo);
    CHECK(score.undoName() == ScoreDocument::tr("Change tuning"));
    REQUIRE(song.laidOut());

    // By its preset when it has one, else by its notes.
    const QString preset = before.value(QStringLiteral("preset")).toString();
    score.setTrackTuning(0, preset.isEmpty() ? notes : preset, 0, false);
    CHECK(score.trackTuning(0).value(QStringLiteral("notes")).toString() == notes);
    CHECK(score.trackTuning(0).value(QStringLiteral("capo")).toInt() == 0);
    score.undo();
    score.undo();
    REQUIRE(song.laidOut());
    CHECK(score.trackTuning(0) == before);
    CHECK(song.unchanged());
}

TEST_CASE("editing: a tuning tried step by step is one undo step (ADR-0495)") {
    SongToEdit song("guitar-techniques.gp");
    ScoreDocument& score = song.score;
    const QVariantMap before = score.trackTuning(0);
    const auto notes = [&score] {
        return score.trackTuning(0).value(QStringLiteral("notes")).toString();
    };
    CHECK(score.retuned().isEmpty());
    REQUIRE(score.turnString(0, 6, -1, true));
    const QString lower = notes();
    CHECK_FALSE(lower == before.value(QStringLiteral("notes")).toString());
    CHECK(score.retuned().value(QStringLiteral("moved")).toInt() > 0);
    REQUIRE(score.turnString(0, 6, -1, true));
    CHECK_FALSE(notes() == lower);
    // Back up and the other way of keeping the notes: still the same step.
    REQUIRE(score.turnString(0, 6, 1, true));
    CHECK(notes() == lower);
    REQUIRE(score.retune(0, notes(), 0, false));
    CHECK(score.undoName() == ScoreDocument::tr("Change tuning"));
    score.undo();
    CHECK(score.trackTuning(0) == before);
    CHECK(song.unchanged());
    CHECK(score.retuned().isEmpty());

    // Another edit in between ends the step.
    REQUIRE(score.turnString(0, 6, -1, true));
    score.setTrackName(0, QStringLiteral("Lead"));
    CHECK(score.retuned().isEmpty());
    REQUIRE(score.turnString(0, 6, -1, true));
    score.undo();
    CHECK(notes() == lower);
    // A string and a track that are not there.
    CHECK_FALSE(score.turnString(0, 9, -1, true));
    CHECK_FALSE(score.turnString(9, 1, -1, true));
}

TEST_CASE("editing: a tuning from the second measure on, and the change taken away again") {
    const char* source = GENERATE(from_range(kSongsToEdit));
    INFO(source);
    SongToEdit song(source);
    ScoreDocument& score = song.score;
    REQUIRE(score.measureCount() >= 2);
    QStringList failures;
    QObject::connect(&score, &ScoreDocument::editFailed,
                     [&failures](const QString& message) { failures.append(message); });

    // From the measure popup (ADR-0201): every string a semitone lower from
    // the caret's measure on, the frets kept.
    score.caretToMeasure(1);
    const QVariantMap before = score.caretTuning();
    REQUIRE(before.value(QStringLiteral("fretted")).toBool());
    CHECK_FALSE(before.value(QStringLiteral("own")).toBool());
    CHECK_FALSE(before.value(QStringLiteral("first")).toBool());
    const QString notes = before.value(QStringLiteral("notes")).toString();
    const std::optional<Tuning> tuning = Tuning::parse(notes.toStdString());
    REQUIRE(tuning);
    CHECK(before.value(QStringLiteral("strings")).toInt() == tuning->stringCount());
    QStringList lower;
    for (int string = tuning->stringCount(); string >= 1; --string) {
        lower << QString::fromStdString(
            Pitch::fromMidi(tuning->openString(string).midiNumber() - 1, SpellingPreference::Flats)
                .toString());
    }
    const Caret caret = score.caret();
    const QVariantMap first =
        score.tuningAt(static_cast<int>(caret.track), static_cast<int>(caret.staff), 0);
    score.setCaretTuning(lower.join(QLatin1Char(' ')), true);
    CHECK(failures.isEmpty());
    const QVariantMap lowered = score.caretTuning();
    CHECK(lowered.value(QStringLiteral("notes")).toString() == lower.join(QLatin1Char(' ')));
    CHECK(lowered.value(QStringLiteral("own")).toBool());
    CHECK(score.undoName() == ScoreDocument::tr("Change tuning"));
    CHECK(score.tuningAt(static_cast<int>(caret.track), static_cast<int>(caret.staff), 0) == first);
    REQUIRE(song.laidOut());

    // Another number of strings is refused; the song stays.
    score.setCaretTuning(QStringLiteral("E1 A1 D2 G2 B2 E3 A3 D4 G4"), false);
    CHECK(failures.size() == 1);
    CHECK(score.caretTuning() == lowered);

    // The cross takes the change away: the measures go back to the tuning
    // before, their frets kept again.
    score.setCaretTuning(QString(), true);
    CHECK(score.caretTuning() == before);
    REQUIRE(song.laidOut());
    REQUIRE(song.undoAll());
    CHECK(song.unchanged());
}

TEST_CASE("editing: two measures selected are copied, pasted before the caret's and transposed") {
    const char* source = GENERATE(from_range(kSongsToEdit));
    INFO(source);
    SongToEdit song(source);
    ScoreDocument& score = song.score;
    const int length = score.measureCount();
    REQUIRE(length > 1);

    // Shift+Right, or Shift+Left on the last measure (ADR-0036): the page
    // tints both, and the status says so.
    const bool last = score.caretMeasure() + 1 >= length;
    score.extendSelection(last ? -1 : 1);
    REQUIRE(score.hasSelection());
    CHECK(score.selectionLast() == score.selectionFirst() + 1);
    CHECK(song.editor.caretStatus().startsWith(CaretEditor::tr("Measures %1-%2 selected")
                                                   .arg(score.selectionFirst() + 1)
                                                   .arg(score.selectionLast() + 1)));

    // Copied, let go, and pasted as new measures before the caret's, which
    // end up selected.
    score.copy();
    CHECK(score.canPaste());
    score.clearSelection();
    const int at = score.caretMeasure();
    score.paste(true);
    REQUIRE(song.laidOut());
    CHECK(score.measureCount() == length + 2);
    CHECK(score.hasSelection());
    CHECK(score.selectionFirst() == at);
    CHECK(score.selectionLast() == at + 1);

    score.transposeSelection(2);
    REQUIRE(song.laidOut());
    CHECK(score.undoName() == ScoreDocument::tr("Transpose"));
    // Escape lets go of them.
    score.clearSelection();
    CHECK_FALSE(score.hasSelection());
    score.undo();
    score.undo();
    REQUIRE(song.laidOut());
    CHECK(score.measureCount() == length);
    CHECK(song.unchanged());
}

TEST_CASE(
    "editing: a fader is heard before it is let go, and a mix set is one edit playback keeps") {
    const char* source = GENERATE(from_range(kSongsToEdit));
    INFO(source);
    SongToEdit song(source);
    ScoreDocument& score = song.score;
    const auto sequence = score.sequence();
    const auto tracks = static_cast<std::size_t>(score.tracks().size());

    // The mixer (ADR-0039): a fader moved is previewed, not an edit.
    const std::pair<std::size_t, ghostnote::core::TrackMix> moved{0, {.volume = 0.25, .pan = 0.5}};
    score.previewTrackMixes({&moved, 1});
    REQUIRE(score.previewMixes().size() == tracks);
    CHECK(score.previewMixes().front().volume == 0.25);
    CHECK_FALSE(score.modified());

    // Let go: one edit, neither drawn nor sequenced (ADR-0111), and
    // playback goes on with the sequence it has.
    const std::uint64_t layouts = score.layoutWork().asked;
    const std::uint64_t sequences = score.sequenceWork().asked;
    score.setTrackMix(0, 0.25, -0.5, false, true);
    CHECK(score.layoutWork().asked == layouts);
    CHECK(score.sequenceWork().asked == sequences);
    const QVariantMap first = score.tracks().front().toMap();
    CHECK(first.value(QStringLiteral("volume")).toDouble() == 0.25);
    CHECK(first.value(QStringLiteral("pan")).toDouble() == -0.5);
    CHECK(first.value(QStringLiteral("solo")).toBool());
    CHECK(score.undoName() == ScoreDocument::tr("Change mix"));
    CHECK(score.sequence() == sequence);
    REQUIRE(song.laidOut());
    // The solo silences the other tracks.
    const QVariantList mixed = score.tracks();
    CHECK((mixed.size() < 2 || !mixed.at(1).toMap().value(QStringLiteral("audible")).toBool()));

    score.undo();
    REQUIRE(song.laidOut());
    CHECK_FALSE(score.tracks().front().toMap().value(QStringLiteral("solo")).toBool());
    CHECK(song.unchanged());
}

TEST_CASE("editing: the track list is built once for each state of the song, however many read "
          "it") {
    // The song panel's model, each of its rows, the sound menus and every
    // property bound to tracks() read it after an edit: one edit builds it
    // once, its undo once more, and reading it again builds nothing.
    const char* source = GENERATE(from_range(kSongsToEdit));
    INFO(source);
    SongToEdit song(source);
    ScoreDocument& score = song.score;
    const auto volume = [&score] {
        return score.tracks().front().toMap().value(QStringLiteral("volume")).toDouble();
    };
    const double opened = volume();
    const int built = score.trackListBuilds();
    const auto readByEveryRow = [&score] {
        for (int row = 0; row < 21; ++row) {
            CHECK_FALSE(score.tracks().isEmpty());
        }
    };
    readByEveryRow();
    CHECK(score.trackListBuilds() == built);

    score.setTrackMix(0, 0.25, -0.5, false, false);
    readByEveryRow();
    CHECK(score.trackListBuilds() == built + 1);
    CHECK(volume() == 0.25);

    score.undo();
    readByEveryRow();
    CHECK(score.trackListBuilds() == built + 2);
    CHECK(volume() == opened);
    REQUIRE(song.laidOut());
    CHECK(score.trackListBuilds() == built + 2);
    CHECK(song.unchanged());
}

TEST_CASE("editing: multitrack visibility and active track focus") {
    Editing editing;
    ScoreDocument& score = editing.score;
    score.addTrack(QStringLiteral("electric-bass"));
    score.addTrack(QStringLiteral("piano"));
    REQUIRE(score.trackNames().size() == 3);
    REQUIRE(settle([&] { return score.caretPage() >= 0; }));

    // Toggling multitrack on and off remembers the previous single track.
    score.setTrack(1);
    CHECK_FALSE(score.multiTrack());
    CHECK(score.visibleTrackCount() == 1);
    CHECK(score.trackVisible(1));
    CHECK_FALSE(score.trackVisible(0));

    score.setMultiTrack(true);
    CHECK(score.multiTrack());
    CHECK(score.track() == ScoreDocument::kAllTracks);
    CHECK(score.visibleTrackCount() == 3);

    score.setMultiTrack(false);
    CHECK_FALSE(score.multiTrack());
    CHECK(score.track() == 1);

    // Showing another track from single-track view promotes to a two-track comparison.
    score.setTrackVisible(2, true);
    CHECK(score.multiTrack());
    CHECK(score.visibleTrackCount() == 2);
    CHECK_FALSE(score.trackVisible(0));
    CHECK(score.trackVisible(1));
    CHECK(score.trackVisible(2));

    // Hiding the caret's track moves the caret to a visible track, and the last
    // visible track cannot be hidden.
    score.focusTrack(1);
    CHECK(score.multiTrack());
    CHECK(score.caretTrack() == 1);
    score.toggleTrackVisible(1);
    CHECK(score.visibleTrackCount() == 1);
    CHECK_FALSE(score.trackVisible(1));
    CHECK(score.trackVisible(2));
    CHECK(score.caretTrack() == 2);
    score.toggleTrackVisible(2);
    CHECK(score.visibleTrackCount() == 1);
    CHECK(score.trackVisible(2));

    // Focusing a hidden track in multitrack keeps multitrack on, reveals it,
    // and moves the caret there.
    score.focusTrack(0);
    CHECK(score.multiTrack());
    CHECK(score.trackVisible(0));
    CHECK(score.caretTrack() == 0);

    score.showAllTracks();
    CHECK(score.multiTrack());
    CHECK(score.visibleTrackCount() == 3);
}

TEST_CASE("editing: seen one at a time, showing a track chosen before loses none") {
    Editing editing;
    ScoreDocument& score = editing.score;
    for (const char* preset : {"electric-bass", "piano", "acoustic-guitar"}) {
        score.addTrack(QString::fromLatin1(preset));
    }
    score.showAllTracks();
    score.setTrackVisible(0, false);
    score.setTrack(1);
    score.setTrackVisible(2, true);
    CHECK(score.multiTrack());
    CHECK(score.visibleTrackCount() == 3);
    CHECK_FALSE(score.trackVisible(0));

    // One that was not among them: the two of them.
    score.setTrack(1);
    score.setTrackVisible(0, true);
    CHECK(score.visibleTrackCount() == 2);
    CHECK(score.trackVisible(0));
    CHECK(score.trackVisible(1));
}

TEST_CASE("editing: one track alone or every track, and back to those before") {
    Editing editing;
    ScoreDocument& score = editing.score;
    for (const char* preset : {"electric-bass", "piano", "acoustic-guitar"}) {
        score.addTrack(QString::fromLatin1(preset));
    }
    REQUIRE(settle([&] { return score.caretPage() >= 0; }));
    const auto shown = [&score] {
        QList<int> tracks;
        for (int t = 0; t < static_cast<int>(score.trackNames().size()); ++t) {
            if (score.trackVisible(t)) {
                tracks << t;
            }
        }
        return tracks;
    };
    const auto marked = [&score](int track) {
        return score.tracks().at(track).toMap().value(QStringLiteral("marked")).toBool();
    };
    score.showAllTracks();
    score.setTrackVisible(1, false);
    REQUIRE(shown() == QList<int>{0, 2, 3});

    // Alone, and back.
    score.showOnlyTrack(2);
    CHECK(shown() == QList<int>{2});
    CHECK(score.caretTrack() == 2);
    score.showOnlyTrack(2);
    CHECK(shown() == QList<int>{0, 2, 3});

    // Every one, and back; an edit between leaves out a track that went.
    score.toggleAllTracks();
    CHECK(shown() == QList<int>{0, 1, 2, 3});
    score.removeTrack(3);
    score.toggleAllTracks();
    CHECK(shown() == QList<int>{0, 2});

    // With one track at a time, the others stay marked for when they are back.
    score.focusTrack(0);
    score.setMultiTrack(false);
    CHECK(shown() == QList<int>{0});
    CHECK(marked(0));
    CHECK_FALSE(marked(1));
    CHECK(marked(2));
    // One not marked, chosen and shown alone, is marked with them.
    score.setTrack(1);
    CHECK(shown() == QList<int>{1});
    score.setMultiTrack(true);
    CHECK(shown() == QList<int>{0, 1, 2});

    // Hidden, the caret's track leaves the caret to the next one, or to the last.
    score.focusTrack(0);
    score.setTrackVisible(0, false);
    CHECK(score.caretTrack() == 1);
    score.focusTrack(2);
    score.setTrackVisible(2, false);
    CHECK(score.caretTrack() == 1);
}

TEST_CASE("editing: every mute and solo taken back as one step") {
    Editing editing;
    ScoreDocument& score = editing.score;
    score.addTrack(QStringLiteral("electric-bass"));
    score.setTrackMix(0, 0.5, 0.25, true, false);
    score.setTrackMix(1, 0.6, 0.0, false, true);
    score.clearMutesAndSolos();
    for (const std::size_t track : {0U, 1U}) {
        CHECK_FALSE(score.song()->track(track).mix().mute);
        CHECK_FALSE(score.song()->track(track).mix().solo);
    }
    CHECK(score.song()->track(0).mix().volume == 0.5);
    CHECK(score.song()->track(0).mix().pan == 0.25);
    score.undo();
    CHECK(score.song()->track(0).mix().mute);
    CHECK(score.song()->track(1).mix().solo);
    // With none, nothing is done and nothing is left to undo.
    score.redo();
    const auto before = score.song();
    score.clearMutesAndSolos();
    CHECK(score.song() == before);
}

TEST_CASE("editing: voice occupancy, swap, move, clear and status bar") {
    Editing editing;
    ScoreDocument& score = editing.score;
    CaretEditor& editor = editing.editor;
    REQUIRE(settle([&] { return score.caretPage() >= 0; }));

    // Enter one note in voice 1: single voice, no "Voice 1" clutter in status.
    score.typeDigit(5);
    REQUIRE(settle([&] { return !score.busy(); }));
    CHECK(score.caretVoice() == 1);
    CHECK(score.caretOccupiedVoices() == 0b0001);
    CHECK(score.caretMeasureVoiceCount() == 1);
    const QString voice1 = CaretEditor::tr("Voice %1").arg(1);
    CHECK_FALSE(editor.caretStatus().contains(voice1));

    // Add a note in voice 2: measure now has 2 voices, status identifies Voice 1/2.
    score.setCaretVoice(2);
    score.moveCaret(Move::StringDown);
    score.moveCaret(Move::StringDown);
    score.typeDigit(3);
    REQUIRE(settle([&] { return !score.busy(); }));
    CHECK(score.caretOccupiedVoices() == 0b0011);
    CHECK(score.caretMeasureVoiceCount() == 2);

    score.setCaretVoice(1);
    CHECK(editor.caretStatus().contains(voice1));

    // Swap voices 1 and 2, verify undo/redo.
    score.swapVoices(1, 2);
    REQUIRE(settle([&] { return !score.busy(); }));
    CHECK(score.caretOccupiedVoices() == 0b0011);
    score.undo();
    REQUIRE(settle([&] { return !score.busy(); }));

    // Move voice 1 into voice 3 and clear voice 3.
    score.moveCaretVoiceTo(3);
    REQUIRE(settle([&] { return !score.busy(); }));
    CHECK(score.caretVoice() == 3);
    CHECK(score.caretOccupiedVoices() == 0b0110);
    score.clearCaretVoice();
    REQUIRE(settle([&] { return !score.busy(); }));
    CHECK(score.caretOccupiedVoices() == 0b0010);
    CHECK(score.caretMeasureVoiceCount() == 1);
    score.undo();
    REQUIRE(settle([&] { return !score.busy(); }));
    CHECK(score.caretOccupiedVoices() == 0b0110);
}

TEST_CASE("editing: piano roll selection, edits, multi-note batches, and command bridges") {
    using ghostnote::core::NoteEffect;
    using ghostnote::core::RollNoteRef;

    Editing editing;
    ScoreDocument& score = editing.score;
    CaretEditor& editor = editing.editor;

    // 1. Add note via addRollNoteAt -> focuses & selects new note; rollLastDuration_ tracks input.
    score.setInputValue(8); // eighth note
    CHECK(score.rollLastDuration() == ghostnote::core::Duration(NoteValue::Eighth));
    score.addRollNoteAt(0, 0, 0, 0, 0, 1, 52); // E3
    CHECK(score.hasRollSelection());
    CHECK(score.rollSelectionCount() == 1);
    CHECK(score.undoName() == ScoreDocument::tr("Add note"));
    REQUIRE(score.song()->track(0).staff(0).measure(0).voices[0].beats.size() >= 1);
    CHECK(score.song()->track(0).staff(0).measure(0).voices[0].beats[0].duration ==
          ghostnote::core::Duration(NoteValue::Eighth));

    // Add second note at offset 1/4 in measure 0, third note at offset 0 in measure 1.
    score.addRollNoteAt(0, 0, 0, 0, 1, 4, 55); // G3
    score.addRollNoteAt(0, 0, 1, 0, 0, 1, 57); // A3
    REQUIRE(score.rollSelectionCount() == 1);

    // 2. Extend selection via navigateRollNote(Left, true) & multi-note move in 1 undo step.
    score.navigateRollNote(static_cast<int>(ScoreDocument::RollDirection::Left), true);
    CHECK(score.rollSelectionCount() == 2);
    const std::vector<RollNoteRef> selected = score.rollSelection();
    REQUIRE(selected.size() == 2);

    const RollNoteRef anchor = selected.front(); // measure 0 offset 1/4 G3
    score.moveRollNote(static_cast<int>(anchor.track), static_cast<int>(anchor.staff),
                       static_cast<int>(anchor.measure), static_cast<int>(anchor.voice),
                       static_cast<int>(anchor.beat), static_cast<int>(anchor.note), 0, 1, 2, 57);
    // Both G3->A3 (+2) and A3->B3 (+2) moved together by +1/4 in one undo step!
    CHECK(score.rollSelectionCount() == 2);
    CHECK(score.undoName() == ScoreDocument::tr("Move note"));
    score.undo();
    CHECK_FALSE(score.hasRollSelection()); // undo clears roll selection
    score.redo();

    // Re-select both notes at the later offset and verify multi-note resize updates
    // rollLastDuration_.
    const auto m0bLast = score.song()->track(0).staff(0).measure(0).voices[0].beats.size() - 1;
    score.selectRollNote(0, 0, 0, 0, static_cast<int>(m0bLast), 0, false, false);
    score.navigateRollNote(static_cast<int>(ScoreDocument::RollDirection::Right), true);
    REQUIRE(score.rollSelectionCount() == 2);
    const RollNoteRef resizeAnchor = score.rollSelection().front();
    score.resizeRollNote(static_cast<int>(resizeAnchor.track), static_cast<int>(resizeAnchor.staff),
                         static_cast<int>(resizeAnchor.measure),
                         static_cast<int>(resizeAnchor.voice), static_cast<int>(resizeAnchor.beat),
                         static_cast<int>(resizeAnchor.note), 1, 4);
    CHECK(score.rollLastDuration() == ghostnote::core::Duration(NoteValue::Quarter));
    CHECK(score.undoName() == ScoreDocument::tr("Resize note"));

    // 3. Bridge transposeSelection & copy/paste & CaretEditor::toggleEffect over rollSelection_.
    score.transposeSelection(1);
    CHECK(score.rollSelectionCount() == 2);
    CHECK(score.undoName() == ScoreDocument::tr("Transpose"));

    score.copy();
    CHECK(score.canPaste());

    editor.toggleEffect(static_cast<int>(NoteEffect::PalmMute));
    CHECK(score.rollSelectionCount() == 2);
    for (const RollNoteRef& ref : score.rollSelection()) {
        CHECK(score.song()
                  ->track(ref.track)
                  .staff(ref.staff)
                  .measure(ref.measure)
                  .voices[ref.voice]
                  .beats[ref.beat]
                  .notes[ref.note]
                  .effects.palmMute);
    }

    // Multi-note string shift as 1 undo step, and chooseFrets bridge.
    int failedCount = 0;
    QObject::connect(&score, &ScoreDocument::editFailed, [&](const QString&) { ++failedCount; });
    score.shiftRollString(true);
    CHECK(score.rollSelectionCount() == 2);
    score.chooseFrets();

    // Multi-note delete in 1 undo step, plus undo restoration.
    score.removeRollSelection();
    CHECK_FALSE(score.hasRollSelection());
    CHECK(score.undoName() == ScoreDocument::tr("Delete note"));
    score.undo();
    // Measure 1 had a leading quarter rest at offset 0 (beat 0) before the moved note (beat 1).
    REQUIRE(score.song()->track(0).staff(0).measure(1).voices[0].beats.size() >= 2);
    CHECK(score.song()->track(0).staff(0).measure(1).voices[0].beats[1].notes.size() == 1);

    // Selection clearing on non-roll moves & clearSelection.
    score.selectRollNote(0, 0, 0, 0, 0, 0, false, false);
    CHECK(score.hasRollSelection());
    score.moveCaret(Move::NextBeat);
    CHECK_FALSE(score.hasRollSelection());

    score.selectRollNote(0, 0, 0, 0, 0, 0, false, false);
    CHECK(score.hasRollSelection());
    score.clearSelection();
    CHECK_FALSE(score.hasRollSelection());

    // Refusal emits editFailed.
    score.selectRollNote(0, 0, 0, 0, 0, 0, false, false);
    score.transposeSelection(100);
    CHECK(failedCount >= 1);
}

TEST_CASE("editing: per-note velocity set, multi-note shift, custom check, and reset") {
    using ghostnote::core::Dynamic;
    using ghostnote::core::NoteVelocity;
    using ghostnote::core::RollNoteRef;
    using ghostnote::core::VelocityMode;

    Editing editing;
    ScoreDocument& score = editing.score;

    int customVelocitySignals = 0;
    QObject::connect(&score, &ScoreDocument::customVelocityChanged,
                     [&] { ++customVelocitySignals; });

    // Enter notes on beats 0..2 of measure 0 and beat 0 of measure 1.
    score.addRollNoteAt(0, 0, 0, 0, 0, 1, 52); // E3 (dynamic mf = 80)
    score.addRollNoteAt(0, 0, 0, 0, 1, 4, 55); // G3 (dynamic mf = 80)
    score.addRollNoteAt(0, 0, 0, 0, 1, 2, 57); // A3 (dynamic mf = 80)
    score.addRollNoteAt(0, 0, 1, 0, 0, 1, 59); // B3 (dynamic mf = 80)
    score.clearRollSelection();
    CHECK_FALSE(score.hasCustomSelectedVelocity());
    CHECK(customVelocitySignals > 0);

    // 1. Single-note setRollNoteVelocity clamps 1..127 and treats repeats/no-ops as zero undo
    // steps.
    score.setRollNoteVelocity(0, 0, 0, 0, 0, 0, 200);
    CHECK(score.undoName() == ScoreDocument::tr("Change note velocity"));
    CHECK(editing.beats(0)[0].notes[0].effects.velocity ==
          NoteVelocity{.mode = VelocityMode::Value, .value = 127});
    CHECK_FALSE(score.hasCustomSelectedVelocity()); // caret is still on measure 1 beat 0
    REQUIRE(editing.beats(0)[0].notes[0].position.has_value());
    score.caretToNote(0, 0, 0, 0, 0, editing.beats(0)[0].notes[0].position->string);
    CHECK(score.hasCustomSelectedVelocity()); // caret moved to beat 0

    const auto songAt127 = *score.song();
    score.setRollNoteVelocity(0, 0, 0, 0, 0, 0, 127); // no-op
    CHECK(*score.song() == songAt127);

    score.setRollNoteVelocity(0, 0, 0, 0, 1, 0, -5); // clamps to 1
    CHECK(editing.beats(0)[1].notes[0].effects.velocity ==
          NoteVelocity{.mode = VelocityMode::Value, .value = 1});

    // Invalid note index emits editFailed.
    const auto failuresBefore = editing.failures.size();
    score.setRollNoteVelocity(0, 0, 0, 0, 0, 99, 70);
    CHECK(editing.failures.size() == failuresBefore + 1);

    // 2. Multi-note roll selection shifts all selected notes together in ONE undo step.
    score.selectRollNote(0, 0, 0, 0, 0, 0, false, false);
    score.selectRollNote(0, 0, 0, 0, 1, 0, false, true);
    score.selectRollNote(0, 0, 0, 0, 2, 0, false, true);
    REQUIRE(score.rollSelectionCount() == 3);

    // Beat 2 has 80; drag Beat 2 -> 95 (delta = +15): Beat 0 stays 127, Beat 1 -> 16, Beat 2 -> 95.
    score.setRollNoteVelocity(0, 0, 0, 0, 2, 0, 95);
    CHECK(editing.beats(0)[0].notes[0].effects.velocity ==
          NoteVelocity{.mode = VelocityMode::Value, .value = 127});
    CHECK(editing.beats(0)[1].notes[0].effects.velocity ==
          NoteVelocity{.mode = VelocityMode::Value, .value = 16});
    CHECK(editing.beats(0)[2].notes[0].effects.velocity ==
          NoteVelocity{.mode = VelocityMode::Value, .value = 95});

    // Single undo reverts all three together.
    score.undo();
    CHECK(editing.beats(0)[1].notes[0].effects.velocity ==
          NoteVelocity{.mode = VelocityMode::Value, .value = 1});
    CHECK_FALSE(editing.beats(0)[2].notes[0].effects.velocity.isCustom());
    score.redo();

    // 3. Reset via resetNoteVelocityAt on multi-note roll selection resets all selected notes in 1
    // step.
    score.selectRollNote(0, 0, 0, 0, 0, 0, false, false);
    score.selectRollNote(0, 0, 0, 0, 1, 0, false, true);
    score.selectRollNote(0, 0, 0, 0, 2, 0, false, true);
    REQUIRE(score.rollSelectionCount() == 3);
    CHECK(score.hasCustomSelectedVelocity());

    score.resetNoteVelocityAt(0, 0, 0, 0, 1, 0);
    CHECK_FALSE(editing.beats(0)[0].notes[0].effects.velocity.isCustom());
    CHECK_FALSE(editing.beats(0)[1].notes[0].effects.velocity.isCustom());
    CHECK_FALSE(editing.beats(0)[2].notes[0].effects.velocity.isCustom());
    CHECK_FALSE(score.hasCustomSelectedVelocity());
    score.undo();
    CHECK(editing.beats(0)[2].notes[0].effects.velocity ==
          NoteVelocity{.mode = VelocityMode::Value, .value = 95});

    // 4. Reset via resetSelectedVelocities() on roll selection.
    score.selectRollNote(0, 0, 0, 0, 0, 0, false, false);
    score.selectRollNote(0, 0, 0, 0, 2, 0, false, true);
    score.resetSelectedVelocities();
    CHECK_FALSE(editing.beats(0)[0].notes[0].effects.velocity.isCustom());
    CHECK_FALSE(editing.beats(0)[2].notes[0].effects.velocity.isCustom());
    // Beat 1 was not in rollSelection_, so its custom velocity stays.
    CHECK(editing.beats(0)[1].notes[0].effects.velocity.isCustom());

    // 5. Measure selection checks and resets both beat notes and grace notes in ONE undo step.
    score.clearRollSelection();
    score.setRollNoteVelocity(0, 0, 1, 0, 0, 0, 105);
    REQUIRE(editing.beats(0)[0].notes[0].position.has_value());
    score.caretToNote(0, 0, 0, 0, 0, editing.beats(0)[0].notes[0].position->string);
    putSymbol(score, "grace", "before");
    REQUIRE(!editing.beats(0)[0].graces.empty());
    // Give the grace note a custom velocity directly via Song batch, while measure 1 keeps custom
    // beat note velocity 105.
    {
        ghostnote::core::Song working = *score.song();
        working.track(0)
            .staff(0)
            .measure(0)
            .voices[0]
            .beats[0]
            .graces[0]
            .notes[0]
            .effects.velocity = NoteVelocity{.mode = VelocityMode::Offset, .value = -12};
        REQUIRE(score.executeEdit(
            ghostnote::core::replaceMeasures(*score.song(), working, "Change note velocity")));
    }
    score.caretToNote(0, 0, 0, 0, 2, editing.beats(0)[2].notes[0].position->string);
    CHECK_FALSE(score.hasCustomSelectedVelocity()); // beat 2 is plain dynamic
    score.caretToMeasure(0);
    score.extendSelection(1);
    REQUIRE(score.hasSelection());
    CHECK(score.hasCustomSelectedVelocity());

    score.resetSelectedVelocities();
    CHECK_FALSE(score.hasCustomSelectedVelocity());
    CHECK_FALSE(editing.beats(0)[0].graces[0].notes[0].effects.velocity.isCustom());
    CHECK_FALSE(editing.beats(0)[1].notes[0].effects.velocity.isCustom());
    CHECK_FALSE(editing.beats(1)[0].notes[0].effects.velocity.isCustom());

    // Single undo restores all custom velocities in [0..1] (including grace note).
    score.undo();
    CHECK(editing.beats(0)[0].graces[0].notes[0].effects.velocity ==
          NoteVelocity{.mode = VelocityMode::Offset, .value = -12});
    CHECK(editing.beats(0)[1].notes[0].effects.velocity.isCustom());
    CHECK(editing.beats(1)[0].notes[0].effects.velocity ==
          NoteVelocity{.mode = VelocityMode::Value, .value = 105});

    // 6. Caret reset (no roll selection, no measure selection).
    score.clearSelection();
    score.caretToNote(0, 0, 1, 0, 0, editing.beats(1)[0].notes[0].position->string);
    CHECK(score.hasCustomSelectedVelocity());
    score.resetSelectedVelocities();
    CHECK_FALSE(editing.beats(1)[0].notes[0].effects.velocity.isCustom());
    CHECK_FALSE(score.hasCustomSelectedVelocity());
    // No-op reset at caret leaves zero undo step.
    const auto beforeNoop = *score.song();
    score.resetSelectedVelocities();
    CHECK(*score.song() == beforeNoop);
}

TEST_CASE("editing: scaleSelectedVelocities, offsetSelectedVelocities, and applyRollVelocities",
          "[app]") {
    using ghostnote::core::NoteVelocity;
    using ghostnote::core::RollNoteRef;
    using ghostnote::core::VelocityMode;

    Editing editing;
    ScoreDocument& score = editing.score;

    // Populate measure 0 (beats 0, 1, 2) and measure 1 (beat 0). Default dynamic mf = 80.
    score.addRollNoteAt(0, 0, 0, 0, 0, 1, 52);
    score.addRollNoteAt(0, 0, 0, 0, 1, 4, 55);
    score.addRollNoteAt(0, 0, 0, 0, 1, 2, 57);
    score.addRollNoteAt(0, 0, 1, 0, 0, 1, 59);
    score.clearRollSelection();

    // 1. No-op parameter validation (zero undo steps).
    const auto baseline = *score.song();
    score.scaleSelectedVelocities(100.0);
    score.scaleSelectedVelocities(0.0);
    score.scaleSelectedVelocities(-50.0);
    score.scaleSelectedVelocities(std::numeric_limits<double>::quiet_NaN());
    score.scaleSelectedVelocities(std::numeric_limits<double>::infinity());
    score.offsetSelectedVelocities(0);
    CHECK(*score.song() == baseline);

    // 2. Caret target (no roll selection, no measure selection).
    REQUIRE(editing.beats(0)[0].notes[0].position.has_value());
    score.caretToNote(0, 0, 0, 0, 0, editing.beats(0)[0].notes[0].position->string);
    score.offsetSelectedVelocities(10); // 80 + 10 = 90
    CHECK(score.undoName() == ScoreDocument::tr("Offset velocities"));
    CHECK(editing.beats(0)[0].notes[0].effects.velocity ==
          NoteVelocity{.mode = VelocityMode::Value, .value = 90});
    CHECK_FALSE(editing.beats(0)[1].notes[0].effects.velocity.isCustom());

    score.scaleSelectedVelocities(110.0); // round(90 * 1.1) = 99
    CHECK(score.undoName() == ScoreDocument::tr("Scale velocities"));
    CHECK(editing.beats(0)[0].notes[0].effects.velocity ==
          NoteVelocity{.mode = VelocityMode::Value, .value = 99});
    score.undo();
    CHECK(editing.beats(0)[0].notes[0].effects.velocity ==
          NoteVelocity{.mode = VelocityMode::Value, .value = 90});
    score.undo();
    CHECK(*score.song() == baseline);

    // Caret on empty beat / free slot refuses without adding an undo step.
    score.caretToMeasure(2);
    const auto failuresBefore = editing.failures.size();
    score.offsetSelectedVelocities(5);
    CHECK(editing.failures.size() == failuresBefore + 1);
    score.scaleSelectedVelocities(90.0);
    CHECK(editing.failures.size() == failuresBefore + 2);
    CHECK(*score.song() == baseline);

    // 3. Roll selection target: transforms only selected notes in ONE undo step.
    score.setRollNoteVelocity(0, 0, 0, 0, 0, 0, 127);
    score.selectRollNote(0, 0, 0, 0, 0, 0, false, false);
    score.selectRollNote(0, 0, 0, 0, 2, 0, false, true);
    score.setRollNoteVelocity(0, 0, 0, 0, 2, 0, 95); // b0 stays 127, b2 -> 95 (delta +15)
    CHECK(editing.beats(0)[0].notes[0].effects.velocity ==
          NoteVelocity{.mode = VelocityMode::Value, .value = 127});
    CHECK(editing.beats(0)[2].notes[0].effects.velocity ==
          NoteVelocity{.mode = VelocityMode::Value, .value = 95});

    score.scaleSelectedVelocities(90.0); // 127->114, 95->86; b1 untouched
    CHECK(score.undoName() == ScoreDocument::tr("Scale velocities"));
    CHECK(editing.beats(0)[0].notes[0].effects.velocity ==
          NoteVelocity{.mode = VelocityMode::Value, .value = 114});
    CHECK_FALSE(editing.beats(0)[1].notes[0].effects.velocity.isCustom());
    CHECK(editing.beats(0)[2].notes[0].effects.velocity ==
          NoteVelocity{.mode = VelocityMode::Value, .value = 86});
    score.undo();
    CHECK(editing.beats(0)[0].notes[0].effects.velocity ==
          NoteVelocity{.mode = VelocityMode::Value, .value = 127});
    CHECK(editing.beats(0)[2].notes[0].effects.velocity ==
          NoteVelocity{.mode = VelocityMode::Value, .value = 95});

    // 4. Measure selection target + clamping 1..127 + saturated no-op zero-undo check.
    score.clearRollSelection();
    score.caretToMeasure(0);
    score.extendSelection(1); // measures 0..1
    REQUIRE(score.hasSelection());
    score.offsetSelectedVelocities(200); // all clamp to 127 in ONE undo step
    CHECK(score.undoName() == ScoreDocument::tr("Offset velocities"));
    CHECK(editing.beats(0)[0].notes[0].effects.velocity ==
          NoteVelocity{.mode = VelocityMode::Value, .value = 127});
    CHECK(editing.beats(0)[1].notes[0].effects.velocity ==
          NoteVelocity{.mode = VelocityMode::Value, .value = 127});
    CHECK(editing.beats(0)[2].notes[0].effects.velocity ==
          NoteVelocity{.mode = VelocityMode::Value, .value = 127});
    CHECK(editing.beats(1)[0].notes[0].effects.velocity ==
          NoteVelocity{.mode = VelocityMode::Value, .value = 127});

    // Saturated ceiling: offsetting +15 when every target is already 127 is a zero-undo no-op.
    const auto allAt127 = *score.song();
    score.offsetSelectedVelocities(15);
    CHECK(*score.song() == allAt127);

    // Saturated floor: offset -200 clamps all to 1, then scaling 50% is a zero-undo no-op.
    score.offsetSelectedVelocities(-200);
    CHECK(editing.beats(0)[1].notes[0].effects.velocity ==
          NoteVelocity{.mode = VelocityMode::Value, .value = 1});
    const auto allAt1 = *score.song();
    score.scaleSelectedVelocities(50.0);
    CHECK(*score.song() == allAt1);

    score.undo(); // back to 127
    CHECK(*score.song() == allAt127);
    score.undo(); // back before measure-selection offset

    // 5. applyRollVelocities deduplicates refs, clamps 1..127, ignores invalid refs, and uses ONE
    //    undo step ("Draw velocity line").
    score.clearSelection();
    const std::array<std::pair<RollNoteRef, int>, 4> updates{{
        {RollNoteRef{.track = 0, .staff = 0, .measure = 0, .voice = 0, .beat = 0, .note = 0}, 50},
        {RollNoteRef{.track = 0, .staff = 0, .measure = 0, .voice = 0, .beat = 0, .note = 0}, 64},
        {RollNoteRef{.track = 0, .staff = 0, .measure = 1, .voice = 0, .beat = 0, .note = 0}, 200},
        {RollNoteRef{.track = 0, .staff = 0, .measure = 0, .voice = 0, .beat = 9, .note = 0}, 90},
    }};
    const auto beforeApply = *score.song();
    score.applyRollVelocities(updates, QStringLiteral("Draw velocity line"));
    CHECK(score.undoName() == ScoreDocument::tr("Draw velocity line"));
    CHECK(editing.beats(0)[0].notes[0].effects.velocity ==
          NoteVelocity{.mode = VelocityMode::Value, .value = 64});
    CHECK(editing.beats(1)[0].notes[0].effects.velocity ==
          NoteVelocity{.mode = VelocityMode::Value, .value = 127});

    // Re-applying identical values creates zero undo step.
    const auto afterApply = *score.song();
    score.applyRollVelocities(updates, QStringLiteral("Draw velocity line"));
    CHECK(*score.song() == afterApply);

    score.undo();
    CHECK(*score.song() == beforeApply);

    // 6. A line over a jump back writes its hairpin on both sides, not on what it jumps over.
    const std::array<std::pair<RollNoteRef, int>, 2> jump{{
        {RollNoteRef{.track = 0, .staff = 0, .measure = 1, .voice = 0, .beat = 0, .note = 0}, 40},
        {RollNoteRef{.track = 0, .staff = 0, .measure = 0, .voice = 0, .beat = 0, .note = 0}, 90},
    }};
    score.drawVelocityLine(jump, 50);
    CHECK(editing.beats(1)[0].effects.hairpin == ghostnote::core::Hairpin::Crescendo);
    CHECK(editing.beats(0)[0].effects.hairpin == ghostnote::core::Hairpin::Crescendo);
    CHECK(editing.beats(0)[1].effects.hairpin == ghostnote::core::Hairpin::None);
    score.undo(); // both, in one step
    CHECK(*score.song() == beforeApply);
}

TEST_CASE("editing: per-note played timing overrides, compound applyRollTimings, and reset",
          "[app]") {
    using ghostnote::core::NoteTiming;
    using ghostnote::core::RollNoteRef;

    Editing editing;
    ScoreDocument& score = editing.score;

    int customTimingSignals = 0;
    QObject::connect(&score, &ScoreDocument::customTimingChanged, [&] { ++customTimingSignals; });

    // Enter notes on measure 0 (beats 0..2) and measure 1 (beat 0).
    score.addRollNoteAt(0, 0, 0, 0, 0, 1, 52); // E3
    score.addRollNoteAt(0, 0, 0, 0, 1, 4, 55); // G3
    score.addRollNoteAt(0, 0, 0, 0, 1, 2, 57); // A3
    score.addRollNoteAt(0, 0, 1, 0, 0, 1, 59); // B3
    score.clearRollSelection();
    CHECK_FALSE(score.hasCustomSelectedTiming());
    CHECK(customTimingSignals > 0);

    // 1. One note's timing: a no-op leaves no undo step.
    timeNote(score, {.beat = 0}, {.startOffset = 90, .playedLength = 500});
    CHECK(score.undoName() == ScoreDocument::tr("Change note timing"));
    CHECK(editing.beats(0)[0].notes[0].effects.timing ==
          NoteTiming{.startOffset = 90, .playedLength = 500});
    CHECK_FALSE(score.hasCustomSelectedTiming()); // caret is on measure 1 beat 0
    REQUIRE(editing.beats(0)[0].notes[0].position.has_value());
    score.caretToNote(0, 0, 0, 0, 0, editing.beats(0)[0].notes[0].position->string);
    CHECK(score.hasCustomSelectedTiming());

    const auto songAfterFirst = *score.song();
    timeNote(score, {.beat = 0}, {.startOffset = 90, .playedLength = 500});
    CHECK(*score.song() == songAfterFirst);

    timeNote(score, {.beat = 0, .note = 99}, {.startOffset = 60, .playedLength = 240}); // no such
    CHECK(*score.song() == songAfterFirst);

    // 2. Tied continuation walk-back + deduplication in applyRollTimings (compound undo step +
    //    RollSelectionScope).
    score.selectRollNote(0, 0, 0, 0, 1, 0, false, false);
    score.selectRollNote(0, 0, 0, 0, 2, 0, false, true);
    REQUIRE(score.rollSelectionCount() == 2);

    const std::array<std::pair<RollNoteRef, NoteTiming>, 3> batchUpdates{{
        {RollNoteRef{.track = 0, .staff = 0, .measure = 0, .voice = 0, .beat = 1, .note = 0},
         NoteTiming{.startOffset = -60, .playedLength = 210}},
        {RollNoteRef{.track = 0, .staff = 0, .measure = 0, .voice = 0, .beat = 1, .note = 0},
         NoteTiming{.startOffset = 45, .playedLength = 360}},
        {RollNoteRef{.track = 0, .staff = 0, .measure = 0, .voice = 0, .beat = 2, .note = 0},
         NoteTiming{.startOffset = -90, .playedLength = 0}},
    }};
    score.applyRollTimings(batchUpdates, QStringLiteral("Change note timing"));
    CHECK(score.undoName() == ScoreDocument::tr("Change note timing"));
    CHECK(score.rollSelectionCount() == 2);
    CHECK(editing.beats(0)[1].notes[0].effects.timing ==
          NoteTiming{.startOffset = 45, .playedLength = 360});
    CHECK(editing.beats(0)[2].notes[0].effects.timing ==
          NoteTiming{.startOffset = -90, .playedLength = 0});
    CHECK(score.hasCustomSelectedTiming());

    // Re-applying identical timings creates zero undo step.
    const auto beforeNoopBatch = *score.song();
    score.applyRollTimings(batchUpdates, QStringLiteral("Change note timing"));
    CHECK(*score.song() == beforeNoopBatch);

    // Single undo reverts both together.
    score.undo();
    CHECK_FALSE(editing.beats(0)[1].notes[0].effects.timing.isCustom());
    CHECK_FALSE(editing.beats(0)[2].notes[0].effects.timing.isCustom());
    score.redo();
    CHECK(editing.beats(0)[1].notes[0].effects.timing.startOffset == 45);
    CHECK(editing.beats(0)[2].notes[0].effects.timing.startOffset == -90);

    // 3. resetSelectedTiming() on roll selection.
    score.selectRollNote(0, 0, 0, 0, 1, 0, false, false);
    score.selectRollNote(0, 0, 0, 0, 2, 0, false, true);
    CHECK(score.hasCustomSelectedTiming());
    score.resetSelectedTiming();
    CHECK(score.undoName() == ScoreDocument::tr("Reset played timing to notation"));
    CHECK_FALSE(editing.beats(0)[1].notes[0].effects.timing.isCustom());
    CHECK_FALSE(editing.beats(0)[2].notes[0].effects.timing.isCustom());
    CHECK_FALSE(score.hasCustomSelectedTiming());
    CHECK(editing.beats(0)[0].notes[0].effects.timing.isCustom()); // beat 0 wasn't selected

    // 4. Measure selection checks and resets beat notes and grace notes in ONE undo step.
    score.clearRollSelection();
    timeNote(score, {.measure = 1}, {.startOffset = 120, .playedLength = 400});
    REQUIRE(editing.beats(0)[1].notes[0].position.has_value());
    score.caretToNote(0, 0, 0, 0, 1, editing.beats(0)[1].notes[0].position->string);
    putSymbol(score, "grace", "before");
    REQUIRE(!editing.beats(0)[1].graces.empty());
    {
        ghostnote::core::Song working = *score.song();
        working.track(0).staff(0).measure(0).voices[0].beats[1].graces[0].notes[0].effects.timing =
            NoteTiming{.startOffset = -40, .playedLength = 120};
        REQUIRE(score.executeEdit(
            ghostnote::core::replaceMeasures(*score.song(), working, "Change note timing")));
    }
    score.caretToNote(0, 0, 0, 0, 2, editing.beats(0)[2].notes[0].position->string);
    CHECK_FALSE(score.hasCustomSelectedTiming());
    score.caretToMeasure(0);
    score.extendSelection(1);
    REQUIRE(score.hasSelection());
    CHECK(score.hasCustomSelectedTiming());

    score.resetSelectedTiming();
    CHECK(score.undoName() == ScoreDocument::tr("Reset played timing to notation"));
    CHECK_FALSE(score.hasCustomSelectedTiming());
    CHECK_FALSE(editing.beats(0)[0].notes[0].effects.timing.isCustom());
    CHECK_FALSE(editing.beats(0)[1].graces[0].notes[0].effects.timing.isCustom());
    CHECK_FALSE(editing.beats(1)[0].notes[0].effects.timing.isCustom());

    score.undo();
    CHECK(editing.beats(0)[0].notes[0].effects.timing ==
          NoteTiming{.startOffset = 90, .playedLength = 500});
    CHECK(editing.beats(0)[1].graces[0].notes[0].effects.timing ==
          NoteTiming{.startOffset = -40, .playedLength = 120});
    CHECK(editing.beats(1)[0].notes[0].effects.timing ==
          NoteTiming{.startOffset = 120, .playedLength = 400});

    // 5. Caret reset (no roll selection, no measure selection).
    score.clearSelection();
    score.caretToNote(0, 0, 1, 0, 0, editing.beats(1)[0].notes[0].position->string);
    CHECK(score.hasCustomSelectedTiming());
    score.resetSelectedTiming();
    CHECK(score.undoName() == ScoreDocument::tr("Reset played timing to notation"));
    CHECK_FALSE(editing.beats(1)[0].notes[0].effects.timing.isCustom());
    CHECK_FALSE(score.hasCustomSelectedTiming());

    const auto beforeNoopReset = *score.song();
    score.resetSelectedTiming();
    CHECK(*score.song() == beforeNoopReset);
}

TEST_CASE("editing: quantizePlayedStarts and humanizeSelectedNotes with undo and reset", "[app]") {
    using ghostnote::core::NoteTiming;
    using ghostnote::core::NoteVelocity;
    using ghostnote::core::RollNoteRef;
    using ghostnote::core::VelocityMode;

    Editing editing;
    ScoreDocument& score = editing.score;

    int customTimingSignals = 0;
    int customVelocitySignals = 0;
    QObject::connect(&score, &ScoreDocument::customTimingChanged, [&] { ++customTimingSignals; });
    QObject::connect(&score, &ScoreDocument::customVelocityChanged,
                     [&] { ++customVelocitySignals; });

    // 1. Empty caret / empty measure selection refuse with NothingAtCaret and zero undo steps.
    const auto emptySong = *score.song();
    const auto emptyFailuresBefore = editing.failures.size();
    score.quantizePlayedStarts(1, 16, 1.0, 0.0);
    CHECK(editing.failures.size() == emptyFailuresBefore + 1);
    score.humanizeSelectedNotes(0.35);
    CHECK(editing.failures.size() == emptyFailuresBefore + 2);
    score.caretToMeasure(0);
    score.extendSelection(1);
    score.quantizePlayedStarts(1, 16, 1.0, 0.0);
    CHECK(editing.failures.size() == emptyFailuresBefore + 3);
    score.humanizeSelectedNotes(0.35);
    CHECK(editing.failures.size() == emptyFailuresBefore + 4);
    score.clearSelection();
    CHECK(*score.song() == emptySong);

    // Populate measure 0 beats at 0/1 (1/4), 1/4 (1/4), 1/2 (1/8), and 5/8 (1/8, odd 1/8 slot),
    // plus measure 1 beat 0 (1/4).
    score.addRollNoteAt(0, 0, 0, 0, 0, 1, 52); // beat 0: E3 at 0/1
    score.addRollNoteAt(0, 0, 0, 0, 1, 4, 55); // beat 1: G3 at 1/4
    score.addRollNoteAt(0, 0, 0, 0, 1, 2, 57); // beat 2: A3 at 1/2
    score.resizeRollNote(0, 0, 0, 0, 2, 0, 1, 8);
    score.selectRollNote(0, 0, 0, 0, 2, 0, false, false); // sets rollLastDuration_ = 1/8
    score.addRollNoteAt(0, 0, 0, 0, 5, 8, 59);            // beat 3: B3 at 5/8 (1200 ticks)
    score.addRollNoteAt(0, 0, 1, 0, 0, 1, 60);            // measure 1 beat 0: C4
    score.clearRollSelection();
    REQUIRE(editing.beats(0).size() >= 4);
    REQUIRE(editing.beats(0)[3].notes.size() == 1);

    // 2. Invalid parameters and zero-op calls preserve zero undo steps and emit no refusal.
    const auto baseline = *score.song();
    const auto failuresNow = editing.failures.size();
    score.caretToNote(0, 0, 0, 0, 0, editing.beats(0)[0].notes[0].position->string);
    score.quantizePlayedStarts(0, 16, 1.0, 0.0);
    score.quantizePlayedStarts(1, 0, 1.0, 0.0);
    score.quantizePlayedStarts(1, 16, std::numeric_limits<double>::quiet_NaN(), 0.0);
    score.quantizePlayedStarts(1, 16, 1.0, std::numeric_limits<double>::infinity());
    score.quantizePlayedStarts(1, 16, 1.0, 0.0); // already at 0 offset on grid
    score.humanizeSelectedNotes(std::numeric_limits<double>::quiet_NaN());
    score.humanizeSelectedNotes(std::numeric_limits<double>::infinity());
    score.humanizeSelectedNotes(0.0);
    CHECK(editing.failures.size() == failuresNow);
    CHECK(*score.song() == baseline);

    // 3. Quantize on roll selection preserves rollSelection_, creates one undo step, and supports
    //    partial strength + swing.
    timeNote(score, {.beat = 0},
             {.startOffset = 42, .playedLength = 300}); // beat 0: keep untouched
    timeNote(score, {.beat = 1},
             {.startOffset = 35, .playedLength = 220}); // beat 1 (1/8): 240+35 = 275
    timeNote(score, {.beat = 2},
             {.startOffset = -50, .playedLength = 400}); // beat 2 (1/4): 480-50 = 430
    score.selectRollNote(0, 0, 0, 0, 1, 0, false, false);
    score.selectRollNote(0, 0, 0, 0, 2, 0, false, true);
    REQUIRE(score.rollSelectionCount() == 2);

    // Strength == 0 is a no-op even when selected notes have custom offsets.
    const auto beforeZeroStrength = *score.song();
    score.quantizePlayedStarts(1, 16, 0.0, 0.0);
    CHECK(*score.song() == beforeZeroStrength);

    // Quantize to 1/16 grid at 100% strength, 0% swing: snaps beats 1 & 2 to 0 offset, keeping
    // playedLength intact and leaving beat 0 untouched.
    const int timingSignalsBeforeQuantize = customTimingSignals;
    score.quantizePlayedStarts(1, 16, 1.0, 0.0);
    CHECK(customTimingSignals > timingSignalsBeforeQuantize);
    CHECK(score.undoName() == ScoreDocument::tr("Quantize played starts"));
    CHECK(score.rollSelectionCount() == 2);
    CHECK(editing.beats(0)[0].notes[0].effects.timing ==
          NoteTiming{.startOffset = 42, .playedLength = 300});
    CHECK(editing.beats(0)[1].notes[0].effects.timing ==
          NoteTiming{.startOffset = 0, .playedLength = 220});
    CHECK(editing.beats(0)[2].notes[0].effects.timing ==
          NoteTiming{.startOffset = 0, .playedLength = 400});

    score.undo();
    CHECK(editing.beats(0)[1].notes[0].effects.timing ==
          NoteTiming{.startOffset = 35, .playedLength = 220});
    CHECK(editing.beats(0)[2].notes[0].effects.timing ==
          NoteTiming{.startOffset = -50, .playedLength = 400});
    score.redo();
    CHECK(editing.beats(0)[1].notes[0].effects.timing.startOffset == 0);
    CHECK(editing.beats(0)[2].notes[0].effects.timing.startOffset == 0);

    // 1/8 swung grid (k=5 odd eighth at 5/8, +80 ticks triplet swing) at 50% strength on beat 3.
    score.selectRollNote(0, 0, 0, 0, 3, 0, false, false);
    score.quantizePlayedStarts(1, 8, 0.5, 1.0);
    CHECK(editing.beats(0)[3].notes[0].effects.timing.startOffset == 40);

    // Caret quantization (no roll selection, no measure selection) quantizes beat 0 note.
    score.clearRollSelection();
    score.caretToNote(0, 0, 0, 0, 0, editing.beats(0)[0].notes[0].position->string);
    score.quantizePlayedStarts(1, 16, 1.0, 0.0);
    CHECK(editing.beats(0)[0].notes[0].effects.timing ==
          NoteTiming{.startOffset = 0, .playedLength = 300});

    // Reset back to clean baseline before testing humanize.
    score.caretToMeasure(0);
    score.extendSelection(1);
    score.resetSelectedTiming();
    score.clearSelection();
    REQUIRE_FALSE(score.hasCustomSelectedTiming());
    REQUIRE_FALSE(score.hasCustomSelectedVelocity());

    // 4. Humanize with explicit deterministic seed preserves roll selection, edits timing +
    //    velocity in ONE undo step, and supports reset back to notation.
    score.selectRollNote(0, 0, 0, 0, 0, 0, false, false);
    score.selectRollNote(0, 0, 0, 0, 1, 0, false, true);
    score.selectRollNote(0, 0, 0, 0, 2, 0, false, true);
    score.selectRollNote(0, 0, 0, 0, 3, 0, false, true);
    REQUIRE(score.rollSelectionCount() == 4);

    const int timingSignalsBeforeHumanize = customTimingSignals;
    const int velocitySignalsBeforeHumanize = customVelocitySignals;
    score.humanizeSelectedNotes(0.8, 42);
    CHECK(customTimingSignals > timingSignalsBeforeHumanize);
    CHECK(customVelocitySignals > velocitySignalsBeforeHumanize);
    CHECK(score.undoName() == ScoreDocument::tr("Humanize notes"));
    CHECK(score.rollSelectionCount() == 4);
    CHECK(score.hasCustomSelectedTiming());
    CHECK(score.hasCustomSelectedVelocity());
    for (std::size_t b = 0; b < 4; ++b) {
        CHECK(editing.beats(0)[b].notes[0].effects.timing.playedLength == 0);
    }
    // Unselected measure 1 note stays untouched.
    CHECK_FALSE(editing.beats(1)[0].notes[0].effects.timing.isCustom());
    CHECK_FALSE(editing.beats(1)[0].notes[0].effects.velocity.isCustom());

    const auto humanizedSeed42 = *score.song();
    score.undo();
    CHECK_FALSE(score.hasCustomSelectedTiming());
    CHECK_FALSE(score.hasCustomSelectedVelocity());

    // Re-running with explicit seed 42 reproduces the exact same song state.
    score.selectRollNote(0, 0, 0, 0, 0, 0, false, false);
    score.selectRollNote(0, 0, 0, 0, 1, 0, false, true);
    score.selectRollNote(0, 0, 0, 0, 2, 0, false, true);
    score.selectRollNote(0, 0, 0, 0, 3, 0, false, true);
    score.humanizeSelectedNotes(0.8, 42);
    CHECK(*score.song() == humanizedSeed42);

    // Existing resetSelectedTiming() and resetSelectedVelocities() restore humanized notes back
    // to notation cleanly.
    score.resetSelectedTiming();
    CHECK_FALSE(score.hasCustomSelectedTiming());
    CHECK(score.hasCustomSelectedVelocity());
    score.resetSelectedVelocities();
    CHECK_FALSE(score.hasCustomSelectedVelocity());
    for (std::size_t b = 0; b < 4; ++b) {
        CHECK(editing.beats(0)[b].notes[0].effects.timing == NoteTiming{});
        CHECK(editing.beats(0)[b].notes[0].effects.velocity == NoteVelocity{});
    }

    // 5. Monotonic internal seed (seed == 0) produces distinct variation across repeated calls.
    score.selectRollNote(0, 0, 0, 0, 0, 0, false, false);
    score.selectRollNote(0, 0, 0, 0, 1, 0, false, true);
    score.selectRollNote(0, 0, 0, 0, 2, 0, false, true);
    score.selectRollNote(0, 0, 0, 0, 3, 0, false, true);
    score.humanizeSelectedNotes(0.8);
    const auto firstDefaultSeed = *score.song();
    score.undo();

    score.selectRollNote(0, 0, 0, 0, 0, 0, false, false);
    score.selectRollNote(0, 0, 0, 0, 1, 0, false, true);
    score.selectRollNote(0, 0, 0, 0, 2, 0, false, true);
    score.selectRollNote(0, 0, 0, 0, 3, 0, false, true);
    score.humanizeSelectedNotes(0.8);
    CHECK(*score.song() != firstDefaultSeed);
}

TEST_CASE("app.a tempo with a decimal is told whole") {
    ghostnote::app::ScoreDocument score;
    score.newSong(QStringLiteral("electric-guitar"));
    score.setTempo(97.5);
    CHECK(score.tempo() == 97.5);
    CHECK(score.tempoAt(0).value(QStringLiteral("bpm")).toDouble() == 97.5);
    score.setTempoFrom(2, 132.5);
    CHECK(score.tempoAt(2).value(QStringLiteral("bpm")).toDouble() == 132.5);
}
