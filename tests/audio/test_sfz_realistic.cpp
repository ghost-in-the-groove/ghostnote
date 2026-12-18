// SPDX-License-Identifier: AGPL-3.0-or-later
// Realistic SFZ library coverage: mixed mono/stereo WAV and FLAC samples
// shared across multiple tracks, missing sample diagnostics, and clean library
// switching with sample-for-sample render determinism.
#include <ghostnote/audio/audio_files.hpp>
#include <ghostnote/audio/offline_renderer.hpp>
#include <ghostnote/audio/player.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/audio/sfz.hpp>
#include <ghostnote/audio/sfz_bank.hpp>
#include <ghostnote/audio/sound_bank.hpp>
#include <ghostnote/audio/sound_bank_chain.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/song.hpp>

#include "../temporary_path.hpp"
#include "pitch_detection.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <numbers>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

using Catch::Matchers::WithinRel;
using ghostnote::audio::AudioFileFormat;
using ghostnote::audio::AudioFileSettings;
using ghostnote::audio::builtinBank;
using ghostnote::audio::createAudioFile;
using ghostnote::audio::OfflineRenderer;
using ghostnote::audio::Player;
using ghostnote::audio::RenderOptions;
using ghostnote::audio::Sequence;
using ghostnote::audio::SfzBank;
using ghostnote::audio::SfzLayer;
using ghostnote::audio::SfzTracks;
using ghostnote::audio::SoundBank;
using ghostnote::audio::stackSoundBanks;
using ghostnote::audio::Touch;
using ghostnote::audio::WavEncoding;
using ghostnote::core::Beat;
using ghostnote::core::Duration;
using ghostnote::core::Dynamic;
using ghostnote::core::Instrument;
using ghostnote::core::InstrumentKind;
using ghostnote::core::Note;
using ghostnote::core::NoteValue;
using ghostnote::core::Pitch;
using ghostnote::core::Song;
using ghostnote::core::Staff;
using ghostnote::core::Track;

namespace {

constexpr double kRenderRate = 48000.0;
constexpr std::uint32_t kSampleRate = 44100;

struct TempFolder {
    std::filesystem::path path;
    explicit TempFolder(std::string_view name) : path(ghostnote::testing::temporaryPath(name)) {
        std::filesystem::remove_all(path);
        std::filesystem::create_directories(path);
    }
    ~TempFolder() {
        std::error_code ignored;
        std::filesystem::remove_all(path, ignored);
    }
    TempFolder(const TempFolder&) = delete;
    TempFolder& operator=(const TempFolder&) = delete;
};

void writeText(const std::filesystem::path& path, std::string_view text) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary);
    REQUIRE(out.good());
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    REQUIRE(out.good());
}

std::vector<float> makePluck(double frequency, double seconds, std::uint32_t rate,
                             std::uint16_t channels, double brightness = 1.0) {
    const auto frames = static_cast<std::size_t>(seconds * rate);
    std::vector<float> out(frames * channels);
    for (std::size_t i = 0; i < frames; ++i) {
        const double t = static_cast<double>(i) / rate;
        double left = 0.0;
        double right = 0.0;
        for (int h = 1; h <= 6; ++h) {
            const double amp = std::exp(-t * (2.0 + h * brightness)) / h;
            left += std::sin(2.0 * std::numbers::pi * h * frequency * t) * amp;
            right += std::sin((2.0 * std::numbers::pi * h * frequency * t) + 0.15 * h) * amp;
        }
        if (channels == 1) {
            out[i] = static_cast<float>(0.35 * left);
        } else {
            out[2 * i] = static_cast<float>(0.35 * left);
            out[(2 * i) + 1] = static_cast<float>(0.35 * right);
        }
    }
    return out;
}

void writeSampleFile(const std::filesystem::path& path, AudioFileFormat format,
                     std::uint16_t channels, double frequency, double seconds,
                     std::uint32_t rate = kSampleRate, double brightness = 1.0) {
    std::filesystem::create_directories(path.parent_path());
    const std::vector<float> samples = makePluck(frequency, seconds, rate, channels, brightness);
    const std::uint64_t frames = samples.size() / channels;
    const AudioFileSettings settings{
        .format = format,
        .sampleRate = rate,
        .channels = channels,
        .encoding = WavEncoding::Pcm16,
    };
    auto sink = createAudioFile(path, settings, frames);
    REQUIRE(sink.has_value());
    REQUIRE((*sink)->write(samples).has_value());
    REQUIRE((*sink)->finish().has_value());
}

// Writes a realistic SFZ instrument combining mono WAV, stereo WAV, mono FLAC,
// and stereo FLAC samples across velocity layers, round-robin takes, and a
// keyswitch, plus optional extra regions (e.g. a missing sample).
std::filesystem::path writeRealisticLibrary(const std::filesystem::path& root,
                                            double pitchScale = 1.0, double brightness = 1.0,
                                            std::string_view extraRegions = {}) {
    constexpr double kLen = 0.16;
    const auto samplesDir = root / "samples";
    writeSampleFile(samplesDir / "e2_mono.wav", AudioFileFormat::Wav, 1, 82.41 * pitchScale, kLen,
                    kSampleRate, brightness);
    writeSampleFile(samplesDir / "a2_stereo.wav", AudioFileFormat::Wav, 2, 110.0 * pitchScale, kLen,
                    kSampleRate, brightness);
    writeSampleFile(samplesDir / "d3_mono.flac", AudioFileFormat::Flac, 1, 146.83 * pitchScale,
                    kLen, kSampleRate, brightness);
    writeSampleFile(samplesDir / "g3_stereo.flac", AudioFileFormat::Flac, 2, 196.0 * pitchScale,
                    kLen, kSampleRate, brightness);
    writeSampleFile(samplesDir / "b3_mono_rr1.wav", AudioFileFormat::Wav, 1, 246.94 * pitchScale,
                    kLen, kSampleRate, brightness);
    writeSampleFile(samplesDir / "b3_stereo_rr2.flac", AudioFileFormat::Flac, 2,
                    246.94 * pitchScale, kLen, kSampleRate, brightness);
    writeSampleFile(samplesDir / "e4_mono.flac", AudioFileFormat::Flac, 1, 329.63 * pitchScale,
                    kLen, kSampleRate, brightness);
    writeSampleFile(samplesDir / "e4_pm_stereo.wav", AudioFileFormat::Wav, 2, 329.63 * pitchScale,
                    kLen, kSampleRate, brightness * 2.5);

    writeText(
        root / "maps" / "sustain.sfz",
        "<group> sw_last=24 sw_label=Sustain\n"
        "<region> sample=e2_mono.wav lokey=40 hikey=44 pitch_keycenter=40 lovel=1 hivel=127\n"
        "<region> sample=a2_stereo.wav lokey=45 hikey=49 pitch_keycenter=45 lovel=1 hivel=127\n"
        "<region> sample=d3_mono.flac lokey=50 hikey=54 pitch_keycenter=50 lovel=1 hivel=127\n"
        "<region> sample=g3_stereo.flac lokey=55 hikey=58 pitch_keycenter=55 lovel=1 hivel=127\n"
        "<group> sw_last=24 sw_label=Sustain seq_length=2\n"
        "<region> sample=b3_mono_rr1.wav lokey=59 hikey=63 pitch_keycenter=59 seq_position=1\n"
        "<region> sample=b3_stereo_rr2.flac lokey=59 hikey=63 pitch_keycenter=59 seq_position=2\n"
        "<group> sw_last=24 sw_label=Sustain\n"
        "<region> sample=e4_mono.flac lokey=64 hikey=76 pitch_keycenter=64 lovel=1 hivel=127\n");

    std::string sfz = "<control>\n"
                      "default_path=samples/\n"
                      "<global>\n"
                      "ampeg_release=0.05\n"
                      "sw_lokey=24 sw_hikey=25 sw_default=24\n"
                      "#include \"maps/sustain.sfz\"\n"
                      "<group> sw_last=25 sw_label=Palm Mute\n"
                      "<region> sample=e4_pm_stereo.wav lokey=40 hikey=76 pitch_keycenter=64\n"
                      "<group> trigger=release rt_decay=6\n"
                      "<region> sample=*silence lokey=40 hikey=76\n";
    sfz += extraRegions;

    const auto sfzPath = root / "guitar.sfz";
    writeText(sfzPath, sfz);
    return sfzPath;
}

Beat makeBeat(NoteValue value, std::vector<int> keys, Touch touch = Touch::Normal) {
    Beat beat{.duration = Duration(value)};
    for (const int key : keys) {
        Note note{.pitch = Pitch::fromMidi(key)};
        note.effects.dynamic = Dynamic::MF;
        note.effects.palmMute = (touch == Touch::PalmMute);
        beat.notes.push_back(note);
    }
    return beat;
}

Song makeFourTrackGuitarSong() {
    Song song;
    // Four clean/jazz/muted/steel fretted guitar tracks (programs 24-27, no auto-drive).
    const std::array<int, 4> programs{24, 25, 26, 27};
    const std::array<const char*, 4> names{"Nylon", "Steel", "Jazz", "Muted"};
    for (std::size_t i = 0; i < 4; ++i) {
        song.addTrack(Track(names[i],
                            Instrument{.name = names[i],
                                       .kind = InstrumentKind::Fretted,
                                       .midiProgram = programs[i]},
                            {Staff{}}));
    }
    song.appendMeasures(2);

    const std::array<std::vector<int>, 4> trackKeys{
        std::vector<int>{40, 45, 50, 55},
        std::vector<int>{59, 60, 64, 67},
        std::vector<int>{42, 47, 52, 57},
        std::vector<int>{45, 55, 59, 64},
    };
    for (std::size_t t = 0; t < 4; ++t) {
        auto& m0 = song.track(t).staff(0).measure(0).voices.at(0).beats;
        m0 = {
            makeBeat(NoteValue::Quarter, {trackKeys[t][0]}),
            makeBeat(NoteValue::Quarter, {trackKeys[t][1]}),
            makeBeat(NoteValue::Quarter, {trackKeys[t][2]}),
            makeBeat(NoteValue::Quarter, {trackKeys[t][3]}),
        };
        auto& m1 = song.track(t).staff(0).measure(1).voices.at(0).beats;
        m1 = {
            makeBeat(NoteValue::Half, {trackKeys[t][0], trackKeys[t][2]}),
            makeBeat(NoteValue::Half, {trackKeys[t][1], trackKeys[t][3]}, Touch::PalmMute),
        };
    }
    return song;
}

std::vector<float> renderSongOffline(const Song& song, const std::shared_ptr<const SoundBank>& bank,
                                     unsigned threads = 0, std::size_t blockFrames = 4096) {
    const Sequence sequence(song);
    OfflineRenderer renderer(song, sequence,
                             RenderOptions{
                                 .sampleRate = kRenderRate,
                                 .tail = 0.25,
                                 .threads = threads,
                                 .bank = bank,
                             });
    std::vector<float> out(static_cast<std::size_t>(renderer.length()) * 2, 0.0f);
    std::size_t writtenFrames = 0;
    while (writtenFrames < static_cast<std::size_t>(renderer.length())) {
        const std::size_t want =
            std::min(blockFrames, static_cast<std::size_t>(renderer.length()) - writtenFrames);
        const std::size_t got =
            renderer.render(std::span(out).subspan(writtenFrames * 2, want * 2));
        if (got == 0) {
            break;
        }
        writtenFrames += got;
    }
    REQUIRE(writtenFrames == static_cast<std::size_t>(renderer.length()));
    return out;
}

double rms(std::span<const float> samples) {
    double sum = 0.0;
    for (const float v : samples) {
        sum += static_cast<double>(v) * static_cast<double>(v);
    }
    return samples.empty() ? 0.0 : std::sqrt(sum / static_cast<double>(samples.size()));
}

} // namespace

TEST_CASE("SFZ realistic: mixed mono and stereo WAV and FLAC library shared across tracks",
          "[audio][sfz]") {
    const TempFolder folder("ghostnote-sfz-realistic-shared");
    const auto sfzPath = writeRealisticLibrary(folder.path);

    const auto opened = SfzBank::open(sfzPath);
    REQUIRE(opened.has_value());
    const auto& bank = *opened;

    CHECK(bank->missingSamples().empty());
    CHECK(bank->sampleCount() == 8);
    CHECK(bank->program().regions.size() == 9);
    CHECK(bank->techniques().palmMute.keyswitch == 25);

    // Every sample is held once in memory as mono float32 (stereo averaged to mono).
    const std::size_t expectedFramesPerSample = static_cast<std::size_t>(0.16 * kSampleRate);
    CHECK(bank->sampleBytes() == 8 * expectedFramesPerSample * sizeof(float));

    // All 4 tracks share the exact same SfzData pointer rather than duplicating sample memory.
    const Song song = makeFourTrackGuitarSong();
    const void* sharedSource = bank->source(song.track(0).instrument());
    REQUIRE(sharedSource != nullptr);
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        CHECK(bank->source(song.track(t).instrument()) == sharedSource);
        CHECK(bank->soundName(song.track(t).instrument()) == "guitar");
    }

    // Re-wrapping for Guitars via with() or stackSoundBanks() keeps sharing the same SfzData.
    const auto guitarsOnly = bank->with(builtinBank(), SfzTracks::Guitars);
    const std::array<SfzLayer, 1> layers{{{bank, SfzTracks::Guitars}}};
    const auto stacked = stackSoundBanks(builtinBank(), layers);
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        CHECK(guitarsOnly->source(song.track(t).instrument()) == sharedSource);
        CHECK(stacked->source(song.track(t).instrument()) == sharedSource);
    }

    // Offline render across 4 tracks is non-silent and sample-for-sample identical
    // across repeated runs, thread counts, and block sizes.
    const std::vector<float> renderA = renderSongOffline(song, bank, 0, 4096);
    const std::vector<float> renderB = renderSongOffline(song, bank, 0, 4096);
    const std::vector<float> renderSingleThread = renderSongOffline(song, bank, 1, 512);
    CHECK(rms(renderA) > 0.01);
    CHECK(renderA == renderB);
    CHECK(renderA == renderSingleThread);

    // Two independent Player instances produce identical output blocks.
    const Sequence sequence(song);
    auto playBlocks = [&](const std::shared_ptr<const SoundBank>& b) {
        Player player(kRenderRate);
        player.setSoundBank(b);
        player.load(song, sequence);
        player.play();
        std::vector<float> left(512);
        std::vector<float> right(512);
        std::vector<float> combined;
        combined.reserve(24 * 512 * 2);
        for (int block = 0; block < 24; ++block) {
            player.render(left, right);
            combined.insert(combined.end(), left.begin(), left.end());
            combined.insert(combined.end(), right.begin(), right.end());
        }
        return combined;
    };
    const std::vector<float> play1 = playBlocks(bank);
    const std::vector<float> play2 = playBlocks(bank);
    CHECK(rms(play1) > 0.01);
    CHECK(play1 == play2);
}

TEST_CASE("SFZ realistic: missing sample reports diagnostics cleanly and renders remaining regions",
          "[audio][sfz]") {
    const TempFolder folder("ghostnote-sfz-realistic-missing");
    const auto sfzPath = writeRealisticLibrary(folder.path, 1.0, 1.0,
                                               "<group> sw_last=24 sw_label=Sustain\n"
                                               "<region> sample=missing_high.flac key=80\n"
                                               "<region> sample=missing_low.wav key=35\n"
                                               "<region> sample=missing_low.wav key=36\n");

    const auto opened = SfzBank::open(sfzPath);
    REQUIRE(opened.has_value());
    const auto& bank = *opened;

    // Missing samples are reported sorted and deduplicated; valid samples still load.
    CHECK(bank->missingSamples() ==
          std::vector<std::string>{"samples/missing_high.flac", "samples/missing_low.wav"});
    CHECK(bank->sampleCount() == 8);
    CHECK(bank->program().regions.size() == 9);

    // Keys mapped exclusively to missing samples render silence.
    const Instrument guitar{.name = "Guitar", .kind = InstrumentKind::Fretted, .midiProgram = 25};
    const auto sound = bank->sound(guitar, kRenderRate);
    sound->noteOn(80, 100, Touch::Normal);
    std::vector<float> silent(4800, 0.0f);
    sound->render(silent);
    CHECK(rms(silent) == 0.0);

    // Valid regions still render deterministically across repeated offline runs.
    const Song song = makeFourTrackGuitarSong();
    const std::vector<float> render1 = renderSongOffline(song, bank);
    const std::vector<float> render2 = renderSongOffline(song, bank);
    CHECK(rms(render1) > 0.01);
    CHECK(render1 == render2);
}

TEST_CASE("SFZ realistic: changing SFZ libraries releases the old bank and preserves renders",
          "[audio][sfz]") {
    const TempFolder folderA("ghostnote-sfz-realistic-lib-a");
    const TempFolder folderB("ghostnote-sfz-realistic-lib-b");
    const auto pathA = writeRealisticLibrary(folderA.path, 1.0, 1.0);
    const auto pathB = writeRealisticLibrary(folderB.path, 1.5, 2.0);

    auto openedA = SfzBank::open(pathA);
    auto openedB = SfzBank::open(pathB);
    REQUIRE(openedA.has_value());
    REQUIRE(openedB.has_value());
    std::shared_ptr<const SfzBank> bankA = *std::move(openedA);
    std::shared_ptr<const SfzBank> bankB = *std::move(openedB);

    const Song song = makeFourTrackGuitarSong();
    const Sequence sequence(song);

    // Capture the baseline offline render of library A before switching.
    const std::vector<float> renderBefore = renderSongOffline(song, bankA);
    const std::vector<float> renderB = renderSongOffline(song, bankB);
    CHECK(rms(renderBefore) > 0.01);
    CHECK(rms(renderB) > 0.01);
    CHECK(renderBefore != renderB);

    // Switch libraries in Player: A -> B, retire old Loaded/SfzSound state, and release A.
    std::weak_ptr<const SfzBank> weakA = bankA;
    Player player(kRenderRate);
    player.setSoundBank(bankA);
    player.load(song, sequence);
    player.play();

    std::vector<float> left(512);
    std::vector<float> right(512);
    std::vector<float> playerA;
    for (int block = 0; block < 16; ++block) {
        player.render(left, right);
        playerA.insert(playerA.end(), left.begin(), left.end());
    }
    CHECK(rms(playerA) > 0.01);

    player.setSoundBank(bankB);
    player.load(song, sequence);
    player.seek(0.0);
    player.render(left, right);
    player.tidy();
    bankA.reset();
    CHECK(weakA.expired());

    std::vector<float> playerB;
    for (int block = 0; block < 16; ++block) {
        player.render(left, right);
        playerB.insert(playerB.end(), left.begin(), left.end());
    }
    CHECK(rms(playerB) > 0.01);
    CHECK(playerA != playerB);

    // Switch back to library A reopened from disk: offline and player renders match before.
    const auto bankAReloaded = SfzBank::open(pathA);
    REQUIRE(bankAReloaded.has_value());
    const std::vector<float> renderAfter = renderSongOffline(song, *bankAReloaded);
    CHECK(renderAfter == renderBefore);

    player.pause();
    player.setSoundBank(*bankAReloaded);
    player.load(song, sequence);
    player.seek(0.0);
    player.render(left, right); // consume pending_ + seekTo_ while paused at frame 0
    player.tidy();
    player.play();
    std::vector<float> playerAAfter;
    for (int block = 0; block < 16; ++block) {
        player.render(left, right);
        playerAAfter.insert(playerAAfter.end(), left.begin(), left.end());
    }
    CHECK(playerAAfter == playerA);
}
