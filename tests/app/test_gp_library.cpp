// SPDX-License-Identifier: AGPL-3.0-or-later
// The automatic Guitar Pro sounds of two songs that share the memory of the
// sampled instruments (ADR-0481), read from banks made by the test and heard
// through a device of its own.
#include <ghostnote/audio/audio_source.hpp>
#include <ghostnote/audio/bank_loader.hpp>
#include <ghostnote/audio/block_timer.hpp>
#include <ghostnote/audio/gp_bank.hpp>
#include <ghostnote/audio/output_device.hpp>
#include <ghostnote/audio/sound_bank.hpp>
#include <ghostnote/core/instrument.hpp>

#include "../audio/gp_archive.hpp"
#include "../temporary_path.hpp"
#include "audio_controller.hpp"
#include "score_document.hpp"
#include <QByteArray>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QString>
#include <QTemporaryDir>
#include <QUrl>
#include <QVariant>
#include <QVariantMap>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace {

using ghostnote::app::ScoreDocument;

template <typename Done>
bool settle(Done done) {
    QElapsedTimer clock;
    clock.start();
    while (!done() && clock.elapsed() < 15000) {
        QCoreApplication::processEvents();
    }
    return done();
}

class FakeDevice final : public ghostnote::audio::OutputDevice {
public:
    /// Plays a block as the audio thread would, and returns its loudest sample.
    float play() {
        if (source_ == nullptr) {
            return 0.0f;
        }
        std::array<float, 256> left{};
        std::array<float, 256> right{};
        source_->render(left, right);
        float peak = 0.0f;
        for (const float sample : left) {
            peak = std::max(peak, std::abs(sample));
        }
        return peak;
    }

    std::expected<void, std::string>
    open(const ghostnote::audio::OutputDeviceChoice& /*device*/) override {
        open_ = true;
        return {};
    }
    std::vector<ghostnote::audio::OutputDeviceInfo> outputDevices() override { return {}; }
    [[nodiscard]] std::string deviceDescription() const override { return "Fake / Default"; }
    [[nodiscard]] double sampleRate() const override { return open_ ? 48000.0 : 0.0; }
    void setSource(ghostnote::audio::AudioSource* source) override { source_ = source; }
    void playTone(double /*frequencyHz*/, double /*seconds*/) noexcept override {}
    void stop() noexcept override {}
    [[nodiscard]] bool isPlaying() const noexcept override { return false; }
    [[nodiscard]] ghostnote::audio::BlockTiming blockTiming() const override { return {}; }
    void resetBlockTiming() noexcept override {}

private:
    bool open_ = false;
    ghostnote::audio::AudioSource* source_ = nullptr;
};

// The bank of a sound chosen by hand: the synthesizer's under another name.
class ChosenBank final : public ghostnote::audio::SoundBank {
public:
    [[nodiscard]] std::unique_ptr<ghostnote::audio::TrackSound>
    make(const ghostnote::core::Instrument& instrument, double sampleRate,
         bool driven) const override {
        return ghostnote::audio::builtinBank()->make(instrument, sampleRate, driven);
    }
    [[nodiscard]] ghostnote::audio::SoundChoice
    choose(const ghostnote::core::Instrument& /*instrument*/) const override {
        return {.name = "chosen", .sources = {this}};
    }
};

// A folder with a guitar's bank and a bass's, each of `bytes` once read.
struct Library {
    std::filesystem::path folder;
    ghostnote::testing::RemovedAfter cleanup{folder};
    std::size_t bytes = 0;

    explicit Library(const char* name) : folder(ghostnote::testing::temporaryPath(name)) {
        namespace banks = ghostnote::audio::test;
        std::filesystem::create_directories(folder);
        const std::string recording = banks::recordedNote(folder);
        const auto guitar = folder / "Strat-Guitar.gp7bank";
        banks::put(guitar, banks::archive(banks::kMap, recording));
        banks::put(folder / "Electric-Bass.gp7bank", banks::archive(banks::kMap, recording));
        ghostnote::audio::BankLoader loader;
        const auto opened = ghostnote::audio::openSampleBank(guitar, loader);
        REQUIRE(opened.has_value());
        bytes = (*opened)->sampleBytes();
        REQUIRE(bytes > 0);
    }
};

// A new song on an instrument of the catalogue, with a note at its start.
struct Tab {
    ScoreDocument score;

    explicit Tab(const char* instrument) {
        score.newSong(QString::fromLatin1(instrument));
        REQUIRE(settle([this] { return !score.busy() && score.sequence() != nullptr; }));
        const auto before = score.sequence();
        score.typeDigit(5);
        REQUIRE(settle([this, &before] {
            return !score.busy() && score.sequence() != before &&
                   !score.sequence()->trackEvents(0).empty();
        }));
    }
};

// The bytes of the file an export wrote, once it has ended.
QByteArray exported(ScoreDocument& score, const QString& path, const auto& start) {
    std::optional<bool> written;
    const auto finished =
        QObject::connect(&score, &ScoreDocument::exportFinished,
                         [&written](const QUrl& /*file*/, bool ok) { written = ok; });
    start(QUrl::fromLocalFile(path));
    CHECK(score.audioExporting());
    REQUIRE(settle([&written] { return written.has_value(); }));
    QObject::disconnect(finished);
    REQUIRE(*written);
    QFile file(path);
    REQUIRE(file.open(QIODevice::ReadOnly));
    return file.readAll();
}

} // namespace

TEST_CASE("automatic sounds: a song's own are read once those of the song before are gone") {
    const Library library("gp-library-two-songs");
    Tab guitar("electric-guitar");
    Tab bass("electric-bass");
    FakeDevice* device = nullptr;
    AudioController audio([&device] {
        auto made = std::make_unique<FakeDevice>();
        device = made.get();
        return made;
    });
    // Room for the sounds of one song, not of both.
    audio.setGpLibrary({library.folder}, library.bytes + library.bytes / 2);
    audio.setSoundBank(std::make_shared<ChosenBank>());
    const auto read = [&audio] {
        return settle([&audio] { return !audio.loadingSoundFont(); });
    };
    const auto plays = [&audio](const char* sound) {
        return audio.trackSound(0).contains(QString::fromLatin1(sound));
    };
    audio.setDocument(&guitar.score);
    audio.setAutoGp(true);
    REQUIRE(read());
    REQUIRE(plays("Strat-Guitar"));
    CHECK(audio.sampleBytes() == library.bytes);
    audio.togglePlayback();
    REQUIRE(settle([&audio] { return audio.playingSong(); }));
    REQUIRE(settle([&device] { return device->play() > 0.001f; }));
    audio.togglePlayback();
    REQUIRE_FALSE(audio.playingSong());

    // The device still has the guitar's sound: the bass's does not fit beside
    // it. The song plays through the sound chosen meanwhile.
    audio.setDocument(&bass.score);
    CHECK(plays("chosen"));
    REQUIRE(read());
    CHECK(plays("chosen"));

    // Once the device plays the new song, the guitar's goes and the bass's is
    // read, with nothing asked.
    CHECK(settle([&] {
        device->play();
        return plays("Electric-Bass");
    }));
    REQUIRE(read());
    CHECK(settle([&] { return audio.sampleBytes() == library.bytes; }));
    CHECK(audio.errorMessage().isEmpty());
    audio.togglePlayback();
    CHECK(settle([&device] { return device->play() > 0.001f; }));
}

TEST_CASE("automatic sounds: an export asked for while they are read waits for them") {
    const Library library("gp-library-export");
    Tab guitar("electric-guitar");
    Tab bass("electric-bass");
    AudioController audio([] { return std::make_unique<FakeDevice>(); });
    audio.setGpLibrary({library.folder}, 4 * library.bytes);
    audio.setSoundBank(std::make_shared<ChosenBank>());
    audio.setDocument(&guitar.score);
    const QTemporaryDir folder;
    REQUIRE(folder.isValid());
    const auto simple = [&audio](const QUrl& file) {
        audio.exportAudio(file);
    };
    const auto chosen = [&audio](const QUrl& file) {
        audio.exportAudioAs(
            file, QVariantMap{{QStringLiteral("format"), QVariant(QStringLiteral("wav16"))}});
    };
    const auto read = [&audio] {
        return settle([&audio] { return !audio.loadingSoundFont(); });
    };
    const QByteArray through =
        exported(guitar.score, folder.filePath(QStringLiteral("chosen.wav")), simple);

    // Nothing the worker reads is heard of before the event loop runs again.
    audio.setAutoGp(true);
    REQUIRE(audio.loadingSoundFont());
    const QByteArray early =
        exported(guitar.score, folder.filePath(QStringLiteral("early.wav")), simple);
    REQUIRE(read());
    REQUIRE(audio.trackSound(0).contains(QStringLiteral("Strat-Guitar")));
    const QByteArray own =
        exported(guitar.score, folder.filePath(QStringLiteral("own.wav")), simple);
    CHECK((own != through)); // compared here: not printed when it fails
    CHECK((early == own));

    SECTION("with another song shown before it is written") {
        audio.setDocument(&bass.score);
        REQUIRE(audio.loadingSoundFont());
        const QByteArray left = exported(bass.score, folder.filePath(QStringLiteral("left.wav")),
                                         [&](const QUrl& file) {
                                             chosen(file);
                                             audio.setDocument(&guitar.score);
                                         });
        audio.setDocument(&bass.score);
        REQUIRE(read());
        REQUIRE(audio.trackSound(0).contains(QStringLiteral("Electric-Bass")));
        const QByteArray after =
            exported(bass.score, folder.filePath(QStringLiteral("bass.wav")), chosen);
        CHECK((left == after));
    }
    SECTION("and stops when told to while it waits") {
        audio.setDocument(&bass.score);
        const QString path = folder.filePath(QStringLiteral("stopped.wav"));
        std::optional<bool> written;
        const auto finished =
            QObject::connect(&bass.score, &ScoreDocument::exportFinished,
                             [&written](const QUrl& /*file*/, bool ok) { written = ok; });
        audio.exportAudio(QUrl::fromLocalFile(path));
        bass.score.stopAudioExport();
        REQUIRE(settle([&written] { return written.has_value(); }));
        QObject::disconnect(finished);
        CHECK_FALSE(*written);
        CHECK_FALSE(QFile::exists(path));
    }
}
