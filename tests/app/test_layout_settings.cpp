// SPDX-License-Identifier: AGPL-3.0-or-later
// The score is laid out with the song's layout settings (ADR-0153): its paper,
// staff space and margins, density and least distances. The document reads
// them and sets them as one undo step, and the pages follow.
#include "score_document.hpp"
#include "songs_to_edit.hpp"
#include <QSizeF>
#include <QString>
#include <QVariant>
#include <QVariantMap>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

namespace {

using Catch::Matchers::WithinAbs;
using ghostnote::app::ScoreDocument;
using ghostnote::app::testing::SongToEdit;

// The page the score shows, in millimetres.
QSizeF paperOf(const ScoreDocument& score) {
    return score.pageSize() * score.staffSpace();
}

QVariantMap withSetting(QVariantMap settings, const QString& name, const QVariant& value) {
    settings.insert(name, value);
    return settings;
}

} // namespace

TEST_CASE("layout settings: the document reads the song's, A4 unless set") {
    SongToEdit song("new");
    const QVariantMap settings = song.score.layoutSettings();
    CHECK(settings.value(QStringLiteral("paperWidth")).toDouble() == 210.0);
    CHECK(settings.value(QStringLiteral("paperHeight")).toDouble() == 297.0);
    CHECK(settings.value(QStringLiteral("staffSpace")).toDouble() == 1.75);
    CHECK(settings.value(QStringLiteral("margin")).toDouble() == 15.0);
    CHECK(settings.value(QStringLiteral("density")).toInt() == 0); // as in Settings
    CHECK(settings.value(QStringLiteral("staffDistance")).toDouble() == 4.0);
    CHECK(settings.value(QStringLiteral("staffInkGap")).toDouble() == 1.0);
    CHECK(settings.value(QStringLiteral("systemDistance")).toDouble() == 6.0);
    CHECK(settings.value(QStringLiteral("systemInkGap")).toDouble() == 2.0);
    CHECK(settings.value(QStringLiteral("lastSystemFill")).toDouble() == 0.6);
    CHECK_THAT(paperOf(song.score).width(), WithinAbs(210.0, 1e-6));
    CHECK_THAT(paperOf(song.score).height(), WithinAbs(297.0, 1e-6));
}

TEST_CASE("layout settings: Letter paper lays the pages out on Letter, one undo step") {
    SongToEdit song("new");
    const QVariantMap a4 = song.score.layoutSettings();
    QVariantMap letter = withSetting(a4, QStringLiteral("paperWidth"), 215.9);
    letter.insert(QStringLiteral("paperHeight"), 279.4);

    REQUIRE(song.score.setLayoutSettings(letter));
    REQUIRE(song.laidOut());
    CHECK(song.score.layoutSettings() == letter);
    CHECK_THAT(paperOf(song.score).width(), WithinAbs(215.9, 1e-6));
    CHECK_THAT(paperOf(song.score).height(), WithinAbs(279.4, 1e-6));
    CHECK(song.score.modified());

    song.score.undo();
    REQUIRE(song.laidOut());
    CHECK(song.score.layoutSettings() == a4);
    CHECK_THAT(paperOf(song.score).width(), WithinAbs(210.0, 1e-6));
    CHECK(song.unchanged());
}

TEST_CASE("layout settings: larger staves take more pages; the same settings change nothing") {
    SongToEdit song("new");
    song.score.setMeasureCount(64);
    REQUIRE(song.laidOut());
    const int pages = song.score.pageCount();
    const QVariantMap before = song.score.layoutSettings();

    // The same settings again: nothing to undo.
    CHECK(song.score.setLayoutSettings(before));
    REQUIRE(song.laidOut());
    song.score.undo();
    REQUIRE(song.laidOut());
    CHECK(song.score.measureCount() == static_cast<int>(song.opened.measureCount()));
    song.score.redo();
    REQUIRE(song.laidOut());

    REQUIRE(song.score.setLayoutSettings(withSetting(before, QStringLiteral("staffSpace"), 2.5)));
    REQUIRE(song.laidOut());
    // One track alone: the staff space asked for.
    CHECK(song.score.staffSpace() == 2.5);
    CHECK(song.score.pageCount() > pages);
    // The paper stays A4.
    CHECK_THAT(paperOf(song.score).width(), WithinAbs(210.0, 1e-6));
}

TEST_CASE("layout settings: a value out of range or unknown changes nothing") {
    SongToEdit song("new");
    const QVariantMap before = song.score.layoutSettings();
    CHECK_FALSE(song.score.setLayoutSettings(withSetting(before, QStringLiteral("density"), 40)));
    CHECK_FALSE(
        song.score.setLayoutSettings(withSetting(before, QStringLiteral("staffSpace"), 9.0)));
    CHECK_FALSE(song.score.setLayoutSettings(withSetting(before, QStringLiteral("margin"), 80.0)));
    CHECK_FALSE(song.score.setLayoutSettings(
        withSetting(before, QStringLiteral("paperWidth"), QStringLiteral("wide"))));
    CHECK_FALSE(song.score.setLayoutSettings(withSetting(before, QStringLiteral("gutter"), 4.0)));
    CHECK(song.score.layoutSettings() == before);
    CHECK(song.unchanged());
}

TEST_CASE("layout settings: settings left out keep their values") {
    SongToEdit song("new");
    REQUIRE(song.score.setLayoutSettings({{QStringLiteral("density"), 120}}));
    REQUIRE(song.laidOut());
    const QVariantMap settings = song.score.layoutSettings();
    CHECK(settings.value(QStringLiteral("density")).toInt() == 120);
    CHECK(settings.value(QStringLiteral("paperWidth")).toDouble() == 210.0);
    CHECK(song.score.song()->layoutSettings().density == 120);
}

TEST_CASE("layout settings: a song without a measure width of its own follows the reader's") {
    SongToEdit song("new");
    song.score.setMeasureCount(64);
    REQUIRE(song.laidOut());
    const auto usual = *song.score.page(0);
    const int count = song.score.pageCount();

    song.score.setMeasureWidth(150);
    REQUIRE(song.laidOut());
    CHECK(song.score.pageCount() >= count);
    CHECK_FALSE(*song.score.page(0) == usual);
    const auto wide = *song.score.page(0);

    // The song's own wins, as one undo step, and 0 gives it up again.
    REQUIRE(song.score.setLayoutSettings({{QStringLiteral("density"), 100}}));
    REQUIRE(song.laidOut());
    CHECK(*song.score.page(0) == usual);
    REQUIRE(song.score.setLayoutSettings({{QStringLiteral("density"), 0}}));
    REQUIRE(song.laidOut());
    CHECK_FALSE(song.score.song()->layoutSettings().density);
    CHECK(*song.score.page(0) == wide);

    // Held to the range a song's is.
    song.score.setMeasureWidth(400);
    CHECK(song.score.measureWidth() == 150);
}
