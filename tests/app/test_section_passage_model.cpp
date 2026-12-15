// SPDX-License-Identifier: AGPL-3.0-or-later
#include "section_passage_model.hpp"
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
