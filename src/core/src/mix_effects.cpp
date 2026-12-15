// SPDX-License-Identifier: AGPL-3.0-or-later
// Mixing effects (ADR-0340): each kind's parameters, the checks a chain and a
// track's sends pass, and the edits of a chain.
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/edit_names.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/placed_changes.hpp>
#include <ghostnote/core/song.hpp>

#include "held_bytes.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <format>
#include <iterator>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>

namespace ghostnote::core {

namespace {

constexpr auto kUtility = std::to_array<EffectParameter>({
    {.name = "gain", .unit = ParameterUnit::Decibels, .min = -48.0, .max = 24.0, .initial = 0.0},
    {.name = "phase", .unit = ParameterUnit::Switch, .min = 0.0, .max = 1.0, .initial = 0.0},
    {.name = "mono", .unit = ParameterUnit::Switch, .min = 0.0, .max = 1.0, .initial = 0.0},
    {.name = "width", .unit = ParameterUnit::Percent, .min = 0.0, .max = 200.0, .initial = 100.0},
    {.name = "swap", .unit = ParameterUnit::Switch, .min = 0.0, .max = 1.0, .initial = 0.0},
    {.name = "mono-below", .unit = ParameterUnit::Hertz, .min = 0.0, .max = 500.0, .initial = 0.0},
});
static_assert(kUtility[UtilityParameter::kGain].name == "gain");
static_assert(kUtility[UtilityParameter::kPhase].name == "phase");
static_assert(kUtility[UtilityParameter::kMono].name == "mono");
static_assert(kUtility[UtilityParameter::kWidth].name == "width");
static_assert(kUtility[UtilityParameter::kSwap].name == "swap");
static_assert(kUtility[UtilityParameter::kMonoBelow].name == "mono-below");

// The equaliser (ADR-0341): its output, then each band's parameters, named
// "band<n>-<name>", then its warmth (ADR-0412) and its auto gain (ADR-0424).
using EqP = EqParameter;
constexpr std::size_t kEqSize = EqP::kAutoGain + 1;
constexpr auto kBandFields =
    std::to_array<std::string_view>({"shape", "frequency", "gain", "q", "slope", "bypass"});
static_assert(kBandFields.size() == EqP::kPerBand);

// The bands' parameter names, written at compile time.
struct BandNames {
    static constexpr std::size_t kLongest = 20; // "band23-frequency" and room
    std::array<std::array<char, kLongest>, EqP::kBands * EqP::kPerBand> text{};
    std::array<std::size_t, EqP::kBands * EqP::kPerBand> size{};
};

consteval BandNames makeBandNames() {
    BandNames names;
    for (std::size_t band = 0; band < EqP::kBands; ++band) {
        for (std::size_t field = 0; field < EqP::kPerBand; ++field) {
            const std::size_t i = (band * EqP::kPerBand) + field;
            std::size_t n = 0;
            const auto put = [&](char c) {
                names.text[i][n++] = c;
            };
            for (const char c : std::string_view("band")) {
                put(c);
            }
            if (band >= 10) {
                put(static_cast<char>('0' + (band / 10)));
            }
            put(static_cast<char>('0' + (band % 10)));
            put('-');
            for (const char c : kBandFields[field]) {
                put(c);
            }
            names.size[i] = n;
        }
    }
    return names;
}
constexpr BandNames kBandNames = makeBandNames();

consteval std::array<EffectParameter, kEqSize> makeEqualizer() {
    std::array<EffectParameter, kEqSize> parameters{};
    parameters[EqP::kOutput] = {
        .name = "output", .unit = ParameterUnit::Decibels, .min = -24.0, .max = 24.0};
    const auto& shapes = EnumNames<EqShape>::kNames;
    const auto& slopes = EnumNames<EqSlope>::kNames;
    for (std::size_t band = 0; band < EqP::kBands; ++band) {
        const auto named = [&](std::size_t field) {
            const std::size_t i = (band * EqP::kPerBand) + field;
            return std::string_view(kBandNames.text[i].data(), kBandNames.size[i]);
        };
        const auto at = [&](std::size_t field) -> EffectParameter& {
            return parameters[EqP::of(band, field)];
        };
        at(EqP::kShape) = {.name = named(EqP::kShape),
                           .unit = ParameterUnit::Choice,
                           .min = 0.0,
                           .max = static_cast<double>(shapes.size() - 1),
                           .choices = shapes};
        at(EqP::kFrequency) = {.name = named(EqP::kFrequency),
                               .unit = ParameterUnit::Hertz,
                               .min = 10.0,
                               .max = 22000.0,
                               .initial = 1000.0};
        at(EqP::kGain) = {
            .name = named(EqP::kGain), .unit = ParameterUnit::Decibels, .min = -30.0, .max = 30.0};
        at(EqP::kQ) = {.name = named(EqP::kQ),
                       .unit = ParameterUnit::Quality,
                       .min = 0.1,
                       .max = 40.0,
                       .initial = 0.707};
        at(EqP::kSlope) = {.name = named(EqP::kSlope),
                           .unit = ParameterUnit::Choice,
                           .min = 0.0,
                           .max = static_cast<double>(slopes.size() - 1),
                           .choices = slopes};
        at(EqP::kBypass) = {.name = named(EqP::kBypass), .unit = ParameterUnit::Switch};
    }
    parameters[EqP::kWarmth] = {
        .name = "warmth", .unit = ParameterUnit::Percent, .min = 0.0, .max = 100.0};
    parameters[EqP::kAutoGain] = {.name = "auto-gain", .unit = ParameterUnit::Switch};
    return parameters;
}
constexpr std::array<EffectParameter, kEqSize> kEqualizer = makeEqualizer();
static_assert(kEqualizer[EqP::of(23, EqP::kFrequency)].name == "band23-frequency");
static_assert(kEqualizer[EqP::of(0, EqP::kShape)].name == "band0-shape");
static_assert(kEqualizer[EqP::kOutput].name == "output");
static_assert(kEqualizer[EqP::kWarmth].name == "warmth");
static_assert(kEqualizer[EqP::kAutoGain].name == "auto-gain");

// The compressor (ADR-0343).
using CompP = CompressorParameter;
constexpr auto kCompressor = std::to_array<EffectParameter>({
    {.name = "threshold",
     .unit = ParameterUnit::Decibels,
     .min = -60.0,
     .max = 0.0,
     .initial = -18.0},
    {.name = "ratio",
     .unit = ParameterUnit::Ratio,
     .min = 1.0,
     .max = std::numeric_limits<double>::infinity(),
     .initial = 4.0},
    {.name = "attack",
     .unit = ParameterUnit::Milliseconds,
     .min = 0.0,
     .max = 300.0,
     .initial = 10.0},
    {.name = "release",
     .unit = ParameterUnit::Milliseconds,
     .min = 5.0,
     .max = 5000.0,
     .initial = 150.0},
    {.name = "knee", .unit = ParameterUnit::Decibels, .min = 0.0, .max = 24.0, .initial = 6.0},
    {.name = "range", .unit = ParameterUnit::Decibels, .min = 0.0, .max = 60.0, .initial = 60.0},
    {.name = "mix", .unit = ParameterUnit::Percent, .min = 0.0, .max = 100.0, .initial = 100.0},
    {.name = "makeup", .unit = ParameterUnit::Decibels, .min = -24.0, .max = 24.0},
    {.name = "auto-makeup", .unit = ParameterUnit::Switch},
    {.name = "link", .unit = ParameterUnit::Percent, .min = 0.0, .max = 100.0, .initial = 100.0},
    {.name = "sidechain-hp", .unit = ParameterUnit::Hertz, .min = 0.0, .max = 1000.0},
    {.name = "auto-release", .unit = ParameterUnit::Percent, .min = 0.0, .max = 100.0},
    {.name = "character",
     .unit = ParameterUnit::Choice,
     .min = 0.0,
     .max = static_cast<double>(EnumNames<CompressorCharacter>::kNames.size() - 1),
     .choices = EnumNames<CompressorCharacter>::kNames},
    {.name = "hold", .unit = ParameterUnit::Milliseconds, .min = 0.0, .max = 500.0},
    {.name = "lookahead", .unit = ParameterUnit::Milliseconds, .min = 0.0, .max = 10.0},
    {.name = "oversample", .unit = ParameterUnit::Switch},
    // ADR-0412.
    {.name = "colour",
     .unit = ParameterUnit::Choice,
     .min = 0.0,
     .max = static_cast<double>(kEnumCount<EffectColour> - 1),
     .choices = EnumNames<EffectColour>::kNames},
    {.name = "colour-drive",
     .unit = ParameterUnit::Decibels,
     .min = 0.0,
     .max = 24.0,
     .initial = 6.0},
    {.name = "colour-place",
     .unit = ParameterUnit::Choice,
     .min = 0.0,
     .max = static_cast<double>(kEnumCount<ColourPlace> - 1),
     .choices = EnumNames<ColourPlace>::kNames},
    {.name = "colour-link",
     .unit = ParameterUnit::Percent,
     .min = 0.0,
     .max = 100.0,
     .initial = 100.0},
    {.name = "listen", .unit = ParameterUnit::Switch},
});
static_assert(kCompressor[CompP::kThreshold].name == "threshold");
static_assert(kCompressor[CompP::kRatio].name == "ratio");
static_assert(kCompressor[CompP::kAttack].name == "attack");
static_assert(kCompressor[CompP::kRelease].name == "release");
static_assert(kCompressor[CompP::kKnee].name == "knee");
static_assert(kCompressor[CompP::kRange].name == "range");
static_assert(kCompressor[CompP::kMix].name == "mix");
static_assert(kCompressor[CompP::kMakeup].name == "makeup");
static_assert(kCompressor[CompP::kAutoMakeup].name == "auto-makeup");
static_assert(kCompressor[CompP::kLink].name == "link");
static_assert(kCompressor[CompP::kSidechainHp].name == "sidechain-hp");
static_assert(kCompressor[CompP::kAutoRelease].name == "auto-release");
static_assert(kCompressor[CompP::kCharacter].name == "character");
static_assert(kCompressor[CompP::kHold].name == "hold");
static_assert(kCompressor[CompP::kLookahead].name == "lookahead");
static_assert(kCompressor[CompP::kOversample].name == "oversample");
static_assert(kCompressor[CompP::kColour].name == "colour");
static_assert(kCompressor[CompP::kColourDrive].name == "colour-drive");
static_assert(kCompressor[CompP::kColourPlace].name == "colour-place");
static_assert(kCompressor[CompP::kColourLink].name == "colour-link");
static_assert(kCompressor[CompP::kListen].name == "listen");
static_assert(kCompressor.size() == CompP::kListen + 1);

// The saturation (ADR-0344).
using SatP = SaturationParameter;
constexpr auto kSaturation = std::to_array<EffectParameter>({
    {.name = "drive", .unit = ParameterUnit::Decibels, .min = 0.0, .max = 48.0, .initial = 12.0},
    {.name = "style",
     .unit = ParameterUnit::Choice,
     .min = 0.0,
     .max = static_cast<double>(kEnumCount<SaturationStyle> - 1),
     .choices = EnumNames<SaturationStyle>::kNames},
    {.name = "clean",
     .unit = ParameterUnit::Choice,
     .min = 0.0,
     .max = static_cast<double>(kEnumCount<SaturationClean> - 1),
     .choices = EnumNames<SaturationClean>::kNames},
    {.name = "tone", .unit = ParameterUnit::Percent, .min = -100.0, .max = 100.0, .initial = 0.0},
    {.name = "mix", .unit = ParameterUnit::Percent, .min = 0.0, .max = 100.0, .initial = 100.0},
    {.name = "output", .unit = ParameterUnit::Decibels, .min = -24.0, .max = 24.0, .initial = 0.0},
    {.name = "match", .unit = ParameterUnit::Switch, .min = 0.0, .max = 1.0, .initial = 1.0},
    {.name = "oversampling",
     .unit = ParameterUnit::Choice,
     .min = 0.0,
     .max = static_cast<double>(kEnumCount<Oversampling> - 1),
     .choices = EnumNames<Oversampling>::kNames},
    // ADR-0425.
    {.name = "low-cut", .unit = ParameterUnit::Hertz, .min = 0.0, .max = 1000.0, .initial = 0.0},
    {.name = "high-cut",
     .unit = ParameterUnit::Hertz,
     .min = 1000.0,
     .max = SatP::kNoHighCut,
     .initial = SatP::kNoHighCut},
    {.name = "dynamics",
     .unit = ParameterUnit::Percent,
     .min = -100.0,
     .max = 100.0,
     .initial = 0.0},
    {.name = "bands",
     .unit = ParameterUnit::Choice,
     .min = 0.0,
     .max = static_cast<double>(kEnumCount<SaturationBands> - 1),
     .choices = EnumNames<SaturationBands>::kNames},
    {.name = "low-split",
     .unit = ParameterUnit::Hertz,
     .min = 40.0,
     .max = 1000.0,
     .initial = 250.0},
    {.name = "high-split",
     .unit = ParameterUnit::Hertz,
     .min = 1000.0,
     .max = 12000.0,
     .initial = 3000.0},
    {.name = "low-drive",
     .unit = ParameterUnit::Decibels,
     .min = 0.0,
     .max = 48.0,
     .initial = 12.0},
    {.name = "low-style",
     .unit = ParameterUnit::Choice,
     .min = 0.0,
     .max = static_cast<double>(kEnumCount<SaturationStyle> - 1),
     .choices = EnumNames<SaturationStyle>::kNames},
    {.name = "high-drive",
     .unit = ParameterUnit::Decibels,
     .min = 0.0,
     .max = 48.0,
     .initial = 12.0},
    {.name = "high-style",
     .unit = ParameterUnit::Choice,
     .min = 0.0,
     .max = static_cast<double>(kEnumCount<SaturationStyle> - 1),
     .choices = EnumNames<SaturationStyle>::kNames},
    {.name = "solo",
     .unit = ParameterUnit::Choice,
     .min = 0.0,
     .max = static_cast<double>(kEnumCount<SaturationSolo> - 1),
     .choices = EnumNames<SaturationSolo>::kNames},
    {.name = "low-mute", .unit = ParameterUnit::Switch},
    {.name = "mid-mute", .unit = ParameterUnit::Switch},
    {.name = "high-mute", .unit = ParameterUnit::Switch},
});
static_assert(kSaturation[SatP::kDrive].name == "drive");
static_assert(kSaturation[SatP::kStyle].name == "style");
static_assert(kSaturation[SatP::kClean].name == "clean");
static_assert(kSaturation[SatP::kTone].name == "tone");
static_assert(kSaturation[SatP::kMix].name == "mix");
static_assert(kSaturation[SatP::kOutput].name == "output");
static_assert(kSaturation[SatP::kMatch].name == "match");
static_assert(kSaturation[SatP::kOversampling].name == "oversampling");
static_assert(kSaturation[SatP::kLowCut].name == "low-cut");
static_assert(kSaturation[SatP::kHighCut].name == "high-cut");
static_assert(kSaturation[SatP::kDynamics].name == "dynamics");
static_assert(kSaturation[SatP::kBands].name == "bands");
static_assert(kSaturation[SatP::kLowSplit].name == "low-split");
static_assert(kSaturation[SatP::kHighSplit].name == "high-split");
static_assert(kSaturation[SatP::kLowDrive].name == "low-drive");
static_assert(kSaturation[SatP::kLowStyle].name == "low-style");
static_assert(kSaturation[SatP::kHighDrive].name == "high-drive");
static_assert(kSaturation[SatP::kHighStyle].name == "high-style");
static_assert(kSaturation[SatP::kSolo].name == "solo");
static_assert(kSaturation[SatP::kLowMute].name == "low-mute");
static_assert(kSaturation[SatP::kMidMute].name == "mid-mute");
static_assert(kSaturation[SatP::kHighMute].name == "high-mute");
static_assert(kSaturation.size() == SatP::kCount);

// The drive pedals (ADR-0411).
using PedalP = DrivePedalParameter;
constexpr auto kOverdrive = std::to_array<EffectParameter>({
    {.name = "drive", .unit = ParameterUnit::Decibels, .min = 0.0, .max = 48.0, .initial = 12.0},
    {.name = "tone", .unit = ParameterUnit::Percent, .min = -100.0, .max = 100.0, .initial = 0.0},
    {.name = "level", .unit = ParameterUnit::Decibels, .min = -24.0, .max = 24.0, .initial = 0.0},
});
constexpr auto kDistortion = std::to_array<EffectParameter>({
    {.name = "drive", .unit = ParameterUnit::Decibels, .min = 0.0, .max = 48.0, .initial = 24.0},
    {.name = "tone", .unit = ParameterUnit::Percent, .min = -100.0, .max = 100.0, .initial = 0.0},
    {.name = "level", .unit = ParameterUnit::Decibels, .min = -24.0, .max = 24.0, .initial = 0.0},
});
constexpr auto kFuzz = std::to_array<EffectParameter>({
    {.name = "drive", .unit = ParameterUnit::Decibels, .min = 0.0, .max = 48.0, .initial = 30.0},
    {.name = "tone", .unit = ParameterUnit::Percent, .min = -100.0, .max = 100.0, .initial = 0.0},
    {.name = "level", .unit = ParameterUnit::Decibels, .min = -24.0, .max = 24.0, .initial = 0.0},
    {.name = "starve", .unit = ParameterUnit::Percent, .min = 0.0, .max = 100.0, .initial = 0.0},
});
static_assert(kOverdrive[PedalP::kDrive].name == "drive");
static_assert(kOverdrive[PedalP::kTone].name == "tone");
static_assert(kOverdrive[PedalP::kLevel].name == "level");
static_assert(kFuzz[PedalP::kStarve].name == "starve");

// The amp (ADR-0416).
using AmpP = AmpParameter;
constexpr auto kAmp = std::to_array<EffectParameter>({
    {.name = "gain", .unit = ParameterUnit::Percent, .min = 0.0, .max = 100.0, .initial = 50.0},
    {.name = "bass", .unit = ParameterUnit::Percent, .min = 0.0, .max = 100.0, .initial = 50.0},
    {.name = "middle", .unit = ParameterUnit::Percent, .min = 0.0, .max = 100.0, .initial = 50.0},
    {.name = "treble", .unit = ParameterUnit::Percent, .min = 0.0, .max = 100.0, .initial = 50.0},
    {.name = "presence", .unit = ParameterUnit::Percent, .min = 0.0, .max = 100.0, .initial = 30.0},
    {.name = "master", .unit = ParameterUnit::Decibels, .min = -24.0, .max = 24.0, .initial = 0.0},
    {.name = "voicing",
     .unit = ParameterUnit::Choice,
     .min = 0.0,
     .max = static_cast<double>(kEnumCount<AmpVoicing> - 1),
     .initial = static_cast<double>(AmpVoicing::Crunch),
     .choices = EnumNames<AmpVoicing>::kNames},
});
static_assert(kAmp[AmpP::kGain].name == "gain");
static_assert(kAmp[AmpP::kBass].name == "bass");
static_assert(kAmp[AmpP::kMiddle].name == "middle");
static_assert(kAmp[AmpP::kTreble].name == "treble");
static_assert(kAmp[AmpP::kPresence].name == "presence");
static_assert(kAmp[AmpP::kMaster].name == "master");
static_assert(kAmp[AmpP::kVoicing].name == "voicing");

// The modulation kinds (ADR-0426).
using ChoP = ChorusParameter;
using FlaP = FlangerParameter;
using PhaP = PhaserParameter;
using TreP = TremoloParameter;
constexpr EffectParameter kRateHz(double initial, double min = 0.02, double max = 10.0) {
    return {
        .name = "rate", .unit = ParameterUnit::Hertz, .min = min, .max = max, .initial = initial};
}
constexpr EffectParameter kRateNote = {.name = "rate-note",
                                       .unit = ParameterUnit::Choice,
                                       .min = 0.0,
                                       .max = static_cast<double>(kEnumCount<TempoSync> - 1),
                                       .initial = static_cast<double>(TempoSync::Off),
                                       .choices = EnumNames<TempoSync>::kNames};
constexpr EffectParameter kPercent(const char* name, double initial, double min = 0.0,
                                   double max = 100.0) {
    return {
        .name = name, .unit = ParameterUnit::Percent, .min = min, .max = max, .initial = initial};
}
constexpr EffectParameter kMilliseconds(const char* name, double initial, double min, double max) {
    return {.name = name,
            .unit = ParameterUnit::Milliseconds,
            .min = min,
            .max = max,
            .initial = initial};
}
constexpr auto kChorus = std::to_array<EffectParameter>({
    kRateHz(0.8, 0.05),
    kRateNote,
    kPercent("depth", 50.0),
    kMilliseconds("delay", 15.0, 5.0, 40.0),
    kPercent("width", 100.0),
    kPercent("mix", 50.0),
});
constexpr auto kFlanger = std::to_array<EffectParameter>({
    kRateHz(0.3),
    kRateNote,
    kPercent("depth", 70.0),
    kMilliseconds("delay", 2.0, 0.2, 10.0),
    kPercent("feedback", 50.0, -95.0, 95.0),
    kPercent("width", 100.0),
    kPercent("mix", 50.0),
});
constexpr auto kPhaser = std::to_array<EffectParameter>({
    kRateHz(0.5),
    kRateNote,
    kPercent("depth", 70.0),
    {.name = "stages",
     .unit = ParameterUnit::Choice,
     .min = 0.0,
     .max = static_cast<double>(kEnumCount<PhaserStages> - 1),
     .initial = static_cast<double>(PhaserStages::Four),
     .choices = EnumNames<PhaserStages>::kNames},
    kPercent("feedback", 40.0, -95.0, 95.0),
    {.name = "vibe", .unit = ParameterUnit::Switch, .min = 0.0, .max = 1.0, .initial = 0.0},
    kPercent("width", 100.0),
    kPercent("mix", 50.0),
});
constexpr auto kTremolo = std::to_array<EffectParameter>({
    kRateHz(5.0, 0.1, 20.0),
    kRateNote,
    kPercent("depth", 50.0),
    {.name = "shape",
     .unit = ParameterUnit::Choice,
     .min = 0.0,
     .max = static_cast<double>(kEnumCount<TremoloShape> - 1),
     .initial = static_cast<double>(TremoloShape::Sine),
     .choices = EnumNames<TremoloShape>::kNames},
    kPercent("width", 0.0),
});
static_assert(kChorus[ChoP::kMix].name == "mix");
static_assert(kFlanger[FlaP::kFeedback].name == "feedback");
static_assert(kPhaser[PhaP::kVibe].name == "vibe");
static_assert(kTremolo[TreP::kShape].name == "shape");

// The rotary speaker (ADR-0428).
using RotP = RotaryParameter;
constexpr auto kRotary = std::to_array<EffectParameter>({
    {.name = "speed",
     .unit = ParameterUnit::Choice,
     .min = 0.0,
     .max = static_cast<double>(kEnumCount<RotarySpeed> - 1),
     .initial = static_cast<double>(RotarySpeed::Slow),
     .choices = EnumNames<RotarySpeed>::kNames},
    {.name = "slow", .unit = ParameterUnit::Hertz, .min = 0.1, .max = 2.0, .initial = 0.7},
    {.name = "fast", .unit = ParameterUnit::Hertz, .min = 3.0, .max = 10.0, .initial = 6.0},
    {.name = "ramp", .unit = ParameterUnit::Seconds, .min = 0.1, .max = 6.0, .initial = 1.0},
    {.name = "crossover",
     .unit = ParameterUnit::Hertz,
     .min = 200.0,
     .max = 1500.0,
     .initial = 800.0},
    kPercent("depth", 100.0),
    {.name = "balance", .unit = ParameterUnit::Decibels, .min = -12.0, .max = 12.0, .initial = 0.0},
    kPercent("width", 100.0),
    kPercent("mix", 100.0),
});
static_assert(kRotary[RotP::kMix].name == "mix");

// The wah (ADR-0431). The sweep's ends are those Dunlop publishes for the
// Cry Baby GCB95, 350 Hz to 2.2 kHz; the Q of the inductor circuit is set by
// a 33 k resistor, about 5 at its centre.
using WahP = WahParameter;
constexpr auto kWah = std::to_array<EffectParameter>({
    {.name = "mode",
     .unit = ParameterUnit::Choice,
     .min = 0.0,
     .max = static_cast<double>(kEnumCount<WahMode> - 1),
     .initial = static_cast<double>(WahMode::Pedal),
     .choices = EnumNames<WahMode>::kNames},
    kPercent("position", 50.0),
    {.name = "low", .unit = ParameterUnit::Hertz, .min = 200.0, .max = 800.0, .initial = 350.0},
    {.name = "high", .unit = ParameterUnit::Hertz, .min = 1000.0, .max = 4000.0, .initial = 2200.0},
    {.name = "resonance", .unit = ParameterUnit::Quality, .min = 1.0, .max = 12.0, .initial = 5.0},
    kPercent("sensitivity", 50.0),
    {.name = "attack",
     .unit = ParameterUnit::Milliseconds,
     .min = 1.0,
     .max = 100.0,
     .initial = 5.0},
    {.name = "release",
     .unit = ParameterUnit::Milliseconds,
     .min = 10.0,
     .max = 1000.0,
     .initial = 150.0},
    {.name = "lag", .unit = ParameterUnit::Milliseconds, .min = 0.0, .max = 200.0, .initial = 20.0},
    kPercent("mix", 100.0),
});
static_assert(kWah[WahP::kMix].name == "mix");

// The volume pedal (ADR-0430).
using VolP = VolumeParameter;
constexpr auto kVolume = std::to_array<EffectParameter>({
    kPercent("position", 100.0),
    {.name = "taper",
     .unit = ParameterUnit::Choice,
     .min = 0.0,
     .max = static_cast<double>(kEnumCount<VolumeTaper> - 1),
     .initial = static_cast<double>(VolumeTaper::Audio),
     .choices = EnumNames<VolumeTaper>::kNames},
});
static_assert(kVolume[VolP::kTaper].name == "taper");

// The octaver and the whammy pedal (ADR-0410, section 7): layers of the
// notes, two octaves either way at most (BendCurve::kMaxCents).
constexpr EffectParameter kInterval(const char* name, double initial) {
    return {.name = name,
            .unit = ParameterUnit::Semitones,
            .min = -24.0,
            .max = 24.0,
            .initial = initial};
}
using OctP = OctaverParameter;
constexpr auto kOctaver = std::to_array<EffectParameter>({
    kPercent("dry", 100.0),
    kInterval("first", -12.0),
    kPercent("first-level", 100.0),
    kInterval("second", -24.0),
    kPercent("second-level", 0.0),
});
static_assert(kOctaver[OctP::kSecondLevel].name == "second-level");
using WhaP = WhammyParameter;
constexpr auto kWhammy = std::to_array<EffectParameter>({
    kInterval("heel", 0.0),
    kInterval("toe", 12.0),
    kPercent("position", 100.0),
    kPercent("level", 100.0),
    kPercent("dry", 0.0),
});
static_assert(kWhammy[WhaP::kDry].name == "dry");

// The reverb (ADR-0345).
using RevP = ReverbParameter;
constexpr auto kReverb = std::to_array<EffectParameter>({
    {.name = "type",
     .unit = ParameterUnit::Choice,
     .min = 0.0,
     .max = static_cast<double>(kEnumCount<ReverbType> - 1),
     .initial = static_cast<double>(ReverbType::Hall),
     .choices = EnumNames<ReverbType>::kNames},
    {.name = "space", .unit = ParameterUnit::Percent, .min = 0.0, .max = 100.0, .initial = 50.0},
    {.name = "decay", .unit = ParameterUnit::Seconds, .min = 0.1, .max = 20.0, .initial = 1.8},
    {.name = "pre-delay",
     .unit = ParameterUnit::Milliseconds,
     .min = 0.0,
     .max = 500.0,
     .initial = 10.0},
    {.name = "pre-delay-note",
     .unit = ParameterUnit::Choice,
     .min = 0.0,
     .max = static_cast<double>(kEnumCount<TempoSync> - 1),
     .choices = EnumNames<TempoSync>::kNames},
    {.name = "brightness",
     .unit = ParameterUnit::Percent,
     .min = 0.0,
     .max = 100.0,
     .initial = 70.0},
    {.name = "distance", .unit = ParameterUnit::Percent, .min = 0.0, .max = 100.0, .initial = 30.0},
    {.name = "width", .unit = ParameterUnit::Percent, .min = 0.0, .max = 100.0, .initial = 100.0},
    {.name = "low-cut", .unit = ParameterUnit::Hertz, .min = 0.0, .max = 1000.0, .initial = 100.0},
    {.name = "high-cut",
     .unit = ParameterUnit::Hertz,
     .min = 1000.0,
     .max = 20000.0,
     .initial = 20000.0},
    {.name = "low-decay",
     .unit = ParameterUnit::Percent,
     .min = 25.0,
     .max = 200.0,
     .initial = 120.0},
    {.name = "high-decay",
     .unit = ParameterUnit::Percent,
     .min = 10.0,
     .max = 150.0,
     .initial = 60.0},
    {.name = "low-crossover",
     .unit = ParameterUnit::Hertz,
     .min = 50.0,
     .max = 1000.0,
     .initial = 250.0},
    {.name = "high-crossover",
     .unit = ParameterUnit::Hertz,
     .min = 1000.0,
     .max = 16000.0,
     .initial = 4000.0},
    {.name = "modulation",
     .unit = ParameterUnit::Percent,
     .min = 0.0,
     .max = 100.0,
     .initial = 50.0},
    {.name = "mix", .unit = ParameterUnit::Percent, .min = 0.0, .max = 100.0, .initial = 100.0},
});
static_assert(kReverb[RevP::kType].name == "type");
static_assert(kReverb[RevP::kSpace].name == "space");
static_assert(kReverb[RevP::kDecay].name == "decay");
static_assert(kReverb[RevP::kPreDelay].name == "pre-delay");
static_assert(kReverb[RevP::kPreDelayNote].name == "pre-delay-note");
static_assert(kReverb[RevP::kBrightness].name == "brightness");
static_assert(kReverb[RevP::kDistance].name == "distance");
static_assert(kReverb[RevP::kWidth].name == "width");
static_assert(kReverb[RevP::kLowCut].name == "low-cut");
static_assert(kReverb[RevP::kHighCut].name == "high-cut");
static_assert(kReverb[RevP::kLowDecay].name == "low-decay");
static_assert(kReverb[RevP::kHighDecay].name == "high-decay");
static_assert(kReverb[RevP::kLowCrossover].name == "low-crossover");
static_assert(kReverb[RevP::kHighCrossover].name == "high-crossover");
static_assert(kReverb[RevP::kModulation].name == "modulation");
static_assert(kReverb[RevP::kMix].name == "mix");
static_assert(kReverb.size() == RevP::kMix + 1);

// The delay (ADR-0346).
using DelP = DelayParameter;
constexpr auto kDelay = std::to_array<EffectParameter>({
    {.name = "time",
     .unit = ParameterUnit::Milliseconds,
     .min = 1.0,
     .max = 2000.0,
     .initial = 375.0},
    {.name = "time-note",
     .unit = ParameterUnit::Choice,
     .min = 0.0,
     .max = static_cast<double>(kEnumCount<TempoSync> - 1),
     .initial = static_cast<double>(TempoSync::DottedEighth),
     .choices = EnumNames<TempoSync>::kNames},
    {.name = "feedback", .unit = ParameterUnit::Percent, .min = 0.0, .max = 95.0, .initial = 35.0},
    {.name = "mode",
     .unit = ParameterUnit::Choice,
     .min = 0.0,
     .max = static_cast<double>(kEnumCount<DelayMode> - 1),
     .initial = static_cast<double>(DelayMode::Stereo),
     .choices = EnumNames<DelayMode>::kNames},
    {.name = "low-cut", .unit = ParameterUnit::Hertz, .min = 0.0, .max = 2000.0, .initial = 200.0},
    {.name = "high-cut",
     .unit = ParameterUnit::Hertz,
     .min = 1000.0,
     .max = 20000.0,
     .initial = 6000.0},
    {.name = "width", .unit = ParameterUnit::Percent, .min = 0.0, .max = 100.0, .initial = 100.0},
    {.name = "mix", .unit = ParameterUnit::Percent, .min = 0.0, .max = 100.0, .initial = 100.0},
    {.name = "character",
     .unit = ParameterUnit::Choice,
     .min = 0.0,
     .max = static_cast<double>(kEnumCount<DelayCharacter> - 1),
     .initial = static_cast<double>(DelayCharacter::Clean),
     .choices = EnumNames<DelayCharacter>::kNames},
    {.name = "drive", .unit = ParameterUnit::Decibels, .min = 0.0, .max = 24.0, .initial = 6.0},
    {.name = "wow", .unit = ParameterUnit::Percent, .min = 0.0, .max = 100.0, .initial = 0.0},
    {.name = "glide",
     .unit = ParameterUnit::Milliseconds,
     .min = 0.0,
     .max = 1000.0,
     .initial = 0.0},
    {.name = "duck", .unit = ParameterUnit::Decibels, .min = 0.0, .max = 24.0, .initial = 0.0},
    {.name = "release",
     .unit = ParameterUnit::Milliseconds,
     .min = 10.0,
     .max = 2000.0,
     .initial = 250.0},
});
static_assert(kDelay[DelP::kTime].name == "time");
static_assert(kDelay[DelP::kTimeNote].name == "time-note");
static_assert(kDelay[DelP::kFeedback].name == "feedback");
static_assert(kDelay[DelP::kMode].name == "mode");
static_assert(kDelay[DelP::kLowCut].name == "low-cut");
static_assert(kDelay[DelP::kHighCut].name == "high-cut");
static_assert(kDelay[DelP::kWidth].name == "width");
static_assert(kDelay[DelP::kMix].name == "mix");
static_assert(kDelay[DelP::kCharacter].name == "character");
static_assert(kDelay[DelP::kDrive].name == "drive");
static_assert(kDelay[DelP::kWow].name == "wow");
static_assert(kDelay[DelP::kGlide].name == "glide");
static_assert(kDelay[DelP::kDuck].name == "duck");
static_assert(kDelay[DelP::kRelease].name == "release");
static_assert(kDelay.size() == DelP::kRelease + 1);

// The transient shaper (ADR-0349).
using TsP = TransientShaperParameter;
constexpr auto kTransientShaper = std::to_array<EffectParameter>({
    {.name = "attack", .unit = ParameterUnit::Decibels, .min = -24.0, .max = 24.0, .initial = 0.0},
    {.name = "sustain", .unit = ParameterUnit::Decibels, .min = -24.0, .max = 24.0, .initial = 0.0},
    {.name = "speed", .unit = ParameterUnit::Percent, .min = 25.0, .max = 400.0, .initial = 100.0},
    {.name = "link", .unit = ParameterUnit::Percent, .min = 0.0, .max = 100.0, .initial = 100.0},
    {.name = "clip", .unit = ParameterUnit::Switch, .min = 0.0, .max = 1.0, .initial = 0.0},
    {.name = "output", .unit = ParameterUnit::Decibels, .min = -24.0, .max = 24.0, .initial = 0.0},
    {.name = "mix", .unit = ParameterUnit::Percent, .min = 0.0, .max = 100.0, .initial = 100.0},
    {.name = "lows", .unit = ParameterUnit::Hertz, .min = 0.0, .max = 500.0, .initial = 0.0},
});
static_assert(kTransientShaper.size() == TsP::kLows + 1);
static_assert(kTransientShaper[TsP::kLows].name == "lows");
static_assert(kTransientShaper[TsP::kAttack].name == "attack");
static_assert(kTransientShaper[TsP::kSustain].name == "sustain");
static_assert(kTransientShaper[TsP::kSpeed].name == "speed");
static_assert(kTransientShaper[TsP::kLink].name == "link");
static_assert(kTransientShaper[TsP::kClip].name == "clip");
static_assert(kTransientShaper[TsP::kOutput].name == "output");
static_assert(kTransientShaper[TsP::kMix].name == "mix");

// The limiter (ADR-0348).
using LimP = LimiterParameter;
constexpr auto kLimiter = std::to_array<EffectParameter>({
    {.name = "gain", .unit = ParameterUnit::Decibels, .min = -12.0, .max = 24.0, .initial = 0.0},
    {.name = "ceiling", .unit = ParameterUnit::Decibels, .min = -24.0, .max = 0.0, .initial = -1.0},
    {.name = "release",
     .unit = ParameterUnit::Milliseconds,
     .min = 1.0,
     .max = 1000.0,
     .initial = 100.0},
    {.name = "auto-release", .unit = ParameterUnit::Switch, .initial = 1.0},
    {.name = "true-peak", .unit = ParameterUnit::Switch, .initial = 1.0},
});
static_assert(kLimiter[LimP::kGain].name == "gain");
static_assert(kLimiter[LimP::kCeiling].name == "ceiling");
static_assert(kLimiter[LimP::kRelease].name == "release");
static_assert(kLimiter[LimP::kAutoRelease].name == "auto-release");
static_assert(kLimiter[LimP::kTruePeak].name == "true-peak");
static_assert(kLimiter.size() == LimP::kTruePeak + 1);

// Multiband dynamics (ADR-0389): each band's curve as the compressor's, a
// gentle one by default, halfway deep.
using MbP = MultibandParameter;
constexpr EffectParameter bandThreshold(std::string_view name) {
    return {
        .name = name, .unit = ParameterUnit::Decibels, .min = -60.0, .max = 0.0, .initial = -24.0};
}
constexpr EffectParameter bandRatio(std::string_view name) {
    return {.name = name,
            .unit = ParameterUnit::Ratio,
            .min = 1.0,
            .max = std::numeric_limits<double>::infinity(),
            .initial = 3.0};
}
constexpr EffectParameter bandGain(std::string_view name) {
    return {.name = name, .unit = ParameterUnit::Decibels, .min = -24.0, .max = 24.0};
}
constexpr auto kMultiband = std::to_array<EffectParameter>({
    {.name = "bands",
     .unit = ParameterUnit::Choice,
     .min = 0.0,
     .max = 1.0,
     .initial = 1.0,
     .choices = EnumNames<MultibandBands>::kNames},
    {.name = "low-crossover",
     .unit = ParameterUnit::Hertz,
     .min = 40.0,
     .max = 1000.0,
     .initial = 150.0},
    {.name = "high-crossover",
     .unit = ParameterUnit::Hertz,
     .min = 1000.0,
     .max = 12000.0,
     .initial = 2500.0},
    {.name = "depth", .unit = ParameterUnit::Percent, .min = 0.0, .max = 100.0, .initial = 50.0},
    {.name = "attack",
     .unit = ParameterUnit::Milliseconds,
     .min = 0.0,
     .max = 300.0,
     .initial = 10.0},
    {.name = "release",
     .unit = ParameterUnit::Milliseconds,
     .min = 5.0,
     .max = 5000.0,
     .initial = 150.0},
    bandThreshold("low-threshold"),
    bandRatio("low-ratio"),
    bandGain("low-gain"),
    bandThreshold("mid-threshold"),
    bandRatio("mid-ratio"),
    bandGain("mid-gain"),
    bandThreshold("high-threshold"),
    bandRatio("high-ratio"),
    bandGain("high-gain"),
    {.name = "mix", .unit = ParameterUnit::Percent, .min = 0.0, .max = 100.0, .initial = 100.0},
});
static_assert(kMultiband[MbP::kBands].name == "bands");
static_assert(kMultiband[MbP::kLowCrossover].name == "low-crossover");
static_assert(kMultiband[MbP::kHighCrossover].name == "high-crossover");
static_assert(kMultiband[MbP::kDepth].name == "depth");
static_assert(kMultiband[MbP::kAttack].name == "attack");
static_assert(kMultiband[MbP::kRelease].name == "release");
static_assert(kMultiband[MbP::kLowThreshold].name == "low-threshold");
static_assert(kMultiband[MbP::kLowRatio].name == "low-ratio");
static_assert(kMultiband[MbP::kLowGain].name == "low-gain");
static_assert(kMultiband[MbP::kMidThreshold].name == "mid-threshold");
static_assert(kMultiband[MbP::kMidRatio].name == "mid-ratio");
static_assert(kMultiband[MbP::kMidGain].name == "mid-gain");
static_assert(kMultiband[MbP::kHighThreshold].name == "high-threshold");
static_assert(kMultiband[MbP::kHighRatio].name == "high-ratio");
static_assert(kMultiband[MbP::kHighGain].name == "high-gain");
static_assert(kMultiband[MbP::kMix].name == "mix");
static_assert(kMultiband.size() == MbP::kMix + 1);

// The cabinet (ADR-0410).
using CabP = CabinetParameter;
constexpr auto kCabinet = std::to_array<EffectParameter>({
    {.name = "blend", .unit = ParameterUnit::Percent, .min = 0.0, .max = 100.0, .initial = 50.0},
    {.name = "level", .unit = ParameterUnit::Decibels, .min = -24.0, .max = 24.0, .initial = 0.0},
});
static_assert(kCabinet[CabP::kBlend].name == "blend");
static_assert(kCabinet[CabP::kLevel].name == "level");

// The split and the mix (ADR-0410, section 2).
using SplitP = SplitParameter;
constexpr auto kSplit = std::to_array<EffectParameter>({
    {.name = "mode",
     .unit = ParameterUnit::Choice,
     .min = 0.0,
     .max = static_cast<double>(EnumNames<SplitMode>::kNames.size() - 1),
     .initial = 0.0,
     .choices = EnumNames<SplitMode>::kNames},
    {.name = "balance",
     .unit = ParameterUnit::Percent,
     .min = -100.0,
     .max = 100.0,
     .initial = 0.0},
    {.name = "crossover",
     .unit = ParameterUnit::Hertz,
     .min = 40.0,
     .max = 12000.0,
     .initial = 800.0},
});
static_assert(kSplit[SplitP::kMode].name == "mode");
static_assert(kSplit[SplitP::kBalance].name == "balance");
static_assert(kSplit[SplitP::kCrossover].name == "crossover");

using GateP = GateParameter;
constexpr auto kGate = std::to_array<EffectParameter>({
    {.name = "mode",
     .unit = ParameterUnit::Choice,
     .min = 0.0,
     .max = static_cast<double>(EnumNames<GateMode>::kNames.size() - 1),
     .initial = 0.0,
     .choices = EnumNames<GateMode>::kNames},
    {.name = "threshold",
     .unit = ParameterUnit::Decibels,
     .min = -80.0,
     .max = 0.0,
     .initial = -45.0},
    {.name = "hysteresis",
     .unit = ParameterUnit::Decibels,
     .min = 0.0,
     .max = 24.0,
     .initial = 6.0},
    {.name = "attack",
     .unit = ParameterUnit::Milliseconds,
     .min = 0.1,
     .max = 50.0,
     .initial = 1.0},
    {.name = "hold",
     .unit = ParameterUnit::Milliseconds,
     .min = 0.0,
     .max = 500.0,
     .initial = 50.0},
    {.name = "release",
     .unit = ParameterUnit::Milliseconds,
     .min = 5.0,
     .max = 2000.0,
     .initial = 150.0},
    {.name = "range", .unit = ParameterUnit::Decibels, .min = -90.0, .max = 0.0, .initial = -80.0},
});
static_assert(kGate[GateP::kMode].name == "mode");
static_assert(kGate[GateP::kThreshold].name == "threshold");
static_assert(kGate[GateP::kHysteresis].name == "hysteresis");
static_assert(kGate[GateP::kAttack].name == "attack");
static_assert(kGate[GateP::kHold].name == "hold");
static_assert(kGate[GateP::kRelease].name == "release");
static_assert(kGate[GateP::kRange].name == "range");
static_assert(kGate.size() == GateP::kRange + 1);

using MixP = MixBlockParameter;
constexpr auto kMix = std::to_array<EffectParameter>({
    {.name = "level-1", .unit = ParameterUnit::Decibels, .min = -60.0, .max = 12.0, .initial = 0.0},
    {.name = "pan-1", .unit = ParameterUnit::Percent, .min = -100.0, .max = 100.0, .initial = 0.0},
    {.name = "level-2", .unit = ParameterUnit::Decibels, .min = -60.0, .max = 12.0, .initial = 0.0},
    {.name = "pan-2", .unit = ParameterUnit::Percent, .min = -100.0, .max = 100.0, .initial = 0.0},
    {.name = "level-3", .unit = ParameterUnit::Decibels, .min = -60.0, .max = 12.0, .initial = 0.0},
    {.name = "pan-3", .unit = ParameterUnit::Percent, .min = -100.0, .max = 100.0, .initial = 0.0},
    {.name = "level-4", .unit = ParameterUnit::Decibels, .min = -60.0, .max = 12.0, .initial = 0.0},
    {.name = "pan-4", .unit = ParameterUnit::Percent, .min = -100.0, .max = 100.0, .initial = 0.0},
});
static_assert(kMix[MixP::level(0)].name == "level-1");
static_assert(kMix[MixP::pan(3)].name == "pan-4");
static_assert(kMix.size() == 2 * MixP::kInputs);
// A capture (ADR-0410, section 9).
using CapP = CaptureParameter;
constexpr auto kCapture = std::to_array<EffectParameter>({
    {.name = "quality",
     .unit = ParameterUnit::Choice,
     .min = 0.0,
     .max = 2.0,
     .initial = 0.0,
     .choices = EnumNames<CaptureQuality>::kNames},
    {.name = "input", .unit = ParameterUnit::Decibels, .min = -24.0, .max = 24.0, .initial = 0.0},
    {.name = "level", .unit = ParameterUnit::Decibels, .min = -24.0, .max = 24.0, .initial = 0.0},
});
static_assert(kCapture[CapP::kQuality].name == "quality");
static_assert(kCapture[CapP::kInput].name == "input");
static_assert(kCapture[CapP::kLevel].name == "level");

// The equaliser `index` of `chain`, which must be one.
void checkEqualizer(std::span<const Effect> chain, std::size_t index);

// Band `band`, which must be one of an equaliser's.
void checkBand(std::size_t band) {
    if (band >= EqP::kBands) {
        throw std::out_of_range(
            std::format("no band {}: an equaliser has bands 0 to {}", band, EqP::kBands - 1));
    }
}

// The effect `index` of `chain`, which must have it.
void checkIndex(std::span<const Effect> chain, std::size_t index) {
    if (index >= chain.size()) {
        throw std::out_of_range(std::format("no effect {} in a chain of {}", index, chain.size()));
    }
}

void checkEqualizer(std::span<const Effect> chain, std::size_t index) {
    checkIndex(chain, index);
    if (chain[index].kind != EffectKind::Equalizer) {
        throw std::invalid_argument(
            std::format("effect {} is a {}, not an eq", index, nameOf(chain[index].kind)));
    }
}

// Throws std::invalid_argument unless `effect`'s changes (ADR-0342) are in
// order, one per place and parameter, of parameters it has and with values
// they allow, a switch's or a choice's at once.
void checkChanges(const Effect& effect, std::span<const EffectParameter> parameters) {
    for (std::size_t i = 0; i < effect.changes.size(); ++i) {
        const EffectChange& change = effect.changes[i];
        if (change.parameter >= parameters.size()) {
            throw std::invalid_argument(std::format("a {} has no parameter {} to change",
                                                    nameOf(effect.kind), change.parameter));
        }
        const EffectParameter& parameter = parameters[change.parameter];
        if (!parameter.allows(change.value)) {
            throw std::invalid_argument(std::format(
                "{}'s {} cannot change to {}", nameOf(effect.kind), parameter.name, change.value));
        }
        if (change.gradual && !parameter.glides()) {
            throw std::invalid_argument(std::format("{}'s {} changes at once, not gradually",
                                                    nameOf(effect.kind), parameter.name));
        }
        if (i > 0 && !effectChangeBefore(effect.changes[i - 1], change)) {
            throw std::invalid_argument(
                std::format("two changes of {}'s {} at one place in measure {}, or out of order",
                            nameOf(effect.kind), parameter.name, change.measure + 1));
        }
    }
}

// `chain` changed as `name` says, as one undo step.
std::unique_ptr<Command> edited(ChainPlace place, std::vector<Effect> chain, std::string name) {
    checkEffects(chain);
    for (const Effect& effect : chain) {
        if (onlyInRig(effect.kind)) {
            throw std::invalid_argument(std::format("{} {} sits only in a rig, not in a chain",
                                                    articleFor(nameOf(effect.kind)),
                                                    nameOf(effect.kind)));
        }
    }
    return std::make_unique<SetEffects>(place, std::move(chain), std::move(name));
}

} // namespace

bool EffectParameter::allows(double value) const noexcept {
    // Written so that NaN fails too.
    if (!(value >= min && value <= max)) {
        return false;
    }
    const bool whole = unit == ParameterUnit::Switch || unit == ParameterUnit::Choice;
    return !whole || value == std::floor(value);
}

std::span<const EffectParameter> effectParameters(EffectKind kind) noexcept {
    switch (kind) {
    case EffectKind::Utility:
        return kUtility;
    case EffectKind::Equalizer:
        return kEqualizer;
    case EffectKind::Compressor:
        return kCompressor;
    case EffectKind::Saturation:
        return kSaturation;
    case EffectKind::Reverb:
        return kReverb;
    case EffectKind::Delay:
        return kDelay;
    case EffectKind::TransientShaper:
        return kTransientShaper;
    case EffectKind::Limiter:
        return kLimiter;
    case EffectKind::Multiband:
        return kMultiband;
    case EffectKind::Overdrive:
        return kOverdrive;
    case EffectKind::Distortion:
        return kDistortion;
    case EffectKind::Fuzz:
        return kFuzz;
    case EffectKind::Cabinet:
        return kCabinet;
    case EffectKind::Amp:
        return kAmp;
    case EffectKind::Split:
        return kSplit;
    case EffectKind::Mix:
        return kMix;
    case EffectKind::Chorus:
        return kChorus;
    case EffectKind::Flanger:
        return kFlanger;
    case EffectKind::Phaser:
        return kPhaser;
    case EffectKind::Tremolo:
        return kTremolo;
    case EffectKind::Capture:
        return kCapture;
    case EffectKind::Gate:
        return kGate;
    case EffectKind::Rotary:
        return kRotary;
    case EffectKind::Wah:
        return kWah;
    case EffectKind::Volume:
        return kVolume;
    case EffectKind::Octaver:
        return kOctaver;
    case EffectKind::Whammy:
        return kWhammy;
    }
    return {};
}

bool onlyInRig(EffectKind kind) noexcept {
    return kind == EffectKind::Cabinet || kind == EffectKind::Split || kind == EffectKind::Mix ||
           kind == EffectKind::Capture || kind == EffectKind::Gate || madeAtSource(kind);
}

bool madeAtSource(EffectKind kind) noexcept {
    return kind == EffectKind::Octaver || kind == EffectKind::Whammy;
}

RepeatedParameters repeatedParameters(EffectKind kind) noexcept {
    if (kind == EffectKind::Equalizer) {
        return {.prefix = "band",
                .first = EqP::kFirstBand,
                .size = EqP::kPerBand,
                .count = EqP::kBands};
    }
    return {};
}

bool EqBand::changesSound() const noexcept {
    switch (shape) {
    case EqShape::None:
        return false;
    case EqShape::Bell:
    case EqShape::LowShelf:
    case EqShape::HighShelf:
        return !bypassed && gain != 0.0;
    case EqShape::LowCut:
    case EqShape::HighCut:
    case EqShape::Notch:
        return !bypassed;
    }
    return false;
}

std::size_t saturationBands(std::span<const double> values) noexcept {
    return static_cast<std::size_t>(values[SatP::kBands]) + 1;
}

bool saturationSilences(std::span<const double> values) noexcept {
    const std::size_t bands = saturationBands(values);
    if (bands == 1) {
        return false;
    }
    const auto solo = static_cast<std::size_t>(values[SatP::kSolo]);
    if (solo != 0 && solo <= bands) {
        return true;
    }
    return values[SatP::kLowMute] != 0.0 || values[SatP::kMidMute] != 0.0 ||
           (bands == 3 && values[SatP::kHighMute] != 0.0);
}

std::size_t multibandBands(std::span<const double> values) noexcept {
    return values[MbP::kBands] == static_cast<double>(MultibandBands::Three) ? 3 : 2;
}

EqBand eqBand(std::span<const double> values, std::size_t band) noexcept {
    const std::span<const double> own = values.subspan(EqP::of(band, 0), EqP::kPerBand);
    return {.shape = static_cast<EqShape>(static_cast<int>(own[EqP::kShape])),
            .frequency = own[EqP::kFrequency],
            .gain = own[EqP::kGain],
            .q = own[EqP::kQ],
            .slope = static_cast<EqSlope>(static_cast<int>(own[EqP::kSlope])),
            .bypassed = own[EqP::kBypass] != 0.0};
}

void setEqBand(std::span<double> values, std::size_t band, const EqBand& value) noexcept {
    const std::span<double> own = values.subspan(EqP::of(band, 0), EqP::kPerBand);
    own[EqP::kShape] = static_cast<double>(value.shape);
    own[EqP::kFrequency] = value.frequency;
    own[EqP::kGain] = value.gain;
    own[EqP::kQ] = value.q;
    own[EqP::kSlope] = static_cast<double>(value.slope);
    own[EqP::kBypass] = value.bypassed ? 1.0 : 0.0;
}

std::optional<std::size_t> firstFreeEqBand(std::span<const double> values) noexcept {
    const auto free = [&](std::size_t band) {
        return eqBand(values, band).shape == EqShape::None;
    };
    for (std::size_t b = EqP::kMacroBands; b < EqP::kBands; ++b) {
        if (free(b)) {
            return b;
        }
    }
    for (std::size_t b = 0; b < EqP::kMacroBands; ++b) {
        if (free(b)) {
            return b;
        }
    }
    return std::nullopt;
}

std::optional<std::size_t> parameterIndex(EffectKind kind, std::string_view name) noexcept {
    const std::span<const EffectParameter> parameters = effectParameters(kind);
    const auto found = std::ranges::find(parameters, name, &EffectParameter::name);
    if (found == parameters.end()) {
        return std::nullopt;
    }
    return static_cast<std::size_t>(found - parameters.begin());
}

Effect Effect::of(EffectKind kind) {
    Effect effect{.kind = kind};
    const std::span<const EffectParameter> parameters = effectParameters(kind);
    effect.values.reserve(parameters.size());
    for (const EffectParameter& parameter : parameters) {
        effect.values.push_back(parameter.initial);
    }
    return effect;
}

EffectId nextEffectId(std::span<const Effect> chain) noexcept {
    EffectId highest = 0;
    for (const Effect& effect : chain) {
        highest = std::max(highest, effect.id);
    }
    if (highest < kMaxEffectId) {
        return highest + 1;
    }
    // Every identifier up to the highest taken: the smallest free one, among
    // at most kMaxEffects + 1.
    EffectId free = 1;
    while (std::ranges::find(chain, free, &Effect::id) != chain.end()) {
        ++free;
    }
    return free;
}

std::optional<std::size_t> effectIndexOf(std::span<const Effect> chain, EffectId id) noexcept {
    if (id == 0) {
        return std::nullopt;
    }
    const auto found = std::ranges::find(chain, id, &Effect::id);
    if (found == chain.end()) {
        return std::nullopt;
    }
    return static_cast<std::size_t>(found - chain.begin());
}

void checkEffects(std::span<const Effect> chain) {
    if (chain.size() > kMaxEffects) {
        throw std::invalid_argument(
            std::format("a chain holds at most {} effects, not {}", kMaxEffects, chain.size()));
    }
    for (std::size_t e = 0; e < chain.size(); ++e) {
        const EffectId id = chain[e].id;
        if (id > kMaxEffectId) {
            throw std::invalid_argument(
                std::format("an effect's id must be from 1 to {}, not {}", kMaxEffectId, id));
        }
        const std::span<const Effect> earlier = chain.first(e);
        if (id != 0 && std::ranges::find(earlier, id, &Effect::id) != earlier.end()) {
            throw std::invalid_argument(std::format("two effects with id {} in one chain", id));
        }
    }
    for (const Effect& effect : chain) {
        if (static_cast<std::size_t>(effect.kind) >= kEnumCount<EffectKind>) {
            throw std::invalid_argument("not a kind of effect");
        }
        const std::span<const EffectParameter> parameters = effectParameters(effect.kind);
        if (effect.values.size() != parameters.size()) {
            throw std::invalid_argument(std::format("a {} has {} parameters, not {}",
                                                    nameOf(effect.kind), parameters.size(),
                                                    effect.values.size()));
        }
        for (std::size_t p = 0; p < parameters.size(); ++p) {
            const EffectParameter& parameter = parameters[p];
            if (!parameter.allows(effect.values[p])) {
                if (parameter.unit == ParameterUnit::Switch) {
                    throw std::invalid_argument(std::format("{}'s {} must be 0 (off) or 1 (on)",
                                                            nameOf(effect.kind), parameter.name));
                }
                if (parameter.unit == ParameterUnit::Choice) {
                    throw std::invalid_argument(std::format("{}'s {} must be a choice from 0 to {}",
                                                            nameOf(effect.kind), parameter.name,
                                                            parameter.max));
                }
                throw std::invalid_argument(std::format("{}'s {} must be from {} to {}",
                                                        nameOf(effect.kind), parameter.name,
                                                        parameter.min, parameter.max));
            }
        }
        checkChanges(effect, parameters);
    }
}

bool effectChangeBefore(const EffectChange& a, const EffectChange& b) noexcept {
    if (a.measure != b.measure) {
        return a.measure < b.measure;
    }
    if (a.offset != b.offset) {
        return a.offset < b.offset;
    }
    return a.parameter < b.parameter;
}

double volumeGain(double position, VolumeTaper taper) noexcept {
    const double p = std::clamp(position, 0.0, 1.0);
    if (taper == VolumeTaper::Linear) {
        return p;
    }
    // A log pot over 60 dB, bent to 0 at the heel so that the pedal can mute.
    constexpr double kFloor = 1e-3;
    return (std::pow(10.0, 3.0 * (p - 1.0)) - kFloor) / (1.0 - kFloor);
}

bool changesSound(const Effect& effect) noexcept {
    if (effect.bypassed) {
        return false;
    }
    if (!effect.changes.empty()) {
        return true;
    }
    const std::span<const EffectParameter> parameters = effectParameters(effect.kind);
    switch (effect.kind) {
    case EffectKind::Utility:
        // Its defaults leave the sound as it is.
        return !std::ranges::equal(effect.values, parameters, {}, {}, &EffectParameter::initial);
    case EffectKind::Equalizer: {
        if (effect.values[EqP::kOutput] != 0.0 || effect.values[EqP::kWarmth] != 0.0) {
            return true;
        }
        for (std::size_t band = 0; band < EqP::kBands; ++band) {
            if (eqBand(effect.values, band).changesSound()) {
                return true;
            }
        }
        return false;
    }
    case EffectKind::Compressor: {
        // Dry, it is not heard; at a ratio of 1 or a range of 0 it takes
        // nothing off, and then only its makeup changes the level. A colour
        // bends what goes in or comes out whatever the mix, and the side
        // chain heard replaces the sound (ADR-0412).
        const std::span<const double> v = effect.values;
        if (v[CompP::kColour] != 0.0 || v[CompP::kListen] != 0.0) {
            return true;
        }
        if (v[CompP::kMix] == 0.0) {
            return false;
        }
        return (v[CompP::kRatio] > 1.0 && v[CompP::kRange] > 0.0) || v[CompP::kMakeup] != 0.0;
    }
    case EffectKind::Saturation:
        // All dry at 0 dB, it is as if it were not there, unless a band it
        // splits off is soloed or muted (ADR-0425).
        return effect.values[SatP::kMix] != 0.0 || effect.values[SatP::kOutput] != 0.0 ||
               saturationSilences(effect.values);
    case EffectKind::Reverb:
        // All dry, it is not heard.
        return effect.values[RevP::kMix] != 0.0;
    case EffectKind::Delay:
        return effect.values[DelP::kMix] != 0.0;
    case EffectKind::TransientShaper:
        // The shaping is heard when it moves something and some of it is
        // mixed in; the output gain and the clip, on what comes out. The
        // lows left alone change nothing by themselves (ADR-0412).
        return ((effect.values[TsP::kAttack] != 0.0 || effect.values[TsP::kSustain] != 0.0) &&
                effect.values[TsP::kMix] != 0.0) ||
               effect.values[TsP::kOutput] != 0.0 || effect.values[TsP::kClip] != 0.0;
    case EffectKind::Limiter:
        // Whatever its settings, a peak above its ceiling is held there.
        return true;
    case EffectKind::Multiband: {
        // A band is heard when its curve takes something off (some depth,
        // some of it mixed in, a ratio above 1) or its gain moves it; the
        // high band only with three bands.
        const std::size_t bands = multibandBands(effect.values);
        const bool mixed = effect.values[MbP::kMix] > 0.0;
        const bool deep = effect.values[MbP::kDepth] > 0.0;
        for (std::size_t band = 0; band < bands; ++band) {
            if (mixed && ((deep && effect.values[MbP::ratio(band)] > 1.0) ||
                          effect.values[MbP::gain(band)] != 0.0)) {
                return true;
            }
        }
        return false;
    }
    case EffectKind::Overdrive:
    case EffectKind::Distortion:
    case EffectKind::Fuzz:
        // A pedal, an amp or a cabinet always colours the sound it is given.
    case EffectKind::Cabinet:
    case EffectKind::Amp:
    case EffectKind::Capture:
        return true;
    case EffectKind::Split:
    case EffectKind::Mix:
        // They route the sound: what they leave alone still has two ways.
    case EffectKind::Gate:
        // A gate shuts the sound between notes or below its threshold.
        return true;
    case EffectKind::Chorus:
        return effect.values[ChoP::kMix] != 0.0;
    case EffectKind::Flanger:
        return effect.values[FlaP::kMix] != 0.0;
    case EffectKind::Phaser:
        return effect.values[PhaP::kMix] != 0.0;
    case EffectKind::Tremolo:
        return effect.values[TreP::kDepth] != 0.0;
    case EffectKind::Rotary:
        return effect.values[RotP::kMix] != 0.0;
    case EffectKind::Wah:
        return effect.values[WahP::kMix] != 0.0;
    case EffectKind::Volume:
        // Toe down leaves the sound as it is, whatever the taper.
        return effect.values[VolP::kPosition] != 100.0;
    case EffectKind::Octaver:
        return effect.values[OctP::kDry] != 100.0 || effect.values[OctP::kFirstLevel] != 0.0 ||
               effect.values[OctP::kSecondLevel] != 0.0;
    case EffectKind::Whammy:
        return effect.values[WhaP::kDry] != 100.0 || effect.values[WhaP::kLevel] != 0.0;
    }
    return true;
}

std::optional<Fraction> tempoSyncLength(TempoSync sync) noexcept {
    // Each note value, then its triplet (two thirds) and dotted (three
    // halves) forms.
    const auto note = [](std::int64_t over) {
        return Fraction(1, over);
    };
    switch (sync) {
    case TempoSync::Off:
        return std::nullopt;
    case TempoSync::SixtyFourth:
        return note(64);
    case TempoSync::ThirtySecondTriplet:
        return note(48);
    case TempoSync::ThirtySecond:
        return note(32);
    case TempoSync::SixteenthTriplet:
        return note(24);
    case TempoSync::Sixteenth:
        return note(16);
    case TempoSync::DottedSixteenth:
        return Fraction(3, 32);
    case TempoSync::EighthTriplet:
        return note(12);
    case TempoSync::Eighth:
        return note(8);
    case TempoSync::DottedEighth:
        return Fraction(3, 16);
    case TempoSync::QuarterTriplet:
        return note(6);
    case TempoSync::Quarter:
        return note(4);
    case TempoSync::DottedQuarter:
        return Fraction(3, 8);
    case TempoSync::HalfTriplet:
        return note(3);
    case TempoSync::Half:
        return note(2);
    case TempoSync::DottedHalf:
        return Fraction(3, 4);
    case TempoSync::Whole:
        return Fraction(1);
    }
    return std::nullopt;
}

void checkSends(const TrackSends& sends) {
    // Written so that NaN fails too.
    if (!(sends.reverb >= 0.0 && sends.reverb <= 1.0) ||
        !(sends.delay >= 0.0 && sends.delay <= 1.0)) {
        throw std::invalid_argument("a send must be from 0 to 1");
    }
}

std::size_t SetEffects::heldBytes() const noexcept {
    std::size_t bytes = detail::heapBytes(effects_);
    for (const Effect& effect : effects_) {
        bytes += detail::heapBytes(effect.values) + detail::heapBytes(effect.changes);
    }
    return bytes;
}

void SetTrackSends::swapWith(Song& song) {
    Track& target = song.track(track_);
    const TrackSends before = target.sends();
    target.setSends(sends_);
    sends_ = before;
}

std::unique_ptr<Command> addEffect(const Song& song, ChainPlace place, EffectKind kind,
                                   std::optional<std::size_t> at) {
    std::vector<Effect> chain = song.effects(place);
    if (at && *at > chain.size()) {
        throw std::out_of_range(std::format("no place {} in a chain of {}", *at, chain.size()));
    }
    if (chain.size() >= kMaxEffects) {
        throw std::invalid_argument(std::format("a chain holds at most {} effects", kMaxEffects));
    }
    const auto before = static_cast<std::ptrdiff_t>(at.value_or(chain.size()));
    Effect added = Effect::of(kind);
    added.id = nextEffectId(chain);
    chain.insert(chain.begin() + before, std::move(added));
    return edited(place, std::move(chain), std::string(edit_names::kAddEffect));
}

std::unique_ptr<Command> removeEffect(const Song& song, ChainPlace place, std::size_t index) {
    std::vector<Effect> chain = song.effects(place);
    checkIndex(chain, index);
    chain.erase(chain.begin() + static_cast<std::ptrdiff_t>(index));
    return edited(place, std::move(chain), std::string(edit_names::kRemoveEffect));
}

std::unique_ptr<Command> moveEffect(const Song& song, ChainPlace place, std::size_t from,
                                    std::size_t to) {
    std::vector<Effect> chain = song.effects(place);
    checkIndex(chain, from);
    checkIndex(chain, to);
    if (from == to) {
        return nullptr;
    }
    const auto first = chain.begin();
    const auto a = static_cast<std::ptrdiff_t>(from);
    const auto b = static_cast<std::ptrdiff_t>(to);
    if (from < to) {
        std::rotate(first + a, first + a + 1, first + b + 1);
    } else {
        std::rotate(first + b, first + a, first + a + 1);
    }
    return edited(place, std::move(chain), std::string(edit_names::kMoveEffect));
}

std::unique_ptr<Command> bypassEffect(const Song& song, ChainPlace place, std::size_t index,
                                      bool bypassed) {
    const std::vector<Effect>& now = song.effects(place);
    checkIndex(now, index);
    if (now[index].bypassed == bypassed) {
        return nullptr;
    }
    std::vector<Effect> chain = now;
    chain[index].bypassed = bypassed;
    return edited(place, std::move(chain),
                  std::string(bypassed ? edit_names::kBypassEffect : edit_names::kTurnEffectOn));
}

std::unique_ptr<Command> setEffectParameter(const Song& song, ChainPlace place, std::size_t index,
                                            std::size_t parameter, double value) {
    const std::vector<Effect>& now = song.effects(place);
    checkIndex(now, index);
    const std::span<const EffectParameter> parameters = effectParameters(now[index].kind);
    if (parameter >= parameters.size()) {
        throw std::out_of_range(
            std::format("a {} has no parameter {}", nameOf(now[index].kind), parameter));
    }
    if (now[index].values[parameter] == value) {
        return nullptr;
    }
    std::vector<Effect> chain = now;
    chain[index].values[parameter] = value;
    return edited(place, std::move(chain), std::string(edit_names::kChangeEffect));
}

std::unique_ptr<Command> changeEffect(const Song& song, ChainPlace place, std::size_t index,
                                      std::size_t parameter, std::size_t measure,
                                      const Fraction& offset, std::optional<double> value,
                                      bool gradual) {
    const std::vector<Effect>& now = song.effects(place);
    checkIndex(now, index);
    const std::span<const EffectParameter> parameters = effectParameters(now[index].kind);
    if (parameter >= parameters.size()) {
        throw std::out_of_range(
            std::format("a {} has no parameter {}", nameOf(now[index].kind), parameter));
    }
    if (measure >= song.measureCount()) {
        throw std::invalid_argument(
            std::format("no measure {} in a song of {}", measure, song.measureCount()));
    }
    if (offset < Fraction(0) ||
        offset >= song.measureHeader(measure).timeSignature.measureLength()) {
        throw std::invalid_argument(std::format("the change is outside measure {}", measure));
    }
    const EffectChange wanted{.measure = measure,
                              .offset = offset,
                              .parameter = parameter,
                              .value = value.value_or(0.0),
                              .gradual = value.has_value() && gradual};
    std::optional<std::vector<EffectChange>> changes =
        withChangeAt(std::span<const EffectChange>(now[index].changes), wanted, value.has_value(),
                     effectChangeBefore);
    if (!changes) {
        return nullptr;
    }
    std::vector<Effect> chain = now;
    chain[index].changes = std::move(*changes);
    return edited(place, std::move(chain), std::string(edit_names::kChangeEffectChanges));
}

std::unique_ptr<Command> addEqBand(const Song& song, ChainPlace place, std::size_t index,
                                   const EqBand& band) {
    const std::vector<Effect>& now = song.effects(place);
    checkEqualizer(now, index);
    if (band.shape == EqShape::None) {
        throw std::invalid_argument("a band needs a shape");
    }
    if (const std::optional<std::size_t> free = firstFreeEqBand(now[index].values)) {
        std::vector<Effect> chain = now;
        setEqBand(chain[index].values, *free, band);
        return edited(place, std::move(chain), std::string(edit_names::kAddBand));
    }
    throw std::invalid_argument(std::format("an eq holds at most {} bands", EqP::kBands));
}

std::unique_ptr<Command> changeEqBand(const Song& song, ChainPlace place, std::size_t index,
                                      std::size_t band, const EqBand& value) {
    const std::vector<Effect>& now = song.effects(place);
    checkEqualizer(now, index);
    checkBand(band);
    if (value.shape == EqShape::None) {
        throw std::invalid_argument("a band needs a shape");
    }
    if (eqBand(now[index].values, band) == value) {
        return nullptr;
    }
    std::vector<Effect> chain = now;
    setEqBand(chain[index].values, band, value);
    return edited(place, std::move(chain), std::string(edit_names::kChangeBand));
}

std::unique_ptr<Command> removeEqBand(const Song& song, ChainPlace place, std::size_t index,
                                      std::size_t band) {
    const std::vector<Effect>& now = song.effects(place);
    checkEqualizer(now, index);
    checkBand(band);
    if (eqBand(now[index].values, band).shape == EqShape::None) {
        throw std::invalid_argument(std::format("band {} is free already", band));
    }
    std::vector<Effect> chain = now;
    setEqBand(chain[index].values, band, EqBand{});
    return edited(place, std::move(chain), std::string(edit_names::kRemoveBand));
}

std::unique_ptr<Command> changeTrackSends(const Song& song, std::size_t track,
                                          const TrackSends& sends) {
    const Track& target = song.track(track);
    checkSends(sends);
    if (sends == target.sends()) {
        return nullptr;
    }
    return std::make_unique<SetTrackSends>(track, sends);
}

} // namespace ghostnote::core
