// SPDX-License-Identifier: AGPL-3.0-or-later
// Mixing effects (ADR-0340): the chains of effects a song holds on its tracks,
// its reverb and delay buses and its master, and how much each track sends to
// the buses. Values only: playback turns them into processors.
#pragma once

#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/names.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace ghostnote::core {

/// What an effect does to the sound. Each kind lists its parameters
/// (effectParameters()); new kinds go at the end.
enum class EffectKind : std::uint8_t {
    /// Gain, polarity, mono, stereo width, the sides swapped and the lows
    /// kept mono: a channel strip's utility.
    Utility,
    /// An equaliser of up to 24 bands (ADR-0341).
    Equalizer,
    /// A compressor, down to a limiter (ADR-0343).
    Compressor,
    /// A saturation: a curve driven, oversampled and antialiased (ADR-0344).
    Saturation,
    /// A reverb: a room, a hall or a plate, on the reverb bus (ADR-0345).
    Reverb,
    /// A delay: echoes in ms or in note values of the tempo map, on the delay
    /// bus (ADR-0346).
    Delay,
    /// A transient shaper: the attack and the sustain of each sound raised or
    /// lowered, whatever its level (ADR-0349).
    TransientShaper,
    /// A brickwall limiter with lookahead, sample or true peak, for the
    /// master (ADR-0348).
    Limiter,
    /// Multiband dynamics: two or three bands split by crossovers that sum
    /// flat, each compressed on its own, one depth for all (ADR-0389).
    Multiband,
    /// An overdrive pedal: soft and asymmetric, a mid hump, the lows cut
    /// before the curve (ADR-0411).
    Overdrive,
    /// A distortion pedal: harder, more gain, a tighter low cut (ADR-0411).
    Distortion,
    /// A fuzz pedal: hard and asymmetric, gating when starved (ADR-0411).
    Fuzz,
    /// A guitar cabinet: one or two impulse responses convolved and blended
    /// (ADR-0410, section 10). Only in a rig: it plays the files its block
    /// carries.
    Cabinet,
    /// A guitar amp of Ghostnote's own: two or three driven stages with
    /// filters between them in one oversampled section, a passive tone stack,
    /// a presence shelf and a master level (ADR-0416).
    Amp,
    /// A split (ADR-0410, section 2): two outputs, both the whole sound, a
    /// balance of it, or what is below and above a crossover. Only in a rig.
    Split,
    /// A mix (ADR-0410, section 2): up to four inputs, each at its level and
    /// pan, made one stereo output. Only in a rig.
    Mix,
    /// A chorus: the sound mixed with copies of it delayed by a time that
    /// swings slowly, two sides out of one (ADR-0426).
    Chorus,
    /// A flanger: a short swept delay mixed in, with feedback, two sides out
    /// of one (ADR-0426).
    Flanger,
    /// A phaser: allpass stages swept by a slow wave, one of the settings a
    /// four-stage vibe (ADR-0426).
    Phaser,
    /// A tremolo: the level swung by a slow wave of a chosen shape
    /// (ADR-0426).
    Tremolo,
    /// A capture of a real amp or pedal, played by a neural network (ADR-0410,
    /// section 9, ADR-0212). Only in a rig: it plays the file its block
    /// carries.
    Capture,
    /// A noise gate (ADR-0410, section 6 and ADR-0427): keyed by the track's
    /// notes, or by a threshold on the level. Only in a rig.
    Gate,
    /// A rotary speaker: a horn and a drum apart, each its own rotor with
    /// its Doppler and its swell, two mics (ADR-0428).
    Rotary,
    /// A wah: one resonant band-pass swept by a position from 0 (heel,
    /// closed) to 1 (toe, open), set by hand, followed from the wah marks or
    /// the notes, or opened by the level (ADR-0431).
    Wah,

    /// A volume pedal: the level set by the pedal's position, along a taper
    /// (ADR-0430).
    Volume,
    /// An octaver: up to two layers of the track's own notes struck again an
    /// interval away, each at its level beside the dry sound. Made at the
    /// source, it stands at a rig's input (ADR-0410, section 7).
    Octaver,
    /// A whammy pedal: one layer of the track's notes moved by an interval
    /// between the heel's and the toe's, set by the pedal's position, beside
    /// the dry sound. Made at the source, it stands at a rig's input
    /// (ADR-0410, section 7).
    Whammy,
};
template <>
struct EnumNames<EffectKind> {
    static constexpr auto kNames = std::to_array<std::string_view>(
        {"utility",          "eq",      "compressor", "saturation", "reverb",     "delay",
         "transient-shaper", "limiter", "multiband",  "overdrive",  "distortion", "fuzz",
         "cabinet",          "amp",     "split",      "mix",        "chorus",     "flanger",
         "phaser",           "tremolo", "capture",    "gate",       "rotary",     "wah",
         "volume",           "octaver", "whammy"});
};
static_assert(namesEnd(EffectKind::Whammy));

/// Whether a kind sits only in a rig (ADR-0410, section 2): it needs a file,
/// a cable or the track's notes, which a chain of mixing effects has not.
[[nodiscard]] bool onlyInRig(EffectKind kind) noexcept;

/// Whether a kind is made at the source, from the track's notes, rather than
/// from its sound (ADR-0410, section 7): an octaver and a whammy pedal. Such
/// a block stands at the rig's input, before every other block.
[[nodiscard]] bool madeAtSource(EffectKind kind) noexcept;

/// How a parameter's value reads.
enum class ParameterUnit : std::uint8_t {
    Decibels,     ///< a level in dB
    Percent,      ///< a share, 100 for all
    Switch,       ///< 0 for off, 1 for on
    Hertz,        ///< a frequency in Hz
    Quality,      ///< a filter's Q: its centre frequency over its width
    Choice,       ///< one of its choices, by its place in their list
    Milliseconds, ///< a time in ms
    Ratio,        ///< a compressor's ratio, n to 1, up to infinity ("inf")
    Seconds,      ///< a time in s
    Semitones,    ///< an interval in semitones, 12 to the octave
};
template <>
struct EnumNames<ParameterUnit> {
    static constexpr auto kNames = std::to_array<std::string_view>(
        {"dB", "%", "switch", "Hz", "Q", "choice", "ms", "ratio", "s", "st"});
};
static_assert(namesEnd(ParameterUnit::Semitones));

/// One parameter of a kind of effect: its name (as `ghostnote-cli` and the
/// native format write it), its unit, its range and its default. A parameter's
/// place in its kind's list is its identifier: parameters are only added at
/// the end.
struct EffectParameter {
    std::string_view name;
    ParameterUnit unit = ParameterUnit::Decibels;
    double min = 0.0;
    double max = 1.0;
    double initial = 0.0;
    /// A choice's names, in order: its value is the place of one of them.
    std::span<const std::string_view> choices{};

    /// Whether `value` may be this parameter's: a number in its range, and a
    /// whole number for a switch or a choice.
    [[nodiscard]] bool allows(double value) const noexcept;

    /// Whether it may move gradually from one value to another during the
    /// song (ADR-0342): any but a switch, a choice or a ratio, which change
    /// at once (a ratio may be infinity, which nothing glides to or from).
    [[nodiscard]] constexpr bool glides() const noexcept {
        return unit != ParameterUnit::Switch && unit != ParameterUnit::Choice &&
               unit != ParameterUnit::Ratio;
    }
};

/// The utility's parameters, by their place in its list.
struct UtilityParameter {
    static constexpr std::size_t kGain = 0;  ///< dB, -48 to +24
    static constexpr std::size_t kPhase = 1; ///< the polarity inverted
    static constexpr std::size_t kMono = 2;  ///< both sides their sum
    static constexpr std::size_t kWidth = 3; ///< %, 0 (mono) to 200; a stereo sound's
    static constexpr std::size_t kSwap = 4;  ///< left and right swapped (ADR-0386)
    /// Hz, 0 (off) to 500: a stereo sound's side taken away below it, so
    /// that its lows are mono (ADR-0386).
    static constexpr std::size_t kMonoBelow = 5;
};

/// What an equaliser's band does to the sound (ADR-0341).
enum class EqShape : std::uint8_t {
    None,      ///< no band: the place is free
    Bell,      ///< a boost or cut around its frequency
    LowShelf,  ///< a boost or cut below its frequency
    HighShelf, ///< a boost or cut above its frequency
    LowCut,    ///< a high-pass: below its frequency taken away
    HighCut,   ///< a low-pass: above its frequency taken away
    Notch,     ///< its frequency taken away, the rest left
};
template <>
struct EnumNames<EqShape> {
    static constexpr auto kNames = std::to_array<std::string_view>(
        {"none", "bell", "low-shelf", "high-shelf", "low-cut", "high-cut", "notch"});
};
static_assert(namesEnd(EqShape::Notch));

/// How steeply a cut falls, in dB per octave.
enum class EqSlope : std::uint8_t {
    Twelve,
    TwentyFour,
    ThirtySix,
    FortyEight,
};
template <>
struct EnumNames<EqSlope> {
    static constexpr auto kNames = std::to_array<std::string_view>({"12", "24", "36", "48"});
};
static_assert(namesEnd(EqSlope::FortyEight));

/// The equaliser's parameters, by their place in its list: its output, then
/// kBands bands of kPerBand parameters each, named "band<n>-<name>" with n
/// from 0 (band0-shape, band0-frequency...), then its warmth.
struct EqParameter {
    static constexpr std::size_t kOutput = 0; ///< dB, -24 to +24
    static constexpr std::size_t kBands = 24;
    static constexpr std::size_t kFirstBand = 1;
    static constexpr std::size_t kPerBand = 6;
    // A band's parameters, by their place among its own.
    static constexpr std::size_t kShape = 0;     ///< an EqShape
    static constexpr std::size_t kFrequency = 1; ///< Hz, 10 to 22000
    static constexpr std::size_t kGain = 2;      ///< dB, -30 to +30; a bell's and a shelf's
    static constexpr std::size_t kQ = 3;         ///< 0.1 to 40; a bell's, a notch's, a cut's
    static constexpr std::size_t kSlope = 4;     ///< an EqSlope; a cut's
    static constexpr std::size_t kBypass = 5;    ///< the band heard as if it were not there

    /// The place of parameter `field` of band `band` in the equaliser's list.
    [[nodiscard]] static constexpr std::size_t of(std::size_t band, std::size_t field) noexcept {
        return kFirstBand + (band * kPerBand) + field;
    }

    /// %, 0 (off) to 100: a warm character from the saturation's core after
    /// the bands, the amount both its share of the sound and its drive
    /// (ADR-0412).
    static constexpr std::size_t kWarmth = kFirstBand + (kBands * kPerBand);
    /// The drive in dB into the warm character at a warmth of 100 %.
    static constexpr double kMostWarmthDrive = 12.0;
    /// A switch: the output raised or lowered by an estimate of how much
    /// louder or softer the bands make the sound (eqAutoGain(), ADR-0424),
    /// so that a change is heard at the same loudness.
    static constexpr std::size_t kAutoGain = kWarmth + 1;
    /// The bands the equaliser's macros set up when free (ADR-0417): a band
    /// added goes past them while another is free (firstFreeEqBand()).
    static constexpr std::size_t kMacroBands = 4;
};

/// How a compressor works (ADR-0343): each character its own curve and
/// timing, none sounding like another.
enum class CompressorCharacter : std::uint8_t {
    Clean, ///< the curve and the times as set, from the peaks
    Glue,  ///< from the average level, a softer knee, a release that follows
    Punch, ///< a harder knee and a slower attack that lets the hits through
    Opto,  ///< a very soft knee, slow to grip, a release in two stages
};
template <>
struct EnumNames<CompressorCharacter> {
    static constexpr auto kNames =
        std::to_array<std::string_view>({"clean", "glue", "punch", "opto"});
};
static_assert(namesEnd(CompressorCharacter::Opto));

/// A colour from the saturation's core that another effect may give its sound
/// (ADR-0412): none, or one of the saturation's styles.
enum class EffectColour : std::uint8_t {
    None, ///< the sound as the effect makes it
    Tube, ///< soft and biased: the second harmonic first
    Tape, ///< soft, the highs emphasised, a high loss and a head bump
    Warm, ///< soft, the lows driven most
    Clip, ///< hard and symmetric: odd harmonics
};
template <>
struct EnumNames<EffectColour> {
    static constexpr auto kNames =
        std::to_array<std::string_view>({"none", "tube", "tape", "warm", "clip"});
};
static_assert(namesEnd(EffectColour::Clip));

/// Where a compressor's colour bends the sound (ADR-0412).
enum class ColourPlace : std::uint8_t {
    After,  ///< what comes out, its mix and makeup included
    Before, ///< what goes in, so that the detector hears it coloured
};
template <>
struct EnumNames<ColourPlace> {
    static constexpr auto kNames = std::to_array<std::string_view>({"after", "before"});
};
static_assert(namesEnd(ColourPlace::Before));

/// The compressor's parameters, by their place in its list (ADR-0343).
struct CompressorParameter {
    static constexpr std::size_t kThreshold = 0;    ///< dB, -60 to 0
    static constexpr std::size_t kRatio = 1;        ///< 1 to infinity, a limiter
    static constexpr std::size_t kAttack = 2;       ///< ms, 0 to 300
    static constexpr std::size_t kRelease = 3;      ///< ms, 5 to 5000
    static constexpr std::size_t kKnee = 4;         ///< dB, 0 (hard) to 24
    static constexpr std::size_t kRange = 5;        ///< dB, 0 to 60: the most it takes off
    static constexpr std::size_t kMix = 6;          ///< %, 0 (dry) to 100
    static constexpr std::size_t kMakeup = 7;       ///< dB, -24 to 24
    static constexpr std::size_t kAutoMakeup = 8;   ///< an estimate of the level taken off, added
    static constexpr std::size_t kLink = 9;         ///< %, 0 (each side its own) to 100
    static constexpr std::size_t kSidechainHp = 10; ///< Hz, 0 (none) to 1000: not heard below
    static constexpr std::size_t kAutoRelease = 11; ///< %, how much the release follows the music
    static constexpr std::size_t kCharacter = 12;   ///< a CompressorCharacter
    static constexpr std::size_t kHold = 13;        ///< ms, 0 to 500, before it releases
    static constexpr std::size_t kLookahead = 14;   ///< ms, 0 to 10; as much latency
    static constexpr std::size_t kOversample = 15;  ///< at twice the rate; adds latency
    // ADR-0412: a colour from the saturation's core and the side chain heard.
    static constexpr std::size_t kColour = 16;      ///< an EffectColour; none by default
    static constexpr std::size_t kColourDrive = 17; ///< dB, 0 to 24, at a threshold of -18
    static constexpr std::size_t kColourPlace = 18; ///< a ColourPlace
    static constexpr std::size_t kColourLink = 19;  ///< %, the threshold's moves in the drive
    static constexpr std::size_t kListen = 20;      ///< what the detector hears, heard
    /// The threshold at which the colour's drive is the drive set; each dB
    /// above it adds the link's share of a dB of drive, each below takes it off.
    static constexpr double kColourThreshold = -18.0;
};

/// How a saturation bends the sound (ADR-0344).
enum class SaturationStyle : std::uint8_t {
    Tube,  ///< soft and biased: the second harmonic first
    Tape,  ///< soft, the highs emphasised, a high loss and a head bump
    Warm,  ///< soft, the lows driven most
    Clip,  ///< hard and symmetric: odd harmonics
    Fuzz,  ///< the fuzz pedal's voicing (ADR-0411): hard, pushed further, lopsided
    Fold,  ///< folded back on itself past full scale: harmonics far up
    Crush, ///< kept with fewer bits the more it is driven: 16 to 2
};
template <>
struct EnumNames<SaturationStyle> {
    static constexpr auto kNames =
        std::to_array<std::string_view>({"tube", "tape", "warm", "clip", "fuzz", "fold", "crush"});
};
static_assert(namesEnd(SaturationStyle::Crush));

/// Which band a saturation keeps clean, driving the rest more.
enum class SaturationClean : std::uint8_t {
    None,  ///< every band driven alike
    Lows,  ///< the lows kept clean
    Highs, ///< the highs kept clean
};
template <>
struct EnumNames<SaturationClean> {
    static constexpr auto kNames = std::to_array<std::string_view>({"none", "lows", "highs"});
};
static_assert(namesEnd(SaturationClean::Highs));

/// How many bands a saturation splits the sound into (ADR-0425), each bent
/// in its own style.
enum class SaturationBands : std::uint8_t {
    One,   ///< the whole sound alike
    Two,   ///< the lows, and the rest above the low split
    Three, ///< the lows, the middle and the highs
};
template <>
struct EnumNames<SaturationBands> {
    static constexpr auto kNames = std::to_array<std::string_view>({"one", "two", "three"});
};
static_assert(namesEnd(SaturationBands::Three));

/// Which of a saturation's bands is heard alone.
enum class SaturationSolo : std::uint8_t {
    None, ///< every band not muted
    Low,
    Mid,
    High,
};
template <>
struct EnumNames<SaturationSolo> {
    static constexpr auto kNames = std::to_array<std::string_view>({"none", "low", "mid", "high"});
};
static_assert(namesEnd(SaturationSolo::High));

/// How many times a saturation raises the rate while it bends the sound.
enum class Oversampling : std::uint8_t {
    Twice,     ///< 2x
    FourTimes, ///< 4x
};
template <>
struct EnumNames<Oversampling> {
    static constexpr auto kNames = std::to_array<std::string_view>({"2x", "4x"});
};
static_assert(namesEnd(Oversampling::FourTimes));

/// The saturation's parameters, by their place in its list.
struct SaturationParameter {
    static constexpr std::size_t kDrive = 0;        ///< dB, 0 to +48, into the curve
    static constexpr std::size_t kStyle = 1;        ///< a SaturationStyle
    static constexpr std::size_t kClean = 2;        ///< a SaturationClean
    static constexpr std::size_t kTone = 3;         ///< %, -100 (dark) to 100 (bright)
    static constexpr std::size_t kMix = 4;          ///< %, 0 (dry) to 100
    static constexpr std::size_t kOutput = 5;       ///< dB, -24 to +24
    static constexpr std::size_t kMatch = 6;        ///< the level matched (an estimate)
    static constexpr std::size_t kOversampling = 7; ///< an Oversampling; 4x when exporting
    // ADR-0425: cuts around the curve and a drive that follows the level.
    static constexpr std::size_t kLowCut = 8;    ///< Hz, 0 (none) to 1000: into the curve
    static constexpr std::size_t kHighCut = 9;   ///< Hz, 1000 to 20000 (none): out of it
    static constexpr std::size_t kDynamics = 10; ///< %, -100 to 100: dB of drive per dB of level
    // ADR-0425: up to three bands, each its own drive and style. The middle
    // band's (the rest above the low split, with two) are kDrive and kStyle.
    static constexpr std::size_t kBands = 11;     ///< a SaturationBands; one by default
    static constexpr std::size_t kLowSplit = 12;  ///< Hz, 40 to 1000: the lows below it
    static constexpr std::size_t kHighSplit = 13; ///< Hz, 1000 to 12000: the highs above it
    static constexpr std::size_t kLowDrive = 14;  ///< dB, 0 to +48
    static constexpr std::size_t kLowStyle = 15;  ///< a SaturationStyle
    static constexpr std::size_t kHighDrive = 16; ///< dB, 0 to +48
    static constexpr std::size_t kHighStyle = 17; ///< a SaturationStyle
    static constexpr std::size_t kSolo = 18;      ///< a SaturationSolo: one band heard alone
    static constexpr std::size_t kLowMute = 19;   ///< the lows not heard (a switch)
    static constexpr std::size_t kMidMute = 20;   ///< the middle not heard
    static constexpr std::size_t kHighMute = 21;  ///< the highs not heard
    /// How many parameters it has.
    static constexpr std::size_t kCount = kHighMute + 1;
    /// A high cut here cuts nothing.
    static constexpr double kNoHighCut = 20000.0;
};

/// The drive pedals' parameters (ADR-0411), by their place in their lists: an
/// overdrive and a distortion have the first three, a fuzz all four.
struct DrivePedalParameter {
    static constexpr std::size_t kDrive = 0;  ///< dB, 0 to +48: how hard it is pushed
    static constexpr std::size_t kTone = 1;   ///< %, -100 (dark) to 100 (bright)
    static constexpr std::size_t kLevel = 2;  ///< dB, -24 to +24: how loud it comes out
    static constexpr std::size_t kStarve = 3; ///< a fuzz's: %, 0 to 100, how it sputters
};

/// How an amp is voiced: how many stages it drives and how hard (ADR-0416).
enum class AmpVoicing : std::uint8_t {
    Clean,  ///< two soft stages: bright and open, breaking up only when pushed
    Crunch, ///< two stages pushed into each other: the edge of breakup
    Lead,   ///< three stages, the last one hard: tight, compressed, singing
};
template <>
struct EnumNames<AmpVoicing> {
    static constexpr auto kNames = std::to_array<std::string_view>({"clean", "crunch", "lead"});
};
static_assert(namesEnd(AmpVoicing::Lead));

/// The amp's parameters, by their place in its list (ADR-0416).
struct AmpParameter {
    static constexpr std::size_t kGain = 0;     ///< %, 0 to 100: how hard the stages are driven
    static constexpr std::size_t kBass = 1;     ///< %, 0 to 100, on the tone stack
    static constexpr std::size_t kMiddle = 2;   ///< %, 0 to 100, on the tone stack
    static constexpr std::size_t kTreble = 3;   ///< %, 0 to 100, on the tone stack
    static constexpr std::size_t kPresence = 4; ///< %, 0 to 100: the top lifted after the stack
    static constexpr std::size_t kMaster = 5;   ///< dB, -24 to +24: how loud it comes out
    static constexpr std::size_t kVoicing = 6;  ///< an AmpVoicing
};

/// How many allpass stages a phaser sweeps (ADR-0426).
enum class PhaserStages : std::uint8_t { Four, Six, Eight };
template <>
struct EnumNames<PhaserStages> {
    static constexpr auto kNames = std::to_array<std::string_view>({"4", "6", "8"});
};
static_assert(namesEnd(PhaserStages::Eight));

/// The wave a tremolo swings its level by (ADR-0426).
enum class TremoloShape : std::uint8_t {
    Sine,     ///< smooth
    Triangle, ///< straight ramps up and down
    Square,   ///< on and off with soft edges
};
template <>
struct EnumNames<TremoloShape> {
    static constexpr auto kNames = std::to_array<std::string_view>({"sine", "triangle", "square"});
};
static_assert(namesEnd(TremoloShape::Square));

/// The modulation kinds' parameters, by their place in their lists
/// (ADR-0426). Each starts with its rate in Hz and in note values.
struct ChorusParameter {
    static constexpr std::size_t kRate = 0;     ///< Hz
    static constexpr std::size_t kRateNote = 1; ///< a TempoSync: off, or the rate
    static constexpr std::size_t kDepth = 2;    ///< %, how far the delay swings
    static constexpr std::size_t kDelay = 3;    ///< ms, the delay it swings about
    static constexpr std::size_t kWidth = 4;    ///< %, how far apart the two sides' waves are
    static constexpr std::size_t kMix = 5;      ///< %
};
struct FlangerParameter {
    static constexpr std::size_t kRate = 0;
    static constexpr std::size_t kRateNote = 1;
    static constexpr std::size_t kDepth = 2;    ///< %
    static constexpr std::size_t kDelay = 3;    ///< ms
    static constexpr std::size_t kFeedback = 4; ///< %, -95 to 95
    static constexpr std::size_t kWidth = 5;    ///< %
    static constexpr std::size_t kMix = 6;      ///< %
};
struct PhaserParameter {
    static constexpr std::size_t kRate = 0;
    static constexpr std::size_t kRateNote = 1;
    static constexpr std::size_t kDepth = 2;    ///< %, the octaves it sweeps
    static constexpr std::size_t kStages = 3;   ///< a PhaserStages
    static constexpr std::size_t kFeedback = 4; ///< %, -95 to 95
    static constexpr std::size_t kVibe = 5;     ///< on: four stages, uneven, no feedback
    static constexpr std::size_t kWidth = 6;    ///< %
    static constexpr std::size_t kMix = 7;      ///< %
};
struct TremoloParameter {
    static constexpr std::size_t kRate = 0;
    static constexpr std::size_t kRateNote = 1;
    static constexpr std::size_t kDepth = 2; ///< %
    static constexpr std::size_t kShape = 3; ///< a TremoloShape
    static constexpr std::size_t kWidth = 4; ///< %, how far apart the two sides' waves are
};

/// The speed a rotary speaker's rotors turn at, or are going to (ADR-0428).
enum class RotarySpeed : std::uint8_t { Slow, Fast };
template <>
struct EnumNames<RotarySpeed> {
    static constexpr auto kNames = std::to_array<std::string_view>({"slow", "fast"});
};
static_assert(namesEnd(RotarySpeed::Fast));

/// A rotary speaker's parameters, by their place in its list (ADR-0428).
struct RotaryParameter {
    static constexpr std::size_t kSpeed = 0;     ///< a RotarySpeed: where the rotors head
    static constexpr std::size_t kSlow = 1;      ///< Hz, the horn's slow turns a second
    static constexpr std::size_t kFast = 2;      ///< Hz, the horn's fast turns a second
    static constexpr std::size_t kRamp = 3;      ///< s, the horn's time to move between them
    static constexpr std::size_t kCrossover = 4; ///< Hz, between the drum and the horn
    static constexpr std::size_t kDepth = 5;     ///< %, the Doppler and the swell
    static constexpr std::size_t kBalance = 6;   ///< dB, the horn over the drum
    static constexpr std::size_t kWidth = 7;     ///< %, how far apart the two mics stand
    static constexpr std::size_t kMix = 8;       ///< %
};

/// What moves a wah's position (ADR-0431).
enum class WahMode : std::uint8_t {
    Pedal,    ///< the position as it is set, by hand or by a lane it follows
    Notes,    ///< in a rig, the position follows the track's notes lane: each
              ///< note opens it as hard as it is struck, and it falls between
    Envelope, ///< the level of the sound opens it, from the position set
};
template <>
struct EnumNames<WahMode> {
    static constexpr auto kNames = std::to_array<std::string_view>({"pedal", "notes", "envelope"});
};
static_assert(namesEnd(WahMode::Envelope));

/// A wah's parameters, by their place in its list (ADR-0431).
struct WahParameter {
    static constexpr std::size_t kMode = 0;        ///< a WahMode
    static constexpr std::size_t kPosition = 1;    ///< %, 0 heel (closed) to 100 toe (open)
    static constexpr std::size_t kLow = 2;         ///< Hz, the band's centre at the heel
    static constexpr std::size_t kHigh = 3;        ///< Hz, and at the toe
    static constexpr std::size_t kResonance = 4;   ///< Q of the band
    static constexpr std::size_t kSensitivity = 5; ///< %, how far the level opens it
    static constexpr std::size_t kAttack = 6;      ///< ms, how fast the level is followed up
    static constexpr std::size_t kRelease = 7;     ///< ms, and down
    static constexpr std::size_t kLag = 8;         ///< ms, how long the position takes to move
    static constexpr std::size_t kMix = 9;         ///< %
};

/// How a volume pedal's position becomes a level (ADR-0430).
enum class VolumeTaper : std::uint8_t {
    Audio,  ///< a log pot: even steps of the position are even steps of level (60 dB)
    Linear, ///< the level is the position
};
template <>
struct EnumNames<VolumeTaper> {
    static constexpr auto kNames = std::to_array<std::string_view>({"audio", "linear"});
};
static_assert(namesEnd(VolumeTaper::Linear));

/// A volume pedal's parameters, by their place in its list (ADR-0430).
struct VolumeParameter {
    static constexpr std::size_t kPosition = 0; ///< %, 0 (heel down) to 100 (toe down)
    static constexpr std::size_t kTaper = 1;    ///< a VolumeTaper
};

/// An octaver's parameters, by their place in its list (ADR-0410, section 7):
/// the dry sound's level, then each layer's interval and level. A layer at
/// level 0 when the song is prepared is not made, and costs nothing.
struct OctaverParameter {
    static constexpr std::size_t kDry = 0;         ///< %
    static constexpr std::size_t kFirst = 1;       ///< semitones, the first layer's interval
    static constexpr std::size_t kFirstLevel = 2;  ///< %
    static constexpr std::size_t kSecond = 3;      ///< semitones, the second layer's interval
    static constexpr std::size_t kSecondLevel = 4; ///< %
    static constexpr std::size_t kLayers = 2;
};

/// A whammy pedal's parameters, by their place in its list (ADR-0410,
/// section 7): its layer is `heel` semitones away with the pedal back, `toe`
/// with it forward, and in a straight line between as `position` moves.
struct WhammyParameter {
    static constexpr std::size_t kHeel = 0;     ///< semitones
    static constexpr std::size_t kToe = 1;      ///< semitones
    static constexpr std::size_t kPosition = 2; ///< %, 0 heel to 100 toe
    static constexpr std::size_t kLevel = 3;    ///< %, the layer's
    static constexpr std::size_t kDry = 4;      ///< %, the dry sound's
};

/// The level (a gain, 0 to 1) a volume pedal at `position` (0 to 1, held to
/// them) gives along `taper`: 0 at 0 and 1 at 1 for both.
[[nodiscard]] double volumeGain(double position, VolumeTaper taper) noexcept;

/// What a reverb's tail is shaped like (ADR-0345).
enum class ReverbType : std::uint8_t {
    Room,  ///< a small room: short lines, close reflections
    Hall,  ///< a hall: long lines, reflections spread wide
    Plate, ///< a plate (Dattorro's tank): dense at once, bright, no room
};
template <>
struct EnumNames<ReverbType> {
    static constexpr auto kNames = std::to_array<std::string_view>({"room", "hall", "plate"});
};
static_assert(namesEnd(ReverbType::Plate));

/// A time in note values, at the tempo where the song is (ADR-0345): none,
/// or a note value, triplet ("t") or dotted (".").
enum class TempoSync : std::uint8_t {
    Off,
    SixtyFourth,
    ThirtySecondTriplet,
    ThirtySecond,
    SixteenthTriplet,
    Sixteenth,
    DottedSixteenth,
    EighthTriplet,
    Eighth,
    DottedEighth,
    QuarterTriplet,
    Quarter,
    DottedQuarter,
    HalfTriplet,
    Half,
    DottedHalf,
    Whole,
};
template <>
struct EnumNames<TempoSync> {
    static constexpr auto kNames = std::to_array<std::string_view>(
        {"off", "1/64", "1/32t", "1/32", "1/16t", "1/16", "1/16.", "1/8t", "1/8", "1/8.", "1/4t",
         "1/4", "1/4.", "1/2t", "1/2", "1/2.", "1/1"});
};
static_assert(namesEnd(TempoSync::Whole));

/// The length of `sync` in whole notes; nothing for TempoSync::Off.
[[nodiscard]] std::optional<Fraction> tempoSyncLength(TempoSync sync) noexcept;

/// The reverb's parameters, by their place in its list (ADR-0345).
struct ReverbParameter {
    static constexpr std::size_t kType = 0;           ///< a ReverbType
    static constexpr std::size_t kSpace = 1;          ///< %, 0 to 100: the size of the lines
    static constexpr std::size_t kDecay = 2;          ///< s, 0.1 to 20: 60 dB down, middle
    static constexpr std::size_t kPreDelay = 3;       ///< ms, 0 to 500
    static constexpr std::size_t kPreDelayNote = 4;   ///< a TempoSync: off, or the pre-delay
    static constexpr std::size_t kBrightness = 5;     ///< %, 0 (dark) to 100 (open)
    static constexpr std::size_t kDistance = 6;       ///< %, 0 (near) to 100 (far)
    static constexpr std::size_t kWidth = 7;          ///< %, 0 (mono) to 100
    static constexpr std::size_t kLowCut = 8;         ///< Hz, 0 (none) to 1000
    static constexpr std::size_t kHighCut = 9;        ///< Hz, 1000 to 20000 (none)
    static constexpr std::size_t kLowDecay = 10;      ///< %, 25 to 200 of the decay, low
    static constexpr std::size_t kHighDecay = 11;     ///< %, 10 to 150 of the decay, high
    static constexpr std::size_t kLowCrossover = 12;  ///< Hz, 50 to 1000: low below
    static constexpr std::size_t kHighCrossover = 13; ///< Hz, 1000 to 16000: high above
    static constexpr std::size_t kModulation = 14;    ///< %, 0 to 100: the lines' slow motion
    static constexpr std::size_t kMix = 15;           ///< %, 0 (dry) to 100 (all reverb)
};

/// How a delay's echoes go between the sides (ADR-0346).
enum class DelayMode : std::uint8_t {
    Stereo,   ///< each side echoes itself
    PingPong, ///< both sides' sum, echoing from one side to the other
};
template <>
struct EnumNames<DelayMode> {
    static constexpr auto kNames = std::to_array<std::string_view>({"stereo", "ping-pong"});
};
static_assert(namesEnd(DelayMode::PingPong));

/// What a delay's repeats pass through as they are written back (ADR-0412,
/// section 7): nothing, or the saturation's core in its warm or tape style.
enum class DelayCharacter : std::uint8_t {
    Clean, ///< each repeat as the cuts leave it
    Warm,  ///< the warm style: the lows driven most, the top softened
    Tape,  ///< the tape style: the highs emphasised, a tape's high loss
};
template <>
struct EnumNames<DelayCharacter> {
    static constexpr auto kNames = std::to_array<std::string_view>({"clean", "warm", "tape"});
};
static_assert(namesEnd(DelayCharacter::Tape));

/// The delay's parameters, by their place in its list (ADR-0346).
struct DelayParameter {
    static constexpr std::size_t kTime = 0;     ///< ms, 1 to 2000
    static constexpr std::size_t kTimeNote = 1; ///< a TempoSync: off, or the time
    static constexpr std::size_t kFeedback = 2; ///< %, 0 to 95: each echo's level of the last
    static constexpr std::size_t kMode = 3;     ///< a DelayMode
    static constexpr std::size_t kLowCut = 4;   ///< Hz, 0 (none) to 2000, in the echoes
    static constexpr std::size_t kHighCut = 5;  ///< Hz, 1000 to 20000 (none), in the echoes
    static constexpr std::size_t kWidth = 6;    ///< %, 0 (mono) to 100
    static constexpr std::size_t kMix = 7;      ///< %, 0 (dry) to 100 (all echoes)
    // ADR-0412, section 7: a warm or tape character, wow, a time that glides.
    static constexpr std::size_t kCharacter = 8; ///< a DelayCharacter; clean by default
    static constexpr std::size_t kDrive = 9;     ///< dB, 0 to 24: how hard the repeats are driven
    static constexpr std::size_t kWow = 10;      ///< %, 0 (none) to 100: the read head wobbling
    static constexpr std::size_t kGlide = 11;    ///< ms, 0 (crossfaded) to 1000: a new time slid to
    // ADR-0412, section 8: the echoes ducked while the input plays.
    static constexpr std::size_t kDuck = 12;    ///< dB, 0 (none) to 24: the echoes lowered
    static constexpr std::size_t kRelease = 13; ///< ms, 10 to 2000: how fast they come back
};

/// The transient shaper's parameters, by their place in its list (ADR-0349).
struct TransientShaperParameter {
    static constexpr std::size_t kAttack = 0;  ///< dB, -24 to 24: what a sound's start gets
    static constexpr std::size_t kSustain = 1; ///< dB, -24 to 24: what its tail gets
    static constexpr std::size_t kSpeed = 2;   ///< %, 25 to 400: how fast it listens
    static constexpr std::size_t kLink = 3;    ///< %, 0 to 100: how much the sides listen as one
    static constexpr std::size_t kClip = 4;    ///< a switch: clips what comes out (ADR-0412)
    static constexpr std::size_t kOutput = 5;  ///< dB, -24 to 24
    static constexpr std::size_t kMix = 6;     ///< %, 0 (dry) to 100 (all shaped)
    /// Hz, 0 (none) to 500: the lows below it left as they are, only the
    /// band above shaped (ADR-0412).
    static constexpr std::size_t kLows = 7;
};

/// The limiter's parameters, by their place in its list (ADR-0348).
struct LimiterParameter {
    static constexpr std::size_t kGain = 0;        ///< dB, -12 to +24: into it
    static constexpr std::size_t kCeiling = 1;     ///< dB, -24 to 0: the most that comes out
    static constexpr std::size_t kRelease = 2;     ///< ms, 1 to 1000
    static constexpr std::size_t kAutoRelease = 3; ///< slower after limiting long (a switch)
    static constexpr std::size_t kTruePeak = 4;    ///< the peaks between samples held (a switch)
};

/// How many bands multiband dynamics split the sound into (ADR-0389).
enum class MultibandBands : std::uint8_t {
    Two,   ///< the lows and the rest, split at the low crossover
    Three, ///< the lows, the middle and the highs
};
template <>
struct EnumNames<MultibandBands> {
    static constexpr auto kNames = std::to_array<std::string_view>({"two", "three"});
};
static_assert(namesEnd(MultibandBands::Three));

/// Multiband dynamics' parameters, by their place in its list (ADR-0389).
/// Each band has a threshold, a ratio and a gain, in the order low, mid,
/// high; with two bands the middle band's take in everything above the low
/// crossover, and the high band's are not heard.
/// How a split shares the sound between its two outputs (ADR-0410).
enum class SplitMode : std::uint8_t {
    Both,      ///< each output the whole sound
    Balance,   ///< the sound shared by the balance: the two add up to it
    Frequency, ///< below the crossover to the first, above it to the second
};
template <>
struct EnumNames<SplitMode> {
    static constexpr auto kNames =
        std::to_array<std::string_view>({"both", "balance", "frequency"});
};
static_assert(namesEnd(SplitMode::Frequency));

/// A split's parameters (ADR-0410), by their place in their list.
struct SplitParameter {
    static constexpr std::size_t kMode = 0; ///< a SplitMode
    /// %, -100 (all to the first output) to 100 (all to the second), even
    /// at 0; heard with SplitMode::Balance.
    static constexpr std::size_t kBalance = 1;
    /// Hz, 40 to 12000: a Linkwitz-Riley crossover of the fourth order,
    /// whose two parts add up flat; heard with SplitMode::Frequency.
    static constexpr std::size_t kCrossover = 2;
};

/// A mix's parameters (ADR-0410), by their place in their list: for each of
/// its inputs, a level and a pan.
struct MixBlockParameter {
    static constexpr std::size_t kInputs = 4;
    /// dB, -60 to +12, input `input`'s level.
    [[nodiscard]] static constexpr std::size_t level(std::size_t input) noexcept {
        return 2 * input;
    }
    /// %, -100 (left) to 100 (right), input `input`'s pan: a mono input
    /// shared between the sides so that they add up to it, a stereo one's
    /// other side turned down.
    [[nodiscard]] static constexpr std::size_t pan(std::size_t input) noexcept {
        return (2 * input) + 1;
    }
};

/// What opens a gate (ADR-0427).
enum class GateMode : std::uint8_t {
    Notes, ///< the track's notes: open just before each one, shut after its release
    Level, ///< the level of the sound: a threshold with hysteresis and hold
};
template <>
struct EnumNames<GateMode> {
    static constexpr auto kNames = std::to_array<std::string_view>({"notes", "level"});
};
static_assert(namesEnd(GateMode::Level));

/// A gate's parameters (ADR-0427), by their place in their list. Both modes
/// take the times and the range; the threshold and the hysteresis are heard
/// with GateMode::Level.
struct GateParameter {
    static constexpr std::size_t kMode = 0;       ///< a GateMode
    static constexpr std::size_t kThreshold = 1;  ///< dB, -80 to 0: opens above it
    static constexpr std::size_t kHysteresis = 2; ///< dB, 0 to 24: shuts this far below it
    /// ms, 0.1 to 50: how long it takes to open; with GateMode::Notes it opens
    /// this long before each note, fully open as the note starts.
    static constexpr std::size_t kAttack = 3;
    /// ms, 0 to 500: how long it stays open after the sound falls below the
    /// threshold, or after a note ends.
    static constexpr std::size_t kHold = 4;
    static constexpr std::size_t kRelease = 5; ///< ms, 5 to 2000: how long it takes to shut
    static constexpr std::size_t kRange = 6;   ///< dB, -90 to 0: how far down it shuts
};

/// A cabinet's parameters (ADR-0410), by their place in their list.
struct CabinetParameter {
    /// %, 0 to 100: how much of the second impulse response is heard against
    /// the first; nothing with one.
    static constexpr std::size_t kBlend = 0;
    static constexpr std::size_t kLevel = 1; ///< dB, -24 to +24, after it
};

/// The size a capture plays at (ADR-0212): an A2 file holds two, Light and
/// Full; a file with one plays it whatever is asked.
enum class CaptureQuality : std::uint8_t {
    Automatic, ///< chosen with the song: the largest size that fits the budget (ADR-0410, section
               ///< 12)
    Light,     ///< the smaller network: A2-Lite
    Full,      ///< the larger: A2-Full
};
template <>
struct EnumNames<CaptureQuality> {
    static constexpr auto kNames = std::to_array<std::string_view>({"automatic", "light", "full"});
};
static_assert(namesEnd(CaptureQuality::Full));

/// A capture's parameters (ADR-0410, section 9), by their place in their list.
struct CaptureParameter {
    /// A CaptureQuality: its size, a change of the rig's structure.
    static constexpr std::size_t kQuality = 0;
    static constexpr std::size_t kInput = 1; ///< dB, -24 to +24, before it
    static constexpr std::size_t kLevel = 2; ///< dB, -24 to +24, after it
};

struct MultibandParameter {
    static constexpr std::size_t kBands = 0;         ///< a MultibandBands
    static constexpr std::size_t kLowCrossover = 1;  ///< Hz, 40 to 1000
    static constexpr std::size_t kHighCrossover = 2; ///< Hz, 1000 to 12000
    /// %, 0 to 100: how much of what each band's curve asks for is taken
    /// off, the one control for the common case.
    static constexpr std::size_t kDepth = 3;
    static constexpr std::size_t kAttack = 4;       ///< ms, 0 to 300, every band's
    static constexpr std::size_t kRelease = 5;      ///< ms, 5 to 5000, every band's
    static constexpr std::size_t kLowThreshold = 6; ///< dB, -60 to 0
    static constexpr std::size_t kLowRatio = 7;     ///< 1 to infinity
    static constexpr std::size_t kLowGain = 8;      ///< dB, -24 to 24, after it
    static constexpr std::size_t kMidThreshold = 9;
    static constexpr std::size_t kMidRatio = 10;
    static constexpr std::size_t kMidGain = 11;
    static constexpr std::size_t kHighThreshold = 12;
    static constexpr std::size_t kHighRatio = 13;
    static constexpr std::size_t kHighGain = 14;
    static constexpr std::size_t kMix = 15; ///< %, 0 (dry) to 100

    /// The most bands, and how many parameters each has from kLowThreshold.
    static constexpr std::size_t kMostBands = 3;
    static constexpr std::size_t kPerBand = 3;
    [[nodiscard]] static constexpr std::size_t threshold(std::size_t band) noexcept {
        return kLowThreshold + (band * kPerBand);
    }
    [[nodiscard]] static constexpr std::size_t ratio(std::size_t band) noexcept {
        return threshold(band) + 1;
    }
    [[nodiscard]] static constexpr std::size_t gain(std::size_t band) noexcept {
        return threshold(band) + 2;
    }
};
static_assert(MultibandParameter::threshold(2) == MultibandParameter::kHighThreshold);
static_assert(MultibandParameter::gain(1) == MultibandParameter::kMidGain);

/// The parameters of `kind`, in order.
[[nodiscard]] std::span<const EffectParameter> effectParameters(EffectKind kind) noexcept;

/// The parameters a kind repeats: `count` groups of `size` parameters from
/// place `first`, named "<prefix><n>-<name>" with n from 0 (an equaliser's
/// bands); a count of 0 for a kind that repeats none.
struct RepeatedParameters {
    std::string_view prefix;
    std::size_t first = 0;
    std::size_t size = 0;
    std::size_t count = 0;
};

/// The parameters `kind` repeats.
[[nodiscard]] RepeatedParameters repeatedParameters(EffectKind kind) noexcept;

/// The place of `kind`'s parameter named `name`, or nothing.
[[nodiscard]] std::optional<std::size_t> parameterIndex(EffectKind kind,
                                                        std::string_view name) noexcept;

/// An effect's parameter changing during the song (ADR-0342), as a track's
/// volume does (ADR-0191): from `offset` whole notes into `measure` on, the
/// parameter at `parameter` (its place in effectParameters()) is `value`. A
/// gradual change moves in a straight line to the next change of the same
/// parameter, reached at that change; with none after it, it holds. Before a
/// parameter's first change, the effect's own value holds. A switch or a
/// choice changes at once, never gradually.
struct EffectChange {
    std::size_t measure = 0;
    Fraction offset{};
    std::size_t parameter = 0;
    double value = 0.0;
    bool gradual = false;

    friend bool operator==(const EffectChange&, const EffectChange&) = default;
};

/// True when `a` comes before `b` in an effect's list of changes: by
/// measure, offset, then parameter.
[[nodiscard]] bool effectChangeBefore(const EffectChange& a, const EffectChange& b) noexcept;

/// An effect's identifier (ADR-0415): unique in its chain, from 1, it names
/// the effect wherever the chain puts it. 0 for an effect no chain has
/// numbered yet: Song::setEffects() gives it one.
using EffectId = std::uint32_t;
/// The highest identifier an effect may have.
inline constexpr EffectId kMaxEffectId = 0x7fffffff;

/// One effect of a chain: its kind, whether it is bypassed (heard as if it
/// were not there), its identifier in its chain (ADR-0415), one value per
/// parameter of its kind, in order, and how those values change during the
/// song (ADR-0342), in order (effectChangeBefore()), at most one per place
/// and parameter. The identifier and the changes go with the effect when its
/// chain is reordered or another is removed, and the changes move with their
/// measures.
struct Effect {
    EffectKind kind = EffectKind::Utility;
    bool bypassed = false;
    /// Its identifier in its chain; 0 until a song numbers it. It fills the
    /// padding after the flag: an effect is no larger for it.
    EffectId id = 0;
    std::vector<double> values{};
    std::vector<EffectChange> changes{};

    /// An effect of `kind` with every parameter at its default.
    [[nodiscard]] static Effect of(EffectKind kind);

    friend bool operator==(const Effect&, const Effect&) = default;
};

/// One band of an equaliser, as its values read.
struct EqBand {
    EqShape shape = EqShape::None;
    double frequency = 1000.0;
    double gain = 0.0;
    double q = 0.707;
    EqSlope slope = EqSlope::Twelve;
    bool bypassed = false;

    /// Whether the band changes the sound: a shape, not bypassed, and a gain
    /// unless it takes something away (a bell or a shelf at 0 dB leaves the
    /// sound as it is).
    [[nodiscard]] bool changesSound() const noexcept;

    friend bool operator==(const EqBand&, const EqBand&) = default;
};

/// Band `band` of an equaliser whose values, in order, are `values`.
[[nodiscard]] EqBand eqBand(std::span<const double> values, std::size_t band) noexcept;

/// How many bands multiband dynamics whose values are `values` split the
/// sound into: 2 or 3 (ADR-0389).
[[nodiscard]] std::size_t multibandBands(std::span<const double> values) noexcept;

/// How many bands a saturation's `values` split the sound into: 1, 2 or 3
/// (ADR-0425).
[[nodiscard]] std::size_t saturationBands(std::span<const double> values) noexcept;

/// Whether a saturation's `values` leave a band it splits off unheard: one
/// soloed (that it has) or one muted.
[[nodiscard]] bool saturationSilences(std::span<const double> values) noexcept;

/// Writes `value` as band `band` into an equaliser's `values`.
void setEqBand(std::span<double> values, std::size_t band, const EqBand& value) noexcept;

/// The band of an equaliser whose values are `values` that a band added takes
/// (ADR-0424): the first free one past the macros' (EqParameter::kMacroBands),
/// then the first free one of theirs; none when every band is taken.
[[nodiscard]] std::optional<std::size_t> firstFreeEqBand(std::span<const double> values) noexcept;

/// The most effects one chain holds.
inline constexpr std::size_t kMaxEffects = 16;

/// The identifier the next effect put into `chain` takes (ADR-0415): one
/// above its highest, or the smallest free one when that is kMaxEffectId.
[[nodiscard]] EffectId nextEffectId(std::span<const Effect> chain) noexcept;

/// The identifier of the utility that holds the level of a return's fader. A
/// return has no gain of its own in the song: the mixing console keeps one in
/// a utility it adds to the bus's chain, and this mark, which goes with the
/// effect when the chain is reordered, through undo and in the file, tells it
/// from a utility the player added. It is the highest identifier, which no
/// effect added otherwise takes (nextEffectId()).
inline constexpr EffectId kReturnFaderId = kMaxEffectId;

/// Whether `effect`, one of a return's chain, is that fader's utility.
[[nodiscard]] inline bool isReturnFader(const Effect& effect) noexcept {
    return effect.id == kReturnFaderId && effect.kind == EffectKind::Utility;
}

/// The place in `chain` of the effect whose identifier is `id`; none for 0
/// or an identifier it does not hold.
[[nodiscard]] std::optional<std::size_t> effectIndexOf(std::span<const Effect> chain,
                                                       EffectId id) noexcept;

/// Throws std::invalid_argument unless `chain` is one a song may hold: at most
/// kMaxEffects effects, no two with one identifier (ADR-0415), none above
/// kMaxEffectId (0 is "not numbered yet"), each of a known kind with a value for each of its
/// parameters, each allowed (EffectParameter::allows()), and changes of its
/// parameters (ADR-0342) in order, at most one per place and parameter, each
/// value allowed, a switch's or a choice's never gradual. Where the changes
/// are is the song's to check (Song::setEffects()).
void checkEffects(std::span<const Effect> chain);

/// Whether `effect` changes the sound: not bypassed, and not at settings that
/// leave it as it is (a utility at 0 dB, not inverted, not mono, 100 % wide;
/// an equaliser with no band that changes it, at 0 dB; a saturation all dry,
/// at 0 dB; a reverb or a delay all dry; a transient shaper that moves
/// nothing, at 0 dB, not clipping; never for a limiter, which holds
/// whatever comes above its ceiling; multiband dynamics with no depth, no
/// ratio above 1 or all dry, its bands' gains at 0 dB) or with changes
/// during the song
/// (ADR-0342).
[[nodiscard]] bool changesSound(const Effect& effect) noexcept;

/// How much of a track goes to the song's reverb and delay buses (ADR-0340),
/// after its fader and pan: from 0 (nothing) to 1 (as loud as the track goes
/// into the mix); the gain is the level squared.
struct TrackSends {
    double reverb = 0.0;
    double delay = 0.0;

    friend bool operator==(const TrackSends&, const TrackSends&) = default;
};

/// Throws std::invalid_argument unless both sends are numbers from 0 to 1.
void checkSends(const TrackSends& sends);

/// The chains a song holds besides its tracks': the buses every track sends
/// to, and the master's, on the mix before the output.
enum class Bus : std::uint8_t {
    Reverb,
    Delay,
    Master,
};
template <>
struct EnumNames<Bus> {
    static constexpr auto kNames = std::to_array<std::string_view>({"reverb", "delay", "master"});
};
static_assert(namesEnd(Bus::Master));

/// Where a chain is: a track's, before its fader, or a bus's.
struct ChainPlace {
    /// The track whose chain it is; none for a bus's.
    std::optional<std::size_t> track{};
    /// The bus whose chain it is, when no track is named.
    Bus bus = Bus::Master;

    [[nodiscard]] static ChainPlace ofTrack(std::size_t t) noexcept { return {.track = t}; }
    [[nodiscard]] static ChainPlace ofBus(Bus b) noexcept { return {.bus = b}; }

    friend bool operator==(const ChainPlace&, const ChainPlace&) = default;
};

} // namespace ghostnote::core
