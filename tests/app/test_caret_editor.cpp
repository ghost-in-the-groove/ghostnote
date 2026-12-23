// SPDX-License-Identifier: AGPL-3.0-or-later
// CaretEditor (ADR-0128): what is at the caret of a document, read and edited
// through the document it is given.
#include <ghostnote/core/duration.hpp>
#include <ghostnote/core/edit_session.hpp>
#include <ghostnote/core/entry.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/measure.hpp>
#include <ghostnote/core/names.hpp>
#include <ghostnote/core/pitch.hpp>
#include <ghostnote/core/refusal.hpp>

#include "caret_editor.hpp"
#include "score_document.hpp"
#include "songs_to_edit.hpp"
#include "symbols_on.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QObject>
#include <QPointF>
#include <QRectF>
#include <QString>
#include <QStringList>
#include <QTranslator>
#include <QVariantMap>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/generators/catch_generators_range.hpp>

#include <algorithm>
#include <array>
#include <optional>
#include <vector>

namespace {

using ghostnote::app::CaretEditor;
using ghostnote::app::ScoreDocument;
using ghostnote::app::testing::kSongsToEdit;
using ghostnote::app::testing::putSymbol;
using ghostnote::app::testing::SongToEdit;
using ghostnote::app::testing::takeSymbol;
using Move = ScoreDocument::CaretMove;

// How many times the editor said that what is at the caret changed.
struct Changes {
    int count = 0;

    explicit Changes(const CaretEditor& editor) {
        QObject::connect(&editor, &CaretEditor::caretChanged, [this] { ++count; });
    }
};

// The duration of the beat at the caret, if the caret is on one.
std::optional<ghostnote::core::Duration> caretDuration(const ScoreDocument& score) {
    const ghostnote::core::Caret caret = score.caret();
    const ghostnote::core::Voice& voice = score.song()
                                              ->track(caret.track)
                                              .staff(caret.staff)
                                              .measure(caret.measure)
                                              .voices.at(caret.voice);
    return caret.beat < voice.beats.size() ? std::optional(voice.beats[caret.beat].duration)
                                           : std::nullopt;
}

// The drum lane (1 at the top) of the kit piece with General MIDI `key`.
int laneOf(int key) {
    const auto pieces = ghostnote::core::drumPieces();
    const auto found = std::ranges::find(pieces, key, &ghostnote::core::DrumPiece::key);
    return static_cast<int>(found - pieces.begin()) + 1;
}

// Whether what was asked of `score` is laid out, as the window waits for it.
bool laidOut(ScoreDocument& score) {
    const auto done = [&score] {
        return score.status() == ScoreDocument::Status::Ready && !score.busy() &&
               score.pageCount() > 0;
    };
    QElapsedTimer clock;
    clock.start();
    while (!done() && clock.elapsed() < 30000) {
        QCoreApplication::processEvents();
    }
    return done();
}

} // namespace

TEST_CASE("caret editor: without a document it reads an empty beat and edits nothing") {
    CaretEditor editor;
    CHECK(editor.document() == nullptr);
    CHECK(editor.caretStatus().isEmpty());
    CHECK_FALSE(editor.caretFretted());
    CHECK_FALSE(editor.caretOnDrums());
    CHECK_FALSE(editor.fretAtCaret());
    CHECK(editor.pitchesAtCaret().empty());
    CHECK(editor.caretEffects() == 0);
    CHECK(editor.caretVibrato() == 0);
    CHECK(editor.caretChord().isEmpty());
    CHECK(editor.caretVerseCount() == 0);
    CHECK(editor.songChords().isEmpty());

    editor.deleteAtCaret();
    editor.insertRest();
    editor.typeNoteName(0, false);
    editor.toggleEffect(0);
    editor.setVibrato(1);
    editor.setNoteDynamic(2);
    editor.setChordSymbol(QStringLiteral("Am"));
    CHECK(editor.setVerse(0, 0, QStringLiteral("la la")) == 0);
    // What does not depend on a song still answers.
    CHECK(editor.effectCount() == CaretEditor::kEffectCount);
    CHECK_FALSE(editor.effectName(0).isEmpty());
    CHECK(editor.effectForKey(editor.effectKey(0)) == 0);
}

TEST_CASE("caret editor: before a song is open it is as without a document") {
    ScoreDocument score;
    CaretEditor editor;
    editor.setDocument(&score);
    CHECK(editor.document() == &score);
    CHECK(editor.caretStatus().isEmpty());
    CHECK_FALSE(editor.caretFretted());
    editor.toggleEffect(0);
    editor.insertRest();
    CHECK_FALSE(score.modified());
}

TEST_CASE("caret editor: it edits the document's song at the document's caret") {
    ScoreDocument score;
    CaretEditor editor;
    editor.setDocument(&score);
    score.newSong(QStringLiteral("electric-guitar"));
    QStringList failures;
    QObject::connect(&score, &ScoreDocument::editFailed,
                     [&failures](const QString& message) { failures.append(message); });

    REQUIRE(editor.caretFretted());
    score.typeDigit(3);
    CHECK(editor.fretAtCaret() == 3);
    REQUIRE(editor.pitchesAtCaret().size() == 1);

    // An effect of the note and a chord over its beat: each an undo step of the
    // document's.
    editor.setVibrato(1);
    CHECK(editor.caretVibrato() == 1);
    CHECK(score.undoName() == QStringLiteral("Change vibrato"));
    editor.setChordSymbol(QStringLiteral("Am"));
    CHECK(editor.caretChord() == QStringLiteral("Am"));
    CHECK(editor.songChords() == QStringList{QStringLiteral("Am")});
    CHECK(editor.caretStatus().contains(QStringLiteral("Am")));
    score.undo();
    CHECK(editor.caretChord().isEmpty());
    CHECK(failures.isEmpty());

    // What the song refuses is told by the document, as its own edits are.
    score.moveCaret(Move::NextBeat); // the free slot: no note to shake
    editor.setVibrato(1);
    REQUIRE(failures.size() == 1);
    CHECK(failures.front() == ScoreDocument::refusalText(ghostnote::core::Refusal::NothingAtCaret));

    // The caret is the document's: on another track, the editor reads that one.
    score.addTrack(QStringLiteral("drum-kit"));
    CHECK(editor.caretOnDrums());
    CHECK_FALSE(editor.caretFretted());
}

TEST_CASE("caret editor: an edit the song refuses says why, and changes nothing") {
    using ghostnote::core::NoteEffect;
    using ghostnote::core::Refusal;
    ScoreDocument score;
    CaretEditor editor;
    editor.setDocument(&score);
    score.newSong(QStringLiteral("electric-guitar"));
    QStringList failures;
    QObject::connect(&score, &ScoreDocument::editFailed,
                     [&failures](const QString& message) { failures.append(message); });
    const auto refused = [&failures](Refusal why) {
        const bool said = failures == QStringList{ScoreDocument::refusalText(why)};
        failures.clear();
        return said;
    };

    score.typeDigit(6);
    const QString typed = score.undoName();
    // The first note of the song: nothing before it to tie to.
    editor.toggleEffect(static_cast<int>(NoteEffect::Tie));
    CHECK(refused(Refusal::NoNoteToTie));
    // Fret 6 is near no node of the string.
    editor.toggleEffect(static_cast<int>(NoteEffect::Harmonic));
    CHECK(refused(Refusal::NoNaturalHarmonic));
    // A drum hit on a guitar.
    editor.toggleDrum();
    CHECK(refused(Refusal::NeedsDrums));
    // A grace note two frets below fret 1 leaves the neck: it comes from above.
    score.typeDigit(1);
    putSymbol(score, "grace", "before");
    CHECK(failures.isEmpty());
    CHECK(ghostnote::core::graceNotesAt(*score.editedSong(), score.caret()) == 1);
    score.undo();
    score.undo();
    CHECK(score.undoName() == typed);

    // The free slot after the note, with no note after it.
    score.moveCaret(ScoreDocument::CaretMove::NextBeat);
    editor.toggleEffect(static_cast<int>(NoteEffect::Vibrato));
    CHECK(refused(Refusal::NothingAtCaret));
    editor.setNoteDynamic(0);
    CHECK(refused(Refusal::NothingAtCaret));
    CHECK(score.undoName() == typed);

    // On a drum track: no note names, no strings.
    score.addTrack(QStringLiteral("drum-kit"));
    REQUIRE(editor.caretOnDrums());
    editor.typeNoteName(0, false);
    CHECK(refused(Refusal::NoNoteNames));
    editor.toggleDrum();
    REQUIRE(failures.isEmpty());
    editor.toggleEffect(static_cast<int>(NoteEffect::PalmMute));
    CHECK(refused(Refusal::NeedsStrings));
}

TEST_CASE("score document: each refusal has words of its own") {
    QStringList texts;
    for (const ghostnote::core::Refusal why :
         ghostnote::core::enumValues<ghostnote::core::Refusal>()) {
        const QString text = ScoreDocument::refusalText(why);
        CHECK_FALSE(text.isEmpty());
        CHECK_FALSE(texts.contains(text));
        texts.append(text);
    }
}

TEST_CASE("caret editor: it says so when the caret moves and when the song under it changes") {
    ScoreDocument score;
    CaretEditor editor;
    const Changes changes(editor);
    editor.setDocument(&score);
    CHECK(changes.count == 1); // another document: another caret

    score.newSong(QStringLiteral("electric-guitar"));
    score.typeDigit(3);
    int before = changes.count;
    score.moveCaret(Move::StringDown);
    CHECK(changes.count > before);
    score.moveCaret(Move::StringUp); // back on the note
    before = changes.count;
    editor.setVibrato(1);
    CHECK(changes.count > before);
    before = changes.count;
    score.undo();
    CHECK(changes.count > before);

    // Given another document, it no longer follows the first.
    ScoreDocument other;
    editor.setDocument(&other);
    before = changes.count;
    score.moveCaret(Move::StringUp);
    CHECK(changes.count == before);
    editor.setDocument(&other); // the same again: nothing to say
    CHECK(changes.count == before);
}

// ---- Typing at the caret of each song the window opens ----------------------

TEST_CASE("caret editor: two digits are one fret and one undo step, and a rest goes in and out") {
    const char* source = GENERATE(from_range(kSongsToEdit));
    INFO(source);
    SongToEdit song(source);
    ScoreDocument& score = song.score;
    CaretEditor& editor = song.editor;
    REQUIRE(editor.caretFretted());

    // A click on the caret keeps it.
    const ghostnote::core::Caret before = score.caret();
    const QPointF centre = score.caretRect().center();
    CHECK(score.placeCaret(score.caretPage(), centre.x(), centre.y()));
    CHECK(score.caret() == before);

    // Both keys at one instant: the first digit's layout can outlast the
    // two-digit window on a loaded machine.
    score.moveCaret(Move::StringDown);
    const auto pressed = ghostnote::core::EditSession::Clock::now();
    score.typeDigit(1, pressed);
    score.typeDigit(2, pressed);
    REQUIRE(song.laidOut());
    CHECK(editor.fretAtCaret() == 12);
    CHECK(score.caretPage() >= 0);
    score.undo();
    REQUIRE(song.laidOut());
    CHECK(song.unchanged());
    score.redo();
    REQUIRE(song.laidOut());
    CHECK(editor.fretAtCaret() == 12);

    score.setInputValue(8);
    CHECK(score.inputValue() == 8);
    editor.insertRest();
    REQUIRE(song.laidOut());
    CHECK_FALSE(editor.fretAtCaret().has_value());
    editor.deleteAtCaret();
    REQUIRE(song.laidOut());
    CHECK(editor.fretAtCaret() == 12);
    REQUIRE(song.undoAll());
    CHECK(song.unchanged());
}

TEST_CASE("caret editor: a triplet eighth typed is the caret's beat until the input is plain") {
    const char* source = GENERATE(from_range(kSongsToEdit));
    INFO(source);
    SongToEdit song(source);
    ScoreDocument& score = song.score;
    REQUIRE(song.editor.caretFretted());

    score.setInputValue(8);
    score.setInputTuplet(3);
    CHECK(score.inputTuplet() == 3);
    score.typeDigit(5);
    REQUIRE(song.laidOut());
    const std::optional<ghostnote::core::Duration> typed = caretDuration(score);
    REQUIRE(typed);
    CHECK(typed->tuplet() == ghostnote::core::Tuplet(3, 2));
    CHECK(typed->value() == ghostnote::core::NoteValue::Eighth);

    // The same tuplet again toggles it off, on the caret's beat too.
    score.setInputTuplet(3);
    CHECK(score.inputTuplet() == 0);
    REQUIRE(song.laidOut());
    const std::optional<ghostnote::core::Duration> plain = caretDuration(score);
    REQUIRE(plain);
    CHECK(plain->tuplet().isNone());
    CHECK(score.undoName() == ScoreDocument::tr("Change duration"));
    REQUIRE(song.undoAll());
    CHECK(song.unchanged());
}

TEST_CASE("caret editor: a note name types its note, and the status names it") {
    const char* source = GENERATE(from_range(kSongsToEdit));
    INFO(source);
    SongToEdit song(source);
    CaretEditor& editor = song.editor;
    REQUIRE(editor.caretPitched());

    editor.typeNoteName(0, false);
    REQUIRE(song.laidOut());
    const std::vector<ghostnote::core::Pitch> typed = editor.pitchesAtCaret();
    REQUIRE(typed.size() == 1);
    CHECK(typed.front().step() == ghostnote::core::Step::C);
    // Before the beat's effects, which a file's beat may have.
    INFO(editor.caretStatus().toStdString());
    CHECK(editor.caretStatus().contains(QStringLiteral("C%1").arg(typed.front().octave())));

    // A semitone up.
    editor.shiftPitch(1);
    REQUIRE(song.laidOut());
    const std::vector<ghostnote::core::Pitch> raised = editor.pitchesAtCaret();
    REQUIRE(raised.size() == 1);
    CHECK(raised.front().midiNumber() == typed.front().midiNumber() + 1);
    REQUIRE(song.undoAll());
    CHECK(song.unchanged());
}

TEST_CASE("caret editor: a note goes to the string above or below, and the caret with it") {
    ScoreDocument score;
    CaretEditor editor;
    editor.setDocument(&score);
    score.newSong(QStringLiteral("electric-guitar"));
    QStringList failures;
    QObject::connect(&score, &ScoreDocument::editFailed,
                     [&failures](const QString& message) { failures.append(message); });

    // E3 at the 7th fret of the A string goes to the 2nd fret of the D string.
    for (int i = 0; i < 4; ++i) {
        score.moveCaret(Move::StringDown);
    }
    REQUIRE(score.caret().string == 5);
    score.typeDigit(7);
    const std::vector<ghostnote::core::Pitch> pitches = editor.pitchesAtCaret();
    REQUIRE(pitches.size() == 1);
    editor.moveToString(true);
    CHECK(score.caret().string == 4);
    CHECK(editor.fretAtCaret() == 2);
    CHECK(editor.pitchesAtCaret() == pitches);
    CHECK(score.undoName().toStdString() == "Change string");
    editor.moveToString(false);
    editor.moveToString(false);
    CHECK(score.caret().string == 6);
    CHECK(editor.fretAtCaret() == 12);
    CHECK(failures.isEmpty());

    // No string below the low E: the window says why.
    editor.moveToString(false);
    REQUIRE(failures.size() == 1);
    CHECK(failures.front().toStdString() ==
          ScoreDocument::refusalText(ghostnote::core::Refusal::NoString).toStdString());
    CHECK(score.caret().string == 6);
}

TEST_CASE("caret editor: a click puts the note written there, with Shift in the chord") {
    using ghostnote::core::Pitch;
    using ghostnote::core::Step;
    ScoreDocument score;
    CaretEditor editor;
    editor.setDocument(&score);
    score.newSong(QStringLiteral("flute"));
    REQUIRE(laidOut(score));
    const int page = score.caretPage();
    REQUIRE(page >= 0);

    // On notation alone the caret spans the staff, a staff space beyond it:
    // its middle is the middle line, B4 in the treble clef.
    const QRectF cell = score.caretRect();
    const QPointF middle = cell.center();
    const QVariantMap place = score.notePlaceAt(page, middle.x(), middle.y());
    REQUIRE(place.contains(QStringLiteral("written")));
    CHECK(place.value(QStringLiteral("written")).toInt() == 34);
    CHECK(place.value(QStringLiteral("name")).toString() == QStringLiteral("B4"));
    CHECK(place.value(QStringLiteral("top")).toDouble() < middle.y());
    CHECK(place.value(QStringLiteral("bottom")).toDouble() > middle.y());
    const double space = place.value(QStringLiteral("space")).toDouble();
    CHECK(space > 0.0);

    REQUIRE(score.placeCaret(page, middle.x(), middle.y()));
    editor.putWritten(place.value(QStringLiteral("written")).toInt(), false);
    REQUIRE(laidOut(score));
    CHECK(editor.pitchesAtCaret() == std::vector<Pitch>{Pitch(Step::B, 0, 4)});
    CHECK(score.undoName() == ScoreDocument::tr("Enter note"));

    // Half a space higher, with Shift: C5 joins the chord.
    const QVariantMap above = score.notePlaceAt(page, middle.x(), middle.y() - space / 2);
    CHECK(above.value(QStringLiteral("name")).toString() == QStringLiteral("C5"));
    editor.putWritten(above.value(QStringLiteral("written")).toInt(), true);
    REQUIRE(laidOut(score));
    std::vector<Pitch> chord = editor.pitchesAtCaret();
    std::ranges::sort(chord, {}, &Pitch::midiNumber);
    CHECK(chord == std::vector<Pitch>{Pitch(Step::B, 0, 4), Pitch(Step::C, 0, 5)});

    // Far from the music, nothing.
    CHECK(score.notePlaceAt(page, middle.x(), middle.y() + 200.0).isEmpty());
}

TEST_CASE("caret editor: a click on tablature puts no note") {
    SongToEdit song("new");
    const QPointF centre = song.score.caretRect().center();
    CHECK(song.score.notePlaceAt(song.score.caretPage(), centre.x(), centre.y()).isEmpty());
}

TEST_CASE("caret editor: a note typed in voice 2 goes into it, which the status names") {
    const char* source = GENERATE(from_range(kSongsToEdit));
    INFO(source);
    SongToEdit song(source);
    ScoreDocument& score = song.score;
    CaretEditor& editor = song.editor;
    REQUIRE(editor.caretPitched());
    const QString voice2 = CaretEditor::tr("Voice %1").arg(2);

    score.setCaretVoice(2);
    CHECK(score.caretVoice() == 2);
    CHECK(editor.caretStatus().contains(voice2));
    if (editor.caretFretted()) {
        score.typeDigit(7);
    } else {
        editor.typeNoteName(2, false);
    }
    REQUIRE(song.laidOut());
    CHECK(score.caretVoice() == 2);
    CHECK_FALSE(editor.pitchesAtCaret().empty());

    // Back in voice 1, the status no longer names a voice.
    score.setCaretVoice(1);
    CHECK(score.caretVoice() == 1);
    CHECK_FALSE(editor.caretStatus().contains(voice2));
    REQUIRE(song.undoAll());
    CHECK(song.unchanged());
}

TEST_CASE("caret editor: on a new drum kit track the caret goes down the lanes, naming each") {
    constexpr int kSnareKey = 38;
    const char* source = GENERATE(from_range(kSongsToEdit));
    INFO(source);
    SongToEdit song(source);
    ScoreDocument& score = song.score;
    CaretEditor& editor = song.editor;

    score.addTrack(QStringLiteral("drum-kit"));
    REQUIRE(song.laidOut());
    CHECK(editor.caretOnDrums());
    const int lanes = static_cast<int>(ghostnote::core::drumPieces().size());
    for (int lane = 1; lane < lanes; ++lane) {
        score.moveCaret(Move::StringUp);
    }
    CHECK(score.caret().string == 1);
    CHECK(editor.caretStatus().endsWith(CaretEditor::laneName(1)));
    const double top = score.caretRect().top();
    for (int lane = 1; lane < laneOf(kSnareKey); ++lane) {
        score.moveCaret(Move::StringDown);
    }
    CHECK(editor.caretStatus().endsWith(CaretEditor::laneName(laneOf(kSnareKey))));
    CHECK(score.caretRect().top() > top);

    // The snare, on and off again.
    editor.toggleDrum();
    REQUIRE(song.laidOut());
    const std::vector<ghostnote::core::Pitch> hits = editor.pitchesAtCaret();
    REQUIRE(hits.size() == 1);
    CHECK(hits.front().midiNumber() == kSnareKey);
    editor.toggleDrum();
    REQUIRE(song.laidOut());
    CHECK(editor.pitchesAtCaret().empty());
    REQUIRE(song.undoAll());
    CHECK(song.unchanged());
}

TEST_CASE("caret editor: every lane of the kit has its name in Spanish") {
    QTranslator spanish;
    REQUIRE(spanish.load(QStringLiteral(GHOSTNOTE_APP_SPANISH_QM)));
    for (const ghostnote::core::DrumPiece& piece : ghostnote::core::drumPieces()) {
        CAPTURE(piece.name);
        CHECK_FALSE(
            spanish.translate("ghostnote::app::PercussionEditor", piece.name.data()).isEmpty());
    }
    REQUIRE(QCoreApplication::installTranslator(&spanish));
    CHECK(CaretEditor::laneName(laneOf(36)) == QStringLiteral("Bombo"));
}

TEST_CASE("caret editor: with several notes chosen each edit is one step for all of them") {
    using ghostnote::core::Beat;
    SongToEdit song("new");
    ScoreDocument& score = song.score;
    CaretEditor& editor = song.editor;
    for (const int fret : {5, 7, 8}) {
        score.typeDigit(fret);
        score.moveCaret(Move::NextBeat);
    }
    score.caretToMeasure(0);
    REQUIRE(song.laidOut());
    const auto marks = [&score](const auto& has) {
        QString all;
        for (const Beat& beat : score.editedSong()->track(0).staff(0).measure(0).voices[0].beats) {
            all += has(beat) ? u'x' : u'-';
        }
        return all;
    };
    const auto shaken = [](const Beat& beat) {
        return beat.notes.front().effects.vibrato != ghostnote::core::Vibrato::None;
    };

    // The caret stays on the first, whose vibrato is then not that of them all.
    editor.setVibrato(1);
    const Changes changes(editor);
    score.setRollSelection({{.beat = 0}, {.beat = 1}, {.beat = 2}});
    CHECK(changes.count > 0);
    CHECK(editor.caretVibrato() == 0);
    editor.toggleEffect(static_cast<int>(ghostnote::core::NoteEffect::Vibrato));
    CHECK(marks(shaken) == QStringLiteral("xxx"));
    CHECK(editor.caretVibrato() == 1);
    editor.toggleEffect(static_cast<int>(ghostnote::core::NoteEffect::Vibrato));
    CHECK(marks(shaken) == QStringLiteral("---"));
    score.undo();
    score.undo();
    CHECK(marks(shaken) == QStringLiteral("x--"));
    score.setRollSelection({{.beat = 0}, {.beat = 1}, {.beat = 2}});

    CHECK(score.rollSelectionCount() == 3);

    editor.deleteAtCaret();
    CHECK(marks([](const Beat& beat) { return !beat.isRest(); }).count(u'x') == 0);
}

TEST_CASE("caret editor: a duration goes to every beat of the notes chosen") {
    using ghostnote::core::Beat;
    SongToEdit song("new");
    ScoreDocument& score = song.score;
    CaretEditor& editor = song.editor;
    // Three notes in the first measure, the first beat a chord, and one in the
    // second, where the caret stays.
    for (int fret = 5; fret < 8; ++fret) {
        score.typeDigit(fret);
        score.moveCaret(Move::NextBeat);
    }
    score.caretToMeasure(0);
    score.moveCaret(Move::StringDown);
    score.typeDigit(5);
    score.caretToMeasure(1);
    score.typeDigit(3);
    REQUIRE(song.laidOut());
    const auto beats = [&score](std::size_t measure) -> const std::vector<Beat>& {
        return score.editedSong()->track(0).staff(0).measure(measure).voices[0].beats;
    };
    REQUIRE(beats(0).size() == 3);
    REQUIRE(beats(0)[0].notes.size() == 2);
    REQUIRE(beats(1).size() == 1);
    const Beat other = beats(1)[0];
    const std::vector<ghostnote::core::RollNoteRef> chosen{
        {.beat = 0, .note = 0}, {.beat = 0, .note = 1}, {.beat = 1}, {.beat = 2}};
    const auto choose = [&] {
        score.caretToMeasure(1);
        score.setRollSelection(chosen);
        REQUIRE(score.caretMeasure() == 1);
    };
    const auto written = [&] {
        QString all;
        for (const Beat& beat : beats(0)) {
            all +=
                QString::number(beat.duration.value() == ghostnote::core::NoteValue::Half ? 2 : 4);
            all += QString(beat.duration.dots(), u'.');
            all += beat.duration.tuplet().isNone() ? QString() : QStringLiteral("t");
            all += u' ';
        }
        return all;
    };

    choose();
    score.toggleDot();
    CHECK(written() == QStringLiteral("4. 4. 4. "));
    CHECK(beats(1)[0] == other);
    // The notes stay chosen, and the caret is on the first.
    CHECK(score.rollSelectionCount() == 4);
    CHECK(score.caretMeasure() == 0);
    CHECK(score.inputDotted());
    score.undo();
    CHECK(written() == QStringLiteral("4 4 4 ")); // one step

    // One of them has it already: the others get it, and then all lose it.
    score.caretToMeasure(0);
    score.toggleDot();
    CHECK(written() == QStringLiteral("4. 4 4 "));
    choose();
    score.setInputValue(2);
    CHECK(written() == QStringLiteral("2. 2 2 "));
    choose();
    score.toggleDot();
    CHECK(written() == QStringLiteral("2. 2. 2. "));
    choose();
    score.toggleDot();
    CHECK(written() == QStringLiteral("2 2 2 "));
    choose();
    score.setInputTuplet(3);
    CHECK(written() == QStringLiteral("2t 2t 2t "));
    choose();
    score.setInputTuplet(3);
    CHECK(written() == QStringLiteral("2 2 2 "));

    // One note chosen away from the caret takes it as well.
    score.caretToMeasure(1);
    score.setRollSelection({{.beat = 1}});
    score.shorterDuration();
    CHECK(written() == QStringLiteral("2 4 2 "));
    CHECK(beats(1)[0] == other);

    // Two notes of one beat take it away once, with the beat after it.
    score.caretToMeasure(1);
    score.setRollSelection({{.beat = 0, .note = 0}, {.beat = 0, .note = 1}, {.beat = 1}});
    editor.deleteBeat();
    REQUIRE(beats(0).size() == 1);
    CHECK(beats(0)[0].notes.front().position->fret == 7);
    CHECK(beats(1).size() == 1);
    CHECK_FALSE(score.hasRollSelection());
    CHECK(score.caretMeasure() == 0);
    score.undo();
    CHECK(beats(0).size() == 3);
}

TEST_CASE("caret editor: no drum changes by semitones, chosen or at the caret") {
    using ghostnote::core::Beat;
    SongToEdit song("new");
    ScoreDocument& score = song.score;
    CaretEditor& editor = song.editor;
    score.typeDigit(5);
    score.addTrack(QStringLiteral("drum-kit"));
    score.setTrack(ScoreDocument::kAllTracks);
    REQUIRE(song.laidOut());
    score.caretToNote(1, 0, 0, 0, 0, 1);
    REQUIRE(editor.caretOnDrums());
    editor.toggleDrum();
    REQUIRE(song.laidOut());
    const auto beats = [&score](std::size_t track) -> const std::vector<Beat>& {
        return score.editedSong()->track(track).staff(0).measure(0).voices[0].beats;
    };
    REQUIRE(beats(1).size() == 1);
    const Beat hit = beats(1)[0];
    int told = 0;
    QObject::connect(&score, &ScoreDocument::editFailed, [&told] { ++told; });

    editor.shiftPitch(1);
    CHECK(beats(1)[0] == hit);
    CHECK(told == 1);
    score.setRollSelection({{.track = 1}});
    editor.shiftPitch(-12);
    CHECK(beats(1)[0] == hit);
    CHECK(told == 2);
    CHECK(score.rollSelectionCount() == 1);

    // Beside a note of the guitar, only that one moves; both stay chosen.
    score.setRollSelection({{.track = 0}, {.track = 1}});
    editor.shiftPitch(2);
    CHECK(beats(0)[0].notes.front().position->fret == 7);
    CHECK(beats(1)[0] == hit);
    CHECK(told == 2);
    CHECK(score.rollSelectionCount() == 2);
}

// ---- Effects on a note typed at the caret of each song the window opens -----

namespace {

// A note typed at the caret, as the effects palette's edits need one: a fret
// on a fretted staff, else a C.
void typeNote(SongToEdit& song) {
    REQUIRE(song.editor.caretPitched());
    if (song.editor.caretFretted()) {
        song.score.typeDigit(5);
    } else {
        song.editor.typeNoteName(0, false);
    }
    REQUIRE(song.laidOut());
}

} // namespace

TEST_CASE("caret editor: the keys map to the note effects") {
    using ghostnote::core::NoteEffect;
    const CaretEditor editor;
    CHECK(editor.effectForKey(QStringLiteral(">")) == static_cast<int>(NoteEffect::Accent));
    CHECK(editor.effectForKey(QStringLiteral("'")) == static_cast<int>(NoteEffect::Staccato));
    CHECK(editor.effectForKey(QStringLiteral("_")) == static_cast<int>(NoteEffect::Tenuto));
    CHECK(editor.effectForKey(QStringLiteral("\"")) == static_cast<int>(NoteEffect::Staccatissimo));
    CHECK(editor.effectForKey(QStringLiteral("p")) == static_cast<int>(NoteEffect::PalmMute));
    CHECK(editor.effectForKey(QStringLiteral("a")) < 0);
}

TEST_CASE(
    "caret editor: an accent and staccato toggle on the caret's note, which the status names") {
    constexpr int kAccent = static_cast<int>(ghostnote::core::NoteEffect::Accent);
    constexpr int kStaccato = static_cast<int>(ghostnote::core::NoteEffect::Staccato);
    const char* source = GENERATE(from_range(kSongsToEdit));
    INFO(source);
    SongToEdit song(source);
    CaretEditor& editor = song.editor;
    typeNote(song);

    // From the note effects palette (ADR-0038).
    const int before = editor.caretEffects();
    editor.toggleEffect(kAccent);
    CHECK((editor.caretEffects() ^ before) == 1 << kAccent);
    CHECK(song.score.undoName() == ScoreDocument::tr("Change effect"));
    editor.toggleEffect(kStaccato);
    CHECK((editor.caretEffects() ^ before) == ((1 << kAccent) | (1 << kStaccato)));
    const bool staccato = (editor.caretEffects() & (1 << kStaccato)) != 0;
    CHECK(staccato == editor.caretStatus().contains(editor.effectName(kStaccato)));
    editor.toggleEffect(kAccent);
    REQUIRE(song.laidOut());
    CHECK((editor.caretEffects() ^ before) == 1 << kStaccato);
    REQUIRE(song.undoAll());
    CHECK(song.unchanged());
}

TEST_CASE("caret editor: the status names each mark of the caret's note while it has it") {
    SongToEdit song("new");
    ScoreDocument& score = song.score;
    // The middle one of three, a chord, so that it can have any of them.
    score.typeDigit(5);
    score.moveCaret(Move::NextBeat);
    score.typeDigit(7);
    score.moveCaret(Move::StringDown);
    score.typeDigit(7);
    score.moveCaret(Move::StringUp);
    score.moveCaret(Move::NextBeat);
    score.typeDigit(8);
    score.moveCaret(Move::PreviousBeat);
    const QString bare = song.editor.caretStatus();

    struct Named {
        const char* symbol;
        const char* form;
        const char* status;
        int amount = 0;
    };
    constexpr std::array kNamed{
        Named{"bend", "release", "Bend and release 1/2", 100},
        Named{"bend", "prebend", "Pre-bend 1 1/2", 300},
        Named{"bend", "bend", "Bend full", 200},
        Named{"whammy", "dip", "Dip -1 1/2", 300},
        Named{"vibrato", "wide", "Wide vibrato"},
        Named{"slide", "legato", "Legato slide"},
        Named{"slide-in", "below", "Slide in from below"},
        Named{"slide-out", "down", "Slide out downwards"},
        Named{"harmonic", "artificial", "Artificial harmonic"},
        Named{"marcato", "on", "Marcato"},
        Named{"trill", "on", "Trill"},
        Named{"turn", "on", "Turn"},
        Named{"fingering", "3", "Finger 3"},
        Named{"pluck", "i", "Plucked with i"},
        Named{"strum", "down", "Strum down"},
        Named{"pick-stroke", "up", "Up stroke"},
        Named{"tremolo", "16", "Tremolo picking 1/16"},
        Named{"slap", "on", "Slap"},
        Named{"diminuendo", "on", "Diminuendo"},
        Named{"fermata", "long", "Long fermata"},
        Named{"ottava", "15ma", "Octave line 15ma"},
        Named{"pedal", "change", "Pedal change"},
        Named{"caesura", "on", "Caesura"},
        Named{"wah", "closed", "Wah closed"},
        Named{"slur", "on", "Slur"},
        Named{"grace", "before", "Grace notes"},
    };
    for (const Named& named : kNamed) {
        INFO(named.symbol);
        putSymbol(score, named.symbol, named.form, named.amount);
        CHECK(song.editor.caretStatus()
                  .split(QStringLiteral(" · "))
                  .contains(QString::fromUtf8(named.status)));
        takeSymbol(score, named.symbol);
        CHECK(song.editor.caretStatus() == bare);
    }
}

TEST_CASE("caret editor: a chord symbol and a text over the caret's beat are offered again") {
    const char* source = GENERATE(from_range(kSongsToEdit));
    INFO(source);
    SongToEdit song(source);
    ScoreDocument& score = song.score;
    CaretEditor& editor = song.editor;
    typeNote(song);

    // Chord symbols (ADR-0080): named, offered again by the popup, taken away.
    editor.setChordSymbol(QStringLiteral("Am7"));
    CHECK(editor.caretChord() == QStringLiteral("Am7"));
    CHECK(score.undoName() == ScoreDocument::tr("Set chord symbol"));
    CHECK(editor.caretStatus().contains(CaretEditor::tr("Chord %1").arg(QStringLiteral("Am7"))));
    CHECK(editor.songChords().contains(QStringLiteral("Am7")));
    editor.setChordSymbol(QString());
    CHECK(editor.caretChord().isEmpty());
    CHECK(score.undoName() == ScoreDocument::tr("Remove chord symbol"));

    // Beat text (ADR-0081): written, offered again, taken away.
    editor.setBeatText(QStringLiteral("let ring"));
    CHECK(editor.caretText() == QStringLiteral("let ring"));
    CHECK(score.undoName() == ScoreDocument::tr("Set beat text"));
    CHECK(editor.caretStatus().contains(QStringLiteral("let ring")));
    CHECK(editor.songTexts().contains(QStringLiteral("let ring")));
    editor.setBeatText(QString());
    CHECK(editor.caretText().isEmpty());
    CHECK(score.undoName() == ScoreDocument::tr("Remove beat text"));
    REQUIRE(song.laidOut());
    REQUIRE(song.undoAll());
    CHECK(song.unchanged());
}

TEST_CASE("caret editor: a clef and a verse go on from the caret") {
    const char* source = GENERATE(from_range(kSongsToEdit));
    INFO(source);
    SongToEdit song(source);
    ScoreDocument& score = song.score;
    CaretEditor& editor = song.editor;
    typeNote(song);

    // A clef change from the caret's measure on, then back (ADR-0087).
    const int clef = editor.caretClef();
    REQUIRE(clef >= 0);
    const int other = clef == 1 ? 0 : 1;
    editor.setClef(other);
    CHECK(editor.caretClef() == other);
    CHECK(score.undoName() == ScoreDocument::tr("Change clef"));
    editor.setClef(clef);
    CHECK(editor.caretClef() == clef);
    REQUIRE(song.laidOut());

    // A new verse typed from the caret's measure, then taken away (ADR-0084).
    const int verse = editor.caretVerseCount();
    if (verse < ScoreDocument::maxVerses()) {
        CHECK(editor.setVerse(verse, score.caretMeasure(), QStringLiteral("la_")) == 0);
        const QVariantMap typed = editor.caretVerse(verse);
        CHECK(typed.value(QStringLiteral("text")).toString() == QStringLiteral("la_"));
        CHECK(typed.value(QStringLiteral("first")).toInt() >= score.caretMeasure());
        CHECK(editor.caretVerseCount() == verse + 1);
        CHECK(score.undoName() == ScoreDocument::tr("Set lyrics"));
        editor.setVerse(verse, 0, QString());
        CHECK(editor.caretVerseCount() == verse);
        CHECK(score.undoName() == ScoreDocument::tr("Remove lyrics"));
    }

    REQUIRE(song.laidOut());
    REQUIRE(song.undoAll());
    CHECK(song.unchanged());
}
