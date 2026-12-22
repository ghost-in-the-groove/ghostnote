// SPDX-License-Identifier: AGPL-3.0-or-later
#include "section_passage_model.hpp"
#include "songs_to_edit.hpp"
#include <QVariantMap>
#include <catch2/catch_test_macros.hpp>

namespace {

using ghostnote::app::SectionPassageModel;
using ghostnote::core::Document;
using ghostnote::core::Song;

Song makeSong() {
    Song song;
    song.appendMeasures(10);
    song.measureHeader(0).section = "Intro";
    song.measureHeader(6).section = "Bridge";
    return song;
}

} // namespace

TEST_CASE(
    "SectionPassageModel previews boundaries, respects cancel and commits replace confirmation",
    "[section_passage][app]") {
    Document doc(makeSong());
    SectionPassageModel model;

    // Selection 2..7 starts on empty boundary 2, ends before Bridge (5), and flags Bridge inside.
    model.openForSelection(doc.song(), 2, 7);
    REQUIRE(model.valid());
    REQUIRE(model.boundaryMeasure() == 2);
    REQUIRE(model.effectiveEndMeasure() == 5);
    REQUIRE(!model.requiresReplaceConfirmation());
    REQUIRE(model.interiorBoundaries().size() == 1);
    REQUIRE(model.sections().size() == 2);

    // Cancelling leaves song sections and ranges completely unchanged.
    model.setDraftName(QStringLiteral("Temporary"));
    model.cancel();
    REQUIRE(doc.song().measureHeader(2).section.empty());
    REQUIRE(model.lastStatus() == QStringLiteral("cancelled"));

    // Selecting measure 6..9 requires confirmation before replacing "Bridge".
    model.openForSelection(doc.song(), 6, 9);
    REQUIRE(model.requiresReplaceConfirmation());
    REQUIRE(model.existingBoundaryName() == QStringLiteral("Bridge"));

    REQUIRE(!model.applyTo(doc, QStringLiteral("Outro"), false));
    REQUIRE(model.lastStatus() == QStringLiteral("confirmation-required"));
    REQUIRE(doc.song().measureHeader(6).section == "Bridge");

    REQUIRE(model.applyTo(doc, QStringLiteral("Outro"), true));
    REQUIRE(model.lastStatus() == QStringLiteral("applied"));
    REQUIRE(doc.song().measureHeader(6).section == "Outro");
    REQUIRE(model.sections().size() == 2);
    REQUIRE(model.sections()[1].toMap().value(QStringLiteral("name")).toString() ==
            QStringLiteral("Outro"));

    // Undoing restores prior boundary and refresh updates model spans cleanly.
    doc.undo();
    model.refreshFromSong(doc.song());
    REQUIRE(doc.song().measureHeader(6).section == "Bridge");
    REQUIRE(model.sections()[1].toMap().value(QStringLiteral("name")).toString() ==
            QStringLiteral("Bridge"));
}

TEST_CASE("Naming a selection previews boundaries and protects an existing section",
          "[app][section_passage]") {
    ghostnote::app::testing::SongToEdit song("new");
    auto& score = song.score;
    score.setSection(0, QStringLiteral("Intro"));
    score.setSection(4, QStringLiteral("Verse"));
    REQUIRE(song.laidOut());
    score.selectAll();
    const auto p = score.sectionPassage();
    CHECK(p.value(QStringLiteral("last")).toInt() == 4);
    CHECK(p.value(QStringLiteral("inside")).toString().contains(QStringLiteral("Verse")));
    CHECK_FALSE(score.namePassage(QStringLiteral("Bridge"), false));
    CHECK(score.hasSelection());
    CHECK(score.sectionPassage() == p);
    REQUIRE(score.namePassage(QStringLiteral("Bridge"), true));
    REQUIRE(song.laidOut());
    CHECK(score.editedSong()->measureHeader(0).section == "Bridge");
    CHECK(score.editedSong()->measureHeader(4).section == "Verse");
    score.undo();
    REQUIRE(song.laidOut());
    CHECK(score.editedSong()->measureHeader(0).section == "Intro");
}
