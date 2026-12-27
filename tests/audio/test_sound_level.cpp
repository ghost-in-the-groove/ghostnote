// SPDX-License-Identifier: AGPL-3.0-or-later
// Every instrument as loud as the next, whatever its bank recorded it at
// (ADR-0506).
#include <ghostnote/audio/loudness.hpp>
#include <ghostnote/audio/sound_bank.hpp>
#include <ghostnote/audio/sound_level.hpp>
#include <ghostnote/audio/track_sound.hpp>
#include <ghostnote/core/instrument.hpp>

#include "counting_bank.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <numbers>
#include <span>
#include <string>
#include <thread>
#include <vector>

using Catch::Matchers::WithinAbs;
using ghostnote::audio::builtinBank;
using ghostnote::audio::InstrumentSound;
using ghostnote::audio::kDrivenLift;
using ghostnote::audio::kSoundLoudness;
using ghostnote::audio::levelledBank;
using ghostnote::audio::LoudnessMeter;
using ghostnote::audio::NoteRef;
using ghostnote::audio::NoteStrike;
using ghostnote::audio::SoundBank;
using ghostnote::audio::SoundChoice;
using ghostnote::audio::TrackSound;
using ghostnote::audio::test::CountingBank;
using ghostnote::core::Instrument;
using ghostnote::core::InstrumentKind;

namespace {

constexpr double kRate = 48'000.0;

// A 1 kHz tone at `level` while a note is held, over after `frames` of it.
class Tone final : public InstrumentSound {
public:
    Tone(float level, std::size_t frames) noexcept : level_(level), frames_(frames) {}

    void noteOn(NoteStrike /*note*/) noexcept override { left_ = frames_; }
    void noteOff(NoteRef /*note*/) noexcept override {}
    void glide(NoteRef /*note*/, double /*cents*/, double /*seconds*/) noexcept override {}
    void releaseAll() noexcept override { left_ = 0; }
    void reset() noexcept override { left_ = 0; }
    void setLevel(float gain) noexcept override { level_ *= gain; }
    [[nodiscard]] std::size_t activeVoices() const noexcept override { return left_ > 0 ? 1 : 0; }
    void render(std::span<float> out) noexcept override {
        for (float& sample : out) {
            if (left_ == 0) {
                return;
            }
            --left_;
            sample += level_ * static_cast<float>(
                                   std::sin(2.0 * std::numbers::pi * 1'000.0 * at_++ / kRate));
        }
    }

private:
    float level_;
    std::size_t frames_;
    std::size_t left_ = 0;
    double at_ = 0.0;
};

// Its instruments differ in level by their program: loud, faint, a click and
// silence; a driven one is ten times louder.
class ToneBank final : public SoundBank {
public:
    [[nodiscard]] SoundChoice choose(const Instrument& /*instrument*/) const override {
        SoundChoice choice{.name = "tone"};
        choice.drive.emplace();
        return choice;
    }
    [[nodiscard]] std::unique_ptr<TrackSound>
    make(const Instrument& instrument, double /*sampleRate*/, bool driven) const override {
        const float drive = driven ? 10.0f : 1.0f;
        switch (instrument.midiProgram) {
        case 0:
            return std::make_unique<Tone>(drive * 0.05f, 480'000);
        case 1:
            return std::make_unique<Tone>(drive * 0.001f, 480'000);
        case 2:
            return std::make_unique<Tone>(drive * 0.05f, 100);
        case 29:
        case 30:
            return std::make_unique<Tone>(drive * 0.01f, 480'000);
        default:
            return std::make_unique<Tone>(0.0f, 480'000);
        }
    }
};

struct Heard {
    double loudness = 0.0;
    float peak = 0.0f;
};

// What `bank` plays for `instrument`, struck once, as a track in the middle.
Heard heard(const SoundBank& bank, const Instrument& instrument, bool driven) {
    const auto sound = bank.make(instrument, kRate, driven);
    sound->noteOn(NoteStrike(60, 80));
    std::vector<float> left(48'000);
    std::vector<float> right(48'000);
    sound->renderStereo(left, right);
    std::vector<float> both;
    Heard result;
    for (std::size_t i = 0; i < left.size(); ++i) {
        both.push_back(2.0f * left[i]);
        both.push_back(2.0f * right[i]);
        result.peak = std::max(result.peak, std::abs(both.back()));
    }
    LoudnessMeter meter(kRate);
    meter.add(both);
    result.loudness = meter.integrated();
    return result;
}

} // namespace

TEST_CASE("Sound level: instruments recorded at any level play as loud", "[audio]") {
    const auto bank = levelledBank(std::make_shared<ToneBank>());
    for (const int program : {0, 1}) {
        for (const bool driven : {false, true}) {
            CAPTURE(program, driven);
            CHECK_THAT(heard(*bank, {.midiProgram = program}, driven).loudness,
                       WithinAbs(kSoundLoudness, 0.1));
        }
    }
}

TEST_CASE("Sound level: distorted guitars play their phrase louder", "[audio]") {
    const auto bank = levelledBank(std::make_shared<ToneBank>());
    for (const int program : {29, 30}) {
        CAPTURE(program);
        CHECK_THAT(heard(*bank, {.midiProgram = program}, true).loudness,
                   WithinAbs(kSoundLoudness + kDrivenLift, 0.1));
    }
}

TEST_CASE("Sound level: a click is raised to its peak alone and silence is left", "[audio]") {
    const auto bank = levelledBank(std::make_shared<ToneBank>());
    CHECK_THAT(20.0 * std::log10(static_cast<double>(heard(*bank, {.midiProgram = 2}, false).peak)),
               WithinAbs(-6.0, 0.1));
    CHECK(heard(*bank, {.midiProgram = 3}, false).peak == 0.0f);
}

TEST_CASE("Sound level: an instrument is measured once", "[audio]") {
    const auto counted = std::make_shared<CountingBank>();
    const auto bank = levelledBank(counted);
    (void)bank->make({.midiProgram = 30}, kRate, false);
    CHECK(counted->made() == 2); // the one measured and the one that plays
    (void)bank->make({.midiProgram = 30}, 44'100.0, false);
    CHECK(counted->made() == 3);
    (void)bank->make({.midiProgram = 40}, kRate, false);
    CHECK(counted->made() == 5);
    CHECK(bank->choose({.midiProgram = 30}).sources == counted->choose({}).sources);
}

TEST_CASE("Sound level: tracks made at once measure their instrument once", "[audio]") {
    const auto counted = std::make_shared<CountingBank>();
    const auto bank = levelledBank(counted);
    constexpr std::size_t kTracks = 8;
    std::vector<std::thread> threads;
    for (std::size_t i = 0; i < kTracks; ++i) {
        threads.emplace_back([&bank] { (void)bank->make({.midiProgram = 30}, kRate, false); });
    }
    for (std::thread& each : threads) {
        each.join();
    }
    CHECK(counted->made() == kTracks + 1);
}

TEST_CASE("Sound level: no bank is the built-in synthesizer, its instruments as loud", "[audio]") {
    const auto bank = levelledBank(nullptr);
    CHECK(bank->choose({}).name == builtinBank()->choose({}).name);
    // One held note against a whole phrase: near, not the same.
    for (const int program : {16, 48, 56, 73}) {
        CAPTURE(program);
        CHECK_THAT(heard(*bank, {.midiProgram = program}, true).loudness,
                   WithinAbs(kSoundLoudness, 4.0));
    }
}
