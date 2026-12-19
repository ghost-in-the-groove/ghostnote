// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/personal_tuning.hpp>
#include <ghostnote/core/song.hpp>

#include <catch2/catch_test_macros.hpp>

#include <string>

namespace {

using ghostnote::core::builtInTuningPresets;
using ghostnote::core::Clef;
using ghostnote::core::InstrumentFamily;
using ghostnote::core::nameOf;
using ghostnote::core::parseTuningInOrder;
using ghostnote::core::PersonalLibraryError;
using ghostnote::core::PersonalTuningLibrary;
using ghostnote::core::Staff;
using ghostnote::core::Tuning;
using ghostnote::core::TuningPresetEntry;
using ghostnote::core::TuningPresetOperationResult;
using ghostnote::core::TuningStringOrder;

} // namespace

TEST_CASE("Personal tuning built-ins are read-only and duplicate to editable copies",
          "[personal_tuning][core]") {
    REQUIRE(nameOf(PersonalLibraryError::BuiltInReadOnly) == "built-in-read-only");
    REQUIRE(nameOf(TuningStringOrder::HighestToLowest) == "highest-to-lowest");

    const auto builtIns = builtInTuningPresets();
    REQUIRE(!builtIns.empty());
    for (const TuningPresetEntry& entry : builtIns) {
        REQUIRE(entry.builtIn);
    }

    PersonalTuningLibrary library;
    const Tuning openC = *Tuning::parse("C2 G2 C3 G3 C4 E4");

    // Colliding with a built-in name or modifying a built-in id fails cleanly.
    REQUIRE(library.save("Guitar Standard", InstrumentFamily::Guitars, openC).error ==
            PersonalLibraryError::BuiltInReadOnly);
    REQUIRE(library.rename("guitar", "My Guitar").error == PersonalLibraryError::BuiltInReadOnly);
    REQUIRE(library.remove("guitar").error == PersonalLibraryError::BuiltInReadOnly);

    // Duplicating a built-in produces an editable user copy.
    const TuningPresetOperationResult dup = library.duplicate("guitar-dadgad", "My DADGAD");
    REQUIRE(dup.ok);
    REQUIRE(dup.entry.has_value());
    REQUIRE(!dup.entry->builtIn);
    REQUIRE(dup.entry->family == InstrumentFamily::Guitars);
    REQUIRE(dup.entry->stringCount() == 6);

    // The editable copy can be renamed and deleted without touching the built-in.
    const TuningPresetOperationResult renamed = library.rename(dup.entry->id, "Celtic DADGAD");
    REQUIRE(renamed.ok);
    REQUIRE(library.findByName("Celtic DADGAD").has_value());
    REQUIRE(library.remove(dup.entry->id).ok);
    REQUIRE(library.findById("guitar-dadgad").has_value());
}

TEST_CASE("Personal tuning save, confirmation replace, string order, capo separation and song "
          "independence",
          "[personal_tuning][core]") {
    PersonalTuningLibrary library;

    // Parse highest-to-lowest (string 1 first) and preserve order metadata.
    const auto highFirst =
        parseTuningInOrder("E4 B3 F#3 D3 A2 D2", TuningStringOrder::HighestToLowest);
    REQUIRE(highFirst.has_value());
    REQUIRE(highFirst->toString() == "D2 A2 D3 F#3 B3 E4");

    const TuningPresetOperationResult savedFromTrack = library.saveFromTrack(
        "My Open D", InstrumentFamily::Guitars, *highFirst, 2, TuningStringOrder::HighestToLowest);
    REQUIRE(savedFromTrack.ok);
    REQUIRE(savedFromTrack.entry.has_value());
    // Capo at fret 2 must NOT shift saved open strings.
    REQUIRE(savedFromTrack.entry->tuning == *highFirst);
    REQUIRE(savedFromTrack.entry->formattedOpenStrings() == "E4 B3 F#3 D3 A2 D2");
    REQUIRE(savedFromTrack.message.find("capo") != std::string::npos);

    // Saving under an existing personal name requests confirmation first.
    const Tuning altered = *Tuning::parse("C#2 G#2 C#3 F#3 B3 E4");
    const TuningPresetOperationResult needConfirm =
        library.save("my open d", InstrumentFamily::Guitars, altered);
    REQUIRE(!needConfirm.ok);
    REQUIRE(needConfirm.error == PersonalLibraryError::ConfirmationRequired);
    REQUIRE(needConfirm.conflictingId == savedFromTrack.entry->id);

    // Confirming replacement updates in place and keeps the id.
    const TuningPresetOperationResult replaced = library.save(
        "My Open D", InstrumentFamily::Guitars, altered, TuningStringOrder::LowestToHighest, true);
    REQUIRE(replaced.ok);
    REQUIRE(replaced.entry->id == savedFromTrack.entry->id);
    REQUIRE(replaced.entry->tuning == altered);

    // Duplicate-name rejection on rename and duplicate.
    REQUIRE(library.save("Baritone 6", InstrumentFamily::Guitars, altered).ok);
    REQUIRE(library.rename(savedFromTrack.entry->id, "Baritone 6").error ==
            PersonalLibraryError::DuplicateName);
    REQUIRE(library.duplicate(savedFromTrack.entry->id, "Baritone 6").error ==
            PersonalLibraryError::DuplicateName);

    // Applying a personal tuning to a staff copies by value: renaming or deleting
    // the preset later leaves existing staves untouched.
    Staff staff(Clef::Treble8vb, library.findById(savedFromTrack.entry->id)->tuning, 2);
    REQUIRE(library.rename(savedFromTrack.entry->id, "Renamed Open").ok);
    REQUIRE(library.remove(savedFromTrack.entry->id).ok);
    REQUIRE(staff.tuning() == altered);
    REQUIRE(staff.capo() == 2);
}
