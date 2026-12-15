// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/document.hpp>
#include <ghostnote/core/section_passage.hpp>

#include <catch2/catch_test_macros.hpp>

namespace {

using ghostnote::core::Document;
using ghostnote::core::nameOf;
using ghostnote::core::planSectionFromSelection;
using ghostnote::core::previewSectionFromSelection;
using ghostnote::core::SectionPassagePreview;
using ghostnote::core::SectionPassageResult;
using ghostnote::core::SectionPassageStatus;
using ghostnote::core::SectionSpan;
using ghostnote::core::Song;
using ghostnote::core::songSectionSpans;

Song makeSongWithSections() {
    Song song;
    song.appendMeasures(12);
    song.measureHeader(0).section = "Intro";
    song.measureHeader(4).section = "Verse";
    song.measureHeader(8).section = "Chorus";
    return song;
}

} // namespace

TEST_CASE("Section passage preview uses first selected measure and explains boundaries",
          "[section_passage][core]") {
    REQUIRE(nameOf(SectionPassageStatus::ConfirmationRequired) == "confirmation-required");

    const Song song = makeSongWithSections();

    // Canonical section spans divide the song cleanly for navigation, overview and timeline.
    const auto spans = songSectionSpans(song);
    REQUIRE(spans.size() == 3);
    REQUIRE(spans[0] == SectionSpan{"Intro", 0, 3});
    REQUIRE(spans[1] == SectionSpan{"Verse", 4, 7});
    REQUIRE(spans[2] == SectionSpan{"Chorus", 8, 11});
    REQUIRE(spans[0].measureCount() == 4);

    // Reversed selection [5, 2] normalizes to boundary = 2 and ends before Chorus (measure 8 -> 7?
    // No, Verse is at 4 -> 3).
    const SectionPassagePreview preview = previewSectionFromSelection(song, 5, 2);
    REQUIRE(preview.valid);
    REQUIRE(preview.boundaryMeasure == 2);
    REQUIRE(preview.selectionEndMeasure == 5);
    REQUIRE(preview.effectiveEndMeasure == 3);
    REQUIRE(preview.existingBoundaryName.empty());
    REQUIRE(!preview.requiresReplaceConfirmation);
    REQUIRE(preview.interiorBoundaries.size() == 1);
    REQUIRE(preview.interiorBoundaries[0].name == "Verse");
    REQUIRE(preview.interiorBoundaries[0].startMeasure == 4);
    REQUIRE(preview.explanation.find("Verse") != std::string::npos);

    // Selecting at an existing boundary flags replacement confirmation.
    const SectionPassagePreview atBoundary = previewSectionFromSelection(song, 4, 7);
    REQUIRE(atBoundary.valid);
    REQUIRE(atBoundary.boundaryMeasure == 4);
    REQUIRE(atBoundary.effectiveEndMeasure == 7);
    REQUIRE(atBoundary.existingBoundaryName == "Verse");
    REQUIRE(atBoundary.requiresReplaceConfirmation);
    REQUIRE(atBoundary.interiorBoundaries.empty());
}

TEST_CASE("Section passage planner requires confirmation to replace and supports undo",
          "[section_passage][core]") {
    Document doc(makeSongWithSections());

    // Replacing existing section "Verse" at measure 4 without confirmation leaves song unchanged.
    const SectionPassageResult blocked =
        planSectionFromSelection(doc.song(), 4, 6, "Pre-Chorus", false);
    REQUIRE(blocked.status == SectionPassageStatus::ConfirmationRequired);
    REQUIRE(blocked.command == nullptr);
    REQUIRE(doc.song().measureHeader(4).section == "Verse");

    // Empty name is refused.
    const SectionPassageResult empty = planSectionFromSelection(doc.song(), 2, 3, "   ", false);
    REQUIRE(empty.status == SectionPassageStatus::EmptyName);
    REQUIRE(empty.command == nullptr);

    // Confirming replacement produces an undoable command.
    SectionPassageResult confirmed = planSectionFromSelection(doc.song(), 4, 6, "Pre-Chorus", true);
    REQUIRE(confirmed.status == SectionPassageStatus::Applied);
    REQUIRE(confirmed.command != nullptr);
    doc.execute(std::move(confirmed.command));

    const auto updatedSpans = songSectionSpans(doc.song());
    REQUIRE(updatedSpans.size() == 3);
    REQUIRE(updatedSpans[1] == SectionSpan{"Pre-Chorus", 4, 7});

    doc.undo();
    REQUIRE(doc.song().measureHeader(4).section == "Verse");
    REQUIRE(songSectionSpans(doc.song())[1] == SectionSpan{"Verse", 4, 7});
}
