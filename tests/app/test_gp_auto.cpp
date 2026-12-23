// SPDX-License-Identifier: AGPL-3.0-or-later
#include "audio_controller.hpp"
#include "score_document.hpp"
#include "songs_to_edit.hpp"
#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QThread>
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <memory>

TEST_CASE("GP automatic assignment is opt-in and reversible without a document") {
    AudioController audio;
    CHECK_FALSE(audio.autoGp());
    audio.setAutoGp(true);
    CHECK(audio.autoGp());
    CHECK_FALSE(audio.loadingSoundFont());
    audio.setAutoGp(false);
    CHECK_FALSE(audio.autoGp());
}
TEST_CASE("GP automatic assignment: opt-in local playback and cancellation", "[app]") {
    if (!qEnvironmentVariableIsSet("GHOSTNOTE_TEST_GP_LOCAL")) {
        SKIP("Local bank playback requires an authorised installation");
    }
    ghostnote::app::testing::SongToEdit song("band.gp");
    AudioController audio;
    audio.setDocument(&song.score);
    const auto previous = audio.trackSound(0);
    const auto wait = [&] {
        QDeadlineTimer deadline(90000);
        while (audio.loadingSoundFont() && !deadline.hasExpired()) {
            QCoreApplication::processEvents();
            QThread::msleep(2);
        }
        REQUIRE_FALSE(audio.loadingSoundFont());
    };
    audio.setAutoGp(true);
    wait();
    INFO(audio.gpReport().toStdString());
    CHECK(audio.trackSound(0).contains(QStringLiteral("Bass")));
    CHECK(audio.trackSound(2).contains(QStringLiteral("Drumkit")));
    audio.refreshGpSounds();
    audio.setAutoGp(false);
    wait();
    CHECK(audio.trackSound(0) == previous);
    CHECK(audio.gpReport().isEmpty());
}
TEST_CASE("GP automatic assignment: the sounds of an open song stay while another plays", "[app]") {
    if (!qEnvironmentVariableIsSet("GHOSTNOTE_TEST_GP_LOCAL")) {
        SKIP("Local bank playback requires an authorised installation");
    }
    auto song = std::make_unique<ghostnote::app::testing::SongToEdit>("band.gp");
    AudioController audio;
    const auto waitFor = [](const auto& done) {
        QDeadlineTimer deadline(90000);
        while (!done() && !deadline.hasExpired()) {
            QCoreApplication::processEvents();
            QThread::msleep(2);
        }
        return done();
    };
    const auto settled = [&] {
        return !audio.loadingSoundFont();
    };
    const auto noneHeld = [&] {
        return audio.sampleBytes() == 0;
    };
    audio.setDocument(&song->score);
    audio.setAutoGp(true);
    REQUIRE(waitFor(settled));
    const std::size_t held = audio.sampleBytes();
    REQUIRE(held > 0);

    // Another tab, then back: nothing let go and nothing read twice.
    audio.setDocument(nullptr);
    CHECK(audio.sampleBytes() == held);
    audio.setDocument(&song->score);
    REQUIRE(waitFor(settled));
    CHECK(audio.sampleBytes() == held);

    SECTION("until the song is closed") {
        audio.setDocument(nullptr);
        song.reset();
        CHECK(waitFor(noneHeld));
    }
    SECTION("until the automatic sounds are turned off") {
        audio.setAutoGp(false);
        CHECK(waitFor(noneHeld));
    }
}
