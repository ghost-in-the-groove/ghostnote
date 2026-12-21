// SPDX-License-Identifier: AGPL-3.0-or-later
#include "mix_console.hpp"
#include "songs_to_edit.hpp"
#include "track_icon_catalogue.hpp"
#include <QTemporaryDir>
#include <catch2/catch_test_macros.hpp>

TEST_CASE("Track icons offer only compatible silhouettes", "[app][icons]") {
    ghostnote::app::TrackIcons icons;
    const auto electric = icons.choices(QStringLiteral("electric-guitar"));
    REQUIRE(electric.size() > 5);
    for (const auto& key : electric) {
        CHECK(key.startsWith(QStringLiteral("guitar_")));
        CHECK_FALSE(key.contains(QStringLiteral("acoustic")));
        CHECK_FALSE(icons.path(key).isEmpty());
    }
    CHECK(icons.choices(QStringLiteral("piano")).contains(QStringLiteral("piano_upright")));
    CHECK_FALSE(icons.choices(QStringLiteral("piano")).contains(QStringLiteral("organ")));
    CHECK_FALSE(icons.choices(QStringLiteral("bass")).contains(QStringLiteral("guitar_body_sg")));
    CHECK(icons.choices(QStringLiteral("cello")).isEmpty());
    CHECK(icons.choices(QStringLiteral("../unknown")).isEmpty());
}

TEST_CASE("An icon follows one track through the mixer, undo and native files", "[app][icons]") {
    ghostnote::app::testing::SongToEdit song("new");
    auto& score = song.score;
    const QString key = QStringLiteral("guitar_body_sg");
    const QString field = QStringLiteral("icon");
    score.addTrack(QStringLiteral("electric-guitar"), key);
    REQUIRE(song.laidOut());
    ghostnote::app::MixConsole desk;
    desk.setDocument(&score);
    auto icon = [&](int index) {
        return score.tracks().at(index).toMap().value(field).toString();
    };
    CHECK(icon(1) == key);
    CHECK(icon(0) == QStringLiteral("electric-guitar"));
    score.setTrackIcon(0, QStringLiteral("guitar_body_telecaster"));
    CHECK(icon(0) == desk.channelMix(0).value(field).toString());
    score.setTrackIcon(0, QStringLiteral("piano_upright"));
    CHECK(icon(0) == QStringLiteral("guitar_body_telecaster"));
    score.undo();
    CHECK(icon(0) == QStringLiteral("electric-guitar"));
    score.redo();
    score.setTrackProgram(0, 25);
    CHECK(icon(0) == QStringLiteral("acoustic-guitar"));
    score.undo();
    CHECK(icon(0) == QStringLiteral("guitar_body_telecaster"));
    QTemporaryDir directory;
    REQUIRE(directory.isValid());
    const auto file = QUrl::fromLocalFile(directory.filePath(QStringLiteral("icons.ghost")));
    score.save(file);
    QElapsedTimer clock;
    clock.start();
    while (score.saving() && clock.elapsed() < 10000) {
        QCoreApplication::processEvents();
    }
    REQUIRE_FALSE(score.saving());
    score.newSong(QStringLiteral("piano"));
    score.open(file);
    REQUIRE(song.laidOut());
    REQUIRE(score.tracks().size() == 2);
    CHECK(icon(0) == QStringLiteral("guitar_body_telecaster"));
    CHECK(icon(1) == key);
    score.setTrackIcon(1, {});
    CHECK(icon(1) == QStringLiteral("electric-guitar"));
}
