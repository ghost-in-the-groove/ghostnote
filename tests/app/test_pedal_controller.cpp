// SPDX-License-Identifier: AGPL-3.0-or-later
// A foot pedal in the window (ADR-0199): each action learned from one press
// of the pedal, then asked for once per press; no MIDI input is opened until
// one is chosen. A pedal's values move a macro of the rig at the caret through
// the document's own preview, never written, and let go when the caret, the
// song, the input, the assignment or a hand ends it (ADR-0441).
#include <ghostnote/audio/pedal.hpp>
#include <ghostnote/audio/rig_knob.hpp>
#include <ghostnote/core/builtin_rigs.hpp>
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>

#include "pedal_controller.hpp"
#include "score_document.hpp"
#include "songs_to_edit.hpp"
#include <QObject>
#include <QSettings>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>
#include <QVariantList>
#include <QVariantMap>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <initializer_list>
#include <optional>
#include <string>
#include <vector>

namespace {

using Catch::Approx;
using ghostnote::app::ScoreDocument;
using ghostnote::app::testing::SongToEdit;
using ghostnote::audio::MidiMessage;
using ghostnote::audio::RigKnob;
namespace core = ghostnote::core;

// Each message of `messages` received from the pedal.
void press(PedalController& pedal, std::initializer_list<const char*> messages) {
    for (const char* text : messages) {
        const auto message = MidiMessage::parse(text);
        REQUIRE(message.has_value());
        pedal.receive(*message);
    }
}

std::string trigger(const PedalController& pedal, const char* action) {
    return pedal.triggers().value(QString::fromUtf8(action)).toString().toStdString();
}

} // namespace

TEST_CASE("pedal: each action learned from a press, then asked for once a press") {
    PedalController pedal;
    QStringList asked;
    QObject::connect(&pedal, &PedalController::pressed,
                     [&asked](const QString& action) { asked.append(action); });

    // Nothing is bound yet.
    press(pedal, {"B0 40 7F", "B0 40 00"});
    CHECK(asked.isEmpty());
    CHECK(trigger(pedal, "play-pause").empty());

    // Learned from the first press, not from a release; the pedal still held
    // asks for nothing until it has come up.
    pedal.learn(QStringLiteral("play-pause"));
    CHECK(pedal.learning() == QStringLiteral("play-pause"));
    press(pedal, {"B0 40 00"});
    CHECK(pedal.learning() == QStringLiteral("play-pause"));
    press(pedal, {"B0 40 7F"});
    CHECK(pedal.learning().isEmpty());
    CHECK(trigger(pedal, "play-pause") == "cc 64 ch 1");
    press(pedal, {"B0 40 7F"});
    CHECK(asked.isEmpty());
    press(pedal, {"B0 40 00", "B0 40 7F", "B0 40 7F", "B0 40 00"});
    CHECK(asked == QStringList{QStringLiteral("play-pause")});

    // The same pedal learned for another action leaves the first.
    pedal.learn(QStringLiteral("next-page"));
    press(pedal, {"B0 40 7F"});
    CHECK(trigger(pedal, "play-pause").empty());
    CHECK(trigger(pedal, "next-page") == "cc 64 ch 1");
    press(pedal, {"B0 40 00", "B0 40 7F"});
    CHECK(asked.back() == QStringLiteral("next-page"));

    // A note for the page before.
    pedal.learn(QStringLiteral("previous-page"));
    press(pedal, {"99 24 64", "89 24 00", "99 24 64"});
    CHECK(trigger(pedal, "previous-page") == "note 36 ch 10");
    CHECK(asked.back() == QStringLiteral("previous-page"));
    CHECK(asked.size() == 3);

    // Cleared, it asks for nothing; learning stops when cancelled, and an
    // action that is not one is never learned.
    pedal.clear(QStringLiteral("previous-page"));
    press(pedal, {"99 24 64"});
    CHECK(asked.size() == 3);
    pedal.learn(QStringLiteral("next-page"));
    pedal.cancelLearning();
    CHECK(pedal.learning().isEmpty());
    pedal.learn(QStringLiteral("rewind"));
    CHECK(pedal.learning().isEmpty());
}

TEST_CASE("pedal: no input opens until one is chosen, and one not connected says so") {
    PedalController pedal;
    CHECK_FALSE(pedal.listening());
    CHECK(pedal.input().isEmpty());
    CHECK(pedal.errorMessage().isEmpty());

    pedal.setInput(QStringLiteral("no-such-input"));
    CHECK_FALSE(pedal.listening());
    CHECK(pedal.inputName().isEmpty());
    CHECK(pedal.errorMessage().toStdString() == "The MIDI input is not connected.");

    pedal.setInput(QString());
    CHECK(pedal.errorMessage().isEmpty());
}

// ---- A pedal's values move a macro of the rig at the caret (ADR-0441) --------

namespace {

// A song of four tracks, a rig on the first two, and a pedal watching it.
struct Stage {
    SongToEdit song{"quartet.gp4"};
    // Before the pedal: it lets go as it goes, and the document tells `told`.
    std::vector<ScoreDocument::RigPreview> told; // what playback was handed, in order
    PedalController pedal;

    Stage() {
        pedal.setDocument(&song.score);
        QObject::connect(&song.score, &ScoreDocument::rigPreviewed,
                         [this] { told.push_back(song.score.rigPreview()); });
        REQUIRE(song.score.editedSong()->trackCount() >= 3);
        // Room for a change of rig a few measures in.
        auto more = core::insertMeasures(*song.score.editedSong(),
                                         song.score.editedSong()->measureCount(), 4);
        REQUIRE(more != nullptr);
        REQUIRE(song.score.executeEdit(std::move(more)));
        addRig(0, "crunch");
        addRig(1, "lead");
        told.clear();
    }
    void addRig(std::size_t track, const char* name) {
        const auto found = core::findBuiltinRig(name);
        REQUIRE(found.has_value());
        auto command =
            core::loadRig(*song.score.editedSong(), track, core::builtinRigs()[*found].rig);
        REQUIRE(command != nullptr);
        REQUIRE(song.score.executeEdit(std::move(command)));
    }
    const core::Track& track(std::size_t at) const { return song.score.editedSong()->track(at); }
    core::RigId rigOf(std::size_t at) const { return track(at).rigs().front().id; }
    // Learns `controller` for slot `slot`, then moves it once.
    void learn(int slot, const char* message) {
        pedal.learnMacro(slot);
        press(pedal, {message});
        told.clear();
    }
    std::size_t lettingGo() const {
        std::size_t count = 0;
        for (const auto& each : told) {
            if (!each.value) {
                ++count;
            }
        }
        return count;
    }
};

QVariantMap row(const PedalController& pedal, int slot) {
    for (const QVariant& each : pedal.macros()) {
        if (each.toMap().value(QStringLiteral("slot")).toInt() == slot) {
            return each.toMap();
        }
    }
    return {};
}

} // namespace

TEST_CASE("pedal: a macro learned from a movement is moved by its values, heard and never written",
          "[app][pedal][rig]") {
    Stage stage;
    // Nothing is learned yet: a sweep moves nothing.
    press(stage.pedal, {"B0 4A 20", "B0 4A 60"});
    CHECK(stage.told.empty());

    // The macro of slot 1 (the rig's tone) is learned from a movement; a note
    // is not one. The movement that teaches it does not move it.
    stage.pedal.learnMacro(1);
    CHECK(stage.pedal.learning() == QStringLiteral("macro:1"));
    press(stage.pedal, {"90 3C 40", "C0 03"});
    CHECK(stage.pedal.learning() == QStringLiteral("macro:1"));
    press(stage.pedal, {"B0 4A 20"});
    CHECK(stage.pedal.learning().isEmpty());
    CHECK(stage.told.empty());
    const QVariantMap learned = row(stage.pedal, 1);
    CHECK(learned.value(QStringLiteral("controller")).toString() == QStringLiteral("cc 74 ch 1"));
    CHECK(learned.value(QStringLiteral("heel")).toInt() == 0);
    CHECK(learned.value(QStringLiteral("toe")).toInt() == 100);
    CHECK_FALSE(learned.value(QStringLiteral("inverted")).toBool());
    CHECK(learned.value(QStringLiteral("name")).toString().size() > 0); // the rig's macro
    CHECK(learned.value(QStringLiteral("problem")).toString().isEmpty());

    // A movement is handed to playback as a macro being dragged is: the
    // rig's macro, in the track at the caret, held at the value.
    const auto song = stage.song.score.song();
    const bool wasModified = stage.song.score.modified();
    const QString undo = stage.song.score.undoName();
    const double toneAsWritten = stage.track(0).rigs().front().macro(1)->value;
    press(stage.pedal, {"B0 4A 7F"});
    REQUIRE(stage.told.size() == 1);
    CHECK(stage.told[0].knob == RigKnob::ofMacro(0, stage.rigOf(0), 1));
    REQUIRE(stage.told[0].value.has_value());
    CHECK(*stage.told[0].value == Approx(1.0));
    CHECK(stage.pedal.holds(1));
    CHECK(stage.pedal.macroValues().at(1).toDouble() == Approx(1.0));
    CHECK(row(stage.pedal, 1).value(QStringLiteral("held")).toBool());
    press(stage.pedal, {"B0 4A 00"});
    CHECK(*stage.told.back().value == Approx(0.0));
    // The song, the history and the file are not touched.
    CHECK(stage.song.score.song() == song);
    CHECK(stage.song.score.modified() == wasModified);
    CHECK(stage.song.score.undoName() == undo);
    CHECK(stage.song.score.editedSong()->track(0).rigs().front().macro(1)->value ==
          Approx(toneAsWritten)); // the rig still says what it said

    // The same value again says nothing again; another controller moves nothing.
    const std::size_t count = stage.told.size();
    press(stage.pedal, {"B0 4A 00", "B0 4B 7F", "B1 4A 7F", "90 3C 40"});
    CHECK(stage.told.size() == count);
}

TEST_CASE("pedal: the messages of one poll make one change a macro, the last",
          "[app][pedal][rig]") {
    Stage stage;
    stage.learn(1, "B0 4A 10");
    stage.pedal.learnMacro(3);
    press(stage.pedal, {"B0 0B 10"});
    stage.told.clear();

    std::vector<MidiMessage> poll;
    for (const char* text : {"B0 4A 20", "B0 4A 40", "B0 0B 7F", "B0 4A 7F", "B0 4A 60"}) {
        poll.push_back(*MidiMessage::parse(text));
    }
    stage.pedal.receive(poll);
    REQUIRE(stage.told.size() == 2); // one for each macro
    CHECK(stage.told[0].knob == RigKnob::ofMacro(0, stage.rigOf(0), 1));
    CHECK(*stage.told[0].value == Approx(96.0 / 127.0));
    CHECK(stage.told[1].knob == RigKnob::ofMacro(0, stage.rigOf(0), 3));
    CHECK(*stage.told[1].value == Approx(1.0));
}

TEST_CASE("pedal: a range and an invert, a pitch bend and a pressure", "[app][pedal][rig]") {
    Stage stage;
    stage.learn(0, "E0 00 40");
    stage.learn(2, "D0 10");
    stage.pedal.setMacroRange(2, 100, 0);
    stage.pedal.setMacroRange(0, 20, 60);
    CHECK(row(stage.pedal, 2).value(QStringLiteral("inverted")).toBool());
    CHECK(row(stage.pedal, 0).value(QStringLiteral("heel")).toInt() == 20);

    press(stage.pedal, {"D0 00"});
    CHECK(*stage.told.back().value == Approx(1.0));
    press(stage.pedal, {"D0 7F"});
    CHECK(*stage.told.back().value == Approx(0.0));
    press(stage.pedal, {"E0 7F 7F"});
    CHECK(*stage.told.back().value == Approx(0.6));
    // Learning again changes the controller, not the range.
    stage.pedal.learnMacro(0);
    press(stage.pedal, {"B0 4A 00"});
    CHECK(row(stage.pedal, 0).value(QStringLiteral("controller")).toString() ==
          QStringLiteral("cc 74 ch 1"));
    CHECK(row(stage.pedal, 0).value(QStringLiteral("toe")).toInt() == 60);
    // Out of range is made to fit; a slot with nothing changes nothing.
    stage.pedal.setMacroRange(0, -5, 500);
    CHECK(row(stage.pedal, 0).value(QStringLiteral("heel")).toInt() == 0);
    CHECK(row(stage.pedal, 0).value(QStringLiteral("toe")).toInt() == 100);
    stage.pedal.setMacroRange(5, 10, 20);
    stage.pedal.setMacroRange(9, 10, 20);
    stage.pedal.learnMacro(8);
    CHECK(stage.pedal.learning().isEmpty());
}

TEST_CASE("pedal: a macro held is let go when the caret leaves its rig, and picked up again",
          "[app][pedal][rig]") {
    Stage stage;
    ScoreDocument& score = stage.song.score;
    stage.learn(1, "B0 4A 10");

    // The caret on another track: the rig of that one is what moves, the old
    // macro goes back to the song.
    press(stage.pedal, {"B0 4A 60"});
    CHECK(stage.pedal.holds(1));
    stage.told.clear();
    score.setCaretTrack(1);
    CHECK_FALSE(stage.pedal.holds(1));
    REQUIRE(stage.lettingGo() == 1);
    CHECK(stage.told.back().knob == RigKnob::ofMacro(0, stage.rigOf(0), 1));
    press(stage.pedal, {"B0 4A 7F"});
    CHECK(stage.told.back().knob == RigKnob::ofMacro(1, stage.rigOf(1), 1));
    CHECK(stage.pedal.holds(1));

    // A track with no rig: let go, and a movement says why it does nothing.
    stage.told.clear();
    score.setCaretTrack(2);
    CHECK(stage.lettingGo() == 1);
    CHECK_FALSE(stage.pedal.holds(1));
    press(stage.pedal, {"B0 4A 20"});
    CHECK(stage.told.size() == 1); // only the let-go
    CHECK_FALSE(stage.pedal.macroProblem().isEmpty());
    CHECK_FALSE(stage.pedal.holds(1));
    // Back where there is a rig, the next movement picks it up.
    score.setCaretTrack(0);
    CHECK(stage.pedal.macroProblem().isEmpty());
    press(stage.pedal, {"B0 4A 21"});
    CHECK(stage.pedal.holds(1));
}

TEST_CASE("pedal: a macro held is let go where the song changes its rig", "[app][pedal][rig]") {
    Stage stage;
    ScoreDocument& score = stage.song.score;
    stage.addRig(0, "metal");
    const core::RigId other = stage.track(0).rigs().back().id;
    auto change = core::changeRig(*score.editedSong(), 0, 2, core::Fraction{}, other);
    REQUIRE(change != nullptr);
    REQUIRE(score.executeEdit(std::move(change)));
    score.caretToMeasure(0);
    stage.learn(1, "B0 4A 10");
    press(stage.pedal, {"B0 4A 60"});
    CHECK(*stage.told.back().value == Approx(96.0 / 127.0));
    CHECK(stage.told.back().knob == RigKnob::ofMacro(0, stage.rigOf(0), 1));

    // Still the first rig's stretch: held through the caret's moves.
    stage.told.clear();
    score.caretToMeasure(1);
    CHECK(stage.pedal.holds(1));
    CHECK(stage.told.empty());
    // The caret reaches the second rig: the first's macro is let go.
    score.caretToMeasure(2);
    CHECK_FALSE(stage.pedal.holds(1));
    REQUIRE(stage.lettingGo() == 1);
    CHECK(stage.told.back().knob == RigKnob::ofMacro(0, stage.rigOf(0), 1));
    press(stage.pedal, {"B0 4A 30"});
    CHECK(stage.told.back().knob == RigKnob::ofMacro(0, other, 1));

    // The change taken away by undo puts the caret back in the first rig.
    stage.told.clear();
    score.undo();
    CHECK_FALSE(stage.pedal.holds(1));
    CHECK(stage.lettingGo() == 1);

    // The rig's macro gone: nothing to hold, and the line says so.
    press(stage.pedal, {"B0 4A 30"});
    CHECK(stage.pedal.holds(1));
    auto clear = core::clearRigMacro(*score.editedSong(), 0, stage.rigOf(0), 1);
    REQUIRE(clear != nullptr);
    stage.told.clear();
    REQUIRE(score.executeEdit(std::move(clear)));
    CHECK_FALSE(stage.pedal.holds(1));
    CHECK(stage.lettingGo() == 1);
    CHECK_FALSE(row(stage.pedal, 1).value(QStringLiteral("problem")).toString().isEmpty());
    stage.told.clear();
    press(stage.pedal, {"B0 4A 31"});
    CHECK(stage.told.empty());
}

TEST_CASE("pedal: another song opened lets the macro go", "[app][pedal][rig]") {
    Stage stage;
    ScoreDocument& score = stage.song.score;

    // Another song opened.
    stage.learn(1, "B0 4A 10");
    press(stage.pedal, {"B0 4A 60"});
    CHECK(stage.pedal.holds(1));
    stage.told.clear();
    score.newSong(QStringLiteral("electric-guitar"));
    CHECK_FALSE(stage.pedal.holds(1));
    CHECK(stage.lettingGo() == 1);
    CHECK_FALSE(stage.pedal.macroProblem().isEmpty()); // no rig in the new song
    press(stage.pedal, {"B0 4A 61"});
    CHECK(stage.pedal.macros().size() == 1); // the controller stays learned
    CHECK_FALSE(stage.pedal.holds(1));
}

TEST_CASE("pedal: the input closing, the assignment going and an audition let the macro go",
          "[app][pedal][rig]") {
    Stage stage;

    // The input chosen changes (here, to one that is not connected).
    stage.learn(1, "B0 4A 10");
    press(stage.pedal, {"B0 4A 60"});
    CHECK(stage.pedal.holds(1));
    stage.told.clear();
    stage.pedal.setInput(QStringLiteral("no-such-input"));
    CHECK_FALSE(stage.pedal.holds(1));
    CHECK(stage.lettingGo() == 1);
    // And closed.
    press(stage.pedal, {"B0 4A 61"});
    stage.told.clear();
    stage.pedal.setInput(QString());
    CHECK_FALSE(stage.pedal.holds(1));
    CHECK(stage.lettingGo() == 1);

    // The assignment cleared.
    press(stage.pedal, {"B0 4A 62"});
    stage.told.clear();
    stage.pedal.clearMacro(1);
    CHECK_FALSE(stage.pedal.holds(1));
    CHECK(stage.lettingGo() == 1);
    CHECK(row(stage.pedal, 1).value(QStringLiteral("controller")).toString().isEmpty());
    press(stage.pedal, {"B0 4A 63"});
    CHECK_FALSE(stage.pedal.holds(1));
    stage.pedal.clearMacro(1); // nothing to clear

    // Learned again from another controller: the old value is let go.
    stage.learn(1, "B0 4A 10");
    press(stage.pedal, {"B0 4A 62"});
    stage.told.clear();
    stage.pedal.learnMacro(1);
    press(stage.pedal, {"B0 4B 10"});
    CHECK_FALSE(stage.pedal.holds(1));
    CHECK(stage.lettingGo() == 1);
    // The controller taken by another slot (the first is left with none) and
    // by a press (an action learned from it).
    stage.learn(2, "B0 4B 10");
    CHECK(row(stage.pedal, 1).value(QStringLiteral("controller")).toString().isEmpty());
    press(stage.pedal, {"B0 4B 62"});
    CHECK(stage.pedal.holds(2));
    stage.told.clear();
    stage.pedal.learn(QStringLiteral("play-pause"));
    press(stage.pedal, {"B0 4B 7F"});
    CHECK(trigger(stage.pedal, "play-pause") == "cc 75 ch 1");
    CHECK_FALSE(stage.pedal.holds(2));
    CHECK(stage.lettingGo() == 1);
    CHECK(row(stage.pedal, 2).value(QStringLiteral("controller")).toString().isEmpty());
    // And a macro learned from the controller of a press takes it away.
    stage.learn(2, "B0 4B 00");
    CHECK(trigger(stage.pedal, "play-pause").empty());

    // An audition: nothing moves while it is on, and a macro held is let go.
    press(stage.pedal, {"B0 4B 62"});
    CHECK(stage.pedal.holds(2));
    stage.told.clear();
    stage.pedal.setAuditioning(true);
    CHECK_FALSE(stage.pedal.holds(2));
    CHECK(stage.lettingGo() == 1);
    CHECK_FALSE(stage.pedal.macroProblem().isEmpty());
    stage.told.clear();
    press(stage.pedal, {"B0 4B 10"});
    CHECK(stage.told.empty());
    stage.pedal.setAuditioning(false);
    CHECK(stage.pedal.macroProblem().isEmpty());
    press(stage.pedal, {"B0 4B 11"});
    CHECK(stage.pedal.holds(2));
}

TEST_CASE("pedal: a macro turned by hand wins, and the pedal picks it up at its next movement",
          "[app][pedal][rig]") {
    Stage stage;
    ScoreDocument& score = stage.song.score;
    stage.learn(1, "B0 4A 10");
    press(stage.pedal, {"B0 4A 60"});
    CHECK(stage.pedal.holds(1));

    const RigKnob knob = RigKnob::ofMacro(0, stage.rigOf(0), 1);
    ScoreDocument::RigPreview hand;
    hand.knob = knob;
    hand.value = 0.9;
    score.previewRig(hand);
    CHECK_FALSE(stage.pedal.holds(1));
    CHECK(*stage.told.back().value == Approx(0.9)); // the hand's value stands
    // The pedal's own let-go and holds are not taken for a hand: another
    // macro's or a parameter's drag changes nothing here.
    ScoreDocument::RigPreview other;
    other.knob = RigKnob::ofMacro(0, stage.rigOf(0), 2);
    other.value = 0.4;
    press(stage.pedal, {"B0 4A 61"});
    CHECK(stage.pedal.holds(1)); // picked up again, the same value or not
    score.previewRig(other);
    CHECK(stage.pedal.holds(1));
    // The hand lets go: the pedal's hold is not the player's now.
    score.previewRig(ScoreDocument::RigPreview{.knob = knob, .value = std::nullopt});
    CHECK_FALSE(stage.pedal.holds(1));
    stage.told.clear();
    press(stage.pedal, {"B0 4A 61"}); // the same value is sent again
    CHECK(stage.told.size() == 1);
    CHECK(stage.pedal.holds(1));
}

TEST_CASE(
    "pedal: with no song, no macro in the slot or no rig a movement does nothing and says why",
    "[app][pedal][rig]") {
    PedalController pedal;
    pedal.learnMacro(1);
    press(pedal, {"B0 4A 10"});
    CHECK_FALSE(pedal.macroProblem().isEmpty()); // no document
    press(pedal, {"B0 4A 60"});
    CHECK_FALSE(pedal.holds(1));

    Stage stage;
    // A slot the rig has no macro in.
    stage.learn(7, "B0 4A 10");
    press(stage.pedal, {"B0 4A 60"});
    CHECK(stage.told.empty());
    CHECK_FALSE(stage.pedal.holds(7));
    CHECK_FALSE(row(stage.pedal, 7).value(QStringLiteral("problem")).toString().isEmpty());
    CHECK(stage.pedal.macroProblem().isEmpty());
    // No rig on the track at the caret.
    stage.song.score.setCaretTrack(2);
    press(stage.pedal, {"B0 4A 61"});
    CHECK(stage.told.empty());
    CHECK_FALSE(stage.pedal.macroProblem().isEmpty());
    // The dialog's lines name the macros of the rig at the caret.
    stage.song.score.setCaretTrack(0);
    int named = 0;
    for (const QVariant& each : stage.pedal.macros()) {
        named += each.toMap().value(QStringLiteral("name")).toString().isEmpty() ? 0 : 1;
    }
    CHECK(named == 4);
    CHECK(stage.pedal.macroValues().size() == 8);
}

TEST_CASE("pedal: the macros are kept with the settings of the machine, only while it remembers",
          "[app][pedal][rig]") {
    const QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const QString file = dir.filePath(QStringLiteral("pedal.ini"));
    {
        PedalController pedal;
        pedal.setSettingsFile(file);
        pedal.learnMacro(2);
        press(pedal, {"B0 0B 10"});
        pedal.setMacroRange(2, 100, 30);
        // Not remembering: nothing is written.
        CHECK_FALSE(QSettings(file, QSettings::IniFormat).contains(QStringLiteral("pedal/macro2")));
        pedal.setRemember(true);
        CHECK(pedal.macros().isEmpty()); // read what the file says: nothing
        pedal.learnMacro(2);
        press(pedal, {"B0 0B 10"});
        pedal.setMacroRange(2, 100, 30);
        pedal.learn(QStringLiteral("next-page"));
        press(pedal, {"B0 40 7F"});
    }
    CHECK(QSettings(file, QSettings::IniFormat).value(QStringLiteral("pedal/macro2")).toString() ==
          QStringLiteral("cc 11 ch 1 from 100 to 30"));
    PedalController again;
    again.setSettingsFile(file);
    CHECK(again.macros().isEmpty());
    again.setRemember(true);
    const QVariantMap kept = row(again, 2);
    CHECK(kept.value(QStringLiteral("controller")).toString() == QStringLiteral("cc 11 ch 1"));
    CHECK(kept.value(QStringLiteral("heel")).toInt() == 100);
    CHECK(kept.value(QStringLiteral("toe")).toInt() == 30);
    CHECK(trigger(again, "next-page") == "cc 64 ch 1");
    // Cleared, it is gone from the file.
    again.clearMacro(2);
    CHECK_FALSE(QSettings(file, QSettings::IniFormat).contains(QStringLiteral("pedal/macro2")));
}
