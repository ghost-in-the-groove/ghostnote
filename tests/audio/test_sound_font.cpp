// SPDX-License-Identifier: AGPL-3.0-or-later
// SoundFonts as sound banks, played through FluidSynth (ADR-0043).
#include <ghostnote/audio/audio_files.hpp>
#include <ghostnote/audio/offline_renderer.hpp>
#include <ghostnote/audio/player.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/audio/sound_font.hpp>
#include <ghostnote/audio/tone_generator.hpp>
#include <ghostnote/core/song.hpp>

#include "counting_bank.hpp"
#include "pitch_detection.hpp"
#include "test_soundfont.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <memory>
#include <numbers>
#include <random>
#include <span>
#include <sstream>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::WithinRel;
using ghostnote::audio::AudioFileFormat;
using ghostnote::audio::builtinBank;
using ghostnote::audio::createAudioFile;
using ghostnote::audio::Dither;
using ghostnote::audio::OfflineRenderer;
using ghostnote::audio::peakLevel;
using ghostnote::audio::Player;
using ghostnote::audio::Sequence;
using ghostnote::audio::SoundFont;
using ghostnote::audio::SoundFontPreset;
using ghostnote::audio::Touch;
using ghostnote::audio::TrackSound;
using ghostnote::audio::WavEncoding;
using ghostnote::audio::test::defaultTestPresets;
using ghostnote::audio::test::keyFrequency;
using ghostnote::audio::test::pitchOf;
using ghostnote::audio::test::TestPreset;
using ghostnote::audio::test::writeTestSoundFont;
using ghostnote::audio::test::writeTestSoundFont3;
using ghostnote::core::Beat;
using ghostnote::core::Duration;
using ghostnote::core::Instrument;
using ghostnote::core::InstrumentKind;
using ghostnote::core::Note;
using ghostnote::core::NoteValue;
using ghostnote::core::Pitch;
using ghostnote::core::Song;
using ghostnote::core::Staff;
using ghostnote::core::Track;

namespace {

constexpr double kRate = 48000.0;

// A file in the temporary directory, named for this process so tests running
// in parallel do not share it, and removed at the end.
class TemporaryFile {
public:
    explicit TemporaryFile(const std::string& extension)
        : path_(std::filesystem::temp_directory_path() /
                ("ghostnote-test-" + std::to_string(std::random_device{}()) + extension)) {}
    ~TemporaryFile() {
        std::error_code ignored;
        std::filesystem::remove(path_, ignored);
    }
    TemporaryFile(const TemporaryFile&) = delete;
    TemporaryFile& operator=(const TemporaryFile&) = delete;
    TemporaryFile(TemporaryFile&&) = delete;
    TemporaryFile& operator=(TemporaryFile&&) = delete;

    [[nodiscard]] const std::filesystem::path& path() const noexcept { return path_; }

private:
    std::filesystem::path path_;
};

const std::filesystem::path& testFontPath() {
    static const TemporaryFile file(".sf2");
    static const bool written = [] {
        writeTestSoundFont(file.path(), defaultTestPresets());
        return true;
    }();
    static_cast<void>(written);
    return file.path();
}

std::shared_ptr<const SoundFont> testFont() {
    auto opened = SoundFont::open(testFontPath());
    if (!opened) {
        FAIL(opened.error());
    }
    return *opened;
}

Instrument pitched(int program) {
    return {.name = "Part", .midiProgram = program};
}

const Instrument kGuitar = pitched(25);
const Instrument kDrums{.name = "Drums", .kind = InstrumentKind::Percussion};

std::size_t frames(double seconds) {
    return static_cast<std::size_t>(std::llround(seconds * kRate));
}

// Renders `seconds` of `sound` into a new buffer.
std::vector<float> render(TrackSound& sound, double seconds) {
    std::vector<float> out(frames(seconds), 0.0f);
    sound.render(out);
    return out;
}

// The pitch of the last `seconds` of `out`.
double pitchAtEnd(const std::vector<float>& out, double seconds) {
    return pitchOf(std::span(out).last(frames(seconds)), kRate);
}

// The pitch of `key` struck with `touch` on a track of `instrument`.
double pitchOfTouch(const Instrument& instrument, int key, Touch touch) {
    const auto sound = testFont()->sound(instrument, kRate);
    sound->noteOn({key, 100, touch});
    return pitchAtEnd(render(*sound, 0.3), 0.2);
}

} // namespace

TEST_CASE("SoundFont: opening reads its presets", "[audio][soundfont]") {
    const auto font = testFont();
    CHECK(font->path() == testFontPath());
    const std::vector<SoundFontPreset>& presets = font->presets();
    REQUIRE(presets.size() == defaultTestPresets().size());
    // By bank, then program.
    CHECK(presets.front() == SoundFontPreset{.bank = 0, .program = 0, .name = "Test Piano"});
    CHECK(presets[1] == SoundFontPreset{.bank = 0, .program = 25, .name = "Test Guitar"});
    CHECK(presets.back() == SoundFontPreset{.bank = 128, .program = 0, .name = "Test Kit"});
}

TEST_CASE("SoundFont: a file that is no SoundFont does not open", "[audio][soundfont]") {
    SECTION("a missing file") {
        const auto opened = SoundFont::open("no-such-font.sf2");
        REQUIRE_FALSE(opened.has_value());
        CHECK_THAT(opened.error(), ContainsSubstring("no-such-font.sf2"));
    }
    SECTION("a text file") {
        const TemporaryFile text(".sf2");
        std::ofstream(text.path()) << "not a SoundFont\n";
        const auto opened = SoundFont::open(text.path());
        REQUIRE_FALSE(opened.has_value());
        CHECK_THAT(opened.error(), ContainsSubstring("SoundFont"));
    }
}

TEST_CASE("SoundFont: each instrument plays its General MIDI preset", "[audio][soundfont]") {
    const auto font = testFont();
    CHECK(font->presetFor(kGuitar).name == "Test Guitar");
    CHECK(font->presetFor(pitched(33)).name == "Test Bass");
    CHECK(font->presetFor(kDrums).name == "Test Kit");
    using ghostnote::audio::SoundReason;
    CHECK(font->choose(kGuitar).title() == "Test Guitar");
    CHECK(font->choose(kGuitar).origin == ghostnote::audio::SoundOrigin::SoundFont);
    CHECK(font->choose(kGuitar).reason == SoundReason::Own);
    CHECK(font->choose(kDrums).reason == SoundReason::Own);
    CHECK(font->choose(pitched(27)).title() == "Test Guitar");
    CHECK(font->choose(pitched(27)).reason == SoundReason::Nearest);
    SECTION("a missing program: the first of its family, else the first program") {
        CHECK(font->presetFor(pitched(27)).name == "Test Guitar"); // guitars are 24-31
        CHECK(font->presetFor(pitched(40)).name == "Test Piano");  // no strings at all
    }
}

TEST_CASE("SoundFont: a note sounds at its pitch until released", "[audio][soundfont]") {
    const auto sound = testFont()->sound(kGuitar, kRate);
    sound->noteOn({57, 100});
    const std::vector<float> held = render(*sound, 0.3);
    CHECK_THAT(pitchAtEnd(held, 0.2), WithinRel(keyFrequency(57), 0.005));
    CHECK(peakLevel(held) > 0.05f);
    CHECK(sound->activeVoices() == 1);

    sound->noteOff(57);
    const std::vector<float> released = render(*sound, 0.5);
    CHECK(peakLevel(std::span(released).last(frames(0.1))) < 1e-4f);
    CHECK(sound->activeVoices() == 0);
}

TEST_CASE("SoundFont: touches play the guitar's muted and harmonics presets",
          "[audio][soundfont]") {
    // The muted preset sounds an octave higher and the harmonics preset 19
    // semitones higher than the guitar's, so the pitch tells which one played.
    CHECK_THAT(pitchOfTouch(kGuitar, 57, Touch::PalmMute), WithinRel(keyFrequency(69), 0.005));
    CHECK_THAT(pitchOfTouch(kGuitar, 57, Touch::Dead), WithinRel(keyFrequency(69), 0.005));
    CHECK_THAT(pitchOfTouch(kGuitar, 57, Touch::Harmonic), WithinRel(keyFrequency(76), 0.005));
    // A bass has no muted program in General MIDI: its own preset.
    CHECK_THAT(pitchOfTouch(pitched(33), 57, Touch::PalmMute), WithinRel(keyFrequency(57), 0.005));
}

TEST_CASE("SoundFont: glides move the notes of their key", "[audio][soundfont]") {
    const auto sound = testFont()->sound(kGuitar, kRate);
    sound->noteOn({57, 100});
    static_cast<void>(render(*sound, 0.05));
    SECTION("at once") {
        sound->glide(57, 200.0, 0.0);
        CHECK_THAT(pitchAtEnd(render(*sound, 0.25), 0.2),
                   WithinRel(keyFrequency(57, 200.0), 0.005));
    }
    SECTION("over time, then held") {
        sound->glide(57, 1200.0, 0.4);
        const double halfway = pitchAtEnd(render(*sound, 0.2), 0.05);
        CHECK(halfway > keyFrequency(57, 400.0));
        CHECK(halfway < keyFrequency(57, 800.0));
        CHECK_THAT(pitchAtEnd(render(*sound, 0.5), 0.2), WithinRel(keyFrequency(69), 0.005));
    }
    SECTION("another key's glide leaves it") {
        sound->glide(60, 300.0, 0.0);
        CHECK_THAT(pitchAtEnd(render(*sound, 0.25), 0.2), WithinRel(keyFrequency(57), 0.005));
    }
    SECTION("a new note starts at its key") {
        sound->glide(57, 500.0, 0.0);
        sound->noteOff(57);
        sound->noteOn({57, 100});
        CHECK_THAT(pitchAtEnd(render(*sound, 0.3), 0.1), WithinRel(keyFrequency(57), 0.005));
    }
}

TEST_CASE("SoundFont: the output does not depend on how render() splits it", "[audio][soundfont]") {
    const auto font = testFont();
    const auto whole = font->sound(kGuitar, kRate);
    const auto pieces = font->sound(kGuitar, kRate);
    std::vector<float> a(9000, 0.0f);
    std::vector<float> b(9000, 0.0f);
    for (TrackSound* sound : {whole.get(), pieces.get()}) {
        sound->noteOn({57, 90});
    }
    whole->render(std::span(a).first(3001));
    const std::vector<std::size_t> cuts{0, 1, 38, 102, 2000, 3001};
    for (std::size_t i = 0; i + 1 < cuts.size(); ++i) {
        pieces->render(std::span(b).subspan(cuts[i], cuts[i + 1] - cuts[i]));
    }
    for (TrackSound* sound : {whole.get(), pieces.get()}) {
        sound->glide(57, 300.0, 0.05);
        sound->noteOn({64, 70, Touch::PalmMute});
    }
    whole->render(std::span(a).subspan(3001));
    for (std::size_t at = 3001; at < b.size(); at += 777) {
        pieces->render(std::span(b).subspan(at, std::min<std::size_t>(777, b.size() - at)));
    }
    CHECK(a == b);
}

TEST_CASE("SoundFont: drums play the kit and ring on after a note off", "[audio][soundfont]") {
    const auto sound = testFont()->sound(kDrums, kRate);
    sound->noteOn({38, 100});
    static_cast<void>(render(*sound, 0.05));
    sound->noteOff(38);
    CHECK(peakLevel(render(*sound, 0.3)) > 0.05f);
    sound->reset();
    // Silent from the next of FluidSynth's 64-frame blocks: the one under way
    // was rendered before the reset.
    const std::vector<float> after = render(*sound, 0.05);
    CHECK(peakLevel(std::span(after).subspan(64)) == 0.0f);
}

TEST_CASE("Offline rendering: a song through a SoundFont", "[audio][soundfont]") {
    Song song;
    song.addTrack(Track("Guitar", kGuitar, {Staff{}}));
    song.appendMeasures(1);
    song.track(0).staff(0).measure(0).voices[0].beats = {Beat{
        .duration = Duration(NoteValue::Whole), .notes = {Note{.pitch = Pitch::fromMidi(57)}}}};
    const Sequence sequence(song);
    OfflineRenderer renderer(song, sequence,
                             {.sampleRate = kRate, .tail = 0.5, .bank = testFont()});
    CHECK(renderer.sounds() == std::vector<std::string>{"Test Guitar"});
    const std::vector<float> stereo = renderer.renderRest();
    std::vector<float> left;
    for (std::size_t i = frames(0.5); i < frames(1.0); ++i) {
        left.push_back(stereo[2 * i]);
    }
    CHECK_THAT(pitchOf(left, kRate), WithinRel(keyFrequency(57), 0.005));
}

TEST_CASE("SoundFont: its sounds play on whatever goes first", "[audio][soundfont]") {
    // Every sound plays the one copy of the font that opening loaded.
    auto font = testFont();
    auto guitar = font->sound(kGuitar, kRate);
    auto bass = font->sound(pitched(33), kRate);
    auto drums = font->sound(kDrums, 44100.0);
    font.reset();
    guitar->noteOn({57, 100});
    bass->noteOn({45, 100});
    drums->noteOn({38, 100});
    static_cast<void>(render(*bass, 0.1));
    static_cast<void>(render(*drums, 0.1));
    bass.reset(); // while its note sounds
    drums.reset();
    CHECK_THAT(pitchAtEnd(render(*guitar, 0.3), 0.2), WithinRel(keyFrequency(57), 0.005));
}

TEST_CASE("SoundFont: a sound made after the others went reads its samples again",
          "[audio][soundfont]") {
    const auto font = testFont();
    {
        const auto first = font->sound(kGuitar, kRate);
        first->noteOn({57, 100});
        static_cast<void>(render(*first, 0.05));
    } // the last sound of the samples lets them go
    const auto again = font->sound(pitched(33), kRate);
    again->noteOn({45, 100});
    CHECK_THAT(pitchAtEnd(render(*again, 0.3), 0.2), WithinRel(keyFrequency(45), 0.005));
}

TEST_CASE("SoundFont: without its file, a sound plays on the built-in synthesizer",
          "[audio][soundfont]") {
    // Opening reads no samples; the first sound that needs them finds the file gone.
    std::shared_ptr<const SoundFont> font;
    {
        const TemporaryFile file(".sf2");
        writeTestSoundFont(file.path(), defaultTestPresets());
        auto opened = SoundFont::open(file.path());
        REQUIRE(opened.has_value());
        font = *opened;
    }
    const auto sound = font->sound(kGuitar, kRate);
    const auto builtin = builtinBank()->sound(kGuitar, kRate);
    for (TrackSound* each : {sound.get(), builtin.get()}) {
        each->noteOn({57, 100});
    }
    const std::vector<float> played = render(*sound, 0.2);
    CHECK(peakLevel(played) > 0.01f);
    CHECK(played == render(*builtin, 0.2));
}

TEST_CASE("Offline rendering: tracks of one SoundFont render alike on any number of threads",
          "[audio][soundfont]") {
    // Each track's synth plays the font's shared presets and samples.
    const std::vector<Instrument> parts{kGuitar,     pitched(33), kDrums,  kGuitar,
                                        pitched(33), kDrums,      kGuitar, pitched(0)};
    Song song;
    for (const Instrument& part : parts) {
        song.addTrack(Track(part.name, part, {Staff{}}));
    }
    constexpr std::size_t kMeasures = 2;
    song.appendMeasures(kMeasures);
    for (std::size_t t = 0; t < parts.size(); ++t) {
        for (std::size_t m = 0; m < kMeasures; ++m) {
            std::vector<Beat>& beats = song.track(t).staff(0).measure(m).voices[0].beats;
            beats.clear();
            for (std::size_t i = 0; i < 8; ++i) {
                const auto key = static_cast<int>(40 + ((t * 5 + m * 3 + i * 7) % 30));
                beats.push_back(Beat{.duration = Duration(NoteValue::Eighth),
                                     .notes = {Note{.pitch = Pitch::fromMidi(key)}}});
            }
        }
    }
    const Sequence sequence(song);
    const auto font = testFont();
    OfflineRenderer one(song, sequence,
                        {.sampleRate = kRate, .tail = 0.5, .threads = 1, .bank = font});
    const std::vector<float> expected = one.renderRest();
    CHECK(peakLevel(expected) > 0.05f);
    for (int round = 0; round < 2; ++round) {
        OfflineRenderer many(song, sequence,
                             {.sampleRate = kRate, .tail = 0.5, .threads = 8, .bank = font});
        CHECK(many.renderRest() == expected);
    }
}

TEST_CASE("SoundFont: a sound gives two channels that add up to its mono frames",
          "[audio][soundfont]") {
    // ADR-0207: what a centred preset plays is half on each side.
    const auto font = testFont();
    const auto mono = font->sound(kGuitar, kRate);
    const auto stereo = font->sound(kGuitar, kRate);
    CHECK(stereo->stereo());
    mono->noteOn({57, 100});
    stereo->noteOn({57, 100});
    const std::vector<float> expected = render(*mono, 0.2);
    std::vector<float> left(expected.size(), 0.0f);
    std::vector<float> right(expected.size(), 0.0f);
    // In two calls, as a player renders it between events.
    stereo->renderStereo(std::span(left).first(1000), std::span(right).first(1000));
    stereo->renderStereo(std::span(left).subspan(1000), std::span(right).subspan(1000));
    CHECK(peakLevel(expected) > 0.05f);
    CHECK(left == right);
    for (std::size_t i = 0; i < expected.size(); ++i) {
        if (std::abs(left[i] + right[i] - expected[i]) > 1e-6f) {
            FAIL("frame " << i << ": " << left[i] << " + " << right[i] << " != " << expected[i]);
        }
    }
}

TEST_CASE("SoundFont: a preset panned to one side plays there, through the track's pan",
          "[audio][soundfont]") {
    // ADR-0207: a kit's drums, or a preset the SoundFont pans, keep their
    // place; the track's pan balances the two sides.
    const TemporaryFile file(".sf2");
    const std::vector<TestPreset> presets{
        {.name = "Test Left", .bank = 0, .program = 25, .rootKey = 69, .pan = -500}};
    writeTestSoundFont(file.path(), presets);
    auto opened = SoundFont::open(file.path());
    REQUIRE(opened.has_value());
    const auto font = *opened;
    {
        const auto sound = font->sound(kGuitar, kRate);
        sound->noteOn({57, 100});
        std::vector<float> left(frames(0.2), 0.0f);
        std::vector<float> right(left.size(), 0.0f);
        sound->renderStereo(left, right);
        CHECK(peakLevel(left) > 0.05f);
        CHECK(peakLevel(right) < 1e-4f);
    }
    Song song;
    song.addTrack(Track("Guitar", kGuitar, {Staff{}}));
    song.appendMeasures(1);
    song.track(0).staff(0).measure(0).voices[0].beats = {Beat{
        .duration = Duration(NoteValue::Whole), .notes = {Note{.pitch = Pitch::fromMidi(57)}}}};
    const Sequence sequence(song);
    const auto sides = [&](double pan) {
        song.track(0).setMix({.volume = ghostnote::core::TrackMix::kDefaultVolume, .pan = pan});
        OfflineRenderer renderer(song, sequence, {.sampleRate = kRate, .tail = 0.0, .bank = font});
        const std::vector<float> stereo = renderer.renderRest();
        std::vector<float> left;
        std::vector<float> right;
        for (std::size_t i = 0; i < stereo.size(); i += 2) {
            left.push_back(stereo[i]);
            right.push_back(stereo[i + 1]);
        }
        return std::pair{peakLevel(left), peakLevel(right)};
    };
    const auto [centreLeft, centreRight] = sides(0.0);
    CHECK(centreLeft > 0.05f);
    CHECK(centreRight < 1e-4f);
    // Turned towards the left, the side it plays on gets louder; turned all
    // the way right, it has nothing left to play.
    CHECK(sides(-1.0).first > centreLeft * 1.3f);
    CHECK(sides(1.0).first < 1e-4f);
}

// ADR-0222: FluidSynth ends the voices a reset silenced only as it renders.
// A track that mute keeps quiet runs its sound, unmixed, until they have
// ended; else they would sound forever, and a paused player would never stop
// running every track's sound.
TEST_CASE("Player: a track muted while its SoundFont sounds lets its voices go",
          "[audio][soundfont][player][mix]") {
    const auto bank = std::make_shared<ghostnote::audio::test::CountingBank>(testFont());
    // A guitar holding A4 through its first measure (two seconds), and a bass
    // resting.
    Song song;
    song.addTrack(Track("Guitar", kGuitar, {Staff{}}));
    song.addTrack(Track("Bass", pitched(33), {Staff{}}));
    song.appendMeasures(2);
    for (std::size_t t = 0; t < 2; ++t) {
        for (std::size_t m = 0; m < 2; ++m) {
            Beat whole{.duration = Duration(NoteValue::Whole)};
            if (t == 0 && m == 0) {
                whole.notes.push_back(Note{.pitch = Pitch::fromMidi(69)});
            }
            song.track(t).staff(0).measure(m).voices[0].beats = {whole};
        }
    }
    Song muted = song;
    muted.track(0).setMix({.mute = true});
    const auto ran = [&] {
        return bank->frames(25) + bank->frames(33);
    };
    Player player(kRate);
    player.setSoundBank(bank);
    player.load(song, Sequence(song));
    player.play();
    // The peak of the last 0.4 s of `seconds` played in blocks of 480 frames.
    const auto play = [&](double seconds) {
        std::vector<float> left(frames(seconds));
        std::vector<float> right(left.size());
        for (std::size_t done = 0; done < left.size(); done += 480) {
            const std::size_t n = std::min<std::size_t>(480, left.size() - done);
            player.render(std::span(left).subspan(done, n), std::span(right).subspan(done, n));
        }
        return peakLevel(std::span(left).last(std::min(left.size(), frames(0.4))));
    };
    const float held = play(0.5);
    REQUIRE(held > 0.05f);

    // Muted, the guitar's sound runs for the block it fades out in and the
    // one that ends its voices, then stops.
    player.updateMix(muted);
    const std::size_t guitar = bank->frames(25);
    CHECK(play(0.5) == 0.0f);
    CHECK(bank->frames(25) == guitar + 960);
    // Heard again, the SoundFont strikes the note held.
    player.updateMix(song);
    CHECK(play(0.5) > 0.5f * held);

    // Muted again and paused: nothing is left ringing, so no sound runs.
    player.updateMix(muted);
    static_cast<void>(play(0.2));
    player.pause();
    const std::size_t paused = ran();
    static_cast<void>(play(0.5));
    CHECK(ran() == paused);
}

namespace {

std::string encodeMonoSine(AudioFileFormat format, std::uint32_t sampleRate,
                           std::size_t frameCount) {
    const TemporaryFile audio(std::string(ghostnote::audio::extensionOf(format)));
    std::vector<float> pcm(frameCount);
    for (std::size_t i = 0; i < frameCount; ++i) {
        const double phase = 2.0 * std::numbers::pi * 440.0 * static_cast<double>(i) /
                             static_cast<double>(sampleRate);
        pcm[i] = static_cast<float>(0.5 * std::sin(phase));
    }
    auto sink = createAudioFile(audio.path(),
                                {.format = format,
                                 .sampleRate = sampleRate,
                                 .channels = 1,
                                 .encoding = WavEncoding::Pcm16,
                                 .dither = Dither::Off},
                                frameCount);
    REQUIRE(sink);
    REQUIRE((*sink)->write(pcm));
    REQUIRE((*sink)->finish());
    std::ifstream in(audio.path(), std::ios::binary);
    REQUIRE(in.good());
    std::ostringstream bytes;
    bytes << in.rdbuf();
    return bytes.str();
}

} // namespace

TEST_CASE("SoundFont: SF3 loads Ogg Vorbis samples and refuses other formats",
          "[audio][soundfont]") {
    constexpr std::uint32_t kSampleRate = 44100;
    constexpr std::uint32_t kFrameCount = 8820;
    constexpr std::uint32_t kLoopStart = 1000;
    constexpr std::uint32_t kLoopEnd = 8000;

    SECTION("an Ogg Vorbis SF3 sample loads and plays") {
        const std::string ogg =
            encodeMonoSine(AudioFileFormat::OggVorbis, kSampleRate, kFrameCount);
        const TemporaryFile file(".sf3");
        writeTestSoundFont3(file.path(), defaultTestPresets(), ogg, kLoopStart, kLoopEnd,
                            kSampleRate);
        const auto opened = SoundFont::open(file.path());
        REQUIRE(opened.has_value());
        const auto sound = (*opened)->sound(kGuitar, kRate);
        CHECK(sound->stereo());
        sound->noteOn({57, 100});
        CHECK_THAT(pitchAtEnd(render(*sound, 0.3), 0.2), WithinRel(keyFrequency(57), 0.005));
    }

    SECTION("a non-Ogg SF3 sample is refused and falls back to the built-in synthesizer") {
        const AudioFileFormat format =
            GENERATE(AudioFileFormat::Wav, AudioFileFormat::Flac, AudioFileFormat::Mp3);
        const std::string encoded = encodeMonoSine(format, kSampleRate, kFrameCount);
        const TemporaryFile file(".sf3");
        writeTestSoundFont3(file.path(), defaultTestPresets(), encoded, kLoopStart, kLoopEnd,
                            kSampleRate);
        const auto opened = SoundFont::open(file.path());
        REQUIRE(opened.has_value());
        const auto sound = (*opened)->sound(kGuitar, kRate);
        CHECK_FALSE(sound->stereo());
        const auto builtin = builtinBank()->sound(kGuitar, kRate);
        for (TrackSound* each : {sound.get(), builtin.get()}) {
            each->noteOn({57, 100});
        }
        const std::vector<float> played = render(*sound, 0.2);
        CHECK(peakLevel(played) > 0.01f);
        CHECK(played == render(*builtin, 0.2));
    }
}
