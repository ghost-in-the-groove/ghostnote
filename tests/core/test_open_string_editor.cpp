// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/open_string_editor.hpp>

#include <catch2/catch_test_macros.hpp>

namespace {

using ghostnote::core::nameOf;
using ghostnote::core::OpenStringEditorSession;
using ghostnote::core::OpenStringPasteResult;
using ghostnote::core::OpenStringRow;
using ghostnote::core::Pitch;
using ghostnote::core::Step;
using ghostnote::core::StringPasteOrder;
using ghostnote::core::Tuning;

} // namespace

TEST_CASE("Open string editor matches pasted drop D, preserves crossed physical order and supports "
          "cancel",
          "[open_string_editor][core]") {
    REQUIRE(nameOf(StringPasteOrder::LowestToHighest) == "lowest-to-highest");
    REQUIRE(nameOf(StringPasteOrder::HighestToLowest) == "highest-to-lowest");

    OpenStringEditorSession editor(Tuning::standardGuitar());
    REQUIRE(editor.stringCount() == 6);
    REQUIRE(editor.focusedString() == 1);
    REQUIRE(!editor.hasStagedChanges());

    // Keyboard navigation clamps cleanly to physical string bounds 1..6.
    REQUIRE(editor.focusPreviousString() == 1);
    for (int i = 0; i < 10; ++i) {
        editor.focusNextString();
    }
    REQUIRE(editor.focusedString() == 6);

    // Edit string 6 (lowest E2) down to D2 by step and compare with pasted drop D.
    REQUIRE(editor.setStringStep(6, Step::D));
    REQUIRE(editor.hasStagedChanges());
    const Tuning editedDropD = editor.stagedTuning();

    OpenStringEditorSession pastedLowFirst(Tuning::standardGuitar());
    REQUIRE(pastedLowFirst.pasteText("D2 A2 D3 G3 B3 E4", StringPasteOrder::LowestToHighest).ok);
    REQUIRE(pastedLowFirst.stagedTuning() == editedDropD);

    OpenStringEditorSession pastedHighFirst(Tuning::standardGuitar());
    REQUIRE(pastedHighFirst.pasteText("E4 B3 G3 D3 A2 D2", StringPasteOrder::HighestToLowest).ok);
    REQUIRE(pastedHighFirst.stagedTuning() == editedDropD);

    // Semitone stepping works cleanly and cancel() restores original standard tuning.
    editor.cancel();
    REQUIRE(!editor.hasStagedChanges());
    REQUIRE(editor.stagedTuning() == Tuning::standardGuitar());

    REQUIRE(editor.stepSemitones(6, -2));
    REQUIRE(editor.stagedTuning() == *Tuning::preset("guitar-drop-d"));
    REQUIRE(editor.auditionPitch(6) == Pitch(Step::D, 0, 2));
    REQUIRE(editor.auditionMidi(6, 2) == Pitch(Step::E, 0, 2).midiNumber());

    // Applying commits the staged tuning as the new original tuning.
    const Tuning applied = editor.apply();
    REQUIRE(applied == *Tuning::preset("guitar-drop-d"));
    REQUIRE(!editor.hasStagedChanges());

    // Respect physical string order even when pitches cross (re-entrant ukulele and crossed paste).
    OpenStringEditorSession uke(*Tuning::preset("ukulele"));
    const std::vector<OpenStringRow> ukeRows = uke.rows();
    REQUIRE(ukeRows.size() == 4);
    REQUIRE(ukeRows[0].pitch == Pitch(Step::A, 0, 4));
    REQUIRE(ukeRows[3].pitch == Pitch(Step::G, 0, 4)); // string 4 higher than strings 3 & 2
    REQUIRE(uke.pasteText("G4 C4 E4 C5", StringPasteOrder::LowestToHighest).ok);
    const std::vector<OpenStringRow> crossed = uke.rows();
    REQUIRE(crossed[0].stringNumber == 1);
    REQUIRE(crossed[0].pitch == Pitch(Step::C, 0, 5));
    REQUIRE(crossed[3].stringNumber == 4);
    REQUIRE(crossed[3].pitch == Pitch(Step::G, 0, 4));
}

TEST_CASE("Open string editor rejects partial and malformed pastes without altering any row",
          "[open_string_editor][core]") {
    OpenStringEditorSession editor(Tuning::standardGuitar());
    REQUIRE(editor.setStringStep(6, Step::D));
    const std::vector<OpenStringRow> before = editor.rows();

    const OpenStringPasteResult partial =
        editor.pasteText("E2 A2 D3 G3", StringPasteOrder::LowestToHighest);
    REQUIRE(!partial.ok);
    REQUIRE(!partial.error.empty());
    REQUIRE(editor.rows() == before);

    const OpenStringPasteResult malformed =
        editor.pasteText("D2 A2 Z9 G3 B3 E4", StringPasteOrder::LowestToHighest);
    REQUIRE(!malformed.ok);
    REQUIRE(!malformed.error.empty());
    REQUIRE(editor.rows() == before);

    const OpenStringPasteResult extra =
        editor.pasteText("E1 D2 A2 D3 G3 B3 E4", StringPasteOrder::LowestToHighest);
    REQUIRE(!extra.ok);
    REQUIRE(editor.rows() == before);
}
