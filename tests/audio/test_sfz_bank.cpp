// SPDX-License-Identifier: AGPL-3.0-or-later
// SFZ instruments played by Ghostnote's sampler (ADR-0066).
#include <ghostnote/audio/flac_reader.hpp>
#include <ghostnote/audio/sfz.hpp>
#include <ghostnote/audio/sfz_bank.hpp>
#include <ghostnote/audio/sound_bank.hpp>
#include <ghostnote/audio/sound_bank_chain.hpp>
#include <ghostnote/audio/wav_reader.hpp>
#include <ghostnote/audio/wav_writer.hpp>
#include <ghostnote/core/instrument.hpp>

#include "../temporary_path.hpp"
#include "audio_budgets.hpp"
#include "pitch_detection.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
#include <memory>
#include <numbers>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#if !defined(_WIN32)
#include <sys/stat.h>
#endif

using Catch::Matchers::WithinRel;
using ghostnote::audio::Attack;
using ghostnote::audio::NoteStrike;
using ghostnote::audio::parseSfz;
using ghostnote::audio::SfzBank;
using ghostnote::audio::SfzProgram;
using ghostnote::audio::Touch;
using ghostnote::audio::TrackSound;
using ghostnote::audio::WavEncoding;
using ghostnote::audio::test::keyFrequency;
using ghostnote::audio::test::pitchOf;
using ghostnote::core::Instrument;
using ghostnote::core::InstrumentKind;

namespace {

constexpr double kRate = 48000.0;

const Instrument kGuitar{.name = "Guitar", .kind = InstrumentKind::Fretted, .midiProgram = 25};
const Instrument kDrums{.name = "Drums", .kind = InstrumentKind::Percussion};

std::shared_ptr<const SfzBank> bankOf(std::string_view text,
                                      const std::filesystem::path& folder = {}) {
    auto program = parseSfz(text, [](std::string_view) -> std::expected<std::string, std::string> {
        return std::unexpected(std::string("no includes here"));
    });
    REQUIRE(program.has_value());
    auto bank = SfzBank::load(*std::move(program), folder, "test");
    REQUIRE(bank.has_value());
    return *std::move(bank);
}

std::vector<float> render(TrackSound& sound, double seconds) {
    std::vector<float> out(static_cast<std::size_t>(seconds * kRate), 0.0f);
    sound.render(out);
    return out;
}

double rms(std::span<const float> x) {
    double sum = 0.0;
    for (const float v : x) {
        sum += static_cast<double>(v) * static_cast<double>(v);
    }
    return x.empty() ? 0.0 : std::sqrt(sum / static_cast<double>(x.size()));
}

// A folder of its own under the system's temporary folder, named for this
// process, removed after.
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

void writeSine(const std::filesystem::path& path, double frequency, double seconds,
               std::uint32_t rate) {
    std::vector<float> samples(static_cast<std::size_t>(seconds * rate));
    for (std::size_t i = 0; i < samples.size(); ++i) {
        samples[i] = static_cast<float>(
            0.5 * std::sin(2.0 * std::numbers::pi * frequency * static_cast<double>(i) / rate));
    }
    REQUIRE(ghostnote::audio::writeWavPcm16(path, samples, {.sampleRate = rate, .channels = 1}));
}

void writeText(const std::filesystem::path& path, std::string_view text) {
    std::ofstream out(path, std::ios::binary);
    out << text;
}

void writeWav(const std::filesystem::path& path, std::span<const float> interleaved,
              ghostnote::audio::WavFormat format) {
    const auto wav = ghostnote::audio::encodeWav(interleaved, format);
    writeText(path, {reinterpret_cast<const char*>(wav.data()), wav.size()});
}

} // namespace

TEST_CASE("SFZ sampler: a region sounds at the pitch of the key", "[audio][sfz]") {
    const auto bank = bankOf("<region> sample=*sine pitch_keycenter=69\n");
    const auto sound = bank->sound(kGuitar, kRate);
    sound->noteOn({69, 100});
    CHECK_THAT(pitchOf(render(*sound, 0.2), kRate), WithinRel(440.0, 0.003));
    sound->reset();
    sound->noteOn({76, 100});
    CHECK_THAT(pitchOf(render(*sound, 0.2), kRate), WithinRel(keyFrequency(76), 0.003));
}

TEST_CASE("SFZ sampler: tune, transpose and key tracking move the pitch", "[audio][sfz]") {
    const auto bank = bankOf(
        "<region> sample=*sine pitch_keycenter=69 transpose=12 tune=-100 pitch_keytrack=50\n");
    const auto sound = bank->sound(kGuitar, kRate);
    sound->noteOn({71, 100}); // two keys up at half a semitone each
    CHECK_THAT(pitchOf(render(*sound, 0.2), kRate), WithinRel(keyFrequency(69 + 11 + 1), 0.003));
}

TEST_CASE("SFZ sampler: a glide bends only the notes of its key", "[audio][sfz]") {
    const auto bank = bankOf("<region> sample=*sine pitch_keycenter=60 hivel=64\n"
                             "<region> sample=*silence pitch_keycenter=60 lovel=65\n");
    const auto sound = bank->sound(kGuitar, kRate);
    sound->noteOn({69, 64});
    sound->noteOn({64, 127}); // silent: the glide must leave 69 alone
    sound->glide(69, 200.0, 0.0);
    sound->glide(64, -500.0, 0.0);
    CHECK_THAT(pitchOf(render(*sound, 0.2), kRate), WithinRel(keyFrequency(71), 0.003));

    // Over time, a glide moves in a straight line in cents.
    sound->glide(69, 0.0, 0.1);
    (void)render(*sound, 0.15);
    CHECK_THAT(pitchOf(render(*sound, 0.2), kRate), WithinRel(keyFrequency(69), 0.003));
}

TEST_CASE("SFZ sampler: velocity picks the layer and sets the level", "[audio][sfz]") {
    const auto bank = bankOf("<region> sample=*silence hivel=40\n"
                             "<region> sample=*sine lovel=41\n");
    const auto sound = bank->sound(kGuitar, kRate);
    sound->noteOn({60, 30});
    CHECK(rms(render(*sound, 0.1)) == 0.0);
    sound->reset();
    sound->noteOn({60, 64});
    const double soft = rms(render(*sound, 0.1));
    sound->reset();
    sound->noteOn({60, 127});
    const double loud = rms(render(*sound, 0.1));
    // The default curve: gain as the square of the velocity.
    CHECK_THAT(soft / loud, WithinRel((64.0 * 64.0) / (127.0 * 127.0), 0.01));
}

TEST_CASE("SFZ sampler: volume, amplitude and amp_veltrack scale the level", "[audio][sfz]") {
    const auto bank = bankOf("<group> amp_veltrack=0\n"
                             "<region> sample=*sine hivel=40\n"
                             "<region> sample=*sine lovel=41 hivel=80 volume=-6.0206\n"
                             "<region> sample=*sine lovel=81 amplitude=25\n");
    const auto level = [&](int velocity) {
        const auto sound = bank->sound(kGuitar, kRate);
        sound->noteOn({60, velocity});
        return rms(render(*sound, 0.1));
    };
    const double full = level(10);
    CHECK_THAT(full, WithinRel(std::sqrt(0.5), 0.01)); // velocity no longer matters
    CHECK_THAT(level(60) / full, WithinRel(0.5, 0.001));
    CHECK_THAT(level(100) / full, WithinRel(0.25, 0.001));
}

TEST_CASE("SFZ sampler: round robin takes the regions of a key in turn", "[audio][sfz]") {
    const auto bank = bankOf("<group> seq_length=2\n"
                             "<region> sample=*sine seq_position=1\n"
                             "<region> sample=*silence seq_position=2\n");
    const auto sound = bank->sound(kGuitar, kRate);
    std::vector<bool> sounded;
    for (int i = 0; i < 4; ++i) {
        sound->noteOn({60, 100});
        sounded.push_back(rms(render(*sound, 0.05)) > 0.0);
        sound->reset();
    }
    CHECK(sounded == std::vector<bool>{true, false, true, false});
}

TEST_CASE("SFZ sampler: a random round robin plays one take of a key per note", "[audio][sfz]") {
    // Four takes, each a quarter of the random range, told apart by their
    // levels.
    const auto bank = bankOf("<region> sample=*sine amplitude=20 lorand=0 hirand=0.25\n"
                             "<region> sample=*sine amplitude=40 lorand=0.25 hirand=0.5\n"
                             "<region> sample=*sine amplitude=60 lorand=0.5 hirand=0.75\n"
                             "<region> sample=*sine amplitude=80 lorand=0.75 hirand=1\n");
    const auto sound = bank->sound(kGuitar, kRate);
    std::vector<int> takes(4, 0);
    std::size_t last = takes.size();
    for (int i = 0; i < 64; ++i) {
        sound->noteOn({60, 127});
        CHECK(sound->activeVoices() == 1);
        const double level = rms(render(*sound, 0.02));
        sound->reset();
        const auto take = static_cast<std::size_t>(std::lround(level / (0.2 / std::sqrt(2.0)))) - 1;
        REQUIRE(take < takes.size());
        CHECK(take != last); // never the same one twice running (ADR-0495)
        last = take;
        ++takes[take];
    }
    // Each take comes up, none far more often than the others.
    for (const int count : takes) {
        CHECK(count >= 6);
        CHECK(count <= 30);
    }

    // The same calls play the same takes: the output depends only on them.
    const auto again = bank->sound(kGuitar, kRate);
    const auto other = bank->sound(kGuitar, kRate);
    for (int i = 0; i < 8; ++i) {
        again->noteOn({60, 127});
        other->noteOn({60, 127});
        CHECK(rms(render(*again, 0.02)) == rms(render(*other, 0.02)));
        again->reset();
        other->reset();
    }
}

TEST_CASE("SFZ sampler: a key let go releases its note through the envelope", "[audio][sfz]") {
    const auto bank = bankOf("<region> sample=*sine ampeg_release=0.1\n"
                             "<region> sample=*silence trigger=release ampeg_release=0.01\n");
    const auto sound = bank->sound(kGuitar, kRate);
    sound->noteOn({60, 100});
    (void)render(*sound, 0.05);
    CHECK(sound->activeVoices() == 1);
    sound->noteOff(60);
    CHECK(sound->activeVoices() == 2); // the release region struck
    const auto released = render(*sound, 0.05);
    CHECK(rms(std::span(released).first(1000)) > rms(std::span(released).last(1000)));
    sound->releaseAll();
    (void)render(*sound, 0.5);
    CHECK(sound->activeVoices() == 0);
}

TEST_CASE("SFZ sampler: the envelope attacks, holds and decays to the sustain", "[audio][sfz]") {
    const auto bank = bankOf("<region> sample=*sine ampeg_attack=0.1 ampeg_hold=0.1 "
                             "ampeg_decay=0.1 ampeg_sustain=25 amp_veltrack=0\n");
    const auto sound = bank->sound(kGuitar, kRate);
    sound->noteOn({60, 100});
    const auto out = render(*sound, 0.5);
    const auto window = [&](double at) {
        return rms(std::span(out).subspan(static_cast<std::size_t>(at * kRate), 960));
    };
    const double peak = std::sqrt(0.5);
    CHECK(window(0.0) < 0.15 * peak);                      // rising from silence
    CHECK_THAT(window(0.12), WithinRel(peak, 0.02));       // held at the top
    CHECK_THAT(window(0.4), WithinRel(0.25 * peak, 0.02)); // settled at the sustain
}

TEST_CASE("SFZ sampler: a keyswitch picks which regions play", "[audio][sfz]") {
    const auto bank = bankOf("<group> sw_lokey=24 sw_hikey=25 sw_default=24\n"
                             "<region> sample=*sine sw_last=24 lokey=40 hikey=80\n"
                             "<region> sample=*silence sw_last=25 lokey=40 hikey=80\n");
    const auto sound = bank->sound(kGuitar, kRate);
    sound->noteOn({60, 100});
    CHECK(rms(render(*sound, 0.05)) > 0.0);
    sound->reset();
    sound->noteOn({25, 100}); // switches, sounds nothing
    sound->noteOff(25);
    sound->noteOn({60, 100});
    CHECK(rms(render(*sound, 0.05)) == 0.0);
}

TEST_CASE("SFZ sampler: a controller range keeps a region quiet", "[audio][sfz]") {
    const auto bank = bankOf("<control> set_cc64=100\n"
                             "<region> sample=*silence hicc64=63\n"
                             "<region> sample=*sine locc64=64\n");
    const auto sound = bank->sound(kGuitar, kRate);
    sound->noteOn({60, 100});
    CHECK(rms(render(*sound, 0.05)) > 0.0);
    CHECK(sound->activeVoices() == 1);
}

TEST_CASE("SFZ sampler: a note under the sustain pedal plays the regions recorded so",
          "[audio][sfz]") {
    // ADR-0516. The pedal up and down tell themselves by their level.
    const auto bank =
        bankOf("<global> amp_veltrack=0\n"
               "<region> sample=*sine key=60 hicc64=63 amplitude=10\n"
               "<region> sample=*sine key=60 locc64=64 amplitude=40\n"
               "<region> sample=*sine key=60 trigger=release hicc64=63\n"
               "<region> sample=*sine key=62 hicc64=63 amplitude=10\n"
               "<region> sample=*sine key=64 ampeg_release=0.01 ampeg_release_oncc64=9\n");
    const auto sound = bank->sound(kGuitar, kRate);
    const auto level = [&](int key, bool sustained) {
        sound->reset();
        NoteStrike note{key, 100};
        note.sustained = sustained;
        sound->noteOn(note);
        return rms(render(*sound, 0.1)) / std::sqrt(0.5);
    };
    CHECK_THAT(level(60, false), WithinRel(0.1, 0.02));
    CHECK_THAT(level(60, true), WithinRel(0.4, 0.02));
    CHECK(sound->activeVoices() == 1);
    // The key comes up as the pedal does: its sound is the one with it up.
    sound->noteOff(60);
    CHECK(sound->activeVoices() == 2);
    // Not recorded with it down: the note as it is, not silence.
    CHECK_THAT(level(62, true), WithinRel(0.1, 0.02));
    // What the pedal adds to the release is not there once it is up.
    CHECK(level(64, true) > 0.0);
    sound->noteOff(64);
    (void)render(*sound, 0.1);
    CHECK(sound->activeVoices() == 0);
}

TEST_CASE("SFZ sampler: a group silences the notes it is off by", "[audio][sfz]") {
    const auto bank = bankOf("<region> sample=*sine key=46 group=1 off_by=2\n"
                             "<region> sample=*sine key=42 group=2\n");
    const auto sound = bank->sound(kGuitar, kRate);
    sound->noteOn({46, 100});
    (void)render(*sound, 0.05);
    sound->noteOn({42, 100});
    (void)render(*sound, 0.05);
    CHECK(sound->activeVoices() == 1);
}

TEST_CASE("SFZ sampler: a palm mute or a dead note dies away sooner", "[audio][sfz]") {
    const auto bank = bankOf("<region> sample=*sine\n");
    const auto tail = [&](Touch touch) {
        const auto sound = bank->sound(kGuitar, kRate);
        sound->noteOn({52, 100, touch});
        const auto out = render(*sound, 0.6);
        return rms(std::span(out).last(4800));
    };
    const double normal = tail(Touch::Normal);
    CHECK(tail(Touch::PalmMute) < 0.1 * normal);
    CHECK(tail(Touch::Dead) < 0.001 * normal);
}

TEST_CASE("SFZ sampler: output does not depend on how render splits it", "[audio][sfz]") {
    const auto bank = bankOf("<region> sample=*sine ampeg_attack=0.003 ampeg_release=0.02\n");
    const auto play = [&](std::size_t block) {
        const auto sound = bank->sound(kGuitar, kRate);
        std::vector<float> out(4800, 0.0f);
        sound->noteOn({57, 90});
        sound->glide(57, 150.0, 0.05);
        for (std::size_t at = 0; at < out.size(); at += block) {
            if (at >= 2400 && at < 2400 + block) {
                sound->noteOff(57);
            }
            sound->render(std::span(out).subspan(at, std::min(block, out.size() - at)));
        }
        return out;
    };
    // The note-off lands on frame 2400 for both block sizes.
    CHECK(play(4800 / 2) == play(48 * 5));
}

TEST_CASE("SFZ sampler: a sample that 16 bits hold takes half the memory and sounds the same",
          "[audio][sfz]") {
    ghostnote::audio::MonoRecording narrow;
    narrow.rate = 44100.0;
    for (int i = 0; i < 6000; ++i) {
        const double whole = 32000.0 * std::sin(0.05 * i) + 900.0 * std::sin(0.71 * i);
        narrow.frames.push_back(
            static_cast<float>(std::clamp(std::round(whole), -32768.0, 32767.0) / 32768.0));
    }
    auto wide = narrow;
    // After the last frame played, one that keeps the whole sample in floats.
    wide.frames.push_back(GENERATE(1.0f, 0.5f / 32768.0f, -1.0f - (1.0f / 32768.0f),
                                   std::numeric_limits<float>::quiet_NaN()));
    const std::string text =
        GENERATE("<region> sample=tone end=5999 loop_mode=loop_continuous loop_start=700"
                 " loop_end=1903",
                 "<region> sample=tone end=5999 loop_mode=loop_continuous loop_end=9",
                 "<region> sample=tone end=5999");
    const auto program =
        parseSfz(text + " pitch_keycenter=57 ampeg_hold=0.01 ampeg_decay=0.05 ampeg_sustain=40",
                 [](std::string_view) {
                     return std::expected<std::string, std::string>(std::unexpected(std::string()));
                 });
    REQUIRE(program.has_value());
    const auto play = [&](const ghostnote::audio::MonoRecording& tone, std::size_t bytes) {
        const auto bank = SfzBank::fromSamples(*program, {{"tone", tone}}, "test");
        REQUIRE(bank.has_value());
        CHECK((*bank)->sampleBytes() == bytes);
        const auto sound = (*bank)->sound(kGuitar, kRate);
        sound->noteOn({57, 100});
        auto out = render(*sound, 0.05);
        sound->glide(57, 130.0, 0.007);
        const auto rest = render(*sound, 0.1);
        out.insert(out.end(), rest.begin(), rest.end());
        return out;
    };
    const auto narrowed = play(narrow, 6000 * sizeof(std::int16_t));
    CHECK(rms(narrowed) > 0.01);
    CHECK(narrowed == play(wide, 6001 * sizeof(float)));
}

TEST_CASE("SFZ sampler: each side of a sample is in 16 bits when they hold it", "[audio][sfz]") {
    const TempFolder folder("ghostnote-sfz-narrow-sides-test");
    writeText(folder.path / "hat.sfz",
              "<control> label_cc4=HiHatPedal\n"
              "<global> key=46 end=5999 loop_mode=one_shot group=1 off_by=1\n"
              "<region> sample=open.wav locc4=0 hicc4=63\n"
              "<region> sample=shut.wav locc4=64 hicc4=127\n");
    // Each sample has a frame more than are played: `left` on one side, `right` on the other.
    const auto play = [&](float left, float right, std::size_t bytes) {
        for (const auto& [name, step] :
             {std::pair{"open.wav", 0.05}, std::pair{"shut.wav", 0.31}}) {
            std::vector<float> frames;
            for (int i = 0; i < 6000; ++i) {
                for (const double phase : {0.0, 1.0}) {
                    frames.push_back(static_cast<float>(
                        std::round(32767.0 * std::sin((step * i) + phase)) / 32768.0));
                }
            }
            frames.insert(frames.end(), {left, right});
            writeWav(folder.path / name, frames,
                     {.sampleRate = 44100, .channels = 2, .encoding = WavEncoding::Float32});
        }
        const auto bank = SfzBank::open(folder.path / "hat.sfz");
        REQUIRE(bank.has_value());
        CHECK((*bank)->sampleBytes() == bytes);
        const auto sound = (*bank)->sound(kDrums, kRate);
        ghostnote::audio::NoteStrike hat(46, 100);
        hat.id = 7;
        hat.setHatPedal(0);
        sound->noteOn(hat);
        std::vector<float> heard = render(*sound, 0.01);
        std::vector<float> sides(2 * heard.size(), 0.0f);
        const auto both = std::span(sides);
        sound->pedal({46, 7}, 127); // the open one fades into the other, as loud
        sound->renderStereo(both.first(heard.size()), both.last(heard.size()));
        CHECK(rms(both.first(heard.size())) != rms(both.last(heard.size())));
        heard.insert(heard.end(), sides.begin(), sides.end());
        return heard;
    };
    constexpr std::size_t kNarrow = 6001 * sizeof(std::int16_t);
    constexpr float kBetween = 0.5f / 32768.0f;
    const auto narrow = play(0.0f, 0.0f, 4 * kNarrow);
    CHECK(rms(narrow) > 0.01);
    CHECK(narrow == play(kBetween, 0.0f, 6 * kNarrow));
    CHECK(narrow == play(0.0f, kBetween, 6 * kNarrow));
    CHECK(narrow == play(kBetween, kBetween, 8 * kNarrow));
}

TEST_CASE("SFZ sampler: frames made four at a time are those made one by one", "[audio][sfz]") {
    // A sampler asked for one frame at a time can make only one.
    std::map<std::string, ghostnote::audio::MonoRecording> recordings;
    auto& tone = recordings["tone"];
    tone.rate = 44100.0;
    for (int i = 0; i < 6000; ++i) {
        tone.frames.push_back(static_cast<float>(std::sin(0.05 * i) + 0.3 * std::sin(0.71 * i)));
    }
    // Neighbours this far apart leave the curve between them out of a float's reach.
    auto& extreme = recordings["extreme"] = tone;
    for (std::size_t i = 1000; i < 1100; ++i) {
        extreme.frames[i] =
            i % 2 == 0 ? std::numeric_limits<float>::max() : std::numeric_limits<float>::lowest();
    }
    const std::string envelope = " pitch_keycenter=57 ampeg_attack=0.002 ampeg_hold=0.01"
                                 " ampeg_decay=0.03 ampeg_sustain=40 ampeg_release=0.02";
    const std::string text =
        GENERATE("<region> sample=tone loop_mode=loop_continuous"
                 " loop_start=700 loop_end=1903",
                 "<region> sample=tone loop_mode=loop_continuous loop_end=9",
                 "<region> sample=tone loop_mode=loop_sustain loop_start=2000",
                 "<region> sample=tone offset=3000",
                 "<region> sample=tone loop_mode=one_shot end=4001", "<region> sample=extreme");
    CAPTURE(text);
    auto program = parseSfz(text + envelope, [](std::string_view) {
        return std::expected<std::string, std::string>(std::unexpected(std::string()));
    });
    REQUIRE(program.has_value());
    const auto play = [&](bool percussion, std::size_t block) {
        program->percussion = percussion;
        const auto bank = SfzBank::fromSamples(*program, recordings, "test");
        REQUIRE(bank.has_value());
        const auto sound = (*bank)->sound(percussion ? kDrums : kGuitar, kRate);
        std::vector<float> left(12000, 0.0f);
        std::vector<float> right(left.size(), 0.0f);
        std::size_t at = 0;
        const auto renderTo = [&](std::size_t end) {
            for (std::size_t frames = 0; at < end; at += frames) {
                frames = std::min(block, end - at);
                sound->renderStereo(std::span(left).subspan(at, frames),
                                    std::span(right).subspan(at, frames));
            }
        };
        sound->noteOn({57, 100});
        renderTo(301);
        // A frame apart, so that a stage of one of them ends on each frame of four.
        for (const int key : {62, 64, 66, 68}) {
            sound->noteOn({key, 40});
            renderTo(at + 1);
        }
        renderTo(2005);
        sound->glide(57, 130.0, 0.007);
        renderTo(4803);
        sound->noteOff(57);
        renderTo(left.size());
        left.insert(left.end(), right.begin(), right.end());
        return left;
    };
    for (const bool percussion : {false, true}) {
        const auto oneByOne = play(percussion, 1);
        CHECK(rms(oneByOne) > 0.01);
        CHECK(play(percussion, 512) == oneByOne);
        CHECK(play(percussion, 12000) == oneByOne);
    }
}

TEST_CASE("SFZ sampler: notes beyond its voices take the oldest", "[audio][sfz]") {
    const auto bank = bankOf("<region> sample=*sine\n");
    const auto sound = bank->sound(kGuitar, kRate);
    for (int i = 0; i < 200; ++i) {
        sound->noteOn({30 + (i % 60), 100});
    }
    CHECK(sound->activeVoices() <= 64);
    CHECK(sound->activeVoices() > 0);
}

// `bank` for its tracks over `base`, or over the built-in synthesizer.
std::shared_ptr<const ghostnote::audio::SoundBank>
over(std::shared_ptr<const SfzBank> bank, ghostnote::audio::SfzTracks tracks,
     std::shared_ptr<const ghostnote::audio::SoundBank> base = nullptr) {
    const ghostnote::audio::SfzLayer layer{.bank = std::move(bank), .tracks = tracks};
    return ghostnote::audio::stackSoundBanks(std::move(base), std::span(&layer, 1));
}

TEST_CASE("SFZ sampler: WAV samples play at their key's pitch, whatever their rate",
          "[audio][sfz]") {
    const TempFolder folder("ghostnote-sfz-wav-test");
    std::filesystem::create_directories(folder.path / "samples");
    writeSine(folder.path / "samples" / "a3.wav", 220.0, 0.3, 44100);
    writeText(folder.path / "guitar.sfz",
              "<control> default_path=samples/\n"
              "<region> sample=a3.wav pitch_keycenter=57 lokey=50 hikey=70\n"
              "<region> sample=a3.wav pitch_keycenter=57 key=40 loop_mode=loop_continuous\n"
              "<region> sample=missing.wav key=30\n");
    const auto bank = SfzBank::open(folder.path / "guitar.sfz");
    REQUIRE(bank.has_value());
    CHECK((*bank)->name() == "guitar");
    CHECK((*bank)->program().regions.size() == 2);
    CHECK((*bank)->missingSamples() == std::vector<std::string>{"samples/missing.wav"});
    CHECK((*bank)->sampleCount() == 1);
    CHECK((*bank)->sampleBytes() == static_cast<std::size_t>(0.3 * 44100) * sizeof(std::int16_t));

    const auto sound = (*bank)->sound(kGuitar, kRate);
    sound->noteOn({57, 100});
    CHECK_THAT(pitchOf(render(*sound, 0.2), kRate), WithinRel(220.0, 0.003));
    sound->reset();
    sound->noteOn({69, 100});
    CHECK_THAT(pitchOf(render(*sound, 0.2), kRate), WithinRel(440.0, 0.003));

    // Without a loop the note ends with its sample; with one it goes on.
    sound->reset();
    sound->noteOn({57, 100});
    (void)render(*sound, 0.4);
    CHECK(sound->activeVoices() == 0);
    sound->noteOn({40, 100});
    (void)render(*sound, 0.6);
    CHECK(sound->activeVoices() == 1);
}

TEST_CASE("SFZ sampler: a stereo sample keeps its sides, averaged for one", "[audio][sfz]") {
    const TempFolder folder("ghostnote-sfz-stereo-test");
    constexpr std::uint32_t rate = 44100;
    writeSine(folder.path / "mono.wav", 220.0, 0.3, rate);
    // The same sine on the left, silence on the right.
    std::vector<float> stereo(static_cast<std::size_t>(0.3 * rate) * 2, 0.0f);
    for (std::size_t i = 0; i < stereo.size() / 2; ++i) {
        stereo[i * 2] = static_cast<float>(
            0.5 * std::sin(2.0 * std::numbers::pi * 220.0 * static_cast<double>(i) / rate));
    }
    writeWav(folder.path / "stereo.wav", stereo,
             {.sampleRate = rate, .channels = 2, .encoding = WavEncoding::Pcm24});
    // Two channels that hold the same are one.
    std::vector<float> twice = stereo;
    for (std::size_t i = 0; i < twice.size(); i += 2) {
        twice[i + 1] = twice[i];
    }
    REQUIRE(ghostnote::audio::writeWavPcm16(folder.path / "twice.wav", twice,
                                            {.sampleRate = rate, .channels = 2}));
    const std::size_t side = static_cast<std::size_t>(0.3 * rate) * sizeof(std::int16_t);
    const std::string text = "<region> sample=mono.wav pitch_keycenter=57 key=57\n"
                             "<region> sample=twice.wav pitch_keycenter=58 key=58\n";
    writeText(folder.path / "mono.sfz", text);
    const auto one = SfzBank::open(folder.path / "mono.sfz");
    REQUIRE(one.has_value());
    CHECK((*one)->sampleBytes() == 2 * side);
    CHECK_FALSE((*one)->sound(kGuitar, kRate)->stereo());

    writeText(folder.path / "guitar.sfz",
              text + "<region> sample=stereo.wav pitch_keycenter=59 key=59\n");
    const auto bank = SfzBank::open(folder.path / "guitar.sfz");
    REQUIRE(bank.has_value());
    CHECK((*bank)->sampleCount() == 3);
    // The sine of 24 bits is held in floats, the silence beside it in 16 bits.
    CHECK((*bank)->sampleBytes() == 5 * side);

    const auto sound = (*bank)->sound(kGuitar, kRate);
    REQUIRE(sound->stereo());
    // The two sides of a note, and the note as one.
    struct Heard {
        std::vector<float> left;
        std::vector<float> right;
        std::vector<float> whole;
    };
    const auto played = [&](int key, Touch touch) {
        const auto frames = static_cast<std::size_t>(0.2 * kRate);
        Heard heard{.left = std::vector<float>(frames, 0.0f),
                    .right = std::vector<float>(frames, 0.0f),
                    .whole = {}};
        sound->reset();
        sound->noteOn({key, 100, touch});
        sound->renderStereo(heard.left, heard.right);
        sound->reset();
        sound->noteOn({key, 100, touch});
        heard.whole = render(*sound, 0.2);
        return heard;
    };
    const Heard mono = played(57, Touch::Normal);
    CHECK(mono.left == mono.right);
    CHECK_THAT(rms(mono.left) / rms(mono.whole), WithinRel(0.5, 1e-6));
    for (const Touch touch : {Touch::Normal, Touch::PalmMute}) {
        const Heard wide = played(59, touch);
        CHECK(rms(wide.right) == 0.0);
        // The two add up to the one, as a mono sound's do.
        CHECK_THAT(rms(wide.left) / rms(wide.whole), WithinRel(1.0, 1e-5));
    }
    CHECK_THAT(rms(played(59, Touch::Normal).whole) / rms(mono.whole), WithinRel(0.5, 0.01));

    // Without room for both sides, all its samples are averaged.
    auto program = ghostnote::audio::readSfz(folder.path / "guitar.sfz");
    REQUIRE(program.has_value());
    ghostnote::audio::detail::SfzBankBudget tight;
    tight.maxBytes = 4 * side;
    const auto averaged =
        ghostnote::audio::detail::loadSfzBankBounded(*program, folder.path, "tight", tight);
    REQUIRE(averaged.has_value());
    CHECK((*averaged)->sampleBytes() == 4 * side);
    CHECK_FALSE((*averaged)->sound(kGuitar, kRate)->stereo());
}

TEST_CASE("SFZ sampler: an instrument with no sample read is an error", "[audio][sfz]") {
    const TempFolder folder("ghostnote-sfz-missing-test");
    writeText(folder.path / "empty.sfz", "<region> sample=nothing.wav\n");
    const auto bank = SfzBank::open(folder.path / "empty.sfz");
    REQUIRE_FALSE(bank.has_value());
    CHECK(bank.error().find("nothing.wav") != std::string::npos);
    CHECK_FALSE(SfzBank::open(folder.path / "absent.sfz").has_value());
}

TEST_CASE("SFZ sampler: controllers at their set values move a region", "[audio][sfz]") {
    const auto level = [](std::string_view text) {
        const auto bank = bankOf(text);
        const auto sound = bank->sound(kGuitar, kRate);
        sound->noteOn({60, 127});
        const double value = rms(render(*sound, 0.1));
        CHECK(sound->activeVoices() == (value > 0.0 ? 1U : 0U));
        return value;
    };
    // A unison layer: silent, and no voice taken, until its switch is up.
    CHECK(level("<region> sample=*sine amplitude_oncc100=100\n") == 0.0);
    const double full =
        level("<control> set_cc100=127\n<region> sample=*sine amplitude_oncc100=100\n");
    CHECK_THAT(full, WithinRel(std::sqrt(0.5), 0.01));
    CHECK_THAT(level("<control> set_cc27=64\n<region> sample=*sine amplitude_cc27=100\n") / full,
               WithinRel(64.0 / 127.0, 0.001));
    CHECK_THAT(level("<control> set_cc7=127\n<region> sample=*sine volume_oncc7=-6.0206\n") / full,
               WithinRel(0.5, 0.001));

    const auto bank = bankOf("<control> set_cc1=127\n<region> sample=*sine pitch_keycenter=60 "
                             "tune_oncc1=1200\n");
    const auto sound = bank->sound(kGuitar, kRate);
    sound->noteOn({60, 100});
    CHECK_THAT(pitchOf(render(*sound, 0.2), kRate), WithinRel(keyFrequency(72), 0.003));
}

TEST_CASE("SFZ sampler: an instrument for guitars or basses leaves the other tracks",
          "[audio][sfz]") {
    using ghostnote::audio::SfzTracks;
    const Instrument bass{.name = "Bass", .kind = InstrumentKind::Fretted, .midiProgram = 33};
    const Instrument piano{.name = "Piano", .kind = InstrumentKind::Keyboard, .midiProgram = 0};
    const auto builtin = ghostnote::audio::builtinBank();
    const auto pitched = bankOf("<region> sample=*sine\n");
    const auto all = over(pitched, SfzTracks::Pitched);
    CHECK(all->choose(kGuitar).title() == "test");
    CHECK(all->choose(piano).title() == "test");
    CHECK(all->choose(kDrums).title() == builtin->choose(kDrums).title());

    const auto guitars = over(pitched, SfzTracks::Guitars);
    CHECK(guitars->choose(kGuitar).title() == "test");
    CHECK(guitars->choose(bass).title() == builtin->choose(bass).title());
    CHECK(guitars->choose(piano).title() == builtin->choose(piano).title());
    CHECK(guitars->choose(kGuitar).sources == pitched->choose(kGuitar).sources); // shared

    // A bass instrument under the guitar one: each plays its own tracks.
    const auto both = over(pitched, SfzTracks::Guitars, over(pitched, SfzTracks::Basses));
    CHECK(both->choose(kGuitar).title() == "test");
    CHECK(both->choose(bass).title() == "test");
    CHECK(both->choose(piano).title() == builtin->choose(piano).title());
    CHECK(both->choose(kDrums).title() == builtin->choose(kDrums).title());

    CHECK(ghostnote::audio::sfzTracksName(SfzTracks::Basses) == "basses");
    CHECK(ghostnote::audio::sfzTracksFromName("guitars") == SfzTracks::Guitars);
    CHECK_FALSE(ghostnote::audio::sfzTracksFromName("woodwinds").has_value());
}

namespace {

// The level of the last 0.1 s of 0.6 s of a note: near 0 once a touch the
// sampler imitates has damped it.
double tailOf(TrackSound& sound, int key, Touch touch) {
    sound.reset();
    sound.noteOn({key, 100, touch});
    const auto out = render(sound, 0.6);
    sound.noteOff(key);
    return rms(std::span(out).last(4800));
}

} // namespace

TEST_CASE("SFZ sampler: a palm mute plays the library's palm-mute keyswitch, for that note only",
          "[audio][sfz]") {
    const auto bank = bankOf("<global> sw_lokey=24 sw_hikey=26 sw_default=24 lokey=40 hikey=80\n"
                             "<group> sw_last=24 sw_label=Sustain\n"
                             "<region> sample=*silence\n"
                             "<group> sw_last=25 sw_label=Palm Mute\n"
                             "<region> sample=*sine\n");
    const auto& techniques = bank->techniques();
    CHECK(techniques.of(ghostnote::core::Technique::PalmMute).keyswitch == 25);
    CHECK(techniques.of(ghostnote::core::Technique::PalmMute).cc == -1);
    CHECK(techniques.of(ghostnote::core::Technique::PalmMute).label == "Palm Mute");
    CHECK_FALSE(techniques.of(ghostnote::core::Technique::Dead).found());
    CHECK_FALSE(techniques.of(ghostnote::core::Technique::Harmonic).found());

    const auto reference = bankOf("<region> sample=*sine\n")->sound(kGuitar, kRate);
    const double open = tailOf(*reference, 52, Touch::Normal);
    const auto sound = bank->sound(kGuitar, kRate);
    // The library's samples play the palm mute: Ghostnote does not damp it too.
    CHECK(tailOf(*sound, 52, Touch::PalmMute) > 0.5 * open);
    // The track stays on its keyswitch: the next plain note sustains.
    CHECK(tailOf(*sound, 52, Touch::Normal) == 0.0);
}

TEST_CASE("SFZ sampler: a palm mute turns up the library's muting controller", "[audio][sfz]") {
    const auto bank = bankOf("<control> label_cc70=Muting\n"
                             "<region> sample=*silence hicc70=63\n"
                             "<region> sample=*sine locc70=64\n");
    CHECK(bank->techniques().of(ghostnote::core::Technique::PalmMute).cc == 70);
    CHECK(bank->techniques().of(ghostnote::core::Technique::PalmMute).keyswitch == -1);
    CHECK(bank->techniques().of(ghostnote::core::Technique::PalmMute).label == "Muting");
    const auto sound = bank->sound(kGuitar, kRate);
    CHECK(tailOf(*sound, 52, Touch::Normal) == 0.0);
    CHECK(tailOf(*sound, 52, Touch::PalmMute) > 0.1);
    CHECK(tailOf(*sound, 52, Touch::Normal) == 0.0); // the controller went back

    // A name on a controller no region listens to is not a technique.
    const auto unused = bankOf("<control> label_cc70=Muting\n<region> sample=*sine\n");
    CHECK_FALSE(unused->techniques().of(ghostnote::core::Technique::PalmMute).found());
    const auto damped = unused->sound(kGuitar, kRate);
    CHECK(tailOf(*damped, 52, Touch::PalmMute) < 0.1 * tailOf(*damped, 52, Touch::Normal));
}

TEST_CASE("SFZ sampler: dead notes and harmonics take the keyswitches named for them",
          "[audio][sfz]") {
    const auto bank = bankOf("<global> sw_lokey=24 sw_hikey=27 sw_default=24 lokey=40 hikey=80\n"
                             "<group> sw_last=24 sw_label=Open\n"
                             "<region> sample=*silence\n"
                             "<group> sw_last=26 sw_label=Dead notes\n"
                             "<region> sample=*sine\n"
                             "<group> sw_last=27 sw_label=Harmonics\n"
                             "<region> sample=*sine amplitude=50\n");
    const auto& techniques = bank->techniques();
    CHECK_FALSE(techniques.of(ghostnote::core::Technique::PalmMute).found());
    CHECK(techniques.of(ghostnote::core::Technique::Dead).keyswitch == 26);
    CHECK(techniques.of(ghostnote::core::Technique::Dead).label == "Dead notes");
    CHECK(techniques.of(ghostnote::core::Technique::Harmonic).keyswitch == 27);
    const auto sound = bank->sound(kGuitar, kRate);
    const double dead = tailOf(*sound, 52, Touch::Dead);
    const double harmonic = tailOf(*sound, 52, Touch::Harmonic);
    CHECK(dead > 0.1);
    CHECK(harmonic > 0.1);
    CHECK(harmonic < 0.6 * dead); // the harmonics' own region, at half amplitude
    CHECK(tailOf(*sound, 52, Touch::Normal) == 0.0);
}

TEST_CASE("SFZ sampler: a technique with no region for the key is imitated instead",
          "[audio][sfz]") {
    const auto bank = bankOf("<global> sw_lokey=24 sw_hikey=25 sw_default=24\n"
                             "<group> sw_last=24 sw_label=Sustain\n"
                             "<region> sample=*sine lokey=40 hikey=80\n"
                             "<group> sw_last=25 sw_label=Palm Mute\n"
                             "<region> sample=*sine lokey=40 hikey=50\n");
    const auto sound = bank->sound(kGuitar, kRate);
    const double open = tailOf(*sound, 60, Touch::Normal);
    CHECK(tailOf(*sound, 45, Touch::PalmMute) > 0.5 * open); // the library's palm mute
    CHECK(tailOf(*sound, 60, Touch::PalmMute) < 0.1 * open); // none up there: damped
}

TEST_CASE("SFZ sampler: taps, slaps and pops play the library's keyswitches, or plain without one",
          "[audio][sfz]") {
    const auto bank = bankOf("<global> sw_lokey=24 sw_hikey=27 sw_default=24\n"
                             "<group> sw_last=24 sw_label=Sustain\n"
                             "<region> sample=*sine lokey=28 hikey=80\n"
                             "<group> sw_last=25 sw_label=Slap\n"
                             "<region> sample=*sine lokey=28 hikey=50 transpose=12\n"
                             "<group> sw_last=26 sw_label=Pop\n"
                             "<region> sample=*sine lokey=28 hikey=80 transpose=24\n");
    const auto sound = bank->sound(kGuitar, kRate);
    const auto pitch = [&](int key, Attack attack) {
        sound->reset();
        sound->noteOn({key, 100, Touch::Normal, 0, attack});
        const double hertz = pitchOf(render(*sound, 0.2), kRate);
        sound->noteOff(key);
        return hertz;
    };
    CHECK_THAT(pitch(45, Attack::Slap), WithinRel(keyFrequency(45 + 12), 0.003));
    CHECK_THAT(pitch(45, Attack::Pop), WithinRel(keyFrequency(45 + 24), 0.003));
    CHECK_THAT(pitch(45, Attack::Auto), WithinRel(keyFrequency(45), 0.003)); // that note alone
    // No keyswitch for taps, and no slap recorded up there: never silent.
    CHECK_THAT(pitch(45, Attack::Tap), WithinRel(keyFrequency(45), 0.003));
    CHECK_THAT(pitch(60, Attack::Slap), WithinRel(keyFrequency(60), 0.003));
}

TEST_CASE("SFZ sampler: a hammer-on plays the library's legato regions", "[audio][sfz]") {
    // The legato samples sound an octave above the key, so they are told
    // apart from the plain note gliding.
    const auto bank = bankOf("<region> sample=*sine trigger=first\n"
                             "<region> sample=*sine trigger=legato transpose=12\n");
    const auto sound = bank->sound(kGuitar, kRate);
    sound->noteOn({57, 100});
    CHECK_THAT(pitchOf(render(*sound, 0.2), kRate), WithinRel(keyFrequency(57), 0.003));
    sound->legato({57, 90}, 200.0);
    (void)render(*sound, 0.05); // the picked note fades out at once
    CHECK(sound->activeVoices() == 1);
    CHECK_THAT(pitchOf(render(*sound, 0.2), kRate), WithinRel(keyFrequency(59 + 12), 0.003));

    // The joined note still answers to the key that was picked: a bend moves
    // it, the key's release ends it.
    sound->glide(57, 400.0, 0.0);
    CHECK_THAT(pitchOf(render(*sound, 0.2), kRate), WithinRel(keyFrequency(61 + 12), 0.003));
    sound->noteOff(57);
    (void)render(*sound, 0.1);
    CHECK(sound->activeVoices() == 0);
}

TEST_CASE("SFZ sampler: with no legato samples a joined note is a glide", "[audio][sfz]") {
    const auto bank = bankOf("<region> sample=*sine\n");
    const auto sound = bank->sound(kGuitar, kRate);
    sound->noteOn({57, 100});
    (void)render(*sound, 0.1);
    sound->legato({57, 90}, -200.0);
    CHECK(sound->activeVoices() == 1);
    CHECK_THAT(pitchOf(render(*sound, 0.2), kRate), WithinRel(keyFrequency(55), 0.003));
}

TEST_CASE("SFZ sampler: a hammer-on plays the keyswitch named for legato, for that note only",
          "[audio][sfz]") {
    const auto bank = bankOf("<global> sw_lokey=24 sw_hikey=25 sw_default=24\n"
                             "<group> sw_last=24 sw_label=Sustain\n"
                             "<region> sample=*sine\n"
                             "<group> sw_last=25 sw_label=Hammer-ons\n"
                             "<region> sample=*sine transpose=12\n");
    const auto& techniques = bank->techniques();
    CHECK(techniques.legato.keyswitch == 25);
    CHECK(techniques.legato.label == "Hammer-ons");
    const auto sound = bank->sound(kGuitar, kRate);
    sound->noteOn({57, 100});
    (void)render(*sound, 0.1);
    sound->legato({57, 90}, 200.0);
    (void)render(*sound, 0.05);
    CHECK_THAT(pitchOf(render(*sound, 0.2), kRate), WithinRel(keyFrequency(59 + 12), 0.003));
    // The track stays on its keyswitch: the next picked note sustains.
    sound->noteOff(57);
    (void)render(*sound, 0.1);
    sound->noteOn({64, 100});
    CHECK_THAT(pitchOf(render(*sound, 0.2), kRate), WithinRel(keyFrequency(64), 0.003));
}

TEST_CASE("SFZ sampler: a picked note on a fretted track is never legato", "[audio][sfz]") {
    // A chord holds its other notes, but every string is picked.
    const auto bank = bankOf("<region> sample=*silence trigger=first\n"
                             "<region> sample=*sine trigger=legato\n");
    const auto guitar = bank->sound(kGuitar, kRate);
    guitar->noteOn({52, 100});
    guitar->noteOn({64, 100});
    CHECK(rms(render(*guitar, 0.1)) == 0.0);

    // On a keyboard, a key going down while another is held is legato.
    const Instrument lead{.name = "Lead", .kind = InstrumentKind::Pitched, .midiProgram = 80};
    const auto keyboard = bank->sound(lead, kRate);
    keyboard->noteOn({52, 100});
    keyboard->noteOn({64, 100});
    CHECK(rms(render(*keyboard, 0.1)) > 0.1);
}

TEST_CASE("SFZ sampler: overdriven and distortion guitars play through a drive",
          "[audio][sfz][drive]") {
    using ghostnote::audio::DriveKind;
    const Instrument overdriven{.name = "Lead", .kind = InstrumentKind::Fretted, .midiProgram = 29};
    const Instrument distortion{
        .name = "Rhythm", .kind = InstrumentKind::Fretted, .midiProgram = 30};
    const auto bank = bankOf("<region> sample=*sine ampeg_release=0.01\n");
    CHECK_FALSE(bank->choose(kGuitar).drive.has_value());
    CHECK(bank->choose(overdriven).drive == DriveKind::Overdrive);
    CHECK(bank->choose(distortion).drive == DriveKind::Distortion);
    CHECK(bank->choose(kGuitar).title() == "test");
    CHECK(bank->choose(overdriven).title() == "test + overdrive");
    CHECK(bank->choose(distortion).title() == "test + distortion");

    const auto play = [&](const SfzBank& from, const Instrument& instrument, std::size_t block) {
        const auto sound = from.sound(instrument, kRate);
        std::vector<float> out(9600, 0.0f);
        sound->noteOn({45, 100});
        for (std::size_t at = 0; at < out.size(); at += block) {
            if (at >= 4800 && at < 4800 + block) {
                sound->noteOff(45);
            }
            sound->render(std::span(out).subspan(at, std::min(block, out.size() - at)));
        }
        CHECK(sound->activeVoices() == 0);
        return out;
    };
    const std::vector<float> clean = play(*bank, kGuitar, 4800);
    const std::vector<float> driven = play(*bank, distortion, 4800);
    // The sine comes out with its odd harmonics, louder than it went in.
    const std::span<const float> held = std::span<const float>(driven).subspan(1200, 3600);
    const std::span<const float> heldClean = std::span<const float>(clean).subspan(1200, 3600);
    CHECK(rms(held) > 0.1);
    CHECK(rms(held) > 0.5 * rms(heldClean));
    CHECK(std::ranges::max(driven) <= 1.0f);
    CHECK(play(*bank, distortion, 100) == driven); // whatever the split
    CHECK(play(*bank, overdriven, 4800) != driven);

    // A library named for its drive plays the tracks as they are.
    auto program = parseSfz("<region> sample=*sine ampeg_release=0.01\n",
                            [](std::string_view) -> std::expected<std::string, std::string> {
                                return std::unexpected(std::string("no includes here"));
                            });
    REQUIRE(program.has_value());
    const auto crunch = SfzBank::load(*std::move(program), {}, "Crunch Guitar");
    REQUIRE(crunch.has_value());
    CHECK_FALSE((*crunch)->choose(distortion).drive.has_value());
    CHECK((*crunch)->choose(distortion).title() == "Crunch Guitar");
    CHECK(play(**crunch, distortion, 4800) == clean);
}

TEST_CASE("SFZ sampler: samples resolve inside the bank folder and its parent, never outside",
          "[audio][sfz]") {
    const TempFolder root("ghostnote-sfz-sample-containment");
    const auto pack = root.path / "pack";
    const auto bankDir = pack / "instrument";
    std::filesystem::create_directories(pack / "Samples");
    std::filesystem::create_directories(bankDir / "sub");

    writeSine(root.path / "secret.wav", 330.0, 0.2, 44100);
    writeSine(pack / "Samples" / "parent.wav", 440.0, 0.2, 44100);
    writeSine(bankDir / "local.wav", 220.0, 0.2, 44100);

    // Parent folder (`../Samples/parent.wav`) and default_path to parent work.
    writeText(bankDir / "parent_ok.sfz", "<control> default_path=../Samples/\n"
                                         "<region> sample=parent.wav pitch_keycenter=69 key=69\n");
    const auto parentOk = SfzBank::open(bankDir / "parent_ok.sfz");
    REQUIRE(parentOk.has_value());
    CHECK((*parentOk)->sampleCount() == 1);
    const auto parentSound = (*parentOk)->sound(kGuitar, kRate);
    parentSound->noteOn({69, 100});
    CHECK_THAT(pitchOf(render(*parentSound, 0.2), kRate), WithinRel(440.0, 0.003));

    writeText(bankDir / "backslash_parent_ok.sfz",
              "<region> sample=..\\Samples\\parent.wav pitch_keycenter=69 key=69\n");
    const auto backslashOk = SfzBank::open(bankDir / "backslash_parent_ok.sfz");
    REQUIRE(backslashOk.has_value());
    CHECK((*backslashOk)->sampleCount() == 1);

    // Escaping above the bank's parent must be refused even when the target exists.
    writeText(bankDir / "escape_only.sfz", "<region> sample=../../secret.wav key=60\n");
    CHECK_FALSE(SfzBank::open(bankDir / "escape_only.sfz").has_value());

    writeText(bankDir / "escape_default_path.sfz", "<control> default_path=../../\n"
                                                   "<region> sample=secret.wav key=60\n");
    CHECK_FALSE(SfzBank::open(bankDir / "escape_default_path.sfz").has_value());

    writeText(bankDir / "escape_nested.sfz", "<region> sample=sub/../../../secret.wav key=60\n"
                                             "<region> sample=local.wav key=57\n");
    const auto partial = SfzBank::open(bankDir / "escape_nested.sfz");
    REQUIRE(partial.has_value());
    CHECK((*partial)->sampleCount() == 1);
    CHECK((*partial)->missingSamples() == std::vector<std::string>{"sub/../../../secret.wav"});
}

TEST_CASE("SFZ sampler: refuses absolute, drive, UNC, NUL, directory, symlink-outside and "
          "oversized samples",
          "[audio][sfz]") {
    const TempFolder root("ghostnote-sfz-sample-guards");
    const auto bankDir = root.path / "pack" / "instrument";
    std::filesystem::create_directories(root.path / "pack" / "Samples");
    std::filesystem::create_directories(bankDir / "samples");

    const auto secretWav = root.path / "secret.wav";
    const auto parentWav = root.path / "pack" / "Samples" / "parent.wav";
    const auto localWav = bankDir / "samples" / "local.wav";
    writeSine(secretWav, 330.0, 0.2, 44100);
    writeSine(parentWav, 440.0, 0.2, 44100);
    writeSine(localWav, 220.0, 0.2, 44100);

    const std::vector<std::string> badSfzs{
        "<region> sample=/etc/passwd\n",
        "<region> sample=" + secretWav.generic_string() + "\n",
        "<control> default_path=/abs/\n<region> sample=secret.wav\n",
        "<control> default_path=samples/\n<region> sample=" + secretWav.generic_string() + "\n",
        R"(<region> sample=C:\Windows\System32\evil.wav)"
        "\n",
        "<region> sample=C:/Windows/System32/evil.wav\n",
        "<region> sample=C:evil.wav\n",
        R"(<control> default_path=C:\outside\)"
        "\n<region> sample=secret.wav\n",
        R"(<region> sample=\\host\share\evil.wav)"
        "\n",
        "<region> sample=//host/share/evil.wav\n",
        R"(<control> default_path=\\host\share\)"
        "\n<region> sample=evil.wav\n",
        "<region> sample=samples\n",
    };
    for (std::size_t i = 0; i < badSfzs.size(); ++i) {
        const auto sfzPath = bankDir / ("bad-" + std::to_string(i) + ".sfz");
        writeText(sfzPath, badSfzs[i]);
        INFO("sfz=" << badSfzs[i]);
        CHECK_FALSE(SfzBank::open(sfzPath).has_value());
    }

    // Embedded NUL byte inside a sample path passed to SfzBank::load must be refused.
    SfzProgram nulProgram;
    std::string nulSample = "samples/local.wav";
    nulSample.push_back('\0');
    nulSample += "evil";
    ghostnote::audio::SfzRegion nulRegion;
    nulRegion.sample = std::move(nulSample);
    nulProgram.regions.push_back(std::move(nulRegion));
    CHECK_FALSE(SfzBank::load(std::move(nulProgram), bankDir, "nul-test").has_value());

    // Symlink pointing outside the bank's parent (file symlink and directory symlink).
    std::error_code linkError;
    std::filesystem::create_symlink(secretWav, bankDir / "link_outside.wav", linkError);
#if !defined(_WIN32)
    REQUIRE_FALSE(linkError);
#endif
    if (!linkError) {
        writeText(bankDir / "use_link_out.sfz", "<region> sample=link_outside.wav\n");
        CHECK_FALSE(SfzBank::open(bankDir / "use_link_out.sfz").has_value());

        std::error_code dirLinkError;
        std::filesystem::create_directory_symlink(root.path, bankDir / "dir_outside", dirLinkError);
        if (!dirLinkError) {
            writeText(bankDir / "use_dir_out.sfz", "<region> sample=dir_outside/secret.wav\n");
            CHECK_FALSE(SfzBank::open(bankDir / "use_dir_out.sfz").has_value());
        }

        std::error_code parentLinkError;
        std::filesystem::create_symlink(parentWav, bankDir / "link_parent.wav", parentLinkError);
        if (!parentLinkError) {
            writeText(bankDir / "use_link_parent.sfz", "<region> sample=link_parent.wav\n");
            const auto ok = SfzBank::open(bankDir / "use_link_parent.sfz");
            REQUIRE(ok.has_value());
            CHECK((*ok)->sampleCount() == 1);
        }
    }

    // Oversized sample file (> 128 MiB) must be refused without decoding into memory.
    constexpr std::uintmax_t kOversizedSample = (std::uintmax_t{128} << 20U) + 1U;
    const auto hugeWav = bankDir / "huge.wav";
    writeSine(hugeWav, 220.0, 0.05, 44100);
    std::filesystem::resize_file(hugeWav, kOversizedSample);
    writeText(bankDir / "use_huge.sfz", "<region> sample=huge.wav\n");
    CHECK_FALSE(SfzBank::open(bankDir / "use_huge.sfz").has_value());
}

#if !defined(_WIN32)
TEST_CASE("SFZ sampler: a FIFO sample inside the bank folder is refused without blocking",
          "[audio][sfz]") {
    const TempFolder root("ghostnote-sfz-sample-fifo");
    const auto fifo = root.path / "pipe.wav";
    REQUIRE(::mkfifo(fifo.c_str(), 0600) == 0);
    writeText(root.path / "pipe.sfz", "<region> sample=pipe.wav\n");

    const auto started = std::chrono::steady_clock::now();
    CHECK_FALSE(SfzBank::open(root.path / "pipe.sfz").has_value());
    CHECK_FALSE(ghostnote::audio::readAudioFile(fifo).has_value());
    CHECK_FALSE(ghostnote::audio::readWav(fifo).has_value());
    CHECK_FALSE(ghostnote::audio::readFlac(fifo).has_value());
    CHECK(std::chrono::steady_clock::now() - started < std::chrono::seconds(2));
}
#endif

TEST_CASE("SFZ sampler: extreme pitch, loop settings and non-finite opcodes render in bounded "
          "time with finite audio",
          "[audio][sfz]") {
    const TempFolder folder("ghostnote-sfz-extreme-render");
    writeSine(folder.path / "tone.wav", 440.0, 0.05, 48000);

    // Parsed SFZ with extreme numeric opcodes and tight loop.
    writeText(folder.path / "extreme.sfz",
              "<region> sample=tone.wav transpose=100000 tune=999999 pitch_keytrack=999999 "
              "pitch_keycenter=0 loop_mode=loop_continuous loop_start=0 loop_end=10 offset=500 "
              "volume=999 amplitude=999999 ampeg_release=999\n"
              "<region> sample=*sine transpose=-100000 tune=-999999 pitch_keytrack=-999999 "
              "tune=nan volume=inf ampeg_attack=nan\n");
    const auto parsedBank = SfzBank::open(folder.path / "extreme.sfz");
    REQUIRE(parsedBank.has_value());

    // Direct SfzProgram construction bypassing parseSfz, carrying NaN, Inf, huge and
    // degenerate loop fields (using default-constructed SfzRegion for GCC compatibility).
    const double qnan = std::numeric_limits<double>::quiet_NaN();
    const double pinf = std::numeric_limits<double>::infinity();
    const double ninf = -std::numeric_limits<double>::infinity();

    SfzProgram direct;
    {
        ghostnote::audio::SfzRegion r;
        r.sample = "tone.wav";
        r.keyCenter = 0;
        r.transpose = 100000;
        r.tune = 1e9;
        r.pitchKeytrack = 1e6;
        r.loopMode = ghostnote::audio::SfzLoopMode::Continuous;
        r.loopStart = 0;
        r.loopEnd = 10;
        r.offset = 500;
        r.end = 1'000'000'000;
        direct.regions.push_back(std::move(r));
    }
    {
        ghostnote::audio::SfzRegion r;
        r.sample = "tone.wav";
        r.loopMode = ghostnote::audio::SfzLoopMode::Continuous;
        r.loopStart = 20;
        r.loopEnd = 20; // degenerate zero-length loop
        r.tune = qnan;
        r.pitchKeytrack = pinf;
        r.volume = pinf;
        r.amplitude = qnan;
        r.ampVeltrack = ninf;
        r.ampKeytrack = pinf;
        r.ampegDelay = qnan;
        r.ampegAttack = pinf;
        r.ampegHold = ninf;
        r.ampegDecay = qnan;
        r.ampegSustain = pinf;
        r.ampegRelease = qnan;
        r.rtDecay = ninf;
        r.loRand = qnan;
        r.hiRand = pinf;
        r.ccModulations.push_back(
            {.target = ghostnote::audio::SfzTarget::Tune, .cc = 1, .depth = qnan});
        r.ccModulations.push_back(
            {.target = ghostnote::audio::SfzTarget::Amplitude, .cc = 2, .depth = pinf});
        direct.regions.push_back(std::move(r));
    }
    {
        ghostnote::audio::SfzRegion r;
        r.sample = "*sine";
        r.transpose = 100000;
        r.tune = 1e12;
        r.pitchKeytrack = 1e9;
        direct.regions.push_back(std::move(r));
    }

    const auto directBank = SfzBank::load(std::move(direct), folder.path, "extreme-direct");
    REQUIRE(directBank.has_value());

    const auto started = std::chrono::steady_clock::now();
    for (const auto& bank : {*parsedBank, *directBank}) {
        for (const double rate : {kRate, 0.0, -48000.0, qnan, pinf, 1e9}) {
            const auto sound = bank->sound(kGuitar, rate);
            sound->noteOn({127, 127});
            sound->glide(127, qnan, 0.1);
            sound->glide(127, pinf, qnan);
            sound->glide(127, 1e6, 0.0);
            sound->legato({127, 100}, qnan);
            sound->legato({127, 100}, 1e6);
            std::vector<float> out(512, 0.0f);
            sound->render(out);
            CHECK(std::ranges::all_of(out, [](float s) { return std::isfinite(s); }));
            sound->noteOff(127);
            std::ranges::fill(out, 0.0f);
            sound->render(out);
            CHECK(std::ranges::all_of(out, [](float s) { return std::isfinite(s); }));
        }
    }
    CHECK(std::chrono::steady_clock::now() - started < std::chrono::seconds(1));
}

TEST_CASE("SFZ sampler: deduplicates equivalent sample paths after lexically_normal and enforces "
          "bank budgets",
          "[audio][sfz]") {
    using ghostnote::audio::detail::loadSfzBankBounded;
    using ghostnote::audio::detail::SfzBankBudget;

    const TempFolder folder("ghostnote-sfz-dedup-and-budget");
    std::filesystem::create_directories(folder.path / "sub");
    writeSine(folder.path / "a.wav", 440.0, 0.1, 48000);
    writeSine(folder.path / "b.wav", 330.0, 0.1, 48000);

    const std::size_t oneSampleBytes = static_cast<std::size_t>(0.1 * 48000) * sizeof(std::int16_t);

    writeText(folder.path / "dedup.sfz", "<region> sample=a.wav key=60\n"
                                         "<region> sample=./a.wav key=61\n"
                                         "<region> sample=sub/../a.wav key=62\n"
                                         "<region> sample=sub\\..\\a.wav key=63\n");
    const auto dedupBank = SfzBank::open(folder.path / "dedup.sfz");
    REQUIRE(dedupBank.has_value());
    CHECK((*dedupBank)->program().regions.size() == 4);
    CHECK((*dedupBank)->sampleCount() == 1);
    CHECK((*dedupBank)->sampleBytes() == oneSampleBytes);

    std::error_code symlinkErr;
    std::filesystem::create_symlink(folder.path / "a.wav", folder.path / "alias_a.wav", symlinkErr);
    if (!symlinkErr) {
        writeText(folder.path / "dedup_symlink.sfz", "<region> sample=a.wav key=60\n"
                                                     "<region> sample=alias_a.wav key=61\n");
        const auto aliasBank = SfzBank::open(folder.path / "dedup_symlink.sfz");
        REQUIRE(aliasBank.has_value());
        CHECK((*aliasBank)->program().regions.size() == 2);
        CHECK((*aliasBank)->sampleCount() == 1);
        CHECK((*aliasBank)->sampleBytes() == oneSampleBytes);
    }

    // Every deduplicated region plays properly.
    const auto sound = (*dedupBank)->sound(kGuitar, kRate);
    for (const int key : {60, 61, 62, 63}) {
        sound->reset();
        sound->noteOn({key, 100});
        CHECK(rms(render(*sound, 0.05)) > 0.0);
    }

    // Bank byte budget and sample file count limit refuse oversized banks cleanly.
    auto program = parseSfz("<region> sample=a.wav key=60\n"
                            "<region> sample=./a.wav key=61\n"
                            "<region> sample=b.wav key=62\n",
                            [](std::string_view) -> std::expected<std::string, std::string> {
                                return std::unexpected(std::string("no includes"));
                            });
    REQUIRE(program.has_value());

    SfzBankBudget exactBytes;
    exactBytes.maxBytes = 2 * oneSampleBytes;
    exactBytes.maxSamples = 2;
    const auto fits = loadSfzBankBounded(*program, folder.path, "fits", exactBytes);
    REQUIRE(fits.has_value());
    CHECK((*fits)->sampleCount() == 2);
    CHECK((*fits)->sampleBytes() == 2 * oneSampleBytes);

    SfzBankBudget tooFewBytes = exactBytes;
    tooFewBytes.maxBytes = (2 * oneSampleBytes) - 1;
    CHECK_FALSE(loadSfzBankBounded(*program, folder.path, "over-bytes", tooFewBytes).has_value());

    SfzBankBudget tooManyFiles = exactBytes;
    tooManyFiles.maxSamples = 1;
    CHECK_FALSE(loadSfzBankBounded(*program, folder.path, "over-files", tooManyFiles).has_value());
}
