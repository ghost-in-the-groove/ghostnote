// SPDX-License-Identifier: AGPL-3.0-or-later
#include "songs_to_edit.hpp"
#include <QVariantMap>
#include <catch2/catch_test_macros.hpp>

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
