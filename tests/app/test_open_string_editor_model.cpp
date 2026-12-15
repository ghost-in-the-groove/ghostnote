// SPDX-License-Identifier: AGPL-3.0-or-later
#include "open_string_editor_model.hpp"
#include <QVariantMap>
#include <catch2/catch_test_macros.hpp>

namespace {

using ghostnote::app::OpenStringEditorModel;

} // namespace

TEST_CASE("OpenStringEditorModel exposes numbered rows, step edits, audition, validated paste, and "
          "cancel",
          "[open_string_editor][app]") {
    OpenStringEditorModel model;
    REQUIRE(model.stringCount() == 6);
    REQUIRE(model.focusedString() == 1);
    REQUIRE(!model.hasStagedChanges());

    // Edit lowest E2 (string 6) down to D2 by step (Step::D == 1) and verify staging.
    REQUIRE(model.setRowStep(6, 1));
    REQUIRE(model.hasStagedChanges());
    REQUIRE(model.stagedTuningText() == QStringLiteral("D2 A2 D3 G3 B3 E4"));
    REQUIRE(model.originalTuningText() == QStringLiteral("E2 A2 D3 G3 B3 E4"));

    // Keyboard focus navigation and audition emit expected string and MIDI number.
    model.focusNext();
    REQUIRE(model.focusedString() == 2);
    model.focusPrevious();
    REQUIRE(model.focusedString() == 1);
    REQUIRE(model.auditionString(6, 0));
    REQUIRE(model.lastAuditionedString() == 6);
    REQUIRE(model.lastAuditionedMidi() == 38); // D2

    // Cancel restores standard tuning.
    model.cancel();
    REQUIRE(!model.hasStagedChanges());
    REQUIRE(model.stagedTuningText() == QStringLiteral("E2 A2 D3 G3 B3 E4"));

    // Reject partial and malformed paste without touching any row.
    REQUIRE(!model.pasteTuningText(QStringLiteral("D2 A2 D3")));
    REQUIRE(!model.lastError().isEmpty());
    REQUIRE(!model.hasStagedChanges());

    REQUIRE(!model.pasteTuningText(QStringLiteral("D2 A2 BAD G3 B3 E4")));
    REQUIRE(!model.hasStagedChanges());

    // Valid paste with crossed pitch order keeps physical rows 1..N intact, then apply commits.
    REQUIRE(model.pasteTuningText(QStringLiteral("D2 A2 D3 G3 E3 E4"),
                                  QStringLiteral("lowest-to-highest")));
    const QVariantList rows = model.rows();
    REQUIRE(rows.size() == 6);
    REQUIRE(rows[1].toMap().value(QStringLiteral("pitch")).toString() == QStringLiteral("E3"));
    REQUIRE(rows[2].toMap().value(QStringLiteral("pitch")).toString() == QStringLiteral("G3"));
    REQUIRE(model.apply() == QStringLiteral("D2 A2 D3 G3 E3 E4"));
    REQUIRE(!model.hasStagedChanges());
}
