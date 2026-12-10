// SPDX-License-Identifier: AGPL-3.0-or-later
// An effect parameter's value as a person types it, and an effect put back
// to its defaults (ADR-0413).
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/effect_defaults.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/parameter_text.hpp>
#include <ghostnote/core/song.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cmath>
#include <cstddef>
#include <format>
#include <limits>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <vector>

using Catch::Approx;
using ghostnote::core::ChainPlace;
using ghostnote::core::CompressorParameter;
using ghostnote::core::DelayParameter;
using ghostnote::core::Effect;
using ghostnote::core::effectAtDefaults;
using ghostnote::core::EffectKind;
using ghostnote::core::EffectParameter;
using ghostnote::core::effectParameters;
using ghostnote::core::EqParameter;
using ghostnote::core::parseParameterValue;
using ghostnote::core::resetEffect;
using ghostnote::core::ReverbParameter;
using ghostnote::core::SaturationParameter;
using ghostnote::core::Song;
using ghostnote::core::UtilityParameter;
using ghostnote::core::ValueReading;

namespace {

const EffectParameter& parameterOf(EffectKind kind, std::size_t place) {
    return effectParameters(kind)[place];
}

std::optional<double> read(EffectKind kind, std::size_t place, std::string_view text,
                           const ValueReading& reading = {}) {
    return parseParameterValue(parameterOf(kind, place), text, reading);
}

} // namespace

TEST_CASE("core.parameter text: a level reads with or without its unit", "[core][effects]") {
    constexpr auto kGain = UtilityParameter::kGain;
    CHECK(read(EffectKind::Utility, kGain, "-6") == -6.0);
    CHECK(read(EffectKind::Utility, kGain, "-6 dB") == -6.0);
    CHECK(read(EffectKind::Utility, kGain, "+3.5dB") == 3.5);
    CHECK(read(EffectKind::Utility, kGain, " 2,5 DB ") == 2.5);
    CHECK(read(EffectKind::Utility, kGain,
               "\xE2\x88\x92"
               "12 dB") == -12.0); // a minus sign
    CHECK_FALSE(read(EffectKind::Utility, kGain, "loud"));
    CHECK_FALSE(read(EffectKind::Utility, kGain, "-6 Hz"));
    CHECK_FALSE(read(EffectKind::Utility, kGain, ""));
    CHECK_FALSE(read(EffectKind::Utility, kGain, "   "));
    // As written: out of the range, for the caller to clamp or refuse.
    CHECK(read(EffectKind::Utility, kGain, "99 dB") == 99.0);
}

TEST_CASE("core.parameter text: a share reads with or without its sign", "[core][effects]") {
    constexpr auto kWidth = UtilityParameter::kWidth;
    CHECK(read(EffectKind::Utility, kWidth, "50") == 50.0);
    CHECK(read(EffectKind::Utility, kWidth, "50%") == 50.0);
    CHECK(read(EffectKind::Utility, kWidth, "12.5 %") == 12.5);
    CHECK_FALSE(read(EffectKind::Utility, kWidth, "50 dB"));
}

TEST_CASE("core.parameter text: a frequency reads in Hz, in kHz or as a note", "[core][effects]") {
    const std::size_t frequency = EqParameter::of(0, EqParameter::kFrequency);
    CHECK(read(EffectKind::Equalizer, frequency, "2000") == 2000.0);
    CHECK(read(EffectKind::Equalizer, frequency, "2000 Hz") == 2000.0);
    CHECK(read(EffectKind::Equalizer, frequency, "2k") == 2000.0);
    CHECK(read(EffectKind::Equalizer, frequency, "2.5 kHz") == Approx(2500.0));
    CHECK(read(EffectKind::Equalizer, frequency, "A4") == Approx(440.0));
    CHECK(read(EffectKind::Equalizer, frequency, "a") == Approx(440.0)); // octave 4
    CHECK(read(EffectKind::Equalizer, frequency, "A3") == Approx(220.0));
    CHECK(read(EffectKind::Equalizer, frequency, "C4") == Approx(261.6256).epsilon(1e-6));
    CHECK(read(EffectKind::Equalizer, frequency, "C#3") == Approx(138.5913).epsilon(1e-6));
    CHECK(read(EffectKind::Equalizer, frequency, "Bb2") == Approx(116.5409).epsilon(1e-6));
    CHECK(read(EffectKind::Equalizer, frequency, "E-1") == Approx(10.30086).epsilon(1e-6));
    CHECK(read(EffectKind::Equalizer, frequency, "A4", {.a4 = 432.0}) == Approx(432.0));
    CHECK_FALSE(read(EffectKind::Equalizer, frequency, "H4"));
    CHECK_FALSE(read(EffectKind::Equalizer, frequency, "A4.5"));
    CHECK_FALSE(read(EffectKind::Equalizer, frequency, "2 ms"));
    // "Off" for a frequency whose least value is none.
    CHECK(read(EffectKind::Utility, UtilityParameter::kMonoBelow, "off") == 0.0);
    CHECK_FALSE(read(EffectKind::Equalizer, frequency, "off"));
}

TEST_CASE("core.parameter text: a time reads in ms, in s or as a note value", "[core][effects]") {
    constexpr auto kAttack = CompressorParameter::kAttack;
    CHECK(read(EffectKind::Compressor, kAttack, "10") == 10.0);
    CHECK(read(EffectKind::Compressor, kAttack, "10 ms") == 10.0);
    CHECK(read(EffectKind::Compressor, kAttack, "0.25 s") == Approx(250.0));
    constexpr auto kDecay = ReverbParameter::kDecay;
    CHECK(read(EffectKind::Reverb, kDecay, "1.8") == Approx(1.8));
    CHECK(read(EffectKind::Reverb, kDecay, "1.8 s") == Approx(1.8));
    CHECK(read(EffectKind::Reverb, kDecay, "800 ms") == Approx(0.8));
    // At 120 quarter notes a minute a whole note lasts 2 s.
    constexpr auto kTime = DelayParameter::kTime;
    CHECK(read(EffectKind::Delay, kTime, "1/8") == Approx(250.0));
    CHECK(read(EffectKind::Delay, kTime, "1/8.") == Approx(375.0));
    CHECK(read(EffectKind::Delay, kTime, "1/8..") == Approx(437.5));
    CHECK(read(EffectKind::Delay, kTime, "1/8t") == Approx(500.0 / 3.0));
    CHECK(read(EffectKind::Delay, kTime, "1/4", {.secondsPerWhole = 4.0}) == Approx(1000.0));
    CHECK(read(EffectKind::Reverb, kDecay, "1/2") == Approx(1.0));
    CHECK_FALSE(read(EffectKind::Delay, kTime, "1/0"));
    CHECK_FALSE(read(EffectKind::Delay, kTime, "1/8x"));
    CHECK_FALSE(read(EffectKind::Delay, kTime, "10 Hz"));
}

TEST_CASE("core.parameter text: a ratio, a Q, a switch and a choice", "[core][effects]") {
    constexpr auto kRatio = CompressorParameter::kRatio;
    CHECK(read(EffectKind::Compressor, kRatio, "4") == 4.0);
    CHECK(read(EffectKind::Compressor, kRatio, "4:1") == 4.0);
    CHECK(read(EffectKind::Compressor, kRatio, "4.0 : 1") == 4.0);
    constexpr double kInfinity = std::numeric_limits<double>::infinity();
    CHECK(read(EffectKind::Compressor, kRatio, "inf") == kInfinity);
    CHECK(read(EffectKind::Compressor, kRatio, "\xE2\x88\x9E:1") == kInfinity); // ∞:1
    const std::size_t q = EqParameter::of(0, EqParameter::kQ);
    CHECK(read(EffectKind::Equalizer, q, "Q 0.71") == Approx(0.71));
    CHECK(read(EffectKind::Equalizer, q, "2") == 2.0);
    constexpr auto kPhase = UtilityParameter::kPhase;
    CHECK(read(EffectKind::Utility, kPhase, "On") == 1.0);
    CHECK(read(EffectKind::Utility, kPhase, "off") == 0.0);
    CHECK(read(EffectKind::Utility, kPhase, "1") == 1.0);
    CHECK_FALSE(read(EffectKind::Utility, kPhase, "maybe"));
    constexpr auto kStyle = SaturationParameter::kStyle;
    CHECK(read(EffectKind::Saturation, kStyle, "tape") == 1.0);
    CHECK(read(EffectKind::Saturation, kStyle, "Clip") == 3.0);
    CHECK(read(EffectKind::Saturation, kStyle, "2") == 2.0);
    CHECK_FALSE(read(EffectKind::Saturation, kStyle, "9"));
    CHECK_FALSE(read(EffectKind::Saturation, kStyle, "fuzzy"));
    // A note value is one of the choices of a time's note.
    CHECK(read(EffectKind::Delay, DelayParameter::kTimeNote, "1/8.") ==
          static_cast<double>(ghostnote::core::TempoSync::DottedEighth));
    CHECK(read(EffectKind::Delay, DelayParameter::kTimeNote, "Off") == 0.0);
}

TEST_CASE("core.parameter text: every default reads back as written", "[core][effects]") {
    // Each parameter's default, written as a number, reads back to itself.
    for (std::size_t k = 0; k < ghostnote::core::kEnumCount<EffectKind>; ++k) {
        const auto kind = static_cast<EffectKind>(k);
        for (const EffectParameter& parameter : effectParameters(kind)) {
            INFO(ghostnote::core::nameOf(kind) << " " << parameter.name);
            const std::optional<double> read =
                parseParameterValue(parameter, std::format("{}", parameter.initial));
            REQUIRE(read);
            CHECK(*read == Approx(parameter.initial).margin(1e-6));
        }
    }
}

namespace {

Song songWithCompressor() {
    Song song;
    const auto* guitar = ghostnote::core::findInstrumentPreset("electric-guitar");
    REQUIRE(guitar != nullptr);
    song.addTrack(ghostnote::core::Track::fromPreset(*guitar));
    Effect compressor = Effect::of(EffectKind::Compressor);
    compressor.bypassed = true;
    compressor.values[CompressorParameter::kThreshold] = -30.0;
    compressor.values[CompressorParameter::kKnee] = 12.0;
    compressor.changes.push_back(
        {.measure = 0, .parameter = CompressorParameter::kMix, .value = 50.0});
    song.appendMeasures(1);
    song.setEffects(ChainPlace::ofTrack(0), {Effect::of(EffectKind::Utility), compressor});
    return song;
}

} // namespace

TEST_CASE("core.effect defaults: an effect is at its defaults by its values alone",
          "[core][effects]") {
    Effect effect = Effect::of(EffectKind::Compressor);
    effect.id = 7; // not Effect::of()'s, and still at its defaults
    effect.bypassed = true;
    CHECK(effectAtDefaults(effect));
    effect.values[CompressorParameter::kKnee] = 12.0;
    CHECK_FALSE(effectAtDefaults(effect));
    const std::array threshold = {CompressorParameter::kThreshold, CompressorParameter::kRatio};
    CHECK(effectAtDefaults(effect, threshold));
    const std::array knee = {CompressorParameter::kKnee};
    CHECK_FALSE(effectAtDefaults(effect, knee));
    const std::array missing = {std::size_t{999}};
    CHECK(effectAtDefaults(effect, missing));
}

TEST_CASE("core.effect defaults: a reset is one step that keeps the id, switch and changes",
          "[core][effects]") {
    Song song = songWithCompressor();
    const ChainPlace place = ChainPlace::ofTrack(0);
    const Effect before = song.effects(place)[1];

    // A section: only the knee.
    const std::array knee = {CompressorParameter::kKnee};
    std::unique_ptr<ghostnote::core::Command> section = resetEffect(song, place, 1, knee);
    REQUIRE(section);
    CHECK(section->name() == "Reset effect");
    section->apply(song);
    CHECK(song.effects(place)[1].values[CompressorParameter::kKnee] == 6.0);
    CHECK(song.effects(place)[1].values[CompressorParameter::kThreshold] == -30.0);
    section->revert(song);
    CHECK(song.effects(place)[1] == before);

    // The whole effect.
    std::unique_ptr<ghostnote::core::Command> all = resetEffect(song, place, 1);
    REQUIRE(all);
    all->apply(song);
    const Effect& reset = song.effects(place)[1];
    CHECK(effectAtDefaults(reset));
    CHECK(reset.id == before.id);
    CHECK(reset.bypassed);
    CHECK(reset.changes == before.changes);
    CHECK_FALSE(resetEffect(song, place, 1)); // nothing to do
    CHECK_FALSE(resetEffect(song, place, 0)); // a utility at its defaults
    CHECK_THROWS_AS(resetEffect(song, place, 2), std::out_of_range);
    const std::array missing = {std::size_t{999}};
    CHECK_THROWS_AS(resetEffect(song, place, 1, missing), std::out_of_range);
}
