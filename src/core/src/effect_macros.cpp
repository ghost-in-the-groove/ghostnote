// SPDX-License-Identifier: AGPL-3.0-or-later
// The macros of each kind of effect and what moving one sets (ADR-0413,
// ADR-0417).
#include <ghostnote/core/edit_names.hpp>
#include <ghostnote/core/effect_macros.hpp>
#include <ghostnote/core/parameter_scale.hpp>
#include <ghostnote/core/song.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <format>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ghostnote::core {

namespace {

using M = MacroMove;
using S = MacroSetting;

constexpr double shape(EqShape value) noexcept {
    return static_cast<double>(value);
}

// ---- The equaliser: four bands of the first places, each with the shape it
// takes while nobody has used it. A band of another shape is no macro's.
using Eq = EqParameter;
constexpr auto kLowGain = std::to_array<M>({{Eq::of(0, Eq::kGain), -12.0, 12.0}});
constexpr auto kLowSetup = std::to_array<S>(
    {{Eq::of(0, Eq::kShape), shape(EqShape::LowShelf)}, {Eq::of(0, Eq::kFrequency), 100.0}});
constexpr auto kMiddleGain = std::to_array<M>({{Eq::of(1, Eq::kGain), -12.0, 12.0}});
constexpr auto kMiddleSetup = std::to_array<S>({{Eq::of(1, Eq::kShape), shape(EqShape::Bell)},
                                                {Eq::of(1, Eq::kFrequency), 1000.0},
                                                {Eq::of(1, Eq::kQ), 0.707}});
constexpr auto kHighGain = std::to_array<M>({{Eq::of(2, Eq::kGain), -12.0, 12.0}});
constexpr auto kHighSetup = std::to_array<S>({{Eq::of(2, Eq::kShape), shape(EqShape::Bell)},
                                              {Eq::of(2, Eq::kFrequency), 4000.0},
                                              {Eq::of(2, Eq::kQ), 0.707}});
constexpr auto kAirGain = std::to_array<M>({{Eq::of(3, Eq::kGain), -12.0, 12.0}});
constexpr auto kAirSetup = std::to_array<S>(
    {{Eq::of(3, Eq::kShape), shape(EqShape::HighShelf)}, {Eq::of(3, Eq::kFrequency), 12000.0}});
constexpr auto kEqMacros = std::to_array<Macro>({
    {"low", kLowGain, MacroNeed{Eq::of(0, Eq::kShape), shape(EqShape::LowShelf)}, kLowSetup},
    {"middle", kMiddleGain, MacroNeed{Eq::of(1, Eq::kShape), shape(EqShape::Bell)}, kMiddleSetup},
    {"high", kHighGain, MacroNeed{Eq::of(2, Eq::kShape), shape(EqShape::Bell)}, kHighSetup},
    {"air", kAirGain, MacroNeed{Eq::of(3, Eq::kShape), shape(EqShape::HighShelf)}, kAirSetup},
});

// ---- The compressor: more threshold and ratio, faster attack and release.
using Comp = CompressorParameter;
constexpr auto kCompAmount =
    std::to_array<M>({{Comp::kThreshold, 0.0, -40.0}, {Comp::kRatio, 2.0, 10.0}});
constexpr auto kCompSpeed =
    std::to_array<M>({{Comp::kAttack, 50.0, 2.0}, {Comp::kRelease, 500.0, 50.0}});
constexpr auto kCompOutput = std::to_array<M>({{Comp::kMakeup, -12.0, 12.0}});
constexpr auto kCompMix = std::to_array<M>({{Comp::kMix, 0.0, 100.0}});
constexpr auto kCompressorMacros = std::to_array<Macro>({
    {"amount", kCompAmount},
    {"speed", kCompSpeed},
    {"output", kCompOutput},
    {"mix", kCompMix},
});

// ---- The saturation.
using Sat = SaturationParameter;
constexpr auto kSatDrive = std::to_array<M>({{Sat::kDrive, 0.0, 36.0}});
constexpr auto kSatTone = std::to_array<M>({{Sat::kTone, -100.0, 100.0}});
constexpr auto kSatOutput = std::to_array<M>({{Sat::kOutput, -12.0, 12.0}});
constexpr auto kSatMix = std::to_array<M>({{Sat::kMix, 0.0, 100.0}});
constexpr auto kSaturationMacros = std::to_array<Macro>({
    {"drive", kSatDrive},
    {"tone", kSatTone},
    {"output", kSatOutput},
    {"mix", kSatMix},
});

// ---- The reverb.
using Rev = ReverbParameter;
constexpr auto kRevSpace = std::to_array<M>({{Rev::kSpace, 0.0, 100.0}});
constexpr auto kRevDecay = std::to_array<M>({{Rev::kDecay, 0.3, 10.0}});
constexpr auto kRevBrightness = std::to_array<M>({{Rev::kBrightness, 0.0, 100.0}});
constexpr auto kRevMix = std::to_array<M>({{Rev::kMix, 0.0, 100.0}});
constexpr auto kReverbMacros = std::to_array<Macro>({
    {"space", kRevSpace},
    {"decay", kRevDecay},
    {"brightness", kRevBrightness},
    {"mix", kRevMix},
});

// ---- The delay: its time is a note value while it has one, milliseconds
// when it has none; the card shows whichever is heard.
using Del = DelayParameter;
constexpr double sync(TempoSync value) noexcept {
    return static_cast<double>(value);
}
constexpr auto kDelNote =
    std::to_array<M>({{Del::kTimeNote, sync(TempoSync::ThirtySecond), sync(TempoSync::Half)}});
constexpr auto kDelTime = std::to_array<M>({{Del::kTime, 30.0, 1200.0}});
constexpr auto kDelFeedback = std::to_array<M>({{Del::kFeedback, 0.0, 90.0}});
constexpr auto kDelTone = std::to_array<M>({{Del::kHighCut, 1500.0, 20000.0}});
constexpr auto kDelMix = std::to_array<M>({{Del::kMix, 0.0, 100.0}});
constexpr auto kDelayMacros = std::to_array<Macro>({
    {"time", kDelNote, MacroNeed{Del::kTimeNote, sync(TempoSync::Off), false}},
    {"time", kDelTime, MacroNeed{Del::kTimeNote, sync(TempoSync::Off), true}},
    {"feedback", kDelFeedback},
    {"tone", kDelTone},
    {"mix", kDelMix},
});

// ---- The transient shaper.
using Tra = TransientShaperParameter;
constexpr auto kTraAttack = std::to_array<M>({{Tra::kAttack, -12.0, 12.0}});
constexpr auto kTraSustain = std::to_array<M>({{Tra::kSustain, -12.0, 12.0}});
constexpr auto kTraOutput = std::to_array<M>({{Tra::kOutput, -12.0, 12.0}});
constexpr auto kTraMix = std::to_array<M>({{Tra::kMix, 0.0, 100.0}});
constexpr auto kTransientMacros = std::to_array<Macro>({
    {"attack", kTraAttack},
    {"sustain", kTraSustain},
    {"output", kTraOutput},
    {"mix", kTraMix},
});

// ---- The limiter.
using Lim = LimiterParameter;
constexpr auto kLimCeiling = std::to_array<M>({{Lim::kCeiling, -12.0, 0.0}});
constexpr auto kLimGain = std::to_array<M>({{Lim::kGain, -6.0, 18.0}});
constexpr auto kLimRelease = std::to_array<M>({{Lim::kRelease, 10.0, 500.0}});
constexpr auto kLimiterMacros = std::to_array<Macro>({
    {"ceiling", kLimCeiling},
    {"gain", kLimGain},
    {"release", kLimRelease},
});

// ---- The utility.
using Uti = UtilityParameter;
constexpr auto kUtiGain = std::to_array<M>({{Uti::kGain, -24.0, 12.0}});
constexpr auto kUtiWidth = std::to_array<M>({{Uti::kWidth, 0.0, 200.0}});
constexpr auto kUtiLows = std::to_array<M>({{Uti::kMonoBelow, 0.0, 300.0}});
constexpr auto kUtilityMacros = std::to_array<Macro>({
    {"gain", kUtiGain},
    {"width", kUtiWidth},
    {"lows-in-mono", kUtiLows},
});

// ---- Multiband dynamics: the depth, then each band's gain; the high band's
// is heard only with three bands.
using Mb = MultibandParameter;
constexpr auto kMbDepth = std::to_array<M>({{Mb::kDepth, 0.0, 100.0}});
constexpr auto kMbLow = std::to_array<M>({{Mb::kLowGain, -12.0, 12.0}});
constexpr auto kMbMid = std::to_array<M>({{Mb::kMidGain, -12.0, 12.0}});
constexpr auto kMbHigh = std::to_array<M>({{Mb::kHighGain, -12.0, 12.0}});
constexpr auto kMultibandMacros = std::to_array<Macro>({
    {"depth", kMbDepth},
    {"low", kMbLow},
    {"mid", kMbMid},
    {"high", kMbHigh, MacroNeed{Mb::kBands, static_cast<double>(MultibandBands::Three), true}},
});

// ---- The drive pedals: how hard, the tone and the level; a fuzz also how
// it starves.
using Ped = DrivePedalParameter;
constexpr auto kPedDrive = std::to_array<M>({{Ped::kDrive, 0.0, 40.0}});
constexpr auto kPedTone = std::to_array<M>({{Ped::kTone, -100.0, 100.0}});
constexpr auto kPedLevel = std::to_array<M>({{Ped::kLevel, -12.0, 12.0}});
constexpr auto kPedStarve = std::to_array<M>({{Ped::kStarve, 0.0, 100.0}});
constexpr auto kPedalMacros = std::to_array<Macro>({
    {"drive", kPedDrive},
    {"tone", kPedTone},
    {"level", kPedLevel},
});
constexpr auto kFuzzMacros = std::to_array<Macro>({
    {"drive", kPedDrive},
    {"tone", kPedTone},
    {"level", kPedLevel},
    {"starve", kPedStarve},
});

// ---- The amp: how hard it is driven, the three tone knobs and the master.
using AmpP = AmpParameter;
constexpr auto kAmpGain = std::to_array<M>({{AmpP::kGain, 0.0, 100.0}});
constexpr auto kAmpBass = std::to_array<M>({{AmpP::kBass, 0.0, 100.0}});
constexpr auto kAmpMiddle = std::to_array<M>({{AmpP::kMiddle, 0.0, 100.0}});
constexpr auto kAmpTreble = std::to_array<M>({{AmpP::kTreble, 0.0, 100.0}});
constexpr auto kAmpMaster = std::to_array<M>({{AmpP::kMaster, -12.0, 12.0}});
constexpr auto kAmpMacros = std::to_array<Macro>({
    {"gain", kAmpGain},
    {"bass", kAmpBass},
    {"middle", kAmpMiddle},
    {"treble", kAmpTreble},
    {"master", kAmpMaster},
});

// ---- The modulation kinds (ADR-0426): the rate is in Hz or in note values,
// whichever it has, as the delay's time is.
using ChoP = ChorusParameter;
using FlaP = FlangerParameter;
using PhaP = PhaserParameter;
using TreP = TremoloParameter;
constexpr auto kChoRate = std::to_array<M>({{ChoP::kRate, 0.1, 5.0}});
constexpr auto kChoNote =
    std::to_array<M>({{ChoP::kRateNote, sync(TempoSync::Whole), sync(TempoSync::Sixteenth)}});
constexpr auto kChoDepth = std::to_array<M>({{ChoP::kDepth, 0.0, 100.0}});
constexpr auto kChoMix = std::to_array<M>({{ChoP::kMix, 0.0, 100.0}});
constexpr auto kChorusMacros = std::to_array<Macro>({
    {"rate", kChoNote, MacroNeed{ChoP::kRateNote, sync(TempoSync::Off), false}},
    {"rate", kChoRate, MacroNeed{ChoP::kRateNote, sync(TempoSync::Off), true}},
    {"depth", kChoDepth},
    {"mix", kChoMix},
});
constexpr auto kFlaRate = std::to_array<M>({{FlaP::kRate, 0.05, 5.0}});
constexpr auto kFlaNote =
    std::to_array<M>({{FlaP::kRateNote, sync(TempoSync::Whole), sync(TempoSync::Sixteenth)}});
constexpr auto kFlaDepth = std::to_array<M>({{FlaP::kDepth, 0.0, 100.0}});
constexpr auto kFlaFeedback = std::to_array<M>({{FlaP::kFeedback, 0.0, 90.0}});
constexpr auto kFlaMix = std::to_array<M>({{FlaP::kMix, 0.0, 100.0}});
constexpr auto kFlangerMacros = std::to_array<Macro>({
    {"rate", kFlaNote, MacroNeed{FlaP::kRateNote, sync(TempoSync::Off), false}},
    {"rate", kFlaRate, MacroNeed{FlaP::kRateNote, sync(TempoSync::Off), true}},
    {"depth", kFlaDepth},
    {"feedback", kFlaFeedback},
    {"mix", kFlaMix},
});
constexpr auto kPhaRate = std::to_array<M>({{PhaP::kRate, 0.05, 5.0}});
constexpr auto kPhaNote =
    std::to_array<M>({{PhaP::kRateNote, sync(TempoSync::Whole), sync(TempoSync::Sixteenth)}});
constexpr auto kPhaDepth = std::to_array<M>({{PhaP::kDepth, 0.0, 100.0}});
constexpr auto kPhaFeedback = std::to_array<M>({{PhaP::kFeedback, 0.0, 90.0}});
constexpr auto kPhaMix = std::to_array<M>({{PhaP::kMix, 0.0, 100.0}});
constexpr auto kPhaserMacros = std::to_array<Macro>({
    {"rate", kPhaNote, MacroNeed{PhaP::kRateNote, sync(TempoSync::Off), false}},
    {"rate", kPhaRate, MacroNeed{PhaP::kRateNote, sync(TempoSync::Off), true}},
    {"depth", kPhaDepth},
    {"feedback", kPhaFeedback},
    {"mix", kPhaMix},
});
constexpr auto kTreRate = std::to_array<M>({{TreP::kRate, 0.5, 12.0}});
constexpr auto kTreNote =
    std::to_array<M>({{TreP::kRateNote, sync(TempoSync::Quarter), sync(TempoSync::Sixteenth)}});
constexpr auto kTreDepth = std::to_array<M>({{TreP::kDepth, 0.0, 100.0}});
constexpr auto kTremoloMacros = std::to_array<Macro>({
    {"rate", kTreNote, MacroNeed{TreP::kRateNote, sync(TempoSync::Off), false}},
    {"rate", kTreRate, MacroNeed{TreP::kRateNote, sync(TempoSync::Off), true}},
    {"depth", kTreDepth},
});

// ---- The rotary speaker: the speed is chosen, the rest are knobs.
using RotP = RotaryParameter;
constexpr auto kRotSpeed = std::to_array<M>({{RotP::kSpeed, 0.0, 1.0}});
constexpr auto kRotDepth = std::to_array<M>({{RotP::kDepth, 0.0, 100.0}});
constexpr auto kRotMix = std::to_array<M>({{RotP::kMix, 0.0, 100.0}});
constexpr auto kRotaryMacros = std::to_array<Macro>({
    {"speed", kRotSpeed},
    {"depth", kRotDepth},
    {"mix", kRotMix},
});

// ---- The wah: the mode is chosen, the position and the mix are knobs.
using WahP = WahParameter;
constexpr auto kWahMode = std::to_array<M>({{WahP::kMode, 0.0, 2.0}});
constexpr auto kWahPosition = std::to_array<M>({{WahP::kPosition, 0.0, 100.0}});
constexpr auto kWahMix = std::to_array<M>({{WahP::kMix, 0.0, 100.0}});
constexpr auto kWahMacros = std::to_array<Macro>({
    {"mode", kWahMode},
    {"position", kWahPosition},
    {"mix", kWahMix},
});

// ---- The volume pedal: its position is its only macro.
using VolP = VolumeParameter;
constexpr auto kVolPosition = std::to_array<M>({{VolP::kPosition, 0.0, 100.0}});
constexpr auto kVolumeMacros = std::to_array<Macro>({
    {"position", kVolPosition},
});

// ---- The kinds that only sit in a rig (ADR-0441, section 10.5): the knobs
// the player reaches for on a block's card.
using GatP = GateParameter;
constexpr auto kGatThreshold = std::to_array<M>({{GatP::kThreshold, -80.0, 0.0}});
constexpr auto kGatRelease = std::to_array<M>({{GatP::kRelease, 5.0, 2000.0}});
constexpr auto kGatRange = std::to_array<M>({{GatP::kRange, -90.0, 0.0}});
constexpr auto kGateMacros = std::to_array<Macro>({
    // The level that opens a gate is heard with its mode on level only.
    {"threshold", kGatThreshold,
     MacroNeed{GatP::kMode, static_cast<double>(GateMode::Level), true}},
    {"release", kGatRelease},
    {"range", kGatRange},
});

using CabP = CabinetParameter;
constexpr auto kCabBlend = std::to_array<M>({{CabP::kBlend, 0.0, 100.0}});
constexpr auto kCabLevel = std::to_array<M>({{CabP::kLevel, -24.0, 24.0}});
constexpr auto kCabinetMacros = std::to_array<Macro>({
    {"blend", kCabBlend},
    {"level", kCabLevel},
});

using CapP = CaptureParameter;
constexpr auto kCapInput = std::to_array<M>({{CapP::kInput, -24.0, 24.0}});
constexpr auto kCapLevel = std::to_array<M>({{CapP::kLevel, -24.0, 24.0}});
constexpr auto kCaptureMacros = std::to_array<Macro>({
    {"input", kCapInput},
    {"level", kCapLevel},
});

using OctP = OctaverParameter;
constexpr auto kOctDry = std::to_array<M>({{OctP::kDry, 0.0, 100.0}});
constexpr auto kOctFirst = std::to_array<M>({{OctP::kFirstLevel, 0.0, 100.0}});
constexpr auto kOctSecond = std::to_array<M>({{OctP::kSecondLevel, 0.0, 100.0}});
constexpr auto kOctaverMacros = std::to_array<Macro>({
    {"dry", kOctDry},
    {"first", kOctFirst},
    {"second", kOctSecond},
});

using WhaP = WhammyParameter;
constexpr auto kWhaPosition = std::to_array<M>({{WhaP::kPosition, 0.0, 100.0}});
constexpr auto kWhaLevel = std::to_array<M>({{WhaP::kLevel, 0.0, 100.0}});
constexpr auto kWhaDry = std::to_array<M>({{WhaP::kDry, 0.0, 100.0}});
constexpr auto kWhammyMacros = std::to_array<Macro>({
    {"position", kWhaPosition},
    {"level", kWhaLevel},
    {"dry", kWhaDry},
});

// A split's balance is heard in its balance mode, its crossover in its
// frequency mode: each knob shows with its mode.
using SplP = SplitParameter;
constexpr auto kSplBalance = std::to_array<M>({{SplP::kBalance, -100.0, 100.0}});
constexpr auto kSplCrossover = std::to_array<M>({{SplP::kCrossover, 40.0, 12000.0}});
constexpr auto kSplitMacros = std::to_array<Macro>({
    {"balance", kSplBalance, MacroNeed{SplP::kMode, static_cast<double>(SplitMode::Balance), true}},
    {"crossover", kSplCrossover,
     MacroNeed{SplP::kMode, static_cast<double>(SplitMode::Frequency), true}},
});

using MixP = MixBlockParameter;
constexpr auto kMixLevel1 = std::to_array<M>({{MixP::level(0), -60.0, 12.0}});
constexpr auto kMixLevel2 = std::to_array<M>({{MixP::level(1), -60.0, 12.0}});
constexpr auto kMixLevel3 = std::to_array<M>({{MixP::level(2), -60.0, 12.0}});
constexpr auto kMixLevel4 = std::to_array<M>({{MixP::level(3), -60.0, 12.0}});
constexpr auto kMixMacros = std::to_array<Macro>({
    {"level-1", kMixLevel1},
    {"level-2", kMixLevel2},
    {"level-3", kMixLevel3},
    {"level-4", kMixLevel4},
});

// ---- Presets (ADR-0430). A compressor pedal: a high ratio and a soft knee
// held on to the note, a slow release that lets it bloom, the level made up
// by hand, as a Dyna-style sustainer's.
constexpr auto kCompressorPedal = std::to_array<ParameterValue>({
    {Comp::kThreshold, -24.0},
    {Comp::kRatio, 10.0},
    {Comp::kAttack, 5.0},
    {Comp::kRelease, 400.0},
    {Comp::kKnee, 12.0},
    {Comp::kMakeup, 6.0},
    {Comp::kAutoMakeup, 0.0},
    {Comp::kCharacter, static_cast<double>(CompressorCharacter::Clean)},
    {Comp::kMix, 100.0},
});
constexpr auto kCompressorPresets = std::to_array<EffectPreset>({
    {"pedal", kCompressorPedal},
});

// ---- Presets (ADR-0436): a few named settings for each kind, each naming the
// parameters it sets and leaving the rest as they are.
constexpr auto kOverdriveBlues = std::to_array<ParameterValue>({
    {Ped::kDrive, 8.0},
    {Ped::kTone, 10.0},
    {Ped::kLevel, 0.0},
});
constexpr auto kOverdriveCrunch = std::to_array<ParameterValue>({
    {Ped::kDrive, 16.0},
    {Ped::kTone, 0.0},
    {Ped::kLevel, -2.0},
});
constexpr auto kOverdriveBoost = std::to_array<ParameterValue>({
    {Ped::kDrive, 4.0},
    {Ped::kTone, 20.0},
    {Ped::kLevel, 4.0},
});
constexpr auto kOverdrivePresets = std::to_array<EffectPreset>({
    {"blues", kOverdriveBlues},
    {"crunch", kOverdriveCrunch},
    {"boost", kOverdriveBoost},
});

constexpr auto kDistortionClassic = std::to_array<ParameterValue>({
    {Ped::kDrive, 24.0},
    {Ped::kTone, 0.0},
    {Ped::kLevel, -4.0},
});
constexpr auto kDistortionTight = std::to_array<ParameterValue>({
    {Ped::kDrive, 30.0},
    {Ped::kTone, -10.0},
    {Ped::kLevel, -6.0},
});
constexpr auto kDistortionWall = std::to_array<ParameterValue>({
    {Ped::kDrive, 38.0},
    {Ped::kTone, 15.0},
    {Ped::kLevel, -8.0},
});
constexpr auto kDistortionPresets = std::to_array<EffectPreset>({
    {"classic", kDistortionClassic},
    {"tight", kDistortionTight},
    {"wall", kDistortionWall},
});

constexpr auto kFuzzVintage = std::to_array<ParameterValue>({
    {Ped::kDrive, 30.0},
    {Ped::kTone, 0.0},
    {Ped::kLevel, -4.0},
    {Ped::kStarve, 20.0},
});
constexpr auto kFuzzSputter = std::to_array<ParameterValue>({
    {Ped::kDrive, 34.0},
    {Ped::kTone, -10.0},
    {Ped::kLevel, -4.0},
    {Ped::kStarve, 65.0},
});
constexpr auto kFuzzWoolly = std::to_array<ParameterValue>({
    {Ped::kDrive, 44.0},
    {Ped::kTone, -30.0},
    {Ped::kLevel, -6.0},
    {Ped::kStarve, 0.0},
});
constexpr auto kFuzzPresets = std::to_array<EffectPreset>({
    {"vintage", kFuzzVintage},
    {"sputter", kFuzzSputter},
    {"woolly", kFuzzWoolly},
});

constexpr auto kAmpSparkle = std::to_array<ParameterValue>({
    {AmpP::kGain, 25.0},
    {AmpP::kBass, 55.0},
    {AmpP::kMiddle, 50.0},
    {AmpP::kTreble, 65.0},
    {AmpP::kPresence, 40.0},
    {AmpP::kMaster, 0.0},
    {AmpP::kVoicing, static_cast<double>(AmpVoicing::Clean)},
});
constexpr auto kAmpEdge = std::to_array<ParameterValue>({
    {AmpP::kGain, 45.0},
    {AmpP::kBass, 50.0},
    {AmpP::kMiddle, 55.0},
    {AmpP::kTreble, 55.0},
    {AmpP::kPresence, 45.0},
    {AmpP::kMaster, 0.0},
    {AmpP::kVoicing, static_cast<double>(AmpVoicing::Crunch)},
});
constexpr auto kAmpRoar = std::to_array<ParameterValue>({
    {AmpP::kGain, 62.0},
    {AmpP::kBass, 55.0},
    {AmpP::kMiddle, 60.0},
    {AmpP::kTreble, 55.0},
    {AmpP::kPresence, 50.0},
    {AmpP::kMaster, 0.0},
    {AmpP::kVoicing, static_cast<double>(AmpVoicing::Crunch)},
});
constexpr auto kAmpSinging = std::to_array<ParameterValue>({
    {AmpP::kGain, 70.0},
    {AmpP::kBass, 50.0},
    {AmpP::kMiddle, 60.0},
    {AmpP::kTreble, 60.0},
    {AmpP::kPresence, 45.0},
    {AmpP::kMaster, -2.0},
    {AmpP::kVoicing, static_cast<double>(AmpVoicing::Lead)},
});
constexpr auto kAmpModern = std::to_array<ParameterValue>({
    {AmpP::kGain, 85.0},
    {AmpP::kBass, 60.0},
    {AmpP::kMiddle, 35.0},
    {AmpP::kTreble, 60.0},
    {AmpP::kPresence, 55.0},
    {AmpP::kMaster, -4.0},
    {AmpP::kVoicing, static_cast<double>(AmpVoicing::Lead)},
});
constexpr auto kAmpPresets = std::to_array<EffectPreset>({
    {"sparkle", kAmpSparkle},
    {"edge", kAmpEdge},
    {"roar", kAmpRoar},
    {"singing", kAmpSinging},
    {"modern", kAmpModern},
});

constexpr auto kEqualizerScoop = std::to_array<ParameterValue>({
    {Eq::of(0, Eq::kShape), static_cast<double>(EqShape::LowShelf)},
    {Eq::of(0, Eq::kFrequency), 100.0},
    {Eq::of(0, Eq::kGain), 3.0},
    {Eq::of(0, Eq::kQ), 0.707},
    {Eq::of(0, Eq::kSlope), static_cast<double>(EqSlope::Twelve)},
    {Eq::of(1, Eq::kShape), static_cast<double>(EqShape::Bell)},
    {Eq::of(1, Eq::kFrequency), 600.0},
    {Eq::of(1, Eq::kGain), -6.0},
    {Eq::of(1, Eq::kQ), 0.8},
    {Eq::of(1, Eq::kSlope), static_cast<double>(EqSlope::Twelve)},
    {Eq::of(2, Eq::kShape), static_cast<double>(EqShape::HighShelf)},
    {Eq::of(2, Eq::kFrequency), 5000.0},
    {Eq::of(2, Eq::kGain), 3.0},
    {Eq::of(2, Eq::kQ), 0.707},
    {Eq::of(2, Eq::kSlope), static_cast<double>(EqSlope::Twelve)},
    {Eq::of(3, Eq::kShape), static_cast<double>(EqShape::None)},
});
constexpr auto kEqualizerPresence = std::to_array<ParameterValue>({
    {Eq::of(0, Eq::kShape), static_cast<double>(EqShape::Bell)},
    {Eq::of(0, Eq::kFrequency), 3000.0},
    {Eq::of(0, Eq::kGain), 4.0},
    {Eq::of(0, Eq::kQ), 1.0},
    {Eq::of(0, Eq::kSlope), static_cast<double>(EqSlope::Twelve)},
    {Eq::of(1, Eq::kShape), static_cast<double>(EqShape::HighShelf)},
    {Eq::of(1, Eq::kFrequency), 8000.0},
    {Eq::of(1, Eq::kGain), 2.0},
    {Eq::of(1, Eq::kQ), 0.707},
    {Eq::of(1, Eq::kSlope), static_cast<double>(EqSlope::Twelve)},
    {Eq::of(2, Eq::kShape), static_cast<double>(EqShape::None)},
    {Eq::of(3, Eq::kShape), static_cast<double>(EqShape::None)},
});
constexpr auto kEqualizerWarm = std::to_array<ParameterValue>({
    {Eq::of(0, Eq::kShape), static_cast<double>(EqShape::LowShelf)},
    {Eq::of(0, Eq::kFrequency), 150.0},
    {Eq::of(0, Eq::kGain), 3.0},
    {Eq::of(0, Eq::kQ), 0.707},
    {Eq::of(0, Eq::kSlope), static_cast<double>(EqSlope::Twelve)},
    {Eq::of(1, Eq::kShape), static_cast<double>(EqShape::HighShelf)},
    {Eq::of(1, Eq::kFrequency), 6000.0},
    {Eq::of(1, Eq::kGain), -4.0},
    {Eq::of(1, Eq::kQ), 0.707},
    {Eq::of(1, Eq::kSlope), static_cast<double>(EqSlope::Twelve)},
    {Eq::of(2, Eq::kShape), static_cast<double>(EqShape::None)},
    {Eq::of(3, Eq::kShape), static_cast<double>(EqShape::None)},
});
constexpr auto kEqualizerTight = std::to_array<ParameterValue>({
    {Eq::of(0, Eq::kShape), static_cast<double>(EqShape::LowCut)},
    {Eq::of(0, Eq::kFrequency), 80.0},
    {Eq::of(0, Eq::kGain), 0.0},
    {Eq::of(0, Eq::kQ), 0.707},
    {Eq::of(0, Eq::kSlope), static_cast<double>(EqSlope::TwentyFour)},
    {Eq::of(1, Eq::kShape), static_cast<double>(EqShape::Bell)},
    {Eq::of(1, Eq::kFrequency), 250.0},
    {Eq::of(1, Eq::kGain), -3.0},
    {Eq::of(1, Eq::kQ), 1.0},
    {Eq::of(1, Eq::kSlope), static_cast<double>(EqSlope::Twelve)},
    {Eq::of(2, Eq::kShape), static_cast<double>(EqShape::None)},
    {Eq::of(3, Eq::kShape), static_cast<double>(EqShape::None)},
});
constexpr auto kEqualizerPresets = std::to_array<EffectPreset>({
    {"scoop", kEqualizerScoop},
    {"presence", kEqualizerPresence},
    {"warm", kEqualizerWarm},
    {"tight", kEqualizerTight},
});

constexpr auto kChorusClassic = std::to_array<ParameterValue>({
    {ChoP::kRate, 0.6},
    {ChoP::kDepth, 40.0},
    {ChoP::kDelay, 12.0},
    {ChoP::kWidth, 100.0},
    {ChoP::kMix, 50.0},
});
constexpr auto kChorusShimmer = std::to_array<ParameterValue>({
    {ChoP::kRate, 1.4},
    {ChoP::kDepth, 25.0},
    {ChoP::kDelay, 8.0},
    {ChoP::kWidth, 100.0},
    {ChoP::kMix, 40.0},
});
constexpr auto kChorusLush = std::to_array<ParameterValue>({
    {ChoP::kRate, 0.3},
    {ChoP::kDepth, 65.0},
    {ChoP::kDelay, 18.0},
    {ChoP::kWidth, 100.0},
    {ChoP::kMix, 55.0},
});
constexpr auto kChorusPresets = std::to_array<EffectPreset>({
    {"classic", kChorusClassic},
    {"shimmer", kChorusShimmer},
    {"lush", kChorusLush},
});

constexpr auto kFlangerJet = std::to_array<ParameterValue>({
    {FlaP::kRate, 0.2},
    {FlaP::kDepth, 70.0},
    {FlaP::kDelay, 3.0},
    {FlaP::kFeedback, 70.0},
    {FlaP::kMix, 50.0},
});
constexpr auto kFlangerSubtle = std::to_array<ParameterValue>({
    {FlaP::kRate, 0.5},
    {FlaP::kDepth, 30.0},
    {FlaP::kDelay, 2.0},
    {FlaP::kFeedback, 25.0},
    {FlaP::kMix, 35.0},
});
constexpr auto kFlangerPresets = std::to_array<EffectPreset>({
    {"jet", kFlangerJet},
    {"subtle", kFlangerSubtle},
});

constexpr auto kPhaserClassic = std::to_array<ParameterValue>({
    {PhaP::kRate, 0.5},
    {PhaP::kDepth, 60.0},
    {PhaP::kStages, static_cast<double>(PhaserStages::Four)},
    {PhaP::kFeedback, 30.0},
    {PhaP::kVibe, 0.0},
    {PhaP::kMix, 50.0},
});
constexpr auto kPhaserDeep = std::to_array<ParameterValue>({
    {PhaP::kRate, 0.25},
    {PhaP::kDepth, 80.0},
    {PhaP::kStages, static_cast<double>(PhaserStages::Eight)},
    {PhaP::kFeedback, 55.0},
    {PhaP::kVibe, 0.0},
    {PhaP::kMix, 55.0},
});
constexpr auto kPhaserVibe = std::to_array<ParameterValue>({
    {PhaP::kRate, 4.5},
    {PhaP::kDepth, 70.0},
    {PhaP::kVibe, 1.0},
    {PhaP::kMix, 100.0},
});
constexpr auto kPhaserPresets = std::to_array<EffectPreset>({
    {"classic", kPhaserClassic},
    {"deep", kPhaserDeep},
    {"vibe", kPhaserVibe},
});

constexpr auto kTremoloVintage = std::to_array<ParameterValue>({
    {TreP::kRate, 5.0},
    {TreP::kDepth, 55.0},
    {TreP::kShape, static_cast<double>(TremoloShape::Sine)},
});
constexpr auto kTremoloChoppy = std::to_array<ParameterValue>({
    {TreP::kRate, 7.0},
    {TreP::kDepth, 85.0},
    {TreP::kShape, static_cast<double>(TremoloShape::Square)},
});
constexpr auto kTremoloSlow = std::to_array<ParameterValue>({
    {TreP::kRate, 2.0},
    {TreP::kDepth, 40.0},
    {TreP::kShape, static_cast<double>(TremoloShape::Triangle)},
});
constexpr auto kTremoloPresets = std::to_array<EffectPreset>({
    {"vintage", kTremoloVintage},
    {"choppy", kTremoloChoppy},
    {"slow", kTremoloSlow},
});

constexpr auto kRotaryChorale = std::to_array<ParameterValue>({
    {RotP::kSpeed, static_cast<double>(RotarySpeed::Slow)},
});
constexpr auto kRotaryTremolo = std::to_array<ParameterValue>({
    {RotP::kSpeed, static_cast<double>(RotarySpeed::Fast)},
});
constexpr auto kRotaryPresets = std::to_array<EffectPreset>({
    {"chorale", kRotaryChorale},
    {"tremolo", kRotaryTremolo},
});

constexpr auto kWahCry = std::to_array<ParameterValue>({
    {WahP::kMode, static_cast<double>(WahMode::Pedal)},
    {WahP::kLow, 350.0},
    {WahP::kHigh, 2200.0},
    {WahP::kResonance, 5.0},
});
constexpr auto kWahFunk = std::to_array<ParameterValue>({
    {WahP::kMode, static_cast<double>(WahMode::Envelope)},
    {WahP::kSensitivity, 70.0},
    {WahP::kLow, 300.0},
    {WahP::kHigh, 2000.0},
    {WahP::kAttack, 5.0},
    {WahP::kRelease, 120.0},
});
constexpr auto kWahVocal = std::to_array<ParameterValue>({
    {WahP::kMode, static_cast<double>(WahMode::Pedal)},
    {WahP::kLow, 400.0},
    {WahP::kHigh, 2400.0},
    {WahP::kResonance, 8.0},
});
constexpr auto kWahPresets = std::to_array<EffectPreset>({
    {"cry", kWahCry},
    {"funk", kWahFunk},
    {"vocal", kWahVocal},
});

constexpr auto kDelaySlapback = std::to_array<ParameterValue>({
    {Del::kTime, 110.0},
    {Del::kFeedback, 15.0},
    {Del::kMix, 25.0},
    {Del::kCharacter, static_cast<double>(DelayCharacter::Clean)},
});
constexpr auto kDelayEighths = std::to_array<ParameterValue>({
    {Del::kTime, 375.0},
    {Del::kFeedback, 35.0},
    {Del::kMix, 30.0},
    {Del::kHighCut, 6000.0},
    {Del::kCharacter, static_cast<double>(DelayCharacter::Clean)},
});
constexpr auto kDelayAmbient = std::to_array<ParameterValue>({
    {Del::kTime, 520.0},
    {Del::kFeedback, 55.0},
    {Del::kMix, 35.0},
    {Del::kWidth, 100.0},
    {Del::kHighCut, 5000.0},
    {Del::kCharacter, static_cast<double>(DelayCharacter::Warm)},
});
constexpr auto kDelayTape = std::to_array<ParameterValue>({
    {Del::kTime, 330.0},
    {Del::kFeedback, 40.0},
    {Del::kMix, 30.0},
    {Del::kCharacter, static_cast<double>(DelayCharacter::Tape)},
    {Del::kWow, 25.0},
});
constexpr auto kDelayPresets = std::to_array<EffectPreset>({
    {"slapback", kDelaySlapback},
    {"eighths", kDelayEighths},
    {"ambient", kDelayAmbient},
    {"tape", kDelayTape},
});

constexpr auto kReverbRoom = std::to_array<ParameterValue>({
    {Rev::kType, static_cast<double>(ReverbType::Room)},
    {Rev::kDecay, 0.8},
    {Rev::kSpace, 30.0},
    {Rev::kMix, 18.0},
});
constexpr auto kReverbPlate = std::to_array<ParameterValue>({
    {Rev::kType, static_cast<double>(ReverbType::Plate)},
    {Rev::kDecay, 1.6},
    {Rev::kBrightness, 70.0},
    {Rev::kMix, 22.0},
});
constexpr auto kReverbHall = std::to_array<ParameterValue>({
    {Rev::kType, static_cast<double>(ReverbType::Hall)},
    {Rev::kDecay, 2.6},
    {Rev::kSpace, 70.0},
    {Rev::kMix, 25.0},
});
constexpr auto kReverbAmbience = std::to_array<ParameterValue>({
    {Rev::kType, static_cast<double>(ReverbType::Room)},
    {Rev::kDecay, 0.4},
    {Rev::kPreDelay, 5.0},
    {Rev::kMix, 12.0},
});
constexpr auto kReverbPresets = std::to_array<EffectPreset>({
    {"room", kReverbRoom},
    {"plate", kReverbPlate},
    {"hall", kReverbHall},
    {"ambience", kReverbAmbience},
});

// Every macro's moves and setup name parameters its kind has, and no more
// values than one macro may set.
consteval bool tableHolds(std::span<const Macro> macros, std::size_t parameters) {
    for (const Macro& macro : macros) {
        if (macro.moves.empty() || macro.moves.size() + macro.setup.size() > kMostMacroValues) {
            return false;
        }
        for (const MacroMove& move : macro.moves) {
            if (move.parameter >= parameters) {
                return false;
            }
        }
        for (const MacroSetting& setting : macro.setup) {
            if (setting.parameter >= parameters) {
                return false;
            }
        }
        if (macro.need && macro.need->parameter >= parameters) {
            return false;
        }
    }
    return true;
}
static_assert(tableHolds(kEqMacros, Eq::kWarmth + 1));
static_assert(tableHolds(kCompressorMacros, Comp::kListen + 1));
static_assert(tableHolds(kSaturationMacros, Sat::kCount));
static_assert(tableHolds(kReverbMacros, Rev::kMix + 1));
static_assert(tableHolds(kDelayMacros, Del::kMix + 1));
static_assert(tableHolds(kTransientMacros, Tra::kLows + 1));
static_assert(tableHolds(kLimiterMacros, Lim::kTruePeak + 1));
static_assert(tableHolds(kUtilityMacros, Uti::kMonoBelow + 1));
static_assert(tableHolds(kMultibandMacros, Mb::kMix + 1));
static_assert(tableHolds(kPedalMacros, Ped::kLevel + 1));
static_assert(tableHolds(kFuzzMacros, Ped::kStarve + 1));
static_assert(tableHolds(kAmpMacros, AmpP::kVoicing + 1));
static_assert(tableHolds(kChorusMacros, ChoP::kMix + 1));
static_assert(tableHolds(kFlangerMacros, FlaP::kMix + 1));
static_assert(tableHolds(kPhaserMacros, PhaP::kMix + 1));
static_assert(tableHolds(kTremoloMacros, TreP::kWidth + 1));
static_assert(tableHolds(kRotaryMacros, RotP::kMix + 1));
static_assert(tableHolds(kWahMacros, WahP::kMix + 1));
static_assert(tableHolds(kVolumeMacros, VolP::kTaper + 1));

// Where `value` of parameter `place` of `kind` stands on its travel, between
// the move's ends: 0 at `from`, 1 at `to`, held to them.
double positionOf(const EffectParameter& spec, const MacroMove& move, double value) noexcept {
    const double from = parameterShare(spec, move.from);
    const double to = parameterShare(spec, move.to);
    if (from == to) {
        return 0.0;
    }
    return std::clamp((parameterShare(spec, value) - from) / (to - from), 0.0, 1.0);
}

// The value the move gives at `position`.
double valueOf(const EffectParameter& spec, const MacroMove& move, double position) noexcept {
    const double from = parameterShare(spec, move.from);
    const double to = parameterShare(spec, move.to);
    return parameterValueAt(spec, from + (to - from) * position);
}

// Whether the place the macro would use has not been used: its need's
// parameter is at its default.
bool placeIsFree(const Effect& effect, const Macro& macro) noexcept {
    if (!macro.need || macro.setup.empty()) {
        return false;
    }
    const std::span<const EffectParameter> parameters = effectParameters(effect.kind);
    const std::size_t at = macro.need->parameter;
    return at < parameters.size() && at < effect.values.size() &&
           effect.values[at] == parameters[at].initial;
}

bool needMet(const Effect& effect, const Macro& macro) noexcept {
    if (!macro.need) {
        return true;
    }
    const std::size_t at = macro.need->parameter;
    if (at >= effect.values.size()) {
        return false;
    }
    return (effect.values[at] == macro.need->value) == macro.need->equal;
}

void checkIndex(std::span<const Effect> chain, std::size_t index) {
    if (index >= chain.size()) {
        throw std::out_of_range(std::format("no effect {} in a chain of {}", index, chain.size()));
    }
}

} // namespace

std::span<const Macro> effectMacros(EffectKind kind) noexcept {
    switch (kind) {
    case EffectKind::Utility:
        return kUtilityMacros;
    case EffectKind::Equalizer:
        return kEqMacros;
    case EffectKind::Compressor:
        return kCompressorMacros;
    case EffectKind::Saturation:
        return kSaturationMacros;
    case EffectKind::Reverb:
        return kReverbMacros;
    case EffectKind::Delay:
        return kDelayMacros;
    case EffectKind::TransientShaper:
        return kTransientMacros;
    case EffectKind::Limiter:
        return kLimiterMacros;
    case EffectKind::Multiband:
        return kMultibandMacros;
    case EffectKind::Overdrive:
    case EffectKind::Distortion:
        return kPedalMacros;
    case EffectKind::Fuzz:
        return kFuzzMacros;
    case EffectKind::Amp:
        return kAmpMacros;
    case EffectKind::Chorus:
        return kChorusMacros;
    case EffectKind::Flanger:
        return kFlangerMacros;
    case EffectKind::Phaser:
        return kPhaserMacros;
    case EffectKind::Tremolo:
        return kTremoloMacros;
    case EffectKind::Rotary:
        return kRotaryMacros;
    case EffectKind::Wah:
        return kWahMacros;
    case EffectKind::Volume:
        return kVolumeMacros;
    // The kinds that only sit in a rig, whose cards show them (ADR-0441).
    case EffectKind::Cabinet:
        return kCabinetMacros;
    case EffectKind::Split:
        return kSplitMacros;
    case EffectKind::Mix:
        return kMixMacros;
    case EffectKind::Gate:
        return kGateMacros;
    case EffectKind::Capture:
        return kCaptureMacros;
    case EffectKind::Octaver:
        return kOctaverMacros;
    case EffectKind::Whammy:
        return kWhammyMacros;
    }
    return {};
}

bool macroApplies(const Effect& effect, const Macro& macro) noexcept {
    return effect.values.size() == effectParameters(effect.kind).size() &&
           (needMet(effect, macro) || placeIsFree(effect, macro));
}

FaceMacros faceMacros(const Effect& effect) noexcept {
    FaceMacros face;
    const std::span<const Macro> macros = effectMacros(effect.kind);
    for (std::size_t m = 0; m < macros.size() && face.count < kMostMacros; ++m) {
        if (macroApplies(effect, macros[m])) {
            face.places[face.count++] = m;
        }
    }
    return face;
}

std::optional<std::size_t> findMacro(const Effect& effect, std::string_view name) noexcept {
    const std::span<const Macro> macros = effectMacros(effect.kind);
    for (std::size_t m = 0; m < macros.size(); ++m) {
        if (macros[m].name == name && macroApplies(effect, macros[m])) {
            return m;
        }
    }
    return std::nullopt;
}

double macroPosition(const Effect& effect, const Macro& macro) noexcept {
    const std::span<const EffectParameter> parameters = effectParameters(effect.kind);
    const MacroMove& lead = macro.moves.front();
    if (lead.parameter >= parameters.size() || lead.parameter >= effect.values.size()) {
        return 0.0;
    }
    return positionOf(parameters[lead.parameter], lead, effect.values[lead.parameter]);
}

double macroDefaultPosition(EffectKind kind, const Macro& macro) noexcept {
    return macroPosition(Effect::of(kind), macro);
}

double macroLeadValue(EffectKind kind, const Macro& macro, double position) noexcept {
    const std::span<const EffectParameter> parameters = effectParameters(kind);
    const MacroMove& lead = macro.moves.front();
    const double at = std::isnan(position) ? 0.0 : std::clamp(position, 0.0, 1.0);
    return lead.parameter < parameters.size() ? valueOf(parameters[lead.parameter], lead, at) : 0.0;
}

MacroValues macroValues(const Effect& effect, const Macro& macro, double position) noexcept {
    MacroValues out;
    if (!macroApplies(effect, macro)) {
        return out;
    }
    const std::span<const EffectParameter> parameters = effectParameters(effect.kind);
    const double at = std::isnan(position) ? 0.0 : std::clamp(position, 0.0, 1.0);
    if (!needMet(effect, macro)) {
        for (const MacroSetting& setting : macro.setup) {
            out.values[out.count++] = {setting.parameter, setting.value};
        }
    }
    for (const MacroMove& move : macro.moves) {
        out.values[out.count++] = {move.parameter, valueOf(parameters[move.parameter], move, at)};
    }
    return out;
}

std::unique_ptr<Command> setEffectParameters(const Song& song, ChainPlace place, std::size_t index,
                                             std::span<const ParameterValue> values,
                                             std::string_view name) {
    const std::vector<Effect>& now = song.effects(place);
    checkIndex(now, index);
    const std::span<const EffectParameter> parameters = effectParameters(now[index].kind);
    for (const ParameterValue& set : values) {
        if (set.parameter >= parameters.size()) {
            throw std::out_of_range(
                std::format("a {} has no parameter {}", nameOf(now[index].kind), set.parameter));
        }
    }
    std::vector<Effect> chain = now;
    bool changed = false;
    for (const ParameterValue& set : values) {
        const double kept = clampParameterValue(parameters[set.parameter], set.value);
        double& at = chain[index].values[set.parameter];
        if (at != kept) {
            at = kept;
            changed = true;
        }
    }
    if (!changed) {
        return nullptr;
    }
    checkEffects(chain);
    return std::make_unique<SetEffects>(place, std::move(chain), std::string(name));
}

std::span<const EffectPreset> effectPresets(EffectKind kind) noexcept {
    switch (kind) {
    case EffectKind::Compressor:
        return kCompressorPresets;
    case EffectKind::Overdrive:
        return kOverdrivePresets;
    case EffectKind::Distortion:
        return kDistortionPresets;
    case EffectKind::Fuzz:
        return kFuzzPresets;
    case EffectKind::Amp:
        return kAmpPresets;
    case EffectKind::Equalizer:
        return kEqualizerPresets;
    case EffectKind::Chorus:
        return kChorusPresets;
    case EffectKind::Flanger:
        return kFlangerPresets;
    case EffectKind::Phaser:
        return kPhaserPresets;
    case EffectKind::Tremolo:
        return kTremoloPresets;
    case EffectKind::Rotary:
        return kRotaryPresets;
    case EffectKind::Wah:
        return kWahPresets;
    case EffectKind::Delay:
        return kDelayPresets;
    case EffectKind::Reverb:
        return kReverbPresets;
    default:
        return {};
    }
}

std::optional<std::size_t> findPreset(EffectKind kind, std::string_view name) noexcept {
    const std::span<const EffectPreset> presets = effectPresets(kind);
    for (std::size_t p = 0; p < presets.size(); ++p) {
        if (presets[p].name == name) {
            return p;
        }
    }
    return std::nullopt;
}

std::unique_ptr<Command> setEffectPreset(const Song& song, ChainPlace place, std::size_t index,
                                         std::size_t preset) {
    const std::vector<Effect>& now = song.effects(place);
    checkIndex(now, index);
    const std::span<const EffectPreset> presets = effectPresets(now[index].kind);
    if (preset >= presets.size()) {
        throw std::out_of_range(
            std::format("a {} has no preset {}", nameOf(now[index].kind), preset));
    }
    return setEffectParameters(song, place, index, presets[preset].values,
                               edit_names::kApplyPreset);
}

std::unique_ptr<Command> setEffectMacro(const Song& song, ChainPlace place, std::size_t index,
                                        std::size_t macro, double position) {
    const std::vector<Effect>& now = song.effects(place);
    checkIndex(now, index);
    const std::span<const Macro> macros = effectMacros(now[index].kind);
    if (macro >= macros.size()) {
        throw std::out_of_range(
            std::format("a {} has no macro {}", nameOf(now[index].kind), macro));
    }
    const MacroValues set = macroValues(now[index], macros[macro], position);
    return setEffectParameters(song, place, index, set.span());
}

} // namespace ghostnote::core
