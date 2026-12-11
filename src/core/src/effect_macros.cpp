// SPDX-License-Identifier: AGPL-3.0-or-later
// The macros of each kind of effect and what moving one sets (ADR-0413,
// ADR-0417).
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
    case EffectKind::Cabinet:
    case EffectKind::Split:
    case EffectKind::Mix:
    case EffectKind::Gate:
    case EffectKind::Capture:
    case EffectKind::Octaver:
    case EffectKind::Whammy:
        // A rig's block, which no chain card shows (ADR-0410).
        return {};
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
    return kind == EffectKind::Compressor ? std::span<const EffectPreset>(kCompressorPresets)
                                          : std::span<const EffectPreset>();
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
    return setEffectParameters(song, place, index, presets[preset].values, "Apply preset");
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
