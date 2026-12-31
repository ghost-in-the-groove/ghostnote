// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/audio/offline_renderer.hpp>
#include <ghostnote/audio/sfz_bank.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/song.hpp>

#include "playback.hpp"
#include "string_gestures.hpp"
#include "track_engine.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <expected>
#include <format>
#include <map>
#include <memory>
#include <numbers>
#include <optional>
#include <span>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace {
namespace audio = ghostnote::audio;
namespace core = ghostnote::core;

core::Song twoStrings(bool capo, int program = 0) {
    core::Song song;
    song.addTrack(
        core::Track("Guitar", {.kind = core::InstrumentKind::Fretted, .midiProgram = program},
                    {core::Staff(core::Clef::Treble8vb, core::Tuning::preset("guitar"))}));
    song.appendMeasures(1);
    auto& staff = song.track(0).staff(0);
    if (capo) {
        staff.setTuning(core::Tuning{core::Pitch::fromMidi(62), core::Pitch::fromMidi(57)}, 2);
    }
    auto& beats = staff.measure(0).voices.at(0).beats;
    beats.push_back(
        {.duration = core::Duration(core::NoteValue::Half), .notes = {staff.frettedNote(1, 0)}});
    beats.push_back(
        {.duration = core::Duration(core::NoteValue::Half), .notes = {staff.frettedNote(2, 5)}});
    return song;
}

TEST_CASE("SFZ: played and rendered events keep the tab string of identical pitches",
          "[audio][sfz]") {
    const auto song = twoStrings(false);
    const audio::Sequence sequence(song);
    const auto frames = audio::detail::eventsByTrack(sequence, 1, 48000);
    REQUIRE(frames[0].size() == 4);
    CHECK(frames[0][0].note.key == 64);
    CHECK(frames[0][0].note.key == frames[0][2].note.key);
    CHECK(frames[0][0].note.string == 1);
    CHECK(frames[0][2].note.string == 2);
}

TEST_CASE("SFZ: open E and the same E on the second string can use different takes",
          "[audio][sfz]") {
    auto program = audio::parseSfz("<control> label_cc71=StringNumber set_cc71=1\n"
                                   "<region> sample=*sine key=64 locc71=1 hicc71=1\n"
                                   "<region> sample=*silence key=64 locc71=2 hicc71=2\n",
                                   [](std::string_view) -> std::expected<std::string, std::string> {
                                       return std::unexpected(std::string("no includes"));
                                   });
    REQUIRE(program);
    const auto bank = audio::SfzBank::load(*std::move(program), {}, "two strings");
    REQUIRE(bank);
    const core::Instrument guitar{.kind = core::InstrumentKind::Fretted, .midiProgram = 27};
    const auto sound = (*bank)->sound(guitar, 48000);
    auto audible = [&](int string) {
        sound->reset();
        sound->noteOn({64, 96, audio::Touch::Normal, string});
        std::array<float, 512> frames{};
        sound->render(frames);
        return std::ranges::any_of(frames, [](float sample) { return sample != 0; });
    };
    CHECK(audible(1));
    CHECK_FALSE(audible(2));
    CHECK(audible(0));
    CHECK(audible(3));

    // Both positions still sound E4 when tuned down a whole step with capo 2.
    const auto song = twoStrings(true);
    const audio::Sequence sequence(song);
    audio::OfflineRenderer renderer(
        song, sequence, {.sampleRate = 48000, .tail = 0, .bank = *bank, .master = false});
    const auto stereo = renderer.renderRest();
    REQUIRE(stereo.size() == 192000);
    const auto attack = std::span(stereo).subspan(4800, 4800);
    const auto second = std::span(stereo).subspan(144000, 4800);
    CHECK(std::ranges::any_of(attack, [](float v) { return v != 0; }));
    CHECK(std::ranges::all_of(second, [](float v) { return v > -0.00001f && v < 0.00001f; }));

    audio::detail::HeldNotes held;
    held.follow({.note = {64, 96, audio::Touch::Normal, 2}});
    sound->reset();
    held.strike(*sound, false);
    std::array<float, 512> frames{};
    sound->render(frames);
    CHECK(std::ranges::all_of(frames, [](float sample) { return sample == 0; }));
    STATIC_REQUIRE(sizeof(audio::NoteEvent) == 32);
    STATIC_REQUIRE(sizeof(audio::detail::FrameEvent) == 32); // 24 before ADR-0513
}

TEST_CASE("SFZ: a doubled guitar plays takes of its own", "[audio][sfz]") {
    auto program = audio::parseSfz("<region> sample=*sine key=64 seq_length=2 seq_position=1\n"
                                   "<region> sample=*silence key=64 seq_length=2 seq_position=2\n",
                                   [](std::string_view) -> std::expected<std::string, std::string> {
                                       return std::unexpected(std::string("no includes"));
                                   });
    REQUIRE(program);
    const auto bank = audio::SfzBank::load(*std::move(program), {}, "two takes");
    REQUIRE(bank);
    auto song = twoStrings(false, 27);
    const auto play = [&](std::size_t track) {
        const audio::Sequence sequence(song);
        return audio::OfflineRenderer(
                   song, sequence,
                   {.sampleRate = 48000, .tail = 0, .bank = *bank, .track = track, .master = false})
            .renderRest();
    };
    const auto alone = play(0);
    // A bass between them plays another library: it is not counted.
    song.addTrack(core::Track("Bass", {.kind = core::InstrumentKind::Fretted, .midiProgram = 33},
                              {core::Staff(core::Clef::Bass8vb, core::Tuning::preset("bass"))}));
    song.addTrack(twoStrings(false, 26).track(0)); // another guitar, on the same library
    CHECK(play(2) == play(0));                     // one guitar, until either is a doubled one
    song.track(2).setDoubled(true);
    // It starts on the second take, where the first guitar gets with its second note.
    const auto sounds = [](std::span<const float> played, std::size_t half) {
        const auto note = played.subspan((half * played.size() / 2) + 8000, 4800);
        return std::ranges::any_of(note, [](float v) { return std::abs(v) > 0.001f; });
    };
    CHECK(sounds(alone, 0));
    CHECK_FALSE(sounds(alone, 1));
    const auto first = play(0); // the first plays as it did, if lower to leave them room
    CHECK(sounds(first, 0));
    CHECK_FALSE(sounds(first, 1));
    const auto other = play(2);
    CHECK_FALSE(sounds(other, 0));
    CHECK(sounds(other, 1));
    song.track(0).setDoubled(true); // both: still two
    CHECK(sounds(play(0), 0) != sounds(play(2), 0));
    song.track(2).setDoubled(false); // the other one alone
    CHECK(play(0) == other);
    CHECK(play(2) == first);

    for (const std::size_t track : {0U, 2U}) {
        song.track(track).setVariedTakes(false);
    }
    CHECK(play(2) == play(0)); // the same take always, by the track's own wish
}

TEST_CASE("SFZ: directional joins bridge the attack on just the selected string", "[audio][sfz]") {
    auto program = audio::parseSfz(
        "<control> label_cc20=StringNumber\n"
        "<global> sw_lokey=24 sw_hikey=31 sw_default=24 ampeg_release=0.001\n"
        "<group> locc20=1 hicc20=1 group=1 off_by=1 off_mode=fast\n"
        "<region> sample=flat amplitude=40 sw_last=24 sw_label=Sustain\n"
        "<region> sample=flat amplitude=20 sw_last=29 sw_label=PullOff hivel=127 lovel=65\n"
        "<region> sample=late amplitude=20 sw_last=29 sw_label=PullOff hivel=64\n"
        "<region> sample=flat amplitude=10 sw_last=28 sw_label=HammerOn\n"
        "<group> locc20=2 hicc20=2 group=2 off_by=2 off_mode=fast\n"
        "<region> sample=flat amplitude=10 sw_last=24 sw_label=Sustain\n",
        [](std::string_view) -> std::expected<std::string, std::string> {
            return std::unexpected(std::string("no includes"));
        });
    REQUIRE(program);
    for (const int rate : {32000, 48000}) {
        const audio::MonoRecording flat{.frames = std::vector<float>(48000, 1.0f), .rate = 48000};
        auto late = flat;
        std::fill_n(late.frames.begin(), 720, 0.0f);
        const auto bank =
            audio::SfzBank::fromSamples(*program, {{"flat", flat}, {"late", late}}, "two strings");
        REQUIRE(bank);
        const core::Instrument guitar{.kind = core::InstrumentKind::Fretted, .midiProgram = 27};
        const auto sound = (*bank)->sound(guitar, rate);
        const audio::NoteStrike first(69, 127, audio::Touch::Normal, 1, audio::Attack::Auto, 0, 7);
        const audio::NoteStrike second(69, 127, audio::Touch::Normal, 2, audio::Attack::Auto, 0, 8);
        auto play = [&](int ms) {
            std::vector<float> out(static_cast<std::size_t>(ms * rate / 1000));
            sound->render(out);
            return out.back();
        };
        sound->noteOn(first);
        sound->noteOn(second);
        CHECK(std::abs(play(10) - 0.5f) < 0.001f);
        // The new take is on its way at once, and has taken over 15 ms later.
        sound->legato(first, -200);
        CHECK(std::abs(play(4) - 0.465f) < 0.002f);
        CHECK(std::abs(play(6) - 0.352f) < 0.002f);
        CHECK(std::abs(play(6) - 0.3f) < 0.001f);
        play(5);
        sound->legato(first, 0);
        play(8);
        sound->legato(first, -200);
        CHECK(std::abs(play(22) - 0.3f) < 0.001f);
        sound->noteOff(first);
        CHECK(std::abs(play(8) - 0.1f) < 0.001f);
        sound->noteOn(first);
        play(10);
        auto soft = first;
        soft.velocity = 64;
        // So has one whose attack comes 15 ms into its sample.
        sound->legato(soft, -200);
        CHECK(std::abs(play(16) - 0.151f) < 0.002f);
        CHECK(std::abs(play(20) - 0.151f) < 0.002f);
    }
}

TEST_CASE("SFZ: a hammered note goes on in step with the wave of the one before", "[audio][sfz]") {
    auto program = audio::parseSfz(
        "<control> label_cc20=StringNumber\n"
        "<global> sw_lokey=24 sw_hikey=31 sw_default=24 pitch_keycenter=69\n"
        "<group> locc20=1 hicc20=1 group=1 off_by=1 off_mode=fast\n"
        "<region> sample=picked sw_last=24 sw_label=Sustain\n"
        "<region> sample=hammered sw_last=28 sw_label=HammerOn pitch_keycenter=70\n",
        [](std::string_view) -> std::expected<std::string, std::string> {
            return std::unexpected(std::string("no includes"));
        });
    REQUIRE(program);
    // Both sound at one pitch, so that nothing but their steps is heard.
    const auto wave = [](double phase) {
        audio::MonoRecording made{.frames = std::vector<float>(48000), .rate = 48000};
        for (std::size_t i = 0; i < made.frames.size(); ++i) {
            made.frames[i] = static_cast<float>(std::sin(
                (2.0 * std::numbers::pi * 440.0 * static_cast<double>(i) / 48000.0) + phase));
        }
        return made;
    };
    for (const double phase : {0.0, 1.0, std::numbers::pi, 5.0}) {
        CAPTURE(phase);
        const auto bank = audio::SfzBank::fromSamples(
            *program, {{"picked", wave(0.0)}, {"hammered", wave(phase)}}, "one string");
        REQUIRE(bank);
        const core::Instrument guitar{.kind = core::InstrumentKind::Fretted, .midiProgram = 27};
        const auto sound = (*bank)->sound(guitar, 48000);
        const audio::NoteStrike note(69, 127, audio::Touch::Normal, 1, audio::Attack::Auto, 0, 7);
        std::vector<float> out(4800);
        const auto level = [&](std::size_t from) { // of two periods
            double power = 0.0;
            for (const float value : std::span(out).subspan(from, 218)) {
                power += static_cast<double>(value) * static_cast<double>(value);
            }
            return std::sqrt(power);
        };
        sound->noteOn(note);
        sound->render(out);
        const double before = level(4582);
        sound->legato(note, 100.0);
        std::ranges::fill(out, 0.0f); // it adds to what is there
        sound->render(out);
        for (std::size_t from = 0; from + 218 <= out.size(); from += 109) {
            CHECK_THAT(level(from) / before, Catch::Matchers::WithinAbs(1.0, 0.03));
        }
    }
}

namespace {
// `seconds` of a sine of `hz` that loses 60 dB in one second when it `dies`.
audio::MonoRecording sineOf(double hz, double seconds, bool dies) {
    audio::MonoRecording made{
        .frames = std::vector<float>(static_cast<std::size_t>(seconds * 48000.0)), .rate = 48000};
    for (std::size_t i = 0; i < made.frames.size(); ++i) {
        const double t = static_cast<double>(i) / 48000.0;
        made.frames[i] = static_cast<float>(0.5 * std::sin(2.0 * std::numbers::pi * hz * t) *
                                            (dies ? std::pow(10.0, -3.0 * t) : 1.0));
    }
    return made;
}

std::shared_ptr<const audio::SfzBank> barBank(std::string_view text,
                                              std::map<std::string, audio::MonoRecording> samples) {
    auto program =
        audio::parseSfz(text, [](std::string_view) -> std::expected<std::string, std::string> {
            return std::unexpected(std::string("no includes"));
        });
    REQUIRE(program);
    const auto bank = audio::SfzBank::fromSamples(*program, std::move(samples), "bar");
    REQUIRE(bank);
    return *bank;
}

double levelOf(std::span<const float> frames) {
    double power = 0.0;
    for (const float value : frames) {
        power += static_cast<double>(value) * static_cast<double>(value);
    }
    return std::sqrt(power / static_cast<double>(frames.size()));
}

audio::NoteStrike struckOn(int string, int id, bool barred) {
    audio::NoteStrike note(69, 127, audio::Touch::Normal, string, audio::Attack::Auto, 0,
                           static_cast<std::uint16_t>(id));
    note.barred = barred;
    return note;
}
const core::Instrument kBarGuitar{.kind = core::InstrumentKind::Fretted, .midiProgram = 27};
} // namespace

TEST_CASE("SFZ: a string slackened by the whammy bar dies at its own pace", "[audio][sfz]") {
    const auto bank = barBank("<region> sample=string pitch_keycenter=69\n",
                              {{"string", sineOf(440.0, 2.0, true)}});
    const auto played = [&](bool barred, double cents, std::size_t block) {
        const auto sound = bank->sound(kBarGuitar, 48000);
        const auto note = struckOn(1, 7, barred);
        sound->noteOn(note);
        sound->glide(note, cents, 0.0);
        std::vector<float> out(28800);
        for (std::size_t from = 0; from < out.size(); from += block) {
            sound->render(std::span(out).subspan(from, std::min(block, out.size() - from)));
        }
        return out;
    };
    const auto still = played(false, 0.0, 512);
    const auto read = played(false, -1200.0, 512);
    for (const double cents : {-1200.0, -500.0, 400.0}) {
        CAPTURE(cents);
        const auto barred = played(true, cents, 512);
        for (const std::size_t at : {9600U, 24000U}) {
            const double fell = 20.0 * std::log10(levelOf(std::span(barred).subspan(at, 4800)) /
                                                  levelOf(std::span(still).subspan(at, 4800)));
            CHECK(std::abs(fell) < 2.5);
        }
        // It goes from one place of its sample to another without a click.
        const double hz = 440.0 * std::exp2(cents / 1200.0);
        // (Its first frames have none before them to go by.)
        for (std::size_t i = 48; i < barred.size(); ++i) {
            REQUIRE(static_cast<double>(std::abs(barred[i] - barred[i - 1])) <
                    1.1 * 0.5 * 2.0 * std::numbers::pi * hz / 48000.0);
        }
        CHECK(played(true, cents, 77) == barred); // whatever the blocks
    }
    // A bend is not the bar: its sample is only read slower.
    CHECK(levelOf(std::span(read).subspan(24000, 4800)) >
          4.0 * levelOf(std::span(still).subspan(24000, 4800)));
}

TEST_CASE("SFZ: part of the palm damps the open string, all of it plays the mute", "[audio][sfz]") {
    const std::string head = "<control> label_cc21=Palm Mute\n<global> pitch_keycenter=69\n";
    const std::string muted = "<region> sample=muted locc21=32 hicc21=127\n";
    const std::string open = "<region> sample=open locc21=0 hicc21=31";
    const std::string palm = " palm_loss=20 palm_damp=200 palm_damp_freq=400";
    const auto bankWith = [&](std::string_view opcodes, double hz) {
        return barBank(head + open + std::string(opcodes) + "\n" + muted,
                       {{"open", sineOf(hz, 2.0, false)}, {"muted", sineOf(hz, 2.0, true)}});
    };
    const auto played = [](const audio::SfzBank& bank, audio::Touch touch, int percent,
                           std::size_t block = 512) {
        const auto sound = bank.sound(kBarGuitar, 48000);
        audio::NoteStrike note(69, 127, touch, 1, audio::Attack::Auto, 0, 7);
        note.palm = static_cast<std::uint8_t>(percent);
        sound->noteOn(note);
        std::vector<float> out(19200);
        for (std::size_t from = 0; from < out.size(); from += block) {
            sound->render(std::span(out).subspan(from, std::min(block, out.size() - from)));
        }
        return out;
    };
    const auto levelAt = [](const std::vector<float>& out, std::size_t at) {
        return 20.0 * std::log10(levelOf(std::span(out).subspan(at, 960)));
    };
    using audio::Touch;
    for (const double hz : {100.0, 4000.0}) {
        CAPTURE(hz);
        const auto told = bankWith(palm, hz);
        const auto plain = bankWith("", hz);
        // What is written today sounds as it did: the numbers are only for a part of the palm.
        CHECK(played(*told, Touch::Normal, 0) == played(*plain, Touch::Normal, 0));
        CHECK(played(*told, Touch::PalmMute, 0) == played(*plain, Touch::PalmMute, 0));
        CHECK(played(*told, Touch::PalmMute, 100) == played(*plain, Touch::PalmMute, 0));
        CHECK(played(*plain, Touch::PalmMute, 50) == played(*plain, Touch::PalmMute, 0));

        const auto open0 = played(*told, Touch::Normal, 0);
        const auto half = played(*told, Touch::PalmMute, 50);
        CHECK(played(*told, Touch::PalmMute, 50, 77) == half); // whatever the blocks
        // Half of 20 dB a second for the whole string, and of 200 for its highs. The lows are
        // under the shelves, and lose a little of those too.
        const double fell = levelAt(half, 9600) - levelAt(open0, 9600);
        CHECK(fell < (hz > 1000.0 ? -20.0 : -2.0));
        CHECK(fell > (hz > 1000.0 ? -24.0 : -4.0));
        // The more of it, the less is left.
        CHECK(levelAt(played(*told, Touch::PalmMute, 25), 9600) > levelAt(half, 9600));
        CHECK(levelAt(played(*told, Touch::PalmMute, 75), 9600) < levelAt(half, 9600));
    }
}

TEST_CASE("SFZ: the finger leaves a string under the palm as faint as the string is",
          "[audio][sfz]") {
    const std::string palm = " palm_loss=20 palm_damp=200 palm_damp_freq=400";
    const auto bank =
        barBank("<global> pitch_keycenter=69\n<region> sample=string loop_mode=one_shot" + palm +
                    "\n<region> sample=finger trigger=release" + palm + "\n",
                {{"string", sineOf(100.0, 0.05, true)}, {"finger", sineOf(4000.0, 0.5, false)}});
    const auto finger = [&](int percent, std::size_t heldFrames) {
        const auto sound = bank->sound(kBarGuitar, 48000);
        audio::NoteStrike note(69, 127, percent > 0 ? audio::Touch::PalmMute : audio::Touch::Normal,
                               1, audio::Attack::Auto, 0, 7);
        note.palm = static_cast<std::uint8_t>(percent);
        sound->noteOn(note);
        std::vector<float> out(heldFrames);
        sound->render(out);
        sound->noteOff(note);
        out.assign(960, 0.0f);
        sound->render(out);
        return 20.0 * std::log10(levelOf(std::span(out).subspan(480))); // past its onset
    };
    // Half of 220 dB a second, for the quarter of a second it was held.
    CHECK_THAT(finger(50, 12000) - finger(0, 12000), Catch::Matchers::WithinAbs(-28.0, 3.0));
    CHECK(finger(50, 24000) < finger(50, 12000) - 20.0);
    CHECK(finger(10, 12000) > finger(50, 12000) + 15.0);
}

TEST_CASE("SFZ: the whammy bar leaves the resonance of the pickup where it is", "[audio][sfz]") {
    const auto bank = barBank(
        "<region> sample=string pitch_keycenter=69 pickup_resonance=3000 pickup_resonance_q=2\n",
        {{"string", sineOf(3000.0, 3.0, false)}});
    const auto level = [&](double cents) {
        const auto sound = bank->sound(kBarGuitar, 48000);
        const auto note = struckOn(1, 7, true);
        sound->noteOn(note);
        sound->glide(note, cents, 0.0);
        std::vector<float> out(9600);
        sound->render(out);
        return levelOf(std::span(out).subspan(4800));
    };
    // What was on the resonance, twice as loud, is an octave under it: 1.265 times. The string
    // is half as fast, 3 dB with its swing as wide as that lets it be.
    CHECK_THAT(level(-1200.0) / level(0.0), Catch::Matchers::WithinAbs(0.447, 0.02));
    CHECK_THAT(level(0.0), Catch::Matchers::WithinAbs(0.5 * std::sqrt(0.5), 0.005));
}

TEST_CASE("SFZ: a slack string meets the frets, and the bar comes back with a noise",
          "[audio][sfz]") {
    const auto bank = barBank(
        "<control> label_cc20=StringNumber\n"
        "<global> sw_lokey=20 sw_hikey=31 sw_default=24 pitch_keycenter=69\n"
        "<region> sample=quiet sw_last=24 sw_label=Sustain\n"
        "<region> sample=string sw_last=21 sw_label=BarReturn trigger=release loop_mode=one_shot\n",
        {{"quiet", sineOf(440.0, 3.0, false)}, {"string", sineOf(3000.0, 0.1, false)}});
    const auto returned = [&](double low, int strings) {
        const auto sound = bank->sound(kBarGuitar, 48000);
        for (int s = 1; s <= strings; ++s) {
            const auto note = struckOn(s, s, true);
            sound->noteOn(note);
            sound->glide(note, low, 0.0);
        }
        std::vector<float> out(4800);
        sound->render(out);
        const std::size_t before = sound->activeVoices();
        for (int s = 1; s <= strings; ++s) {
            sound->glide(struckOn(s, s, true), 0.0, 0.01);
        }
        return sound->activeVoices() - before;
    };
    CHECK(returned(-700.0, 1) == 1);
    CHECK(returned(-700.0, 6) == 1); // one bar
    CHECK(returned(-100.0, 1) == 0); // hardly moved
    // The next note takes the string with the bar on its way back, or still down.
    const auto taken = [&](double from) {
        const auto sound = bank->sound(kBarGuitar, 48000);
        sound->noteOn(struckOn(1, 1, true));
        sound->glide(struckOn(1, 1, true), -200.0, 0.0);
        sound->glide(struckOn(1, 1, true), from, 0.0);
        std::vector<float> out(2400);
        sound->render(out);
        sound->noteOnAhead(struckOn(1, 2, false), 480);
        std::ranges::fill(out, 0.0f);
        sound->render(out);
        double heard = 0.0; // of the 3000 Hz of the springs
        for (const bool sine : {true, false}) {
            double sum = 0.0;
            for (std::size_t i = 960; i < 1920; ++i) {
                const double turn = std::numbers::pi * static_cast<double>(i) / 8.0;
                sum += static_cast<double>(out[i]) * (sine ? std::sin(turn) : std::cos(turn));
            }
            heard = std::hypot(heard, sum / 480.0);
        }
        return heard;
    };
    CHECK(taken(-60.0) > 0.1);
    CHECK(taken(-200.0) < 0.01);

    const auto frets = barBank("<control> label_cc20=StringNumber\n"
                               "<global> sw_lokey=20 sw_hikey=31 sw_default=24 pitch_keycenter=69\n"
                               "<region> sample=string sw_last=24 sw_label=Sustain amplitude=50\n"
                               "<region> sample=string sw_last=20 sw_label=BarRattle "
                               "trigger=release volume=-20 lovel=64\n",
                               {{"string", sineOf(440.0, 3.0, false)}});
    const auto met = [&](double low, int velocity) {
        const auto sound = frets->sound(kBarGuitar, 48000);
        auto note = struckOn(1, 1, true);
        note.velocity = static_cast<std::uint8_t>(velocity);
        sound->noteOn(note);
        std::vector<float> out(4800);
        sound->render(out);
        sound->glide(note, low, 0.0);
        sound->glide(note, low - 10.0, 0.0); // once
        return sound->activeVoices();
    };
    CHECK(met(-700.0, 127) == 2);
    CHECK(met(-500.0, 127) == 1);
    CHECK(met(-700.0, 40) == 1);
}

TEST_CASE("SFZ: a kit recorded with four groups of microphones rings on through a fill",
          "[audio][sfz]") {
    auto program =
        audio::parseSfz("<global> loop_mode=one_shot\n<region> sample=flat\n<region> sample=flat\n"
                        "<region> sample=flat\n<region> sample=flat\n",
                        [](std::string_view) -> std::expected<std::string, std::string> {
                            return std::unexpected(std::string("no includes"));
                        });
    REQUIRE(program);
    const audio::MonoRecording flat{.frames = std::vector<float>(48000, 1.0f), .rate = 48000};
    const auto bank = audio::SfzBank::fromSamples(*program, {{"flat", flat}}, "four microphones");
    REQUIRE(bank);
    const auto sound = (*bank)->sound({.kind = core::InstrumentKind::Percussion}, 48000);
    for (int key = 36; key < 66; ++key) {
        sound->noteOn(audio::NoteStrike(key, 100));
    }
    CHECK(sound->activeVoices() == 120); // none of the thirty strokes cut short
}

TEST_CASE("SFZ: a stroke ends what its string still sounds of the notes let go", "[audio][sfz]") {
    auto program =
        audio::parseSfz("<control> label_cc20=StringNumber\n"
                        "<global> sw_lokey=24 sw_hikey=31 sw_default=24 ampeg_release=10\n"
                        "<region> sample=flat sw_last=24 sw_label=Sustain\n"
                        "<region> sample=flat sw_last=28 sw_label=HammerOn\n",
                        [](std::string_view) -> std::expected<std::string, std::string> {
                            return std::unexpected(std::string("no includes"));
                        });
    REQUIRE(program);
    const audio::MonoRecording flat{.frames = std::vector<float>(96000, 1.0f), .rate = 48000};
    const auto strike = [](int string, int id, int staff = 0) {
        return audio::NoteStrike(69, 100, audio::Touch::Normal, string, audio::Attack::Auto, staff,
                                 static_cast<std::uint16_t>(id));
    };
    // How much of a note let go on the first string is heard 60 ms after `next`,
    // against what was heard of it before.
    const auto left = [&](const audio::NoteStrike& next, bool hammered, bool finger = false) {
        auto own = *program;
        if (finger) {
            own.regions.push_back(own.regions.front());
            own.regions.back().trigger = audio::SfzTrigger::Release;
        }
        const auto bank = audio::SfzBank::fromSamples(own, {{"flat", flat}}, "one string");
        REQUIRE(bank);
        const core::Instrument guitar{.kind = core::InstrumentKind::Fretted, .midiProgram = 27};
        const auto sound = (*bank)->sound(guitar, 48000);
        const auto alone = (*bank)->sound(guitar, 48000);
        const auto play = [](audio::TrackSound& played, int ms) {
            std::vector<float> out(static_cast<std::size_t>(ms) * 48);
            played.render(out);
            return out.back();
        };
        const auto first = strike(1, 7);
        sound->noteOn(first);
        play(*sound, 50);
        if (hammered) {
            sound->legato(first, 200);
            play(*sound, 50);
        }
        sound->noteOff(first);
        const float before = play(*sound, 20);
        sound->noteOn(next);
        alone->noteOn(next);
        return (play(*sound, 60) - play(*alone, 60)) / before;
    };
    for (const bool hammered : {false, true}) {
        CAPTURE(hammered);
        CHECK(std::abs(left(strike(1, 8), hammered)) < 0.001f);
        CHECK(left(strike(2, 8), hammered) > 0.9f);    // another string
        CHECK(left(strike(1, 8, 1), hammered) > 0.9f); // ...or that one of another staff
        CHECK(left(strike(0, 8), hammered) > 0.9f);    // no string is known
    }
    // The sound of the finger that left the string is not the string's.
    CHECK(left(strike(1, 8), false, true) > 0.4f);
    CHECK(left(strike(1, 8), false, true) < 0.6f);
}

TEST_CASE("SFZ: a release falls fast and then slowly", "[audio][sfz]") {
    // 80 dB in 0.1 s until 20 dB are gone, a quarter of that time, and then 80 dB in a second.
    const auto bank = audio::SfzBank::fromSamples(
        *audio::parseSfz("<control> label_cc20=StringNumber\n"
                         "<region> sample=flat ampeg_attack=0.1 ampeg_release=0.1 "
                         "ampeg_release_tail=10 ampeg_release_tail_time=1\n",
                         [](std::string_view) -> std::expected<std::string, std::string> {
                             return std::unexpected(std::string("no includes"));
                         }),
        {{"flat", {.frames = std::vector<float>(192000, 1.0f), .rate = 48000}}}, "two paces");
    REQUIRE(bank);
    const core::Instrument guitar{.kind = core::InstrumentKind::Fretted, .midiProgram = 27};
    const auto dbAfter = [](audio::TrackSound& sound, int ms, std::size_t block) {
        std::vector<float> out(static_cast<std::size_t>(ms) * 48);
        for (std::size_t i = 0; i < out.size(); i += block) {
            sound.render(std::span(out).subspan(i, std::min(block, out.size() - i)));
        }
        return 20.0 * std::log10(std::max(static_cast<double>(std::abs(out.back())), 1e-9));
    };
    for (const std::size_t block : {std::size_t{1}, std::size_t{480}}) {
        const auto sound = (*bank)->sound(guitar, 48000);
        const audio::NoteStrike note(60, 127, audio::Touch::Normal, 1, audio::Attack::Auto, 0, 1);
        sound->noteOn(note);
        const double full = dbAfter(*sound, 200, block);
        sound->noteOff(note);
        CHECK_THAT(dbAfter(*sound, 15, block) - full, Catch::Matchers::WithinAbs(-12.0, 0.1));
        CHECK_THAT(dbAfter(*sound, 110, block) - full, Catch::Matchers::WithinAbs(-28.0, 0.1));
        CHECK_THAT(dbAfter(*sound, 200, block) - full, Catch::Matchers::WithinAbs(-44.0, 0.1));
        // A stroke ends the tail too.
        sound->noteOn({72, 1, audio::Touch::Normal, 1, audio::Attack::Auto, 0, 2});
        CHECK(dbAfter(*sound, 60, block) - full < -83.0); // the new one's own force
        // One let go as it starts keeps the tail it had time for.
        const auto brief = (*bank)->sound(guitar, 48000);
        brief->noteOn(note);
        const double part = dbAfter(*brief, 50, block);
        brief->noteOff(note);
        CHECK_THAT(dbAfter(*brief, 125, block) - part, Catch::Matchers::WithinAbs(-28.0, 0.1));
    }
}

TEST_CASE("SFZ: a string cut dry falls faster than one left with care, and rubs less",
          "[audio][sfz]") {
    const auto levels = [](std::string_view tail, int leaves, bool hushed = false) {
        const auto bank = audio::SfzBank::fromSamples(
            *audio::parseSfz(std::format("<region> sample=flat ampeg_release=0.2 {}\n"
                                         "<region> sample=flat trigger=release amplitude=0.1\n",
                                         tail),
                             [](std::string_view) -> std::expected<std::string, std::string> {
                                 return std::unexpected(std::string("no includes"));
                             }),
            {{"flat", {.frames = std::vector<float>(96000, 1.0f), .rate = 48000}}}, "ends");
        REQUIRE(bank);
        const core::Instrument guitar{.kind = core::InstrumentKind::Fretted, .midiProgram = 27};
        const auto sound = (*bank)->sound(guitar, 48000);
        audio::NoteStrike note(60, 127, audio::Touch::Normal, 1, audio::Attack::Auto, 0, 1);
        sound->noteOn(note);
        std::vector<float> held(4800);
        sound->render(held);
        std::vector<float> out(48000);
        note.leaves = static_cast<unsigned>(leaves) & 15U;
        note.hushed = hushed;
        sound->noteOff(note);
        sound->render(out);
        return std::array{out[48 * 40], out[48 * 150], out.back()};
    };
    constexpr std::string_view kTail = "ampeg_release_tail=5 ampeg_release_tail_time=1";
    const auto careful = levels(kTail, 1);
    const auto plain = levels(kTail, 0);
    const auto dry = levels(kTail, 15);
    CHECK(levels(kTail, 8) == plain);
    for (const std::size_t i : {std::size_t{0}, std::size_t{1}, std::size_t{2}}) {
        CAPTURE(i);
        CHECK(careful[i] > 1.3f * plain[i]);
        CHECK(dry[i] < plain[i] / 1.3f);
    }
    // One whose end was recorded is always let go as it was.
    CHECK(levels("", 1) == levels("", 0));
    // Under a ghost note the string ends alone.
    CHECK(levels("", 0)[2] > 0.0f);
    CHECK(levels("", 0, true)[2] < 1e-12f);
    CHECK(levels("", 15) == levels("", 0));
}

TEST_CASE("Fretted playback sizes slides to the stroke without moving the arrival",
          "[audio][sfz]") {
    using namespace audio::detail;
    CHECK(slideTravel(2, 80) == 0.050);
    CHECK(slideTravel(-7, 25) > slideTravel(-7, 120));
    CHECK(slideTravel(7, 75) > slideTravel(4, 75));
    for (const auto slide : {core::SlideOut::Legato, core::SlideOut::Shift}) {
        auto song = twoStrings(false, 27);
        auto& staff = song.track(0).staff(0);
        auto& beats = staff.measure(0).voices.at(0).beats;
        beats[1].notes = {staff.frettedNote(1, 7)};
        beats[0].notes[0].effects.slideOut = slide;
        const audio::Sequence sequence(song);
        auto events = eventsByTrack(sequence, 1, 48000);
        const auto findPitch = [&] {
            return std::ranges::find(events.front(), audio::EventKind::Pitch,
                                     &audio::detail::FrameEvent::kind);
        };
        REQUIRE(findPitch() != events.front().end());
        const auto end =
            findPitch()->frame + std::llround(static_cast<double>(findPitch()->glide) * 48000.0);
        prepareStringGestures(song, sequence, events, 48000);
        const auto pitch = findPitch();
        REQUIRE(pitch != events.front().end());
        CHECK(pitch->frame + std::llround(static_cast<double>(pitch->glide) * 48000.0) == end);
        CHECK(std::abs(static_cast<double>(pitch->glide) -
                       slideTravel(7, sequence.notes().front().velocity)) < 0.00003);
        CHECK(std::ranges::is_sorted(events.front(), {}, &FrameEvent::frame));
    }
}

TEST_CASE("SFZ: one contact for a written brush, none for a plain chord", "[audio][sfz]") {
    auto program = audio::parseSfz(
        "<global> sw_lokey=19 sw_hikey=24 sw_default=24\n"
        "<region> sample=contact amplitude=0 sw_last=24 sw_label=Sustain\n"
        "<region> sample=contact loop_mode=one_shot sw_last=19 sw_label=StrumDown key=60\n"
        "<region> sample=contact loop_mode=one_shot sw_last=20 sw_label=StrumUp key=60\n",
        [](std::string_view) -> std::expected<std::string, std::string> {
            return std::unexpected(std::string("no includes"));
        });
    REQUIRE(program);
    const audio::MonoRecording contact{.frames = std::vector<float>(800, 0.3f), .rate = 48000};
    const auto bank =
        audio::SfzBank::fromSamples(*std::move(program), {{"contact", contact}}, "brush");
    REQUIRE(bank);
    for (const auto dir : {core::Strum::Down, core::Strum::Up, core::Strum::None}) {
        auto song = twoStrings(false, 27);
        auto& staff = song.track(0).staff(0);
        auto& beat = staff.measure(0).voices.at(0).beats.front();
        beat.notes.push_back(staff.frettedNote(2, 1));
        beat.effects.strum = dir;
        const audio::Sequence sequence(song);
        auto events = audio::detail::eventsByTrack(sequence, 1, 48000);
        audio::detail::prepareStringGestures(song, sequence, events, 48000);
        int contacts = 0;
        for (const auto& event : events.front()) {
            if (event.note.strum) {
                ++contacts;
                CHECK(event.note.string == (dir == core::Strum::Down ? 2 : 1));
            }
        }
        CHECK(contacts == (dir == core::Strum::None ? 0 : 1));
        audio::OfflineRenderer renderer(
            song, sequence, {.sampleRate = 48000, .tail = 0, .bank = *bank, .master = false});
        const auto stereo = renderer.renderRest();
        CHECK(std::ranges::any_of(stereo, [](float x) { return x != 0; }) ==
              (dir != core::Strum::None));
    }

    // It touches the strings 16 ms before their notes, when told of them in time.
    const auto sound =
        (*bank)->sound({.kind = core::InstrumentKind::Fretted, .midiProgram = 27}, 48000);
    for (const auto& [told, silent] : {std::pair(2400, 1632), std::pair(480, 0), std::pair(0, 0)}) {
        sound->reset();
        audio::NoteStrike note(64, 100, audio::Touch::Normal, 1, audio::Attack::Down, 0, 1);
        note.strum = true;
        if (told > 0) {
            sound->noteOnAhead(note, told);
        } else {
            sound->noteOn(note);
        }
        std::vector<float> out(3000);
        sound->render(out);
        const auto first = std::ranges::find_if(out, [](float x) { return x != 0; });
        CHECK(first - out.begin() == silent);
    }
}

// Two strings whose plucks open with 36 ms of rub at a tenth of the note, and
// a harmonic without one.
audio::SfzProgram rubbedStrings() {
    auto program = audio::parseSfz(
        "<control> label_cc20=StringNumber\n"
        "<global> sw_lokey=24 sw_hikey=25 sw_default=24 amp_veltrack=0 ampeg_release=0.001\n"
        "<group> locc20=1 hicc20=1 group=1 off_by=1 off_mode=fast\n"
        "<region> sample=pluck sw_last=24 sw_label=Sustain offset=1152\n"
        "<region> sample=flat sw_last=25 sw_label=Harmonics\n"
        "<region> sample=flat trigger=release sw_last=24 sw_label=Sustain off_by=1\n"
        "<group> locc20=2 hicc20=2\n" // its notes end with no group to end them
        "<region> sample=pluck sw_last=24 sw_label=Sustain offset=1152\n",
        [](std::string_view) -> std::expected<std::string, std::string> {
            return std::unexpected(std::string("no includes"));
        });
    REQUIRE(program);
    return *std::move(program);
}

std::shared_ptr<const audio::SfzBank> rubbedBank() {
    audio::MonoRecording pluck{.frames = std::vector<float>(160000, 1.0f), .rate = 32000};
    std::fill_n(pluck.frames.begin(), 1152, 0.1f);
    const audio::MonoRecording flat{.frames = std::vector<float>(160000, 0.5f), .rate = 32000};
    const auto bank =
        audio::SfzBank::fromSamples(rubbedStrings(), {{"pluck", pluck}, {"flat", flat}}, "rubs");
    REQUIRE(bank);
    return *bank;
}

TEST_CASE("SFZ: a pluck rubs its string before its time, over the end of the last note",
          "[audio][sfz]") {
    const auto bank = rubbedBank();
    const core::Instrument guitar{.kind = core::InstrumentKind::Fretted, .midiProgram = 27};
    for (const int rate : {32000, 48000}) {
        const auto sound = bank->sound(guitar, rate);
        const auto ms = [rate](int count) {
            return static_cast<std::size_t>(count * rate / 1000);
        };
        const auto play = [&](int count) {
            std::vector<float> out(ms(count));
            sound->render(out);
            return out;
        };
        const auto near = [](float value, float wanted) {
            return std::abs(value - wanted) < 0.02f;
        };
        const auto strike = [](int key, int string, std::uint16_t id,
                               audio::Touch touch = audio::Touch::Normal) {
            return audio::NoteStrike(key, 100, touch, string, audio::Attack::Auto, 0, id);
        };
        const auto first = strike(60, 1, 1);
        const auto second = strike(60, 1, 2);
        const auto lead = static_cast<std::int64_t>(ms(36));
        CHECK(sound->leadOf(first) == lead);
        CHECK(sound->leadOf(strike(60, 0, 1)) == 0); // no string to rub
        CHECK(sound->leadOf(strike(60, 3, 1)) == 0); // no take of its own
        CHECK(sound->leadOf(strike(60, 1, 1, audio::Touch::Harmonic)) == 0);

        // The whole rub, then the note at its time; half the room, half the rub.
        for (const int room : {36, 18}) {
            sound->reset();
            sound->noteOnAhead(first, static_cast<std::int64_t>(ms(room)));
            const auto out = play(room + 20);
            CHECK(near(out[ms(room) / 2], 0.1f));
            CHECK(near(out[ms(room) - 4], 0.1f));
            CHECK(near(out[ms(room) + 4], 1.0f));
        }

        // The note before ends in a straight line of 40 ms from the start of the
        // rub, its own release never heard; another string rings on.
        sound->reset();
        sound->noteOn(first);
        sound->noteOn(strike(60, 2, 9));
        CHECK(near(play(20).back(), 2.0f));
        sound->noteOnAhead(second, lead);
        auto out = play(36);
        CHECK(near(out[ms(20)], 1.0f + 0.5f + 0.1f));
        CHECK(near(out[ms(30)], 1.0f + 0.25f + 0.1f));
        sound->noteOff(first);
        out = play(20);
        CHECK(near(out[ms(2)], 1.0f + 0.05f + 1.0f));
        CHECK(near(out.back(), 2.0f));

        sound->noteOnAhead(strike(60, 2, 10), lead);
        out = play(36);
        CHECK(near(out[ms(20)], 1.0f + 0.5f + 0.1f));

        // So does a note of another string that ends where this one begins.
        sound->reset();
        sound->noteOn(first);
        play(20);
        sound->noteOffAhead(first);
        sound->noteOnAhead(strike(60, 2, 11), lead);
        out = play(60);
        CHECK(near(out[ms(20)], 0.5f + 0.1f));
        CHECK(near(out.back(), 1.0f));

        // A note told ahead with no rub to play waits for its time.
        sound->reset();
        sound->noteOnAhead(strike(60, 1, 3, audio::Touch::Harmonic), lead);
        out = play(60);
        CHECK(std::ranges::all_of(std::span(out).first(ms(36)), [](float v) { return v == 0; }));
        CHECK(near(out.back(), 0.5f));
    }
}

TEST_CASE("SFZ: the whole slide into a note rubs its string too", "[audio][sfz]") {
    auto program = audio::parseSfz(
        "<control> label_cc20=StringNumber\n"
        "<global> sw_lokey=19 sw_hikey=25 sw_default=24 amp_veltrack=0 locc20=1 hicc20=1\n"
        "<region> sample=pluck sw_last=24 sw_label=Sustain offset=1152\n"
        "<region> sample=pluck sw_last=19 sw_label=SlideInUp offset=960\n"
        "<region> sample=pluck sw_last=20 sw_label=SlideInDown\n"
        "<region> sample=pluck sw_last=22 sw_label=SlideIn\n",
        [](std::string_view) -> std::expected<std::string, std::string> {
            return std::unexpected(std::string("no includes"));
        });
    REQUIRE(program);
    audio::MonoRecording pluck{.frames = std::vector<float>(32000, 1.0f), .rate = 32000};
    std::fill_n(pluck.frames.begin(), 960, 0.1f);
    const auto bank = audio::SfzBank::fromSamples(*std::move(program), {{"pluck", pluck}}, "into");
    REQUIRE(bank);
    const auto sound =
        (*bank)->sound({.kind = core::InstrumentKind::Fretted, .midiProgram = 27}, 32000);
    audio::NoteStrike note(66, 100, audio::Touch::Normal, 1, audio::Attack::Down, 0, 1);
    CHECK(sound->leadOf(note) == 1152);
    note.slideIn = true;
    CHECK(sound->leadOf(note) == 0); // only the end of a slide
    note.slideJoin = true;
    CHECK(sound->leadOf(note) == 960);
    sound->noteOnAhead(note, 960);
    std::vector<float> out(1200);
    sound->render(out);
    CHECK(std::abs(out[900] / out[1100] - 0.1f) < 0.01f);
    note.slideIn = false; // from above, with none in its sample
    CHECK(sound->leadOf(note) == 0);
}

TEST_CASE("SFZ: rubs keep the song's times, its log, its seeks and its ends", "[audio][sfz]") {
    const auto bank = rubbedBank();
    core::Song song = twoStrings(false, 27);
    auto& staff = song.track(0).staff(0);
    auto& beats = staff.measure(0).voices.at(0).beats;
    beats.clear();
    for (const int string : {1, 1, 2, 1}) { // half a second each at 120
        beats.push_back({.duration = core::Duration(core::NoteValue::Quarter),
                         .notes = {staff.frettedNote(string, string == 1 ? 0 : 5)}});
    }
    const audio::Sequence sequence(song);
    constexpr int kRate = 32000;
    const auto render = [&](std::optional<std::pair<double, double>> range) {
        audio::OfflineRenderer renderer(song, sequence,
                                        {.sampleRate = kRate,
                                         .tail = 0,
                                         .logEvents = true,
                                         .bank = bank,
                                         .range = range,
                                         .master = false});
        auto stereo = renderer.renderRest();
        return std::pair(std::move(stereo), renderer.log());
    };
    const auto at = [](const std::vector<float>& stereo, double seconds) {
        return stereo.at(2 * static_cast<std::size_t>(std::llround(seconds * kRate)));
    };
    const auto near = [](float value, float wanted) {
        return std::abs(value - wanted) < 0.02f * wanted;
    };
    const auto [whole, log] = render(std::nullopt);
    const float full = at(whole, 0.3);
    REQUIRE(full > 0.0f);
    CHECK(near(at(whole, 0.003), full)); // no time before the song for a rub
    CHECK(near(at(whole, 0.46), full));
    // 16 ms into the next note's rub: 60 % of this one and the rub.
    CHECK(near(at(whole, 0.48), full * (0.6f + 0.1f)));
    CHECK(near(at(whole, 0.98), full * (0.6f + 0.1f))); // the same between two strings
    CHECK(near(at(whole, 1.48), full * (0.6f + 0.1f)));
    CHECK(near(at(whole, 0.51), full));
    std::vector<std::int64_t> strikes;
    for (const auto& event : log) {
        if (event.kind == audio::EventKind::NoteOn) {
            strikes.push_back(event.frame);
            CHECK(event.cents == 0);
        }
    }
    CHECK(strikes == std::vector<std::int64_t>{0, 16000, 32000, 48000});

    // From the second note, and from inside its rub: it is struck, on time.
    for (const double from : {0.5, 0.48}) {
        const auto [part, struck] = render(std::pair(from, 1.0));
        CHECK(near(at(part, 0.503 - from), full));
        CHECK(near(at(part, 0.7 - from), full));
        // The third note's time is the end of the range: nothing of it is heard.
        CHECK(near(at(part, 0.98 - from), full));
        CHECK(std::ranges::count(struck, audio::EventKind::NoteOn, &audio::LoggedEvent::kind) == 1);
    }
}

// A string whose slides drag the finger: a pluck at full level, the first
// frame of each fret's drag at a twentieth of it a fret, and half of it for a
// slide with none. The open string and fret 12 have no drag.
std::shared_ptr<const audio::SfzBank> draggedBank(std::string_view more = {},
                                                  std::string_view control = {}) {
    std::string text = std::format("<control> label_cc20=StringNumber {}\n", control) +
                       "<global> sw_lokey=17 sw_hikey=31 sw_default=24 amp_veltrack=0 "
                       "ampeg_release=0.001\n"
                       "<group> locc20=1 hicc20=1 group=1 off_by=1 off_mode=fast\n"
                       "<region> sample=flat sw_last=24 sw_label=Sustain\n"
                       "<region> sample=flat amplitude=50 sw_last=30 sw_label=SlideUp\n"
                       "<region> sample=flat amplitude=50 sw_last=31 sw_label=SlideDown\n";
    for (const auto* const label : {"17 sw_label=DragDown", "18 sw_label=DragUp"}) {
        for (int fret = 1; fret < 12; ++fret) {
            text += std::format("<region> sample=flat key={} amplitude={} sw_last={}\n", 64 + fret,
                                5 * fret, label);
        }
    }
    text += "<group> locc20=1 hicc20=1\n<region> sample=flat amplitude=0 sw_last=22 "
            "sw_label=SlideOut\n";
    text += more;
    auto program =
        audio::parseSfz(text, [](std::string_view) -> std::expected<std::string, std::string> {
            return std::unexpected(std::string("no includes"));
        });
    REQUIRE(program);
    const audio::MonoRecording flat{.frames = std::vector<float>(160000, 1.0f), .rate = 32000};
    const auto bank = audio::SfzBank::fromSamples(*std::move(program), {{"flat", flat}}, "drags");
    REQUIRE(bank);
    return *bank;
}

// A quarter note at 120 that slides to a half note.
core::Song slideSong(int from, int to, core::SlideOut slide) {
    core::Song song = twoStrings(false, 27);
    auto& staff = song.track(0).staff(0);
    auto& beats = staff.measure(0).voices.at(0).beats;
    beats.clear();
    beats.push_back({.duration = core::Duration(core::NoteValue::Quarter),
                     .notes = {staff.frettedNote(1, from)}});
    beats.push_back(
        {.duration = core::Duration(core::NoteValue::Half), .notes = {staff.frettedNote(1, to)}});
    beats[0].notes[0].effects.slideOut = slide;
    return song;
}

TEST_CASE("The palm stops the strings no finger can leave", "[audio][sfz]") {
    using Place = std::pair<int, int>; // string and fret
    const auto song = [](const std::vector<std::vector<Place>>& chords) {
        core::Song out = slideSong(5, 5, core::SlideOut::None);
        auto& staff = out.track(0).staff(0);
        auto& beats = staff.measure(0).voices.at(0).beats;
        beats.clear();
        for (const auto& chord : chords) {
            beats.push_back({.duration = core::Duration(core::NoteValue::Eighth), .notes = {}});
            for (const auto& [string, fret] : chord) {
                beats.back().notes.push_back(staff.frettedNote(string, fret));
            }
        }
        return out;
    };
    // Of each note, in the order they end: whether the palm stops it.
    const auto stopped = [](const core::Song& played) {
        const audio::Sequence sequence(played);
        std::vector<bool> out;
        for (const auto& event : sequence.events()) {
            if (event.kind == audio::EventKind::NoteOff) {
                out.push_back(event.note.palm > 0);
            }
        }
        return out;
    };
    using Told = std::vector<bool>;
    CHECK(stopped(song({{{2, 5}}, {}})) == Told{false});
    CHECK(stopped(song({{{2, 0}}, {}})) == Told{true});
    // One hand for the whole chord.
    CHECK(stopped(song({{{6, 3}, {5, 5}}, {}})) == Told{false, false});
    CHECK(stopped(song({{{6, 0}, {5, 2}}, {}})) == Told{true, true});
    core::Song strummed = song({{{6, 0}, {5, 2}}, {}});
    strummed.track(0)
        .staff(0)
        .measure(0)
        .voices.at(0)
        .beats[0]
        .notes[1]
        .effects.timing.startOffset = 160; // 0.17 s
    CHECK(stopped(strummed) == Told{true, true});
    const audio::Sequence down(strummed); // on all of it at once
    CHECK(down.notes()[0].end == down.notes()[1].end);
    // On to other strings: the hand rests on the thick ones, and struck again needs neither.
    CHECK(stopped(song({{{2, 0}}, {{1, 5}}, {}})) == Told{true, false});
    CHECK(stopped(song({{{1, 0}}, {{2, 5}}, {}})) == Told{false, false});
    CHECK(stopped(song({{{2, 0}}, {{2, 5}}, {}})) == Told{false, false});
    CHECK(stopped(song({{{6, 3}}, {{5, 5}}, {}})) == Told{false, false});

    // What a note pulled off to an open string ends as.
    core::Song pulled = song({{{1, 5}}, {{1, 0}}, {}});
    auto& notes = pulled.track(0).staff(0).measure(0).voices.at(0).beats;
    notes[1].notes[0].effects.legatoFromPrevious = true;
    CHECK(std::ranges::count(stopped(pulled), true) == 1);
    // The palm of a mute is there already.
    core::Song muted = song({{{2, 5}}, {}});
    muted.track(0).staff(0).measure(0).voices.at(0).beats[0].notes[0].effects.palmMute = true;
    CHECK(stopped(muted) == Told{true});
    // It would stop the string that goes on, too.
    core::Song held = song({{{5, 3}}, {{1, 0}}, {}, {}});
    held.track(0).staff(0).measure(0).voices.at(0).beats[0].notes[0].effects.letRing = true;
    CHECK(stopped(held) == Told{false, false});
}

TEST_CASE("SFZ: a palm stops a string highs first, and no finger is heard", "[audio][sfz]") {
    const auto bankWith = [](const std::string& palm, double hz) {
        return barBank(
            "<global> pitch_keycenter=69 ampeg_release=0.3\n<region> sample=string" + palm +
                "\n<region> sample=finger trigger=release\n",
            {{"string", sineOf(hz, 2.0, false)}, {"finger", sineOf(4000.0, 0.5, false)}});
    };
    const std::string numbers = " palm_loss=20 palm_damp=400 palm_damp_freq=400";
    const auto after = [](const audio::SfzBank& bank, std::uint8_t palm,
                          std::uint8_t mute = 0) { // 50 to 60 ms on
        const auto sound = bank.sound(kBarGuitar, 48000);
        audio::NoteStrike note(69, 127, mute > 0 ? audio::Touch::PalmMute : audio::Touch::Normal, 1,
                               audio::Attack::Auto, 0, 7);
        note.palm = mute;
        std::vector<float> out(9600);
        sound->noteOn(note);
        sound->render(out);
        const double before = levelOf(std::span(out).subspan(4800));
        note.palm = palm;
        sound->noteOff(note);
        out.assign(2880, 0.0f);
        sound->render(out);
        return 20.0 * std::log10(levelOf(std::span(out).subspan(2400)) / before);
    };
    const double low = after(*bankWith(numbers, 100.0), 100);
    const double high = after(*bankWith(numbers, 4000.0), 100);
    CHECK_THAT(low, Catch::Matchers::WithinAbs(-34.0, 5.0)); // 620 dB a second
    CHECK(high < low - 15.0);
    CHECK(after(*bankWith(numbers, 100.0), 0) > -8.0); // the finger, over it
    // It is heard as it lands, unless it was there since the stroke.
    const std::string lands = "\n<global>\n<region> sample=finger trigger=release sw_lokey=10 "
                              "sw_hikey=24 sw_last=10 sw_label=HandDown sw_default=24";
    CHECK(after(*bankWith(numbers + lands, 100.0), 100) > low + 15.0);
    CHECK(after(*bankWith(numbers + lands, 100.0), 100, 50) < low + 1.0);
    CHECK_THAT(after(*bankWith(numbers + lands, 100.0), 0),
               Catch::Matchers::WithinAbs(after(*bankWith(numbers, 100.0), 0), 0.1));
    CHECK_FALSE(
        bankWith(numbers + lands, 100.0)->techniques().of(core::Technique::PalmMute).found());
    // One hand lands on a whole chord.
    const auto chord = [&](std::vector<int> strings) {
        const auto sound =
            bankWith(" volume=-140" + numbers + lands, 100.0)->sound(kBarGuitar, 48000);
        for (const bool stop : {false, true}) {
            for (const int string : strings) {
                auto note = struckOn(string, string, false);
                note.palm = stop ? 100 : 0;
                stop ? sound->noteOff(note) : sound->noteOn(note);
            }
        }
        std::vector<float> out(2400);
        sound->render(out);
        return levelOf(out);
    };
    CHECK(chord({5}) > 0.01);
    CHECK_THAT(chord({5, 6}), Catch::Matchers::WithinRel(chord({5}), 0.01));
    // A bank that does not say what a palm takes ends its notes as it did.
    CHECK(after(*bankWith("", 100.0), 100) == after(*bankWith("", 100.0), 0));
}

TEST_CASE("SFZ: the finger is not heard as a ghost note takes its string", "[audio][sfz]") {
    const auto hushed = [](const core::Song& song) {
        const audio::Sequence sequence(song);
        std::vector<bool> out;
        for (const auto& event : sequence.events()) {
            if (event.kind == audio::EventKind::NoteOff) {
                out.push_back(event.note.hushed);
            }
        }
        return out;
    };
    using Told = std::vector<bool>;
    auto song = slideSong(5, 5, core::SlideOut::None);
    CHECK(hushed(song) == Told{false, false});
    auto& beats = song.track(0).staff(0).measure(0).voices.at(0).beats;
    beats[1].notes[0].effects.ghost = true;
    CHECK(hushed(song) == Told{true, false});
    // Also of the string a note was hammered on to.
    beats.insert(
        beats.begin() + 1,
        slideSong(5, 7, core::SlideOut::None).track(0).staff(0).measure(0).voices.at(0).beats[0]);
    beats[1].notes[0].effects.legatoFromPrevious = true;
    CHECK(hushed(song) == Told{true, false});
    // After a rest it is no longer there to cover.
    beats[1].notes.clear();
    CHECK(hushed(song) == Told{false, false});

    // The noise is not heard, and the note after it is struck as loud as it would have been.
    const auto bank = barBank("<global> amp_random=12 pitch_keycenter=69 ampeg_release=0.001\n"
                              "<region> sample=string\n"
                              "<region> sample=string trigger=release loop_mode=one_shot\n",
                              {{"string", sineOf(440.0, 0.2, false)}});
    const auto played = [&](bool hush) {
        const auto sound = bank->sound(kBarGuitar, 48000);
        auto note = struckOn(1, 7, false);
        sound->noteOn(note);
        note.hushed = hush;
        std::vector<float> noise(19200);
        sound->render(std::span(noise).first(2400));
        sound->noteOff(note);
        sound->render(noise);
        sound->noteOn(struckOn(1, 8, false));
        std::vector<float> after(2400);
        sound->render(after);
        return std::pair(levelOf(std::span(noise).subspan(2400, 2400)), after);
    };
    const auto [loud, next] = played(false);
    const auto [hushedNoise, same] = played(true);
    CHECK(loud > 0.1);
    CHECK(hushedNoise < 1e-6);
    CHECK(next == same);
}

// Its level each millisecond, of its first note's.
std::vector<float> levels(const core::Song& song, const std::shared_ptr<const audio::SfzBank>& bank,
                          double from = 0.0) {
    const audio::Sequence sequence(song);
    audio::OfflineRenderer renderer(song, sequence,
                                    {.sampleRate = 32000,
                                     .tail = 0,
                                     .bank = bank,
                                     .range = std::pair(from, 1.5),
                                     .master = false});
    const auto stereo = renderer.renderRest();
    std::vector<float> out;
    for (std::size_t at = 0; at < stereo.size(); at += std::size_t{2} * 32) {
        out.push_back(stereo[at]);
    }
    return out;
}

TEST_CASE("Fretted playback times the drags of a slide by the note it goes to", "[audio][sfz]") {
    using audio::detail::dragStarts;
    using Starts = std::vector<std::int64_t>;
    CHECK(dragStarts(4, 25, 0, 1000, 0, 1000) == Starts{648, 756, 860, 960});
    CHECK(dragStarts(4, 75, 0, 1000, 0, 1000) == Starts{780, 844, 904, 960});
    CHECK(dragStarts(4, 120, 0, 1000, 0, 1000) == Starts{903, 922, 941, 960});
    CHECK(dragStarts(2, 25, 0, 1000, 0, 1000) == Starts{960});
    // Over half of the note it leaves, it goes faster, up to the fastest there is.
    CHECK(dragStarts(4, 25, 500, 1000, 0, 1000) == Starts{750, 822, 892, 960});
    CHECK(dragStarts(4, 75, 800, 1000, 0, 1000) == Starts{900, 920, 940, 960});
    CHECK(dragStarts(4, 75, 875, 1000, 0, 1000) == Starts{903, 922, 941, 960});
    CHECK(dragStarts(2, 25, 950, 1000, 0, 1000) == Starts{960});
    // Where not even that fits, the gaps shrink alike; with no room for the last, none.
    CHECK(dragStarts(3, 25, 940, 1000, 0, 1000) == Starts{940, 950, 960});
    CHECK(dragStarts(3, 25, 960, 1000, 0, 1000).empty());
    // The last comes before the rub of the note, when that starts sooner.
    CHECK(dragStarts(4, 75, 0, 1000, 48, 1000) == Starts{768, 832, 892, 948});
    CHECK(dragStarts(4, 75, 0, 1000, 30, 1000) == Starts{780, 844, 904, 960});
}

TEST_CASE("SFZ: a slide drags the finger over every fret on its way", "[audio][sfz]") {
    const auto bank = draggedBank();
    const auto near = [](float value, float wanted) {
        return std::abs(value - wanted) < 0.01f;
    };
    for (const bool down : {true, false}) {
        for (const auto slide : {core::SlideOut::Legato, core::SlideOut::Shift}) {
            const int from = down ? 10 : 2;
            const int to = down ? 6 : 6;
            const auto song = slideSong(from, to, slide);
            auto heard = levels(song, bank);
            const float full = heard.at(200);
            REQUIRE(full > 0.0f);
            for (float& level : heard) {
                level /= full;
            }
            const auto starts = audio::detail::dragStarts(4, 80, 0, 500, 0, 1000);
            REQUIRE(starts.size() == 4);
            CHECK(near(heard.at(static_cast<std::size_t>(starts[0]) - 2), 1.0f));
            float before = 1.0f;
            for (std::size_t k = 0; k < starts.size(); ++k) {
                const auto at = static_cast<std::size_t>(starts[k]);
                const int fret = from + ((down ? -1 : 1) * static_cast<int>(k + 1));
                const float own = 0.05f * static_cast<float>(fret);
                // Whole from its first frame, over the straight end of the last.
                CHECK(near(heard.at(at + 1), own + (before * 0.975f)));
                CHECK(near(heard.at(at + 20), own + (before * 0.5f)));
                CHECK(
                    near(heard.at(at + (k < 3 ? 42 : 39)), own + (k < 3 ? 0.0f : before / 40.0f)));
                before = own;
            }
            // The note it goes to: already there, or picked at its time.
            const float then = slide == core::SlideOut::Legato ? 0.3f : 1.0f;
            CHECK(near(heard.at(510), then));
            CHECK(near(heard.at(1400), then));
        }
    }
    // With `drag_follow` the string goes on as loud as it was, whatever level each fret has...
    const auto follows = [](int dB) {
        std::string text = "<control> label_cc20=StringNumber\n"
                           "<global> sw_lokey=17 sw_hikey=31 sw_default=24 locc20=1 hicc20=1 "
                           "group=1 off_by=1 off_mode=fast\n"
                           "<region> sample=flat volume=-20 sw_last=24 sw_label=Sustain\n";
        for (int fret = 1; fret < 12; ++fret) {
            text += std::format("<region> sample=flat key={} amplitude={} sw_last=17 "
                                "sw_label=DragDown drag_follow={}\n",
                                64 + fret, 5 * fret, dB);
        }
        auto program =
            audio::parseSfz(text, [](std::string_view) -> std::expected<std::string, std::string> {
                return std::unexpected(std::string("no includes"));
            });
        REQUIRE(program);
        const audio::MonoRecording flat{.frames = std::vector<float>(160000, 1.0f), .rate = 32000};
        const auto own =
            audio::SfzBank::fromSamples(*std::move(program), {{"flat", flat}}, "follows");
        REQUIRE(own);
        auto heard = levels(slideSong(10, 6, core::SlideOut::Legato), *own);
        const float full = heard.at(200);
        REQUIRE(full > 0.0f);
        for (float& level : heard) {
            level /= full;
        }
        return heard;
    };
    const auto kept = follows(40);
    for (std::size_t at = 200; at < 1400; ++at) {
        CAPTURE(at);
        CHECK(near(kept.at(at), 1.0f));
    }
    // ...but no softer than its own level less that: here 13 dB over what it was at fret 9, and
    // then as loud as that one.
    CHECK(near(follows(0).at(1400), 4.5f));

    // Started at the note it goes to, the slide's own sample plays it.
    const auto song = slideSong(10, 6, core::SlideOut::Legato);
    const float full = levels(song, bank).at(200);
    CHECK(near(levels(song, bank, 0.5).at(100) / full, 0.5f));
}

TEST_CASE("SFZ: a slide to a note picked again drags to its fret before the rub", "[audio][sfz]") {
    std::string text = "<control> label_cc20=StringNumber\n"
                       "<global> sw_lokey=17 sw_hikey=24 sw_default=24 amp_veltrack=0 "
                       "pitch_keytrack=0 locc20=1 hicc20=1 group=1 off_by=1 off_mode=fast\n"
                       "<region> sample=pluck offset=1600 sw_last=24 sw_label=Sustain\n"
                       "<region> sample=flat amplitude=50 sw_last=18 sw_label=DragUp\n";
    auto program =
        audio::parseSfz(text, [](std::string_view) -> std::expected<std::string, std::string> {
            return std::unexpected(std::string("no includes"));
        });
    REQUIRE(program);
    const audio::MonoRecording flat{.frames = std::vector<float>(64000, 1.0f), .rate = 32000};
    audio::MonoRecording pluck = flat;
    std::fill_n(pluck.frames.begin(), 1600, 0.1f); // 50 ms
    const auto bank = audio::SfzBank::fromSamples(*std::move(program),
                                                  {{"pluck", pluck}, {"flat", flat}}, "shift");
    REQUIRE(bank);
    const auto heard = levels(slideSong(4, 6, core::SlideOut::Shift), *bank);
    const float full = heard.at(200);
    REQUIRE(full > 0.0f);
    const auto near = [&](std::size_t at, float wanted) {
        return std::abs(heard.at(at) / full - wanted) < 0.03f;
    };
    CHECK(near(444, 1.0f));
    CHECK(near(449, 0.5f + (1.0f - 3.0f / 40.0f)));          // the drag, over the note it leaves
    CHECK(near(470, 0.25f + (1.0f - 24.0f / 40.0f) + 0.1f)); // both fall under the rub
    CHECK(near(496, 0.1f));
    CHECK(near(503, 1.0f));
}

TEST_CASE("SFZ: a note slides by itself to the next, under the finger's own noise",
          "[audio][sfz]") {
    // The noise of the finger on each fret but 11, 6 dB a second fainter as the note rings.
    std::string noises = "<group> locc20=1 hicc20=1 trigger=release rt_decay=6\n";
    for (const auto* const label : {"17 sw_label=DragDown", "18 sw_label=DragUp"}) {
        for (int fret = 1; fret < 11; ++fret) {
            noises += std::format("<region> sample=flat end=319 key={} amplitude={} sw_last={}\n",
                                  64 + fret, 2 * fret, label);
        }
    }
    const auto bank = draggedBank(noises);
    using Told = std::vector<std::tuple<std::int64_t, int, bool>>; // when, to where, the finger
    const auto told = [&](const core::Song& song) {
        const audio::Sequence sequence(song);
        auto events = audio::detail::eventsByTrack(sequence, 1, 1000);
        const auto sound = bank->sound(song.track(0).instrument(), 1000);
        audio::detail::dragSlides(song, sequence, 0, events.front(), *sound, 1000);
        Told out;
        for (const auto& event : events.front()) {
            if (event.kind == audio::EventKind::Pitch) {
                out.emplace_back(event.frame, event.cents, event.note.slideIn);
            }
        }
        return out;
    };
    constexpr auto kShift = core::SlideOut::Shift;
    // 45 ms on each fret, the last one too; the finger is heard 12 ms before it.
    CHECK(told(slideSong(9, 7, kShift)) ==
          Told{{398, -100, true}, {406, -100, false}, {443, -200, true}, {451, -200, false}});
    CHECK(told(slideSong(5, 6, kShift)) == Told{{443, 100, true}, {451, 100, false}});
    // In no more than half of the note: seven frets in 250 ms.
    const auto quick = told(slideSong(9, 2, kShift));
    REQUIRE(quick.size() == 14);
    CHECK(std::get<0>(quick.front()) == 238);
    // To one that is not picked again it drags, with no noise.
    constexpr auto kLegato = core::SlideOut::Legato;
    CHECK(told(slideSong(9, 7, kLegato)) == Told{{460, -200, false}});
    // Over a fret without its noise it drags as ever.
    CHECK(told(slideSong(10, 11, kShift)) == Told{{460, 100, false}});
    CHECK(told(slideSong(10, 11, kLegato)) == Told{{460, 100, false}});

    // The string goes on at its level, and the finger is on it for its 10 ms alone.
    const auto heard = levels(slideSong(9, 7, kShift), bank);
    const float full = heard.at(200);
    REQUIRE(full > 0.0f);
    const auto near = [&](std::size_t at, double wanted) {
        return std::abs(static_cast<double>(heard.at(at) / full) - wanted) < 0.004;
    };
    CHECK(near(396, 1.0));
    CHECK(near(402, 1.0 + (0.16 * std::pow(10.0, -6.0 * 0.398 / 20.0))));
    CHECK(near(430, 1.0));
    CHECK(near(447, 1.0 + (0.14 * std::pow(10.0, -6.0 * 0.443 / 20.0))));
    CHECK(near(490, 1.0));
    CHECK(near(700, 1.0));
}

TEST_CASE("SFZ: a drag goes on in step with the string where the finger's noise is apart",
          "[audio][sfz]") {
    const auto wave = [](double phase) {
        audio::MonoRecording made{.frames = std::vector<float>(48000), .rate = 48000};
        for (std::size_t i = 0; i < made.frames.size(); ++i) {
            made.frames[i] = static_cast<float>(std::sin(
                (2.0 * std::numbers::pi * 440.0 * static_cast<double>(i) / 48000.0) + phase));
        }
        return made;
    };
    // The lowest level of the 40 ms in which the note left falls under the drag, of the note's.
    const auto lowest = [&](double phase, std::string_view noise) {
        auto program = audio::parseSfz(
            std::format("<control> label_cc20=StringNumber\n"
                        "<global> sw_lokey=17 sw_hikey=31 sw_default=24 locc20=1 hicc20=1 "
                        "group=1 off_by=1 off_mode=fast\n"
                        "<region> sample=picked sw_last=24 sw_label=Sustain pitch_keycenter=69\n"
                        "<region> sample=dragged key=70 sw_last=18 sw_label=DragUp\n{}",
                        noise),
            [](std::string_view) -> std::expected<std::string, std::string> {
                return std::unexpected(std::string("no includes"));
            });
        REQUIRE(program);
        const auto bank = audio::SfzBank::fromSamples(
            *std::move(program), {{"picked", wave(0.0)}, {"dragged", wave(phase)}}, "one string");
        REQUIRE(bank);
        const core::Instrument guitar{.kind = core::InstrumentKind::Fretted, .midiProgram = 27};
        const auto sound = (*bank)->sound(guitar, 48000);
        audio::NoteStrike note(69, 127, audio::Touch::Normal, 1, audio::Attack::Auto, 0, 7);
        const auto level = [](std::span<const float> frames) {
            double power = 0.0;
            for (const float value : frames) {
                power += static_cast<double>(value) * static_cast<double>(value);
            }
            return std::sqrt(power);
        };
        std::vector<float> out(4800);
        sound->noteOn(note);
        sound->render(out);
        const double before = level(std::span(out).last(218)); // two periods
        std::ranges::fill(out, 0.0f);
        note.slideJoin = true;
        sound->drag(note, 100.0);
        sound->render(out);
        double least = 10.0;
        for (std::size_t from = 0; from + 218 <= out.size(); from += 109) {
            least = std::min(least, level(std::span(out).subspan(from, 218)) / before);
        }
        return least;
    };
    constexpr std::string_view kNoise =
        "<region> sample=picked key=70 sw_last=18 sw_label=DragUp trigger=release amplitude=1\n";
    for (const double phase : {0.0, 1.0, std::numbers::pi, 5.0}) {
        CAPTURE(phase);
        CHECK(lowest(phase, kNoise) > 0.97);
    }
    CHECK(lowest(std::numbers::pi, "") < 0.2); // as ever where there is none
}

TEST_CASE("Fretted playback drags only where the library has every fret of the way",
          "[audio][sfz]") {
    const auto bank = draggedBank();
    const auto drags = [&](const core::Song& song) {
        const audio::Sequence sequence(song);
        auto events = audio::detail::eventsByTrack(sequence, 1, 48000);
        const auto sound = bank->sound(song.track(0).instrument(), 48000);
        audio::detail::dragSlides(song, sequence, 0, events.front(), *sound, 48000);
        CHECK(std::ranges::is_sorted(events.front(), {}, &audio::detail::FrameEvent::frame));
        int count = 0;
        int glides = 0;
        for (const auto& event : events.front()) {
            const bool pitch = event.kind == audio::EventKind::Pitch;
            count += pitch && event.note.slideJoin ? 1 : 0;
            glides += pitch && !event.note.slideJoin ? 1 : 0;
        }
        return std::pair(count, glides);
    };
    using Counts = std::pair<int, int>;
    constexpr auto kLegato = core::SlideOut::Legato;
    CHECK(drags(slideSong(10, 6, kLegato)) == Counts{4, 0});
    CHECK(drags(slideSong(10, 8, kLegato)) == Counts{1, 0});
    CHECK(drags(slideSong(6, 7, core::SlideOut::Shift)) == Counts{1, 0});
    CHECK(drags(slideSong(3, 0, kLegato)) == Counts{0, 1});  // the open string has none
    CHECK(drags(slideSong(9, 12, kLegato)) == Counts{0, 1}); // nor fret 12
    CHECK(drags(slideSong(6, 6, kLegato)) == Counts{0, 0});

    auto bent = slideSong(10, 6, kLegato);
    auto& voice = bent.track(0).staff(0).measure(0).voices.at(0);
    voice.beats[0].notes[0].effects.bend =
        core::BendCurve({{.position = 0, .cents = 0}, {.position = 50, .cents = 100}});
    CHECK(drags(bent).first == 0);

    // A note tied on slides as the whole chain, with its vibrato up to there.
    auto tied = slideSong(10, 6, kLegato);
    auto& beats = tied.track(0).staff(0).measure(0).voices.at(0).beats;
    beats.insert(beats.begin(), beats.front());
    beats[0].notes[0].effects.slideOut = core::SlideOut::None;
    beats[0].notes[0].effects.vibrato = core::Vibrato::Slight;
    beats[1].notes[0].effects.tiedFromPrevious = true;
    beats[2].duration = core::Duration(core::NoteValue::Quarter);
    const auto [count, glides] = drags(tied);
    CHECK(count == 4);
    CHECK(glides > 4);
}

// A string that sounds each way at a level of its own: picked at full level,
// hammered on at half, pulled off at a quarter, down to the open string but not
// up to it, dead at a tenth and, when named, scraped with the pick at 0.7.
std::shared_ptr<const audio::SfzBank> handBank(bool scrapes) {
    auto program = audio::parseSfz(
        std::string("<control> label_cc20=StringNumber\n"
                    "<global> sw_lokey=24 sw_hikey=29 sw_default=24 amp_veltrack=0 hikey=88 "
                    "ampeg_release=0.001\n"
                    "<region> sample=flat sw_last=24 sw_label=Sustain\n"
                    "<region> sample=flat amplitude=10 sw_last=26 sw_label=Dead\n"
                    "<region> sample=flat amplitude=50 lokey=65 sw_last=28 sw_label=HammerOn\n"
                    "<region> sample=flat amplitude=25 lokey=64 sw_last=29 sw_label=PullOff\n"
                    "<region> sample=flat amplitude=70 key=101 sw_last=24") +
            (scrapes ? " region_label=PickScrape\n" : "\n"),
        [](std::string_view) -> std::expected<std::string, std::string> {
            return std::unexpected(std::string("no includes"));
        });
    REQUIRE(program);
    const audio::MonoRecording flat{.frames = std::vector<float>(160000, 1.0f), .rate = 32000};
    const auto bank = audio::SfzBank::fromSamples(*std::move(program), {{"flat", flat}}, "hand");
    REQUIRE(bank);
    return *bank;
}

// What the engine tells the sound of the only track.
std::vector<audio::detail::FrameEvent> told(const core::Song& song,
                                            const std::shared_ptr<const audio::SfzBank>& bank) {
    const audio::Sequence sequence(song);
    auto events = audio::detail::eventsByTrack(sequence, 1, 1000);
    const std::vector<std::shared_ptr<audio::TrackSound>> sounds{
        bank->sound(song.track(0).instrument(), 1000)};
    audio::detail::joinStrokes(song, sequence, events, sounds, 1000);
    return events.front();
}

core::NoteEffects& firstEffects(core::Song& song) {
    return song.track(0).staff(0).measure(0).voices.at(0).beats.at(0).notes.at(0).effects;
}

TEST_CASE("SFZ: a trill, a mordent and a turn are picked once and slurred", "[audio][sfz]") {
    using audio::EventKind;
    const auto bank = handBank(false);
    // The keys it hears, and whether each is picked.
    using Heard = std::vector<std::pair<int, bool>>;
    const auto heard = [&](const core::Song& song) {
        Heard keys;
        std::vector<std::pair<int, int>> held;
        for (const auto& event : told(song, bank)) {
            if (event.kind == EventKind::NoteOn || event.kind == EventKind::Legato) {
                const bool picked = event.kind == EventKind::NoteOn;
                keys.emplace_back(event.note.key + (picked ? 0 : event.cents / 100), picked);
                if (picked) {
                    held.emplace_back(event.note.key, event.note.id);
                }
            }
            if (event.kind == EventKind::NoteOff) {
                CHECK(std::erase(held, std::pair<int, int>(event.note.key, event.note.id)) == 1);
            }
        }
        CHECK(held.empty()); // every strike let go of once
        return keys;
    };
    // A quarter at fret 5 (key 69), then a half at fret 7.
    auto song = slideSong(5, 7, core::SlideOut::None);
    firstEffects(song).trill = {.semitones = 2, .speed = core::NoteValue::Sixteenth};
    CHECK(heard(song) == Heard{{69, true}, {71, false}, {69, false}, {71, false}, {71, true}});

    // Each at the level of its own sample, for 125 ms.
    const auto levelsOf = levels(song, bank);
    const float full = levelsOf.at(60);
    REQUIRE(full > 0.0f);
    const auto near = [&](std::size_t at, float wanted) {
        return std::abs((levelsOf.at(at) / full) - wanted) < 0.01f;
    };
    CHECK(near(185, 0.5f));
    CHECK(near(310, 0.25f));
    CHECK(near(435, 0.5f));
    CHECK(near(700, 1.0f));

    // What follows its last quick note is still about it.
    auto slurred = song;
    slurred.track(0).staff(0).measure(0).voices.at(0).beats.at(1).notes.at(0).effects = {
        .legatoFromPrevious = true};
    slurred.track(0).staff(0).measure(0).voices.at(0).beats.at(1).notes.at(0).position->fret = 9;
    slurred.track(0).staff(0).measure(0).voices.at(0).beats.at(1).notes.at(0).pitch =
        core::Pitch::fromMidi(73);
    CHECK(heard(slurred) == Heard{{69, true}, {71, false}, {69, false}, {71, false}, {73, false}});

    // So is every strike let go of when another voice strikes the string meanwhile.
    auto crossed = song;
    auto& staff = crossed.track(0).staff(0);
    staff.measure(0).voices.at(1).beats = {
        {.duration = core::Duration(core::NoteValue::ThirtySecond)},
        {.duration = core::Duration(core::NoteValue::Sixteenth),
         .notes = {staff.frettedNote(1, 12)}}};
    CHECK(heard(crossed) ==
          Heard{{69, true}, {76, true}, {71, true}, {69, false}, {71, false}, {71, true}});

    firstEffects(song).trill = {};
    firstEffects(song).ornament = core::Ornament::Turn;
    CHECK(heard(song) == Heard{{71, true}, {69, false}, {67, false}, {69, false}, {71, true}});
    firstEffects(song).ornament = core::Ornament::Mordent;
    CHECK(heard(song) == Heard{{69, true}, {67, false}, {69, false}, {71, true}});

    // Struck again where the hand or the library cannot slur it.
    const Heard struck{{69, true}, {71, true}, {69, true}, {71, true}, {71, true}};
    firstEffects(song) = {.trill = {.semitones = 2, .speed = core::NoteValue::Sixteenth}};
    auto muted = song;
    firstEffects(muted).palmMute = true;
    CHECK(heard(muted) == struck);
    auto bent = song;
    firstEffects(bent).bend =
        core::BendCurve({{.position = 0, .cents = 0}, {.position = 50, .cents = 100}});
    CHECK(heard(bent) == struck);
    auto dived = song;
    dived.track(0).staff(0).measure(0).voices.at(0).beats.at(0).effects.whammyBar =
        core::BendCurve({{.position = 0, .cents = 0}, {.position = 50, .cents = -100}});
    CHECK(heard(dived) == struck);
    // Pulled off to the open string, and struck where only a hammer-on is missing.
    auto open = slideSong(0, 7, core::SlideOut::None);
    firstEffects(open).trill = {.semitones = 2, .speed = core::NoteValue::Sixteenth};
    CHECK(heard(open) == Heard{{64, true}, {66, false}, {64, false}, {66, false}, {71, true}});
    auto below = slideSong(1, 7, core::SlideOut::None);
    firstEffects(below).trill = {.semitones = -2, .speed = core::NoteValue::Sixteenth};
    CHECK(heard(below) == Heard{{65, true}, {63, true}, {65, false}, {63, true}, {71, true}});
}

TEST_CASE("SFZ: a beat scraped with the pick is one scrape of the library", "[audio][sfz]") {
    using audio::EventKind;
    auto song = twoStrings(false, 27);
    auto& staff = song.track(0).staff(0);
    auto& beats = staff.measure(0).voices.at(0).beats;
    beats[0].notes.push_back(staff.frettedNote(2, 3));
    beats[0].effects.pickScrape = core::PickScrape::Up;
    for (auto& note : beats[0].notes) {
        note.effects.deadNote = true;
    }
    const auto strikes = [&](bool named) {
        std::vector<std::pair<int, audio::Touch>> keys;
        for (const auto& event : told(song, handBank(named))) {
            if (event.kind == EventKind::NoteOn) {
                keys.emplace_back(event.note.key, event.note.touch);
            }
        }
        return keys;
    };
    using Strikes = std::vector<std::pair<int, audio::Touch>>;
    CHECK(strikes(true) == Strikes{{101, audio::Touch::Normal}, {64, audio::Touch::Normal}});
    CHECK(strikes(false) ==
          Strikes{{62, audio::Touch::Dead}, {64, audio::Touch::Dead}, {64, audio::Touch::Normal}});
    const auto heard = levels(song, handBank(true));
    CHECK(std::abs((heard.at(500) / heard.at(1200)) - 0.7f) < 0.01f);
    const auto before = levels(song, handBank(false));
    CHECK(std::abs((before.at(500) / before.at(1200)) - 0.2f) < 0.01f);
}

TEST_CASE("SFZ: a note slid off goes fret by fret as it fades", "[audio][sfz]") {
    using Frets = std::vector<std::pair<std::int64_t, int>>; // the frame of each, and its fret
    const auto bank = draggedBank();
    const auto frets = [&](const core::Song& song) {
        Frets moves;
        for (const auto& event : told(song, bank)) {
            if (event.kind == audio::EventKind::Pitch) {
                CHECK(event.cents % 100 == 0);
                moves.emplace_back(event.frame, event.note.key + (event.cents / 100) - 64);
            }
        }
        return moves;
    };
    const auto song = slideSong(5, 7, core::SlideOut::Downwards);
    CHECK(frets(song) == Frets{{286, 4}, {341, 3}, {396, 2}, {451, 1}});
    CHECK(frets(slideSong(5, 7, core::SlideOut::Upwards)) ==
          Frets{{286, 6}, {341, 7}, {396, 8}, {451, 9}});
    // Farther from the nut the frets pass sooner, and only those the neck has.
    CHECK(frets(slideSong(10, 7, core::SlideOut::Downwards)).size() == 7);
    CHECK(frets(slideSong(10, 7, core::SlideOut::Upwards)) == Frets{{286, 11}});

    const auto heard = levels(song, bank);
    CHECK(std::abs((heard.at(270) / heard.at(200)) - 1.0f) < 0.01f);
    CHECK(std::abs((heard.at(461) / heard.at(200)) - 0.25f) < 0.02f);

    // One bent too glides as before.
    auto bent = song;
    firstEffects(bent).bend =
        core::BendCurve({{.position = 0, .cents = 0}, {.position = 50, .cents = 100}});
    const audio::Sequence sequence(bent);
    const auto what = [](const audio::detail::FrameEvent& event) {
        return std::tuple(event.frame, event.kind, event.note.key, int{event.cents});
    };
    CHECK(std::ranges::equal(
        told(bent, bank), audio::detail::eventsByTrack(sequence, 1, 1000).front(), {}, what, what));
}

TEST_CASE("SFZ: a note slid into is picked frets away and goes fret by fret", "[audio][sfz]") {
    using audio::EventKind;
    // Frame, key and whether it is picked, of what sounds until the second note.
    using Heard = std::vector<std::tuple<std::int64_t, int, bool>>;
    const auto bank = draggedBank();
    const auto heard = [&](const core::Song& song) {
        Heard keys;
        std::vector<std::pair<int, int>> held;
        for (const auto& event : told(song, bank)) {
            if (event.kind == EventKind::NoteOn) {
                keys.emplace_back(event.frame, event.note.key, true);
                held.emplace_back(event.note.key, event.note.id);
            } else if (event.kind == EventKind::NoteOff) {
                CHECK(std::erase(held, std::pair<int, int>(event.note.key, event.note.id)) == 1);
            } else {
                REQUIRE(!held.empty());
                CHECK(held.back() == std::pair<int, int>(event.note.key, event.note.id));
                CHECK(event.cents % 100 == 0);
                keys.emplace_back(event.frame, event.note.key + (event.cents / 100), false);
            }
        }
        CHECK(held.empty());
        keys.pop_back(); // the second note
        return keys;
    };
    auto song = slideSong(5, 7, core::SlideOut::None);
    firstEffects(song).slideIn = core::SlideIn::FromBelow;
    CHECK(heard(song) ==
          Heard{{0, 69, true}, {0, 66, false}, {35, 67, false}, {60, 68, false}, {85, 69, false}});
    firstEffects(song).slideIn = core::SlideIn::FromAbove;
    CHECK(heard(song) ==
          Heard{{0, 69, true}, {0, 72, false}, {35, 71, false}, {60, 70, false}, {85, 69, false}});

    // With the pick, the library's own stroke for it; with a finger, a plain note.
    CHECK(told(song, bank).front().note.slideIn);
    auto plucked = song;
    plucked.track(0).setPlayingStyle(core::PlayingStyle::Fingers);
    CHECK(!told(plucked, bank).front().note.slideIn);
    CHECK(heard(plucked) == heard(song));

    // Never from the open string.
    auto low = slideSong(2, 7, core::SlideOut::None);
    firstEffects(low).slideIn = core::SlideIn::FromBelow;
    CHECK(heard(low) == Heard{{0, 66, true}, {0, 65, false}, {35, 66, false}});

    // One moved in another way too glides as before.
    auto bent = song;
    firstEffects(bent).bend =
        core::BendCurve({{.position = 0, .cents = 0}, {.position = 50, .cents = 100}});
    const auto events = told(bent, bank);
    CHECK(events.front().note.key == 69);
    CHECK(events.front().note.slideIn);
}

TEST_CASE("SFZ: a library with the whole slide into a note plays it unmoved", "[audio][sfz]") {
    using audio::EventKind;
    const auto bank =
        draggedBank("<region> sample=flat amplitude=20 sw_last=19 sw_label=SlideInUp\n"
                    "<region> sample=flat amplitude=30 sw_last=20 sw_label=SlideInDown\n");
    const auto slid = [](int fret, core::SlideIn from, core::SlideOut off = core::SlideOut::None) {
        auto song = slideSong(fret, 7, off);
        firstEffects(song).slideIn = from;
        return song;
    };
    const float plain = levels(slideSong(5, 7, core::SlideOut::None), bank).at(200);
    const auto near = [](float value, float wanted) {
        return std::abs(value - wanted) < 0.01f;
    };
    // Fret 14 has no drag to go there with, and needs none.
    for (const int fret : {2, 5, 14}) {
        for (const auto from : {core::SlideIn::FromBelow, core::SlideIn::FromAbove}) {
            const auto song = slid(fret, from);
            CHECK(told(song, bank).size() == 4); // the two notes and their ends
            CHECK(near(levels(song, bank).at(200) / plain,
                       from == core::SlideIn::FromBelow ? 0.2f : 0.3f));
        }
    }

    // Slid off after it, the note still fades fret by fret.
    const auto both = slid(5, core::SlideIn::FromBelow, core::SlideOut::Downwards);
    for (const auto& event : told(both, bank)) {
        CHECK((event.kind == EventKind::NoteOn || !event.note.slideJoin));
    }
    const auto heard = levels(both, bank);
    CHECK(near(heard.at(200) / plain, 0.2f));
    CHECK(near(heard.at(461) / heard.at(200), 0.25f));

    // As before where the finger plucks, the note is too short or it would start
    // on the open string; then without the stroke of the slide.
    auto plucked = slid(5, core::SlideIn::FromBelow);
    plucked.track(0).setPlayingStyle(core::PlayingStyle::Fingers);
    auto brief = slid(5, core::SlideIn::FromBelow);
    brief.track(0).staff(0).measure(0).voices.at(0).beats[0].duration =
        core::Duration(core::NoteValue::Sixteenth);
    for (const auto& song : {plucked, brief, slid(1, core::SlideIn::FromBelow)}) {
        const auto events = told(song, bank);
        CHECK(!events.front().note.slideJoin);
        CHECK(std::ranges::any_of(events, [](const auto& event) {
            return event.kind == EventKind::Pitch && event.cents < 0;
        }));
        CHECK(near(levels(song, bank).at(50) / plain, 1.0f));
    }

    // Where the library has the finger's own, it plays that.
    const auto fingers =
        draggedBank("<region> sample=flat amplitude=20 hicc22=2 sw_last=19 sw_label=SlideInUp\n"
                    "<region> sample=flat amplitude=40 locc22=3 sw_last=19 sw_label=SlideInUp\n",
                    "label_cc22=Stroke");
    CHECK(near(levels(plucked, fingers).at(200) / plain, 0.4f));
    CHECK(near(levels(slid(5, core::SlideIn::FromBelow), fingers).at(200) / plain, 0.2f));

    // Struck again in the middle, it is not slid into again.
    audio::detail::HeldNotes held;
    held.follow(told(slid(5, core::SlideIn::FromBelow), bank).front());
    struct {
        std::vector<audio::NoteStrike> notes;
        void noteOn(audio::NoteStrike note) { notes.push_back(note); }
        void glide(audio::NoteStrike /*note*/, double /*cents*/, double /*seconds*/) {}
        void changeProgram(int /*program*/) {}
    } sound;
    held.strike(sound, false);
    REQUIRE(sound.notes.size() == 1);
    CHECK(!sound.notes.front().slideJoin);
}

TEST_CASE("SFZ: a library with the whole slide off a note goes on with it", "[audio][sfz]") {
    using audio::EventKind;
    const auto bank = draggedBank("<region> sample=flat amplitude=40 off_by=1 sw_last=21 "
                                  "sw_label=SlideOutDown\n"
                                  "<region> sample=flat amplitude=60 volume=-9 off_by=1 "
                                  "sw_last=23 sw_label=SlideOutUp\n");
    const auto near = [](float value, float wanted) {
        return std::abs(value - wanted) < 0.01f;
    };
    for (const auto way : {core::SlideOut::Downwards, core::SlideOut::Upwards}) {
        const bool down = way == core::SlideOut::Downwards;
        // Fret 14 has no drag to leave it with, and needs none.
        for (const int fret : {5, 14}) {
            const auto song = slideSong(fret, 7, way);
            const auto events = told(song, bank);
            const auto leaves =
                std::ranges::find(events, EventKind::Pitch, &audio::detail::FrameEvent::kind);
            REQUIRE(events.size() == 5); // the two notes and their ends, and it
            REQUIRE(leaves != events.end());
            CHECK(leaves->frame == 250); // half of the note, shorter than the slide
            CHECK(leaves->cents == (down ? -100 : 100));
            CHECK((leaves->note.slideOut && leaves->note.slideJoin));
            const auto heard = levels(song, bank);
            CHECK(near(heard.at(300) / heard.at(240), down ? 0.4f : 0.6f));
            CHECK(near(heard.at(490) / heard.at(300), 1.0f));
            CHECK(near(heard.at(560) / heard.at(240), 1.0f)); // the next note ends it
        }
    }

    // It rings on over a rest; the next stroke on another string (without samples here) ends it.
    for (const bool struck : {false, true}) {
        core::Song other = slideSong(5, 7, core::SlideOut::Downwards);
        auto& beats = other.track(0).staff(0).measure(0).voices[0].beats;
        if (struck) {
            beats[1].notes = {other.track(0).staff(0).frettedNote(4, 2)};
        } else {
            beats[1].notes.clear();
        }
        const auto heard = levels(other, bank);
        CHECK(near(heard.at(490) / heard.at(300), 1.0f));
        CHECK(near(heard.at(560) / heard.at(240), struck ? 0.0f : 0.4f));
    }

    // As loud as a softer note is, and off one slid into.
    const auto both =
        draggedBank("<region> sample=flat amplitude=20 sw_last=19 "
                    "sw_label=SlideInUp\n"
                    "<region> sample=flat off_by=1 sw_last=21 sw_label=SlideOutDown\n");
    auto song = slideSong(5, 7, core::SlideOut::Downwards);
    firstEffects(song).slideIn = core::SlideIn::FromBelow;
    const auto heard = levels(song, both);
    CHECK(near(heard.at(200) / heard.at(700), 0.2f));
    CHECK(near(heard.at(300) / heard.at(200), 1.0f));

    // Its wave goes on from the note's, whatever moment that is at.
    auto program = audio::parseSfz(
        "<control> label_cc20=StringNumber\n"
        "<global> sw_lokey=17 sw_hikey=31 sw_default=24 amp_veltrack=0 locc20=1 hicc20=1\n"
        "<region> sample=wave sw_last=24 sw_label=Sustain\n"
        "<region> sample=turned sw_last=21 sw_label=SlideOutDown\n",
        [](std::string_view) -> std::expected<std::string, std::string> {
            return std::unexpected(std::string("no includes"));
        });
    REQUIRE(program);
    audio::MonoRecording wave{.frames = std::vector<float>(64000), .rate = 32000};
    audio::MonoRecording turned = wave;
    for (std::size_t i = 0; i < wave.frames.size(); ++i) {
        const double turn = 2.0 * std::numbers::pi * 261.6256 * static_cast<double>(i) / 32000.0;
        wave.frames[i] = static_cast<float>(std::sin(turn));
        turned.frames[i] = static_cast<float>(-0.3 * std::sin(turn));
    }
    const auto waves = audio::SfzBank::fromSamples(*std::move(program),
                                                   {{"wave", wave}, {"turned", turned}}, "waves");
    REQUIRE(waves);
    song = slideSong(5, 7, core::SlideOut::Downwards);
    const audio::Sequence sequence(song);
    audio::OfflineRenderer renderer(
        song, sequence, {.sampleRate = 48000, .tail = 0, .bank = *waves, .master = false});
    const auto stereo = renderer.renderRest();
    float least = 1.0f;
    float most = 0.0f;
    for (std::size_t from = 9600; from < 21600; from += 240) { // 5 ms, a period and more
        float top = 0.0f;
        for (std::size_t i = from; i < from + 240; ++i) {
            top = std::max(top, std::abs(stereo[2 * i]));
        }
        least = std::min(least, top);
        most = std::max(most, top);
    }
    CHECK(least > 0.94f * most);
}

TEST_CASE("SFZ: a player who strays from the score slides and slurs all the same",
          "[audio][sfz][human]") {
    using audio::EventKind;
    constexpr const char* kSlurs = "<region> sample=flat sw_last=28 sw_label=HammerOn\n"
                                   "<region> sample=flat sw_last=29 sw_label=PullOff\n";
    const auto bank = draggedBank(kSlurs);
    const auto whole = draggedBank(
        std::string(kSlurs) + "<region> sample=flat sw_last=19 sw_label=SlideInUp offset=1000\n"
                              "<region> sample=flat sw_last=21 sw_label=SlideOutDown\n");
    // The strikes, the slurred notes and the drags the engine plays a song with, and
    // the force written for each.
    using Heard = std::vector<std::tuple<EventKind, int, int, int>>;
    const auto played = [](const core::Song& song,
                           const std::shared_ptr<const audio::SfzBank>& from) {
        const audio::Sequence sequence(song);
        const auto made = audio::detail::makeTracks(
            song, sequence, {.sampleRate = 48000},
            [&](std::size_t /*track*/, const core::Instrument& instrument,
                const std::vector<int>& /*programs*/) {
                return std::shared_ptr<audio::TrackSound>(from->sound(instrument, 48000));
            });
        Heard found;
        for (const auto& [frame, glide, cents, note, kind] : made.tracks.at(0).events) {
            const bool struck = kind == EventKind::NoteOn; // its cents are how early it comes
            if (struck || kind == EventKind::Legato ||
                (kind == EventKind::Pitch && note.slideJoin)) {
                found.emplace_back(kind, note.key, struck ? 0 : cents,
                                   note.written > 0 ? note.written : note.velocity);
            }
        }
        return found;
    };
    std::vector<core::Song> songs;
    for (int fret = 3; fret < 9; ++fret) {
        for (const auto slide : {core::SlideOut::Legato, core::SlideOut::Shift,
                                 core::SlideOut::Downwards, core::SlideOut::None}) {
            songs.push_back(slideSong(fret, fret == 6 ? 3 : 6, slide));
        }
        firstEffects(songs.back()).slideIn = core::SlideIn::FromBelow;
        songs.push_back(slideSong(fret, 10, core::SlideOut::None));
        firstEffects(songs.back()).trill = {.semitones = 2, .speed = core::NoteValue::Sixteenth};
    }
    std::size_t joined = 0;
    std::size_t dragged = 0;
    for (core::Song& song : songs) {
        for (const auto& from : {bank, whole}) {
            song.track(0).setHumanTouch(false);
            const Heard written = played(song, from);
            song.track(0).setHumanTouch(true);
            CHECK(played(song, from) == written);
            for (const auto& [kind, key, cents, force] : written) {
                joined += kind == EventKind::Legato ? 1U : 0U;
                dragged += kind == EventKind::Pitch ? 1U : 0U;
            }
        }
    }
    CHECK(joined > 20);
    CHECK(dragged > 20);
}
} // namespace
