// SPDX-License-Identifier: AGPL-3.0-or-later
// The SoundFont and the SFZ instruments the tracks play through, opened from
// the CLI tests' files by AudioController's own interface: a file that does
// not open says why and leaves the sound as it was, and the built-in
// synthesizer comes back (ADR-0043, ADR-0066). That the window is given the
// sound the command line names is the smoke test's (`app.smoke_soundfont`,
// `app.smoke_sfz`); what the sound does once opened is not (ADR-0181).
#include "audio_controller.hpp"
#include "score_document.hpp"
#include "songs_to_edit.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QString>
#include <QStringList>
#include <catch2/catch_test_macros.hpp>

namespace {

using ghostnote::app::testing::SongToEdit;

bool opened(const AudioController& audio) {
    QElapsedTimer clock;
    clock.start();
    while (audio.loadingSoundFont() && clock.elapsed() < 10000) {
        QCoreApplication::processEvents();
    }
    return !audio.loadingSoundFont();
}

QString soundFontFile() {
    return QString::fromUtf8(GHOSTNOTE_TEST_SOUNDFONT);
}

QString sfzFile() {
    return QString::fromUtf8(GHOSTNOTE_TEST_SFZ);
}

} // namespace

TEST_CASE("sound files: a SoundFont opens and a missing one fails without replacing it") {
    REQUIRE(QFileInfo::exists(soundFontFile()));
    AudioController audio;
    audio.setSoundFont(soundFontFile());
    REQUIRE(opened(audio));
    INFO(audio.errorMessage().toStdString());
    CHECK(audio.soundFont() == soundFontFile());
    CHECK(audio.soundFontName() == QStringLiteral("test-soundfont"));
    CHECK(audio.errorMessage().isEmpty());

    // A file that is not there fails with a message and keeps the SoundFont.
    audio.setSoundFont(soundFontFile() + QStringLiteral(".missing"));
    REQUIRE(opened(audio));
    CHECK_FALSE(audio.errorMessage().isEmpty());
    CHECK(audio.soundFont() == soundFontFile());

    audio.useBuiltinSound();
    CHECK(audio.soundFont().isEmpty());
    CHECK(audio.soundFontName().isEmpty());
}

TEST_CASE("sound files: an SFZ instrument plays the basses and the others keep their sound") {
    REQUIRE(QFileInfo::exists(sfzFile()));
    SongToEdit song("band.gp");
    AudioController audio;
    audio.setDocument(&song.score);
    QStringList before;
    for (int track = 0; track < song.score.trackNames().size(); ++track) {
        before << audio.trackSound(track);
    }

    audio.setSfz(QStringLiteral("basses"), sfzFile());
    audio.setSfz(QStringLiteral("guitars"), sfzFile());
    REQUIRE(opened(audio));
    INFO(audio.errorMessage().toStdString());
    CHECK(audio.errorMessage().isEmpty());
    CHECK(audio.bassSfz() == sfzFile());
    CHECK(audio.guitarSfz() == sfzFile());
    CHECK(audio.bassSfzName() == QStringLiteral("test-guitar"));
    // Each track of band.gp that is not a guitar or a bass keeps what it had.
    int changed = 0;
    for (int track = 0; track < before.size(); ++track) {
        if (audio.trackSound(track) == QStringLiteral("test-guitar")) {
            ++changed;
        } else {
            CHECK(audio.trackSound(track) == before[track]);
        }
    }
    CHECK(changed >= 1);

    // A file that is no instrument fails and keeps the basses' instrument.
    audio.setSfz(QStringLiteral("basses"), sfzFile() + QStringLiteral(".missing"));
    REQUIRE(opened(audio));
    CHECK_FALSE(audio.errorMessage().isEmpty());
    CHECK(audio.bassSfz() == sfzFile());

    // Taking that away gives the basses the other tracks' sound again, and
    // leaves the guitars' instrument.
    audio.clearSfz(QStringLiteral("basses"));
    CHECK(audio.bassSfz().isEmpty());
    CHECK(audio.guitarSfz() == sfzFile());

    audio.useBuiltinSound();
    CHECK(audio.guitarSfz().isEmpty());
    CHECK(audio.bassSfz().isEmpty());
    CHECK(audio.soundFont().isEmpty());
    for (int track = 0; track < before.size(); ++track) {
        CHECK(audio.trackSound(track) == before[track]);
    }
}
