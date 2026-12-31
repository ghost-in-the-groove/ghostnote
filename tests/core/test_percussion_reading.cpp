// SPDX-License-Identifier: AGPL-3.0-or-later
// One recipe from a stroke to a note (ADR-0470): the same stroke is the same note
// whether drum entry, a MIDI key or a file's own name made it.
#include <ghostnote/core/measure.hpp>
#include <ghostnote/core/percussion.hpp>

#include <catch2/catch_test_macros.hpp>

using namespace ghostnote::core;

TEST_CASE("Percussion reading: a stroke is a note of its output key, with its id when the key "
          "does not say it",
          "[core][percussion]") {
    for (int id = 0; id < 128; ++id) {
        const DrumSound sound = drumSound(id);
        const Note note = drumNote(id);
        CAPTURE(id);
        CHECK(note.pitch.midiNumber() == sound.output);
        CHECK(note.drumArticulation == (id == sound.output ? 0 : id));
        CHECK(note.drumSource == 0);
        // The note says the stroke it was made for.
        CHECK(drumId(note) == id);
    }
    // The shaker is key 70 with its id 82, and the same note from every reader.
    const Note shaker = drumNote(82);
    CHECK(shaker.pitch.midiNumber() == 70);
    CHECK(shaker.drumArticulation == 82);
    CHECK(drumNoteOfKey(82).pitch.midiNumber() == shaker.pitch.midiNumber());
    CHECK(drumNoteOfKey(82).drumArticulation == shaker.drumArticulation);
}

TEST_CASE(
    "Percussion reading: a General MIDI key is the stroke of that number, other keys are only keys",
    "[core][percussion]") {
    CHECK(drumId(drumNoteOfKey(38)) == 38);
    CHECK(drumId(drumNoteOfKey(42)) == 42);
    CHECK(drumNoteOfKey(38).drumArticulation == 0);
    // A General MIDI key whose sound is another key's.
    CHECK(drumNoteOfKey(30).pitch.midiNumber() == 49);
    CHECK(drumId(drumNoteOfKey(30)) == 30);
    // The extended ids are editing identities, not universal MIDI assignments: key 91 is key
    // 91, not a rimshot, and keys outside the table's range are themselves.
    for (const int key : {0, 5, 26, 88, 91, 92, 100, 127}) {
        CAPTURE(key);
        const Note note = drumNoteOfKey(key);
        CHECK(note.pitch.midiNumber() == key);
        CHECK(note.drumArticulation == 0);
    }
}

TEST_CASE("Percussion reading: the key a stroke is exchanged as reads back to the stroke",
          "[core][percussion]") {
    for (int id = 0; id < 128; ++id) {
        CAPTURE(id);
        const int key = drumExchangeKey(id);
        CHECK(key >= 0);
        CHECK(key <= 127);
        if (id >= 27 && id <= 87 && drumKnown(id)) {
            CHECK(key == id);
            CHECK(drumId(drumNoteOfKey(key)) == id);
        } else {
            CHECK(key == drumSound(id).output);
        }
    }
    CHECK(drumExchangeKey(82) == 82);
    CHECK(drumExchangeKey(91) == 40); // a rimshot is an electric snare to MIDI
    CHECK(drumExchangeKey(92) == 46);
    // A note that names no stroke is exchanged as its own key, even one that is an extended id.
    CHECK(drumExchangeKey(drumNoteOfKey(91)) == 91);
    CHECK(drumExchangeKey(drumNote(91)) == 40);
    CHECK(drumExchangeKey(drumNote(82)) == 82);
    CHECK(drumExchangeKey(drumNote(36)) == 36);
}

TEST_CASE("Percussion reading: a key names a source of the kit when it is the only one",
          "[core][percussion]") {
    DrumKit kit;
    kit.sources = {{.piece = "Snare", .technique = "Hit", .midi = 38, .line = 3, .id = 38},
                   {.piece = "Kick", .technique = "Hit", .midi = 36, .line = 7, .id = 36},
                   {.piece = "Snare", .technique = "Again", .midi = 38, .line = 3, .id = 38}};
    Note kick;
    kick.pitch = Pitch::fromMidi(36);
    Note snare;
    snare.pitch = Pitch::fromMidi(38);
    Note rim = drumNote(91);
    CHECK(impliedDrumSource(&kit, kick) == 2);
    CHECK(impliedDrumSource(&kit, snare) == 0); // two entries share the key
    CHECK(impliedDrumSource(&kit, rim) == 0);   // it names its own stroke
    CHECK(impliedDrumSource(nullptr, kick) == 0);
}

TEST_CASE("Percussion reading: the keys past General MIDI's are the kit's own",
          "[core][percussion]") {
    CHECK(drumNamed("Half-open hi-hat") == 92);
    CHECK(drumNamed("Snare") == 38);
    CHECK(drumNamed("Half-open") == 0);
    CHECK(drumNamed("") == 0);
    CHECK(drumKitKey(26));
    CHECK_FALSE(drumKitKey(27));
    CHECK_FALSE(drumKitKey(87));
    CHECK(drumKitKey(88));
}

TEST_CASE("Percussion reading: how far open a hi-hat is says how it is written",
          "[core][percussion]") {
    // The signs, where the pedal is for each, and back.
    for (const int stroke : {42, 92, 46}) {
        CHECK(hatStrokeAt(hatPedalOf(stroke)) == stroke);
        CHECK(hatPedalOf(drumNote(stroke)) == hatPedalOf(stroke));
    }
    CHECK(hatStrokeAt(127) == 42);
    CHECK(hatStrokeAt(90) == 42); // some electronic kits' most
    CHECK(hatStrokeAt(87) == 92);
    CHECK(hatStrokeAt(43) == 46);
    CHECK(hatPedalOf(drumNote(44)) == -1); // the foot closes it, no stick opens it

    // Opened, it stays on the tip; without a value it is the plain sign again.
    Note hat = drumNote(42);
    setHatPedal(hat, {70});
    CHECK(hat.pitch.midiNumber() == 42);
    CHECK(drumId(hat) == 92);
    CHECK(hatPedalOf(hat) == 70);
    setHatPedal(hat, {});
    CHECK(hat == drumNote(92));
    Note snare = drumNote(38);
    setHatPedal(snare, {10});
    CHECK(snare == drumNote(38));

    // From one place of the hat to another it keeps its opening; off it, none.
    setHatPedal(hat, {60});
    strikeDrumKey(hat, 18, kDrumByPedal);
    CHECK(hat.pitch.midiNumber() == 18);
    CHECK(drumId(hat) == 92);
    CHECK(hat.effects.hatPedal == HatPedal{60});
    strikeDrumKey(hat, 38, 0);
    CHECK(hat == drumNote(38));
    strikeDrumKey(hat, 46, kDrumByPedal); // from another drum, closed
    CHECK(drumId(hat) == 42);
    CHECK(hatPedalOf(hat) == 96);
}

TEST_CASE("Percussion: a hi-hat keeps where its pedal goes as it is struck elsewhere") {
    Note hat = drumNote(46);
    setHatPedal(hat, {.value = 20, .to = 127});
    CHECK(hat.effects.hatPedal.moves());
    CHECK(drumId(hat) == 46); // the score writes how it is struck
    strikeDrumKey(hat, 18, kDrumByPedal);
    CHECK(hat.effects.hatPedal == HatPedal{.value = 20, .to = 127});
    CHECK_FALSE(HatPedal{.value = 20, .to = 20}.moves());
    CHECK_FALSE(HatPedal{.value = -1, .to = 20}.isValid());
}
