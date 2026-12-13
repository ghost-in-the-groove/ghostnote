// SPDX-License-Identifier: AGPL-3.0-or-later
#include "score_document.hpp"
#include <QString>
#include <catch2/catch_test_macros.hpp>

using ghostnote::app::ScoreDocument;

TEST_CASE("editor controls: tuning families follow the instrument and preserve custom setups") {
    ScoreDocument score;
    score.newSong(QStringLiteral("electric-guitar"));
    CHECK(score.trackTuning(0).value(QStringLiteral("family")).toString() == QStringLiteral("guitar"));
    score.newSong(QStringLiteral("electric-bass"));
    score.setTrackTuning(0, QStringLiteral("bass-6"), 0, true);
    CHECK(score.trackTuning(0).value(QStringLiteral("family")).toString() == QStringLiteral("bass"));
    score.setTrackTuning(0, QStringLiteral("D1 G1 C2 F2 A2 D3"), 0, true);
    CHECK(score.caretTuning().value(QStringLiteral("family")).toString() == QStringLiteral("bass"));
    score.newSong(QStringLiteral("ukulele"));
    CHECK(score.trackTuning(0).value(QStringLiteral("family")).toString() == QStringLiteral("ukulele"));
    score.newSong(QStringLiteral("piano"));
    CHECK_FALSE(score.trackTuning(0).value(QStringLiteral("fretted")).toBool());
}
