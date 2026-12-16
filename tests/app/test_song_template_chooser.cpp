// SPDX-License-Identifier: AGPL-3.0-or-later
#include "song_template_chooser.hpp"
#include <QVariantMap>
#include <catch2/catch_test_macros.hpp>

namespace {

using ghostnote::app::SongTemplateChooser;

} // namespace

TEST_CASE("SongTemplateChooser previews and instantiates every built-in template and blank path",
          "[song_templates][app]") {
    SongTemplateChooser chooser;
    const QVariantList items = chooser.templates();
    REQUIRE(items.size() == 11);

    // Direct blank-song path stays independent of selection.
    const auto blank = chooser.createBlankSong();
    REQUIRE(blank.trackCount() == 1);
    REQUIRE(blank.measureCount() == 8);
    REQUIRE(blank.info().title.empty());

    // Instantiate every template through the chooser and verify caret, staves,
    // source path, and immutability of the catalogue.
    for (const QVariant& item : items) {
        const QVariantMap summary = item.toMap();
        const QString id = summary.value(QStringLiteral("id")).toString();
        CAPTURE(id.toStdString());

        const QVariantMap result = chooser.instantiateSummary(id);
        REQUIRE(result.value(QStringLiteral("ok")).toBool());
        REQUIRE(!result.value(QStringLiteral("hasSourcePath")).toBool());
        REQUIRE(result.value(QStringLiteral("firstCaretTrack")).toInt() == 0);
        REQUIRE(result.value(QStringLiteral("firstCaretStaff")).toInt() == 0);
        REQUIRE(result.value(QStringLiteral("firstCaretMeasure")).toInt() == 0);
        REQUIRE(result.value(QStringLiteral("trackCount")).toInt() ==
                summary.value(QStringLiteral("trackCount")).toInt());
        REQUIRE(result.value(QStringLiteral("measureCount")).toInt() ==
                summary.value(QStringLiteral("measureCount")).toInt());
        REQUIRE(!result.value(QStringLiteral("staves")).toList().isEmpty());
    }

    chooser.setSelectedTemplateId(QStringLiteral("rock-band"));
    const QVariantMap selected = chooser.selectedSummary();
    REQUIRE(selected.value(QStringLiteral("name")).toString() == QStringLiteral("Rock Band"));
    REQUIRE(selected.value(QStringLiteral("sections")).toList().size() == 5);

    const QVariantMap missing = chooser.instantiateSummary(QStringLiteral("unknown-preset"));
    REQUIRE(!missing.value(QStringLiteral("ok")).toBool());
    REQUIRE(!chooser.lastError().isEmpty());
}
