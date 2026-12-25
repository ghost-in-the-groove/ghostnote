// SPDX-License-Identifier: AGPL-3.0-or-later
// SFZ folders that choose their samples by stroke, and by chance (ADR-0493).
#include <ghostnote/audio/sfz.hpp>
#include <ghostnote/audio/sfz_bank.hpp>
#include <ghostnote/core/instrument.hpp>

#include "pitch_detection.hpp"
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <expected>
#include <map>
#include <memory>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {
namespace audio = ghostnote::audio;
namespace core = ghostnote::core;
using audio::Attack;
using audio::Touch;

constexpr double kRate = 48000.0;
constexpr int kKey = 69;
const core::Instrument kGuitar{.kind = core::InstrumentKind::Fretted, .midiProgram = 27};

// Each stroke's region sounds at a level of its own, so the level tells which played.
constexpr std::string_view kFourStrokes = "<region> sample=*sine amplitude=10 locc22=1 hicc22=1\n"
                                          "<region> sample=*sine amplitude=20 locc22=2 hicc22=2\n"
                                          "<region> sample=*sine amplitude=40 locc22=3 hicc22=3\n"
                                          "<region> sample=*sine amplitude=80 locc22=4 hicc22=4\n";

audio::SfzProgram parsed(std::string_view text) {
    auto program =
        audio::parseSfz(text, [](std::string_view) -> std::expected<std::string, std::string> {
            return std::unexpected(std::string("no includes here"));
        });
    REQUIRE(program);
    return *std::move(program);
}

std::unique_ptr<audio::TrackSound> soundOf(const std::string& text) {
    const auto bank = audio::SfzBank::load(parsed(text), {}, "strokes");
    REQUIRE(bank);
    return (*bank)->sound(kGuitar, kRate);
}

std::vector<float> render(audio::TrackSound& sound, std::size_t frames) {
    std::vector<float> out(frames, 0.0f);
    sound.render(out);
    return out;
}

// The level sounding now, in percent.
int level(audio::TrackSound& sound) {
    float peak = 0.0f;
    for (const float sample : render(sound, 480)) {
        peak = std::max(peak, std::abs(sample));
    }
    return static_cast<int>(std::lround(100.0f * peak));
}

// The level of one note, let go and died away after.
int struck(audio::TrackSound& sound, Attack stroke = Attack::Auto, int string = 0,
           Touch touch = Touch::Normal) {
    sound.noteOn({kKey, 127, touch, string, stroke});
    const int heard = level(sound);
    sound.noteOff(kKey);
    render(sound, 480);
    return heard;
}
} // namespace

TEST_CASE("SFZ strokes: down and up go by turns until the score writes one", "[audio][sfz]") {
    const auto sound = soundOf("<control> label_cc22=Stroke\n" + std::string(kFourStrokes));
    CHECK(struck(*sound) == 10);
    CHECK(struck(*sound) == 20);
    CHECK(struck(*sound, Attack::Up) == 20);
    CHECK(struck(*sound) == 10); // on from the one written
    CHECK(struck(*sound, Attack::Down) == 10);
    CHECK(struck(*sound) == 20);
    CHECK(struck(*sound, Attack::Finger) == 40);
    CHECK(struck(*sound, Attack::Middle) == 80);
    CHECK(struck(*sound, Attack::Tap) == 40); // tapped, slapped and popped with a finger
    sound->reset();
    CHECK(struck(*sound) == 10);
}

TEST_CASE("SFZ strokes: a library may stand on the fingers", "[audio][sfz]") {
    const auto sound =
        soundOf("<control> label_cc22=Stroke set_cc22=3\n" + std::string(kFourStrokes));
    CHECK(struck(*sound) == 40);
    CHECK(struck(*sound) == 80);
    CHECK(struck(*sound) == 40);
    CHECK(struck(*sound, Attack::Down) == 10);
}

TEST_CASE("SFZ strokes: a chord takes one turn", "[audio][sfz]") {
    const auto sound = soundOf("<control> label_cc22=Stroke\n"
                               "<region> sample=*silence key=60\n"
                               "<group> lokey=61 hikey=127\n" +
                               std::string(kFourStrokes));
    sound->noteOn({60, 127});
    CHECK(struck(*sound) == 10);
    CHECK(struck(*sound) == 20);
}

TEST_CASE("SFZ strokes: one not recorded gives way before the string does", "[audio][sfz]") {
    const auto sound =
        soundOf("<control> label_cc20=StringNumber label_cc22=Stroke\n"
                "<region> sample=*sine amplitude=10 locc20=2 hicc20=2 locc22=0 hicc22=0\n"
                "<region> sample=*sine amplitude=20 locc20=0 hicc20=0 locc22=1 hicc22=1\n"
                "<region> sample=*sine amplitude=40 locc20=0 hicc20=0 locc22=0 hicc22=0\n");
    CHECK(struck(*sound, Attack::Down, 2) == 10); // its string, on the standing stroke
    CHECK(struck(*sound, Attack::Down, 3) == 20); // no such string: its stroke on the standing one
    CHECK(struck(*sound, Attack::Up, 3) == 40);
}

TEST_CASE("SFZ strokes: a technique without the stroke still plays its own samples",
          "[audio][sfz]") {
    const auto sound =
        soundOf("<control> label_cc22=Stroke\n"
                "<global> sw_lokey=24 sw_hikey=25 sw_default=24\n"
                "<region> sample=*sine amplitude=20 sw_last=24 sw_label=Sustain\n"
                "<region> sample=*sine amplitude=50 sw_last=25 sw_label=Palm Mute hicc22=0\n");
    // An imitated mute would play the plain sample softer.
    CHECK(struck(*sound, Attack::Up, 0, Touch::PalmMute) == 50);
    CHECK(struck(*sound, Attack::Up) == 20);
}

TEST_CASE("SFZ strokes: joined notes and releases keep the stroke", "[audio][sfz]") {
    const audio::MonoRecording flat{.frames = std::vector<float>(48000, 1.0f), .rate = kRate};
    // Not a generator: one that a key coming up strikes is let go before it sounds.
    const auto bank = audio::SfzBank::fromSamples(
        parsed("<control> label_cc22=Stroke\n"
               "<global> sw_lokey=24 sw_hikey=25 sw_default=24 ampeg_release=0.001\n"
               "<region> sample=flat amplitude=10 sw_last=24 sw_label=Sustain\n"
               "<region> sample=flat amplitude=20 sw_last=25 sw_label=Legato locc22=2 hicc22=2\n"
               "<region> sample=flat amplitude=40 sw_last=25 sw_label=Legato locc22=1 hicc22=1\n"
               "<region> sample=flat amplitude=80 trigger=release locc22=2 hicc22=2\n"
               "<region> sample=flat amplitude=60 trigger=release locc22=1 hicc22=1\n"),
        {{"flat", flat}}, "releases");
    REQUIRE(bank);
    const auto sound = (*bank)->sound(kGuitar, kRate);
    sound->noteOn({kKey, 127, Touch::Normal, 0, Attack::Up});
    CHECK(level(*sound) == 10);
    sound->legato({kKey, 127}, 200.0);
    render(*sound, 480);
    CHECK(level(*sound) == 20);
    sound->noteOff(kKey);
    render(*sound, 480); // the joined note dies away
    CHECK(level(*sound) == 80);
}

TEST_CASE("SFZ directional joins follow the last fret and release it", "[audio][sfz]") {
    const audio::MonoRecording flat{.frames = std::vector<float>(48000, 1.0f), .rate = kRate};
    const auto bank = audio::SfzBank::fromSamples(
        parsed("<control> label_cc20=StringNumber label_cc22=Stroke\n"
               "<global> sw_lokey=24 sw_hikey=31 sw_default=24 ampeg_release=0.001\n"
               "<region> sample=flat amplitude=10 sw_last=24 sw_label=Sustain\n"
               "<region> sample=flat amplitude=15 sw_last=27 sw_label=Legato\n"
               "<group> locc20=2 hicc20=2 locc22=2 hicc22=2\n"
               "<region> sample=flat amplitude=20 sw_last=28 sw_label=HammerOn\n"
               "<region> sample=flat amplitude=30 sw_last=29 sw_label=PullOff\n"
               "<region> sample=flat amplitude=40 sw_last=30 sw_label=SlideUp\n"
               "<region> sample=flat amplitude=50 sw_last=31 sw_label=SlideDown\n"
               "<region> sample=flat amplitude=60 sw_last=24 key=71 trigger=release\n"),
        {{"flat", flat}}, "joins");
    REQUIRE(bank);
    const auto sound = (*bank)->sound(kGuitar, kRate);
    audio::NoteStrike note(kKey, 127, Touch::Normal, 2, Attack::Up, 0, 7);
    sound->noteOn(note);
    CHECK(level(*sound) == 10);
    const auto to = [&](int cents) {
        sound->legato(note, cents);
        render(*sound, 480);
        return level(*sound);
    };
    CHECK(to(400) == 20);
    CHECK(to(200) == 30);
    note.slideJoin = true;
    CHECK(to(500) == 40);
    CHECK(to(200) == 50);
    sound->noteOff(note);
    render(*sound, 480);
    CHECK(level(*sound) == 60);
}

TEST_CASE("SFZ optional attacks fall back when a key is missing", "[audio][sfz]") {
    const auto sound =
        soundOf("<global> sw_lokey=23 sw_hikey=34 sw_default=24\n"
                "<region> sample=*sine amplitude=10 sw_last=24 sw_label=Sustain\n"
                "<region> sample=*sine amplitude=20 sw_last=23 sw_label=Accent\n"
                "<region> sample=*sine amplitude=30 sw_last=32 sw_label=SlideIn\n"
                "<region> sample=*sine amplitude=40 sw_last=34 sw_label=Pinch key=69\n");
    audio::NoteStrike note(kKey, 127);
    sound->noteOn(note);
    CHECK(level(*sound) == 20);
    sound->reset();
    note.slideIn = true;
    sound->noteOn(note);
    CHECK(level(*sound) == 30);
    sound->reset();
    note.slideIn = false;
    note.artificial = true;
    sound->noteOn(note);
    CHECK(level(*sound) == 40);
    sound->reset();
    ++note.key;
    sound->noteOn(note);
    CHECK(level(*sound) == 10);
}

TEST_CASE("SFZ strokes: a library without the label plays as before", "[audio][sfz]") {
    const auto sound = soundOf("<region> sample=*sine amplitude=10 locc22=0 hicc22=0\n"
                               "<region> sample=*sine amplitude=20 locc22=1 hicc22=127\n");
    for (const Attack stroke : {Attack::Auto, Attack::Auto, Attack::Up, Attack::Finger}) {
        CHECK(struck(*sound, stroke) == 10);
    }
}

TEST_CASE("SFZ chance: level and pitch move within what is written", "[audio][sfz]") {
    const auto program = parsed("<region> sample=*sine amp_random=6 pitch_random=50\n");
    CHECK(program.coverage.notPlayed.empty());
    const auto sound = soundOf("<region> sample=*sine pitch_keycenter=69 amplitude=20 amp_random=6 "
                               "pitch_random=50\n");
    std::set<int> levels;
    double lowest = 1e9;
    double highest = -1e9;
    for (int i = 0; i < 24; ++i) {
        sound->noteOn({kKey, 127});
        const auto heard = render(*sound, 4800);
        sound->noteOff(kKey);
        render(*sound, 480);
        const int peak = static_cast<int>(std::lround(100.0f * *std::ranges::max_element(heard)));
        CHECK(peak >= 20);
        CHECK(peak <= 40);
        levels.insert(peak);
        const double cents = 1200.0 * std::log2(audio::test::pitchOf(heard, kRate) / 440.0);
        lowest = std::min(lowest, cents);
        highest = std::max(highest, cents);
    }
    CHECK(levels.size() > 6);
    CHECK(lowest > -52.0);
    CHECK(lowest < -20.0);
    CHECK(highest < 52.0);
    CHECK(highest > 20.0);
}

TEST_CASE("SFZ chance: a note starts within the frames written", "[audio][sfz]") {
    // Every frame holds its own number, so the first one heard is where it started.
    audio::MonoRecording ramp{.frames = std::vector<float>(1000), .rate = kRate};
    for (std::size_t i = 0; i < ramp.frames.size(); ++i) {
        ramp.frames[i] = static_cast<float>(i) / 1000.0f;
    }
    const auto bank = audio::SfzBank::fromSamples(
        parsed("<region> sample=ramp pitch_keycenter=69 offset=100 offset_random=3\n"),
        {{"ramp", ramp}}, "ramp");
    REQUIRE(bank);
    const auto sound = (*bank)->sound(kGuitar, kRate);
    std::set<long> starts;
    for (int i = 0; i < 64; ++i) {
        sound->noteOn({kKey, 127});
        starts.insert(std::lround(1000.0f * render(*sound, 1).front()));
        sound->noteOff(kKey);
        render(*sound, 480);
    }
    CHECK(starts == std::set<long>{100, 101, 102, 103});
}

TEST_CASE("SFZ chance: a track whose repeated notes do not vary plays one take", "[audio][sfz]") {
    const auto sound = soundOf("<group> amp_random=6 pitch_random=50\n"
                               "<region> sample=*sine amplitude=10 seq_length=2 seq_position=1\n"
                               "<region> sample=*sine amplitude=20 seq_length=2 seq_position=2\n"
                               "<group> lorand=0 hirand=0.5\n"
                               "<region> sample=*sine amplitude=30\n"
                               "<group> lorand=0.5 hirand=1\n"
                               "<region> sample=*sine amplitude=60\n");
    const auto takes = [&sound](bool varied) {
        std::vector<std::vector<float>> heard;
        for (int i = 0; i < 6; ++i) {
            sound->reset();
            audio::NoteStrike note{kKey, 127};
            note.varied = varied;
            sound->noteOn(note);
            heard.push_back(render(*sound, 480));
        }
        return heard;
    };
    for (const auto& take : takes(false)) {
        CHECK(take == takes(false).front());
    }
    const auto varied = takes(true);
    for (std::size_t i = 1; i < varied.size(); ++i) {
        CHECK_FALSE(varied[i] == varied[i - 1]);
    }
}
