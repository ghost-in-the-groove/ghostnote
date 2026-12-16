// SPDX-License-Identifier: AGPL-3.0-or-later
#include "measure_batch_model.hpp"
#include <catch2/catch_test_macros.hpp>

namespace {

using ghostnote::app::MeasureBatchModel;
using ghostnote::core::Document;
using ghostnote::core::findInstrumentPreset;
using ghostnote::core::Song;
using ghostnote::core::Track;

Document makeDoc(std::size_t measures) {
    Song song;
    song.addTrack(Track::fromPreset(*findInstrumentPreset("electric-guitar")));
    song.appendMeasures(measures);
    return Document(std::move(song));
}

} // namespace

TEST_CASE(
    "MeasureBatchModel previews resulting measure count, rejects overflow, and applies undoably",
    "[measure_batch][app]") {
    Document doc = makeDoc(4);
    MeasureBatchModel model;

    model.previewInsert(doc.song(), 1, true, 3);
    REQUIRE(model.ready());
    REQUIRE(model.status() == QStringLiteral("ready"));
    REQUIRE(!model.isPhysicalCopy());
    REQUIRE(model.insertAt() == 2);
    REQUIRE(model.currentMeasureCount() == 4);
    REQUIRE(model.resultingMeasureCount() == 7);

    // Overflow rejects before mutating document.
    REQUIRE(!model.applyInsert(doc, 1, true, 5, 8));
    REQUIRE(model.status() == QStringLiteral("exceeds-measure-limit"));
    REQUIRE(!model.ready());
    REQUIRE(doc.song().measureCount() == 4);

    // Insert before anchor 0 succeeds and undoes cleanly.
    REQUIRE(model.applyInsert(doc, 0, false, 2));
    REQUIRE(model.insertAt() == 0);
    REQUIRE(doc.song().measureCount() == 6);
    doc.undo();
    REQUIRE(doc.song().measureCount() == 4);

    // Duplicate last & repeat selection report physical copies and resulting counts.
    model.previewDuplicateLast(doc.song(), 2);
    REQUIRE(model.isPhysicalCopy());
    REQUIRE(model.resultingMeasureCount() == 6);
    REQUIRE(model.applyDuplicateLast(doc, 2));
    REQUIRE(doc.song().measureCount() == 6);

    REQUIRE(model.applyRepeatSelection(doc, 0, 1, 2));
    REQUIRE(doc.song().measureCount() == 10);
    doc.undo();
    REQUIRE(doc.song().measureCount() == 6);
}
