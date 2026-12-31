// SPDX-License-Identifier: AGPL-3.0-or-later
// The SoundFont and the SFZ instruments the tracks play through, opened from
// the CLI tests' files by AudioController's own interface: a file that does
// not open says why and leaves the sound as it was, and the built-in
// synthesizer comes back (ADR-0043, ADR-0066). That the window is given the
// sound the command line names is the smoke test's (`app.smoke_soundfont`,
// `app.smoke_sfz`); what the sound does once opened is not (ADR-0181).
#include <ghostnote/audio/sound_bank.hpp>
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/instrument.hpp>

#include "audio_controller.hpp"
#include "score_document.hpp"
#include "songs_to_edit.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QString>
#include <QStringList>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <cstddef>
#include <tuple>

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

TEST_CASE("sound files: an instrument is told the sound its own track would play") {
    AudioController audio;
    audio.setSoundFont(soundFontFile());
    audio.setSfz(QStringLiteral("guitars"), sfzFile());
    REQUIRE(opened(audio));
    const auto status = [&audio](const char* kind, int program, const char* field) {
        return audio.instrumentSoundStatus(QString::fromLatin1(kind), program)
            .value(QString::fromLatin1(field))
            .toString();
    };
    CHECK(status("fretted", 25, "resolvedSound") == QStringLiteral("test-guitar"));
    CHECK(status("fretted", 25, "sourceName") == QStringLiteral("test-guitar"));
    // The guitars' instrument plays no piano and no drums.
    CHECK(status("keyboard", 0, "resolvedSound") == QStringLiteral("Test Piano"));
    CHECK(status("keyboard", 0, "sourceName") == QStringLiteral("test-soundfont"));
    CHECK(status("keyboard", 0, "message").isEmpty());
    CHECK(status("percussion", 0, "resolvedSound") == QStringLiteral("Test Kit"));
    // A program the SoundFont has not is played by the nearest, and it says so.
    CHECK(status("pitched", 40, "resolvedSound") == QStringLiteral("Test Piano"));
    CHECK_FALSE(status("pitched", 40, "message").isEmpty());

    audio.useBuiltinSound();
    CHECK(status("fretted", 25, "resolvedSound") == QStringLiteral("guitar"));
    CHECK_FALSE(status("fretted", 25, "message").isEmpty());
}

TEST_CASE("sound files: the last sound asked for is the one used, the ones before let go") {
    AudioController audio;
    audio.setSfz(QStringLiteral("guitars"), sfzFile() + QStringLiteral(".missing"));
    audio.setSfz(QStringLiteral("guitars"), sfzFile());
    audio.setSfz(QStringLiteral("basses"), sfzFile());
    REQUIRE(opened(audio));
    CHECK(audio.errorMessage().isEmpty());
    CHECK(audio.guitarSfz() == sfzFile());
    CHECK(audio.bassSfz() == sfzFile());
    // The guitars and the basses share the one instrument.
    using ghostnote::core::Instrument;
    using ghostnote::core::InstrumentKind;
    const Instrument guitar{.kind = InstrumentKind::Fretted, .midiProgram = 25};
    const Instrument bass{.kind = InstrumentKind::Fretted, .midiProgram = 33};
    CHECK(audio.soundBank()->choose(guitar).sources == audio.soundBank()->choose(bass).sources);

    audio.setSfz(QStringLiteral("guitars"), sfzFile() + QStringLiteral(".missing"));
    audio.clearSfz(QStringLiteral("guitars"));
    REQUIRE(opened(audio));
    CHECK(audio.guitarSfz().isEmpty());
    CHECK(audio.errorMessage().isEmpty());
}

TEST_CASE("sound files: an instrument both parts choose again is still in memory once") {
    using ghostnote::core::Instrument;
    using ghostnote::core::InstrumentKind;
    const Instrument guitar{.kind = InstrumentKind::Fretted, .midiProgram = 25};
    const Instrument bass{.kind = InstrumentKind::Fretted, .midiProgram = 33};
    AudioController audio;
    const auto holds = [&audio](std::size_t bytes) {
        QElapsedTimer clock;
        clock.start();
        while (audio.sampleBytes() != bytes && clock.elapsed() < 10000) {
            QCoreApplication::processEvents();
        }
        return audio.sampleBytes() == bytes;
    };
    const auto sources = [&audio](const Instrument& instrument) {
        return audio.soundBank()->choose(instrument).sources;
    };
    audio.setSfz(QStringLiteral("guitars"), sfzFile());
    audio.setSfz(QStringLiteral("basses"), sfzFile());
    REQUIRE(opened(audio));
    const std::size_t once = audio.sampleBytes();
    REQUIRE(once > 0);

    // One part, then the other: the first has it read again, with the samples
    // that did not change, and the second shares that reading.
    const auto [first, second] =
        GENERATE(table<const char*, const char*>({{"guitars", "basses"}, {"basses", "guitars"}}));
    audio.setSfz(QString::fromLatin1(first), sfzFile());
    REQUIRE(opened(audio));
    CHECK(sources(guitar) != sources(bass));
    CHECK(holds(once));
    audio.setSfz(QString::fromLatin1(second), sfzFile());
    REQUIRE(opened(audio));
    CHECK(audio.errorMessage().isEmpty());
    CHECK(sources(guitar) == sources(bass));
    CHECK(holds(once));
}

TEST_CASE("sound files: a track with a rig is named without the bank's drive") {
    SongToEdit song("new");
    song.score.newSong(QStringLiteral("distortion-guitar"));
    REQUIRE(song.laidOut());
    AudioController audio;
    audio.setDocument(&song.score);
    audio.setSfz(QStringLiteral("guitars"), sfzFile());
    REQUIRE(opened(audio));
    CHECK(audio.trackSound(0) == QStringLiteral("test-guitar + distortion"));
    REQUIRE(song.score.executeEdit(ghostnote::core::addRig(*song.score.song(), 0, "Test")));
    REQUIRE(song.laidOut());
    CHECK(audio.trackSound(0) == QStringLiteral("test-guitar"));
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
    CHECK(audio.trackSound(2) == QStringLiteral("drums"));

    // The drums play one of their own, and go back.
    audio.setSfz(QStringLiteral("percussion"), sfzFile());
    REQUIRE(opened(audio));
    CHECK(audio.drumSfz() == sfzFile());
    CHECK(audio.drumSfzName() == QStringLiteral("test-guitar"));
    CHECK(audio.trackSound(2) == QStringLiteral("test-guitar"));
    CHECK_FALSE(audio.drumKeys().isEmpty()); // a row for each in the piano roll
    audio.clearSfz(QStringLiteral("percussion"));
    CHECK(audio.drumSfz().isEmpty());
    CHECK(audio.drumKeys().isEmpty());
    CHECK(audio.trackSound(2) == QStringLiteral("drums"));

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
