// SPDX-License-Identifier: AGPL-3.0-or-later
#include "chord_explorer_model.hpp"
#include <catch2/catch_test_macros.hpp>

namespace {

using ghostnote::app::ChordExplorerModel;

} // namespace

TEST_CASE("ChordExplorerModel synchronizes query search, structured builder, tones and free text",
          "[chord_explorer][app]") {
    ChordExplorerModel model;
    model.openForSymbol(QStringLiteral("Cmaj7"));

    REQUIRE(model.resolved());
    REQUIRE(model.status() == QStringLiteral("resolved"));
    REQUIRE(model.activeSymbol() == QStringLiteral("Cmaj7"));
    REQUIRE(model.originalSymbol() == QStringLiteral("Cmaj7"));
    REQUIRE(model.tones().size() == 4);

    // Partial, unsupported and invalid queries never clobber the valid symbol.
    model.setQuery(QStringLiteral("Cadd"));
    REQUIRE(!model.resolved());
    REQUIRE(model.status() == QStringLiteral("partial"));
    REQUIRE(model.activeSymbol() == QStringLiteral("Cmaj7"));
    REQUIRE(!model.suggestions().isEmpty());

    model.setQuery(QStringLiteral("Cunknown"));
    REQUIRE(model.status() == QStringLiteral("unsupported-suffix"));
    REQUIRE(model.activeSymbol() == QStringLiteral("Cmaj7"));

    // Structured builder edits update activeSymbol and constituent tones equivalently to name
    // lookup.
    model.setBuilderRoot(4, 0);       // G
    model.setBuilderQuality(0);       // Major
    model.setBuilderSeventh(1);       // Minor7
    model.toggleAlteration(9, -1);    // b9
    model.setBuilderBass(true, 1, 0); // /D
    REQUIRE(model.resolved());
    REQUIRE(model.canonicalName() == QStringLiteral("G7b9/D"));
    REQUIRE(model.bassPitch() == QStringLiteral("D"));

    const QVariantList builtTones = model.tones();
    ChordExplorerModel namedModel;
    namedModel.setQuery(QStringLiteral("G7(b9)/D"));
    REQUIRE(namedModel.resolved());
    REQUIRE(namedModel.canonicalName() == QStringLiteral("G7b9/D"));
    REQUIRE(namedModel.tones() == builtTones);

    // Free-text fallback preserves arbitrary symbols, and cancel restores originalSymbol.
    REQUIRE(model.applyFreeText(QStringLiteral("N.C.")));
    REQUIRE(model.freeTextMode());
    REQUIRE(model.activeSymbol() == QStringLiteral("N.C."));

    model.cancel();
    REQUIRE(model.activeSymbol() == QStringLiteral("Cmaj7"));
    REQUIRE(!model.freeTextMode());
}
