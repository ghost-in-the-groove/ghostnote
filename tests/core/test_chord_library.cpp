// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/chord_fingering.hpp>
#include <ghostnote/core/chord_instrument.hpp>
#include <ghostnote/core/chord_library.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/measure.hpp>
#include <ghostnote/core/pitch.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tuning.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <optional>
#include <string>
#include <vector>

namespace {

using namespace ghostnote::core;

} // namespace

TEST_CASE("Chord library protects built-ins, supports personal copies, favourites, and filters",
          "[core][chord][library]") {
    ChordLibrary lib(true);
    const std::optional<ChordLibraryItem> builtinC = lib.findById("builtin:c-open");
    REQUIRE(builtinC.has_value());
    CHECK(builtinC->builtin);

    // Built-ins cannot be overwritten or deleted directly.
    ChordLibraryItem modified = *builtinC;
    modified.name = "My C";
    CHECK(lib.updateItem("builtin:c-open", modified).error ==
          PersonalLibraryError::BuiltInReadOnly);
    CHECK(lib.removeItem("builtin:c-open").error == PersonalLibraryError::BuiltInReadOnly);

    // Favourites toggle works on built-ins without losing read-only status.
    REQUIRE(lib.toggleFavourite("builtin:c-open").ok);
    CHECK(lib.findById("builtin:c-open")->favourite);
    CHECK(lib.builtinFavouriteIds() == std::vector<std::string>{"builtin:c-open"});

    // Duplicating a built-in yields an editable personal copy.
    const ChordLibraryMutation dup = lib.duplicateItem("builtin:c-open", "Warm Open C");
    REQUIRE(dup.ok);
    const std::optional<ChordLibraryItem> personalC = lib.findById(dup.entry->id);
    REQUIRE(personalC.has_value());
    CHECK_FALSE(personalC->builtin);
    CHECK(personalC->name == "Warm Open C");
    CHECK(personalC->tuning == Tuning::standardGuitar().toString());
    CHECK(personalC->stringCount == 6);

    // A copy without a name is called after its source.
    const ChordLibraryMutation copy = lib.duplicateItem("builtin:c-open");
    REQUIRE(copy.ok);
    CHECK(copy.entry->name == "C (Copy)");
    CHECK(copy.entry->id == "personal-c-copy");
    REQUIRE(lib.removeItem(copy.entry->id).ok);

    // A personal chord may take a built-in's name: "C" is a voicing of one's own too.
    ChordLibraryItem ownC;
    ownC.name = "C";
    ownC.chordSymbol = "C";
    ownC.relativeFrets = parseFretShape("x35553", 6);
    const ChordLibraryMutation addedOwnC = lib.addItem(ownC);
    REQUIRE(addedOwnC.ok);
    REQUIRE(lib.removeItem(addedOwnC.entry->id).ok);

    // Duplicate personal names ask for confirmation unless replaceExisting is set.
    ChordLibraryItem conflict;
    conflict.name = "warm open c";
    conflict.chordSymbol = "Cadd9";
    conflict.relativeFrets = parseFretShape("x32030", 6);
    conflict.tuning = "guitar";
    conflict.tags = {"Custom", "Open", "custom"};
    conflict.favourite = true;
    CHECK(lib.addItem(conflict, false).error == PersonalLibraryError::ConfirmationRequired);
    REQUIRE(lib.addItem(conflict, true).ok);
    const std::optional<ChordLibraryItem> replaced = lib.findById(dup.entry->id);
    REQUIRE(replaced.has_value());
    CHECK(replaced->chordSymbol == "Cadd9");
    CHECK(replaced->tags == std::vector<std::string>{"custom", "open"});

    // Optional shape harmony-only item is also allowed.
    ChordLibraryItem harmonyOnly;
    harmonyOnly.name = "Lush Dream Em9";
    harmonyOnly.chordSymbol = "Em9";
    harmonyOnly.tags = {"jazz", "color"};
    harmonyOnly.favourite = true;
    const ChordLibraryMutation addedHarmony = lib.addItem(harmonyOnly);
    REQUIRE(addedHarmony.ok);

    CHECK(lib.filter(ChordLibraryFilter{.favouritesOnly = true}).size() == 3);
    CHECK(lib.filter(ChordLibraryFilter{.tag = "jazz", .personalOnly = true}).size() == 1);
    CHECK(lib.filter(ChordLibraryFilter{.query = "ukulele"}).size() == 1);
    CHECK(lib.filter(ChordLibraryFilter{.stringCount = 4}).size() == 1);
}

TEST_CASE("Chord library saves a removed favourite again", "[core][chord][library]") {
    ChordLibrary lib(true);
    ChordLibraryItem am7;
    am7.name = "Am7 - x02010";
    am7.chordSymbol = "Am7";
    am7.relativeFrets = parseFretShape("x02010", 6);
    am7.tuning = "guitar";

    const ChordLibraryMutation first = lib.saveFavourite(am7);
    REQUIRE(first.ok);
    // Already a favourite, or unmarked: the same chord is marked, not doubled.
    CHECK(lib.saveFavourite(am7).ok);
    REQUIRE(lib.toggleFavourite(first.entry->id).ok);
    CHECK(lib.favourites().empty());
    REQUIRE(lib.saveFavourite(am7).ok);
    CHECK(lib.favourites().size() == 1);
    CHECK(lib.personalItems().size() == 1);

    // The same shape under a capo is another voicing with a name of its own.
    am7.capo = 2;
    const ChordLibraryMutation capoed = lib.saveFavourite(am7);
    REQUIRE(capoed.ok);
    CHECK(capoed.entry->name == "Am7 - x02010 (2)");
    CHECK(lib.favourites().size() == 2);
}

TEST_CASE("Chord library recall distinguishes physical shape preservation from sounding harmony",
          "[core][chord][library]") {
    ChordLibrary lib(true);
    const std::optional<ChordLibraryItem> guitarC = lib.findById("builtin:c-open");
    REQUIRE(guitarC.has_value());

    // Exact context match on standard guitar.
    const ChordLibraryRecall exactRecall =
        recallChordItem(*guitarC, Tuning::standardGuitar(), 0, 24, ChordRecallMode::PhysicalShape);
    CHECK(exactRecall.status == ChordRecallStatus::Valid);
    CHECK(exactRecall.validForTarget);
    CHECK(exactRecall.contextMatched);
    CHECK(exactRecall.recalledFrets == guitarC->relativeFrets);

    // Drop D leaves x32010 sounding as C (6th string is muted), revalidating the physical shape.
    const Tuning dropD = *Tuning::preset("guitar-drop-d");
    const ChordLibraryRecall dropDPhysical =
        recallChordItem(*guitarC, dropD, 0, 24, ChordRecallMode::PhysicalShape);
    CHECK(dropDPhysical.validForTarget);
    CHECK_FALSE(dropDPhysical.contextMatched);
    CHECK(dropDPhysical.status == ChordRecallStatus::RevalidatedPhysical);
    CHECK(dropDPhysical.recalledFrets == guitarC->relativeFrets);

    // Open G changes strings 5 and 1: physical shape stays playable but changes sounding harmony,
    // while SoundingHarmony finds true C major shapes under Open G.
    const Tuning openG = *Tuning::preset("guitar-open-g");
    const ChordLibraryRecall openGPhysical =
        recallChordItem(*guitarC, openG, 0, 24, ChordRecallMode::PhysicalShape);
    CHECK(openGPhysical.status == ChordRecallStatus::RevalidatedPhysical);
    CHECK(openGPhysical.validForTarget);
    CHECK(openGPhysical.recalledFrets == guitarC->relativeFrets);
    CHECK_FALSE(openGPhysical.alternatives.empty());

    const ChordLibraryRecall openGHarmony =
        recallChordItem(*guitarC, openG, 0, 24, ChordRecallMode::SoundingHarmony);
    CHECK(openGHarmony.status == ChordRecallStatus::HarmonyMatched);
    CHECK(openGHarmony.validForTarget);
    REQUIRE(openGHarmony.recalledFrets.has_value());
    CHECK(*openGHarmony.recalledFrets != *guitarC->relativeFrets);
    const ChordAnalysis cMajor = *describeChordName("C");
    const FingeringValidation verifyOpenG =
        validateChordFingering(openG, *openGHarmony.recalledFrets, 0, {}, {}, &cMajor);
    CHECK(verifyOpenG.playable);

    // 4-string ukulele: PhysicalShape cannot fit 6-string shape -> NeedsAlternative;
    // SoundingHarmony returns a valid 4-string C major voicing.
    Song ukeSong;
    ukeSong.addTrack(Track::fromPreset(*findInstrumentPreset("ukulele")));
    ukeSong.appendMeasures(1);
    const ResolvedInstrument ukeResolved = resolveChordInstrument(ukeSong, 0, 0);

    const ChordLibraryRecall ukePhysical =
        recallChordItem(*guitarC, ukeResolved, ChordRecallMode::PhysicalShape);
    CHECK(ukePhysical.status == ChordRecallStatus::NeedsAlternative);
    CHECK_FALSE(ukePhysical.validForTarget);
    CHECK_FALSE(ukePhysical.alternatives.empty());

    const ChordLibraryRecall ukeHarmony =
        recallChordItem(*guitarC, ukeResolved, ChordRecallMode::SoundingHarmony);
    CHECK(ukeHarmony.status == ChordRecallStatus::HarmonyMatched);
    CHECK(ukeHarmony.validForTarget);
    REQUIRE(ukeHarmony.recalledFrets.has_value());
    CHECK(ukeHarmony.recalledFrets->size() == 4);

    // Keyboard returns HarmonyOnly; drums return UnsupportedInstrument.
    Song pianoSong;
    pianoSong.addTrack(Track::fromPreset(*findInstrumentPreset("piano")));
    pianoSong.appendMeasures(1);
    CHECK(recallChordItem(*guitarC, resolveChordInstrument(pianoSong, 0, 0)).status ==
          ChordRecallStatus::HarmonyOnly);

    Song drumSong;
    drumSong.addTrack(Track::fromPreset(*findInstrumentPreset("drum-kit")));
    drumSong.appendMeasures(1);
    CHECK(recallChordItem(*guitarC, resolveChordInstrument(drumSong, 0, 0)).status ==
          ChordRecallStatus::UnsupportedInstrument);
}

TEST_CASE("Chord library deletion leaves inserted score music untouched",
          "[core][chord][library]") {
    ChordLibrary lib(false);
    ChordLibraryItem custom;
    custom.name = "Hero C";
    custom.chordSymbol = "C";
    custom.relativeFrets = parseFretShape("x32010", 6);
    custom.tuning = "guitar";
    const ChordLibraryMutation saved = lib.addItem(custom);
    REQUIRE(saved.ok);

    const InstrumentPreset* guitarPreset = findInstrumentPreset("acoustic-guitar");
    REQUIRE(guitarPreset != nullptr);
    Song song;
    song.addTrack(Track::fromPreset(*guitarPreset));
    song.appendMeasures(1);
    Beat beat;
    beat.chord = SharedOptional<ChordSymbol>(ChordSymbol{
        .name = custom.chordSymbol,
        .diagram = ChordDiagram::ofFrets({-1, 3, 2, 0, 1, 0}),
    });
    beat.notes.push_back(Note{.pitch = Pitch(Step::C, 0, 3), .position = FretPosition{5, 3}});
    song.track(0).staff(0).measure(0).voices[0].beats.push_back(beat);

    REQUIRE(lib.removeItem(saved.entry->id).ok);
    CHECK(lib.personalItems().empty());
    const Beat& keptBeat = song.track(0).staff(0).measure(0).voices[0].beats.front();
    REQUIRE(keptBeat.chord.hasValue());
    CHECK(keptBeat.chord->name == "C");
    REQUIRE(keptBeat.chord->diagram.has_value());
    CHECK(keptBeat.chord->diagram->frets == std::vector<std::int8_t>{-1, 3, 2, 0, 1, 0});
    CHECK(keptBeat.notes.size() == 1);
}
