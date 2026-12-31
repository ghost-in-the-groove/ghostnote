// SPDX-License-Identifier: AGPL-3.0-or-later
// SFZ instruments (ADR-0066): the text format of sample-based instruments,
// read into regions that say which sample a key and velocity play and how.
#pragma once

#include <ghostnote/audio/synth.hpp>
#include <ghostnote/core/midi.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ghostnote::audio {

/// What strikes a region.
enum class SfzTrigger : std::uint8_t {
    Attack,  ///< a key going down (the default)
    Release, ///< a key coming up: release noises
    First,   ///< a key going down while no other is held
    Legato,  ///< a key going down while another is held
};

/// How a region plays its sample.
enum class SfzLoopMode : std::uint8_t {
    NoLoop,     ///< to its end or until the release ends (the default)
    OneShot,    ///< to its end, whatever the key does
    Continuous, ///< looping from loop_start to loop_end until the release ends
    Sustain,    ///< looping while the key is held, then on to its end
};

/// A controller a region needs within a range to play (locc / hicc).
struct SfzCcRange {
    int cc = 0;
    int lo = 0;
    int hi = core::kMidiMax;

    friend bool operator==(const SfzCcRange&, const SfzCcRange&) = default;
};

/// What a controller moves (`amplitude_oncc64`, `ampeg_release_oncc1`...).
enum class SfzTarget : std::uint8_t {
    Amplitude,  ///< multiplies the amplitude by depth % of the controller's value
    Volume,     ///< adds depth dB at the controller's top
    Tune,       ///< adds depth cents
    AmpegDelay, ///< adds depth seconds
    AmpegAttack,
    AmpegHold,
    AmpegDecay,
    AmpegSustain, ///< adds depth percent
    AmpegRelease,
};

/// A controller moving one of a region's values, by `depth` at its top (127)
/// and in proportion below. Ghostnote's controllers keep their `set_ccN` values,
/// so the move is made when a note starts.
struct SfzCcModulation {
    SfzTarget target = SfzTarget::Amplitude;
    int cc = 0;
    double depth = 0.0;

    friend bool operator==(const SfzCcModulation&, const SfzCcModulation&) = default;
};

/// One region: a sample and the keys, velocities and controllers that play
/// it, with the opcodes of its headers above folded in.
struct SfzRegion {
    Attack attack = Attack::Auto;
    /// The sample's path as the file writes it, with `default_path` in front
    /// and `/` between folders, or a generator ("*sine", "*silence").
    std::string sample;
    int loKey = 0;
    int hiKey = core::kMidiMax;
    int loVel = 1;
    int hiVel = core::kMidiMax;
    int keyCenter = 60;           ///< the key the sample sounds at unchanged
    double tune = 0.0;            ///< cents
    int transpose = 0;            ///< semitones
    double pitchKeytrack = 100.0; ///< cents the pitch moves per key
    double volume = 0.0;          ///< dB
    double amplitude = 100.0;     ///< percent
    double ampVeltrack = 100.0;   ///< percent of the gain velocity sets
    double ampKeytrack = 0.0;     ///< dB per key away from ampKeycenter
    int ampKeycenter = 60;
    /// amp_velcurve_N: the gain (0-1) at velocity N, straight lines between.
    std::vector<std::pair<int, double>> ampVelcurve;
    double ampegDelay = 0.0;     ///< seconds
    double ampegAttack = 0.0;    ///< seconds
    double ampegHold = 0.0;      ///< seconds
    double ampegDecay = 0.0;     ///< seconds
    double ampegSustain = 100.0; ///< percent
    double ampegRelease = 0.001; ///< seconds
    /// `ampeg_release_tail`: where the release slows down, in percent of the level the note was
    /// let go at, and the seconds it would take from full to -80 dB from there; 0 for one pace.
    double releaseTail = 0.0;
    double releaseTailTime = 0.0;
    /// `drag_follow`: a finger's drag comes in as loud as its string is by then, or this many dB
    /// under its own level at the least; under 0 it keeps its own.
    double dragFollow = -1.0;
    /// `pickup_resonance`: Hz, with `pickup_resonance_q`. Where the pickup that recorded the
    /// sample resonates, which the whammy bar does not move with the string; 0 for none.
    double pickupResonance = 0.0;
    double pickupResonanceQ = 1.0;
    /// `palm_loss`, `palm_damp`: dB a second the picking hand's palm takes from the string, and
    /// from its highs on top, from `palm_damp_freq` Hz up, when all of it is there (ADR-0523).
    /// For a palm mute that presses less. A release region has lost what its note has.
    double palmLoss = 0.0;
    double palmDamp = 0.0;
    double palmDampFrequency = 400.0;
    [[nodiscard]] bool palmed() const noexcept { return palmLoss > 0.0 || palmDamp > 0.0; }
    int seqLength = 1;   ///< round robin: the region plays one note in seqLength...
    int seqPosition = 1; ///< ...the seqPosition-th
    double loRand = 0.0; ///< random round robin: the region plays when a note's
    double hiRand = 1.0; ///< ...random number in [0, 1) falls in [loRand, hiRand)
    SfzTrigger trigger = SfzTrigger::Attack;
    std::vector<SfzCcRange> ccRanges;
    int swLoKey = -1;       ///< keyswitch range: keys that only switch...
    int swHiKey = -1;       ///< ...(-1: none)
    int swLast = -1;        ///< plays only after this keyswitch (-1: always)
    int swDefault = -1;     ///< the keyswitch before any is struck
    std::string swLabel;    ///< the name of its keyswitch (`sw_label`)
    std::int64_t group = 0; ///< exclusive group...
    std::int64_t offBy = 0; ///< ...whose notes silence this one (0: none)
    bool offFast = true;    ///< silenced at once, or else through its release
    bool scrape = false;    ///< the pick scraped along the strings (`region_label=PickScrape`)
    SfzLoopMode loopMode = SfzLoopMode::NoLoop;
    bool loopModeSet = false;    ///< loop_mode was written (else the sample's own loop decides)
    std::int64_t loopStart = -1; ///< frames (-1: the sample's own loop or start)
    std::int64_t loopEnd = -1;   ///< frames (-1: the sample's own loop or end)
    std::int64_t offset = 0;     ///< frames skipped at the start
    std::int64_t end = -1;       ///< the last frame played (-1: the sample's end)
    // Chance, drawn when a note starts (ADR-0493).
    double ampRandom = 0.0;        ///< dB, from 0 to this
    double pitchRandom = 0.0;      ///< cents, up or down
    std::int64_t offsetRandom = 0; ///< frames, from 0 to this, added to offset
    double rtDecay = 0.0;          ///< dB a release region loses per second the key was held
    std::vector<SfzCcModulation> ccModulations; ///< one per target and controller

    friend bool operator==(const SfzRegion&, const SfzRegion&) = default;
};

/// Inclusive numeric range and non-finite fallback for an SFZ parameter.
struct SfzRange {
    double min = 0.0;
    double max = 0.0;
    double fallback = 0.0;
};

/// Value bounds for a modulation target (`SfzTarget`), matching the
/// corresponding `SfzRegion` field (`Amplitude` is in percent, `0..1000`).
[[nodiscard]] constexpr SfzRange sfzTargetRange(SfzTarget target) noexcept {
    switch (target) {
    case SfzTarget::Amplitude:
        return {.min = 0.0, .max = 1000.0, .fallback = 0.0};
    case SfzTarget::Volume:
        return {.min = -144.0, .max = 48.0, .fallback = 0.0};
    case SfzTarget::Tune:
        return {.min = -12700.0, .max = 12700.0, .fallback = 0.0};
    case SfzTarget::AmpegDelay:
    case SfzTarget::AmpegAttack:
    case SfzTarget::AmpegHold:
    case SfzTarget::AmpegDecay:
        return {.min = 0.0, .max = 100.0, .fallback = 0.0};
    case SfzTarget::AmpegSustain:
        return {.min = 0.0, .max = 100.0, .fallback = 100.0};
    case SfzTarget::AmpegRelease:
        return {.min = 0.0, .max = 100.0, .fallback = 0.001};
    }
    return {.min = 0.0, .max = 0.0, .fallback = 0.0};
}

/// Modulation depth bounds for `target` (`amplitude_onccN`, `ampeg_release_onccN`, ...).
[[nodiscard]] constexpr SfzRange sfzTargetDepthRange(SfzTarget target) noexcept {
    switch (target) {
    case SfzTarget::Amplitude:
        return {.min = -1000.0, .max = 1000.0, .fallback = 0.0};
    case SfzTarget::Volume:
        return {.min = -144.0, .max = 48.0, .fallback = 0.0};
    case SfzTarget::Tune:
        return {.min = -12700.0, .max = 12700.0, .fallback = 0.0};
    case SfzTarget::AmpegDelay:
    case SfzTarget::AmpegAttack:
    case SfzTarget::AmpegHold:
    case SfzTarget::AmpegDecay:
    case SfzTarget::AmpegSustain:
    case SfzTarget::AmpegRelease:
        return {.min = -100.0, .max = 100.0, .fallback = 0.0};
    }
    return {.min = 0.0, .max = 0.0, .fallback = 0.0};
}

/// Clamps `value` to `range`, substituting `range.fallback` when non-finite.
[[nodiscard]] inline double clampSfzValue(double value, SfzRange range) noexcept {
    return std::clamp(std::isfinite(value) ? value : range.fallback, range.min, range.max);
}

/// Clamps a target value (`amplitude`, `volume`, `tune`, `ampeg_*`) to its valid bounds.
[[nodiscard]] inline double clampTargetValue(SfzTarget target, double value) noexcept {
    return clampSfzValue(value, sfzTargetRange(target));
}

/// Clamps a modulation depth for `target` to its valid bounds.
[[nodiscard]] inline double clampTargetDepth(SfzTarget target, double depth) noexcept {
    return clampSfzValue(depth, sfzTargetDepthRange(target));
}

/// Clamps all numeric fields, velocity curves, controller ranges and modulation
/// depths of `region` into valid bounds, substituting safe defaults for non-finite values.
void clampRegionBounds(SfzRegion& region);

/// An opcode Ghostnote does not play, with the numbers in its name as "N"
/// ("lfoN_pitch_onccN"), and how many regions it reaches: written in the
/// region, in a header above it or in a `<control>` before it.
struct SfzOpcodeCount {
    std::string opcode;
    std::size_t regions = 0;

    friend bool operator==(const SfzOpcodeCount&, const SfzOpcodeCount&) = default;
};

/// An opcode Ghostnote leaves out on purpose, named as SfzOpcodeCount names
/// one, and why it changes nothing Ghostnote plays.
struct SfzIgnoredOpcode {
    std::string opcode;
    std::string_view why; ///< a sentence of the parser's own, valid for the program's life

    friend bool operator==(const SfzIgnoredOpcode&, const SfzIgnoredOpcode&) = default;
};

/// How much of an instrument Ghostnote plays as it is written (ADR-0473): a
/// region is played whole when every opcode that reaches it is played or
/// left out on purpose. Counted over the regions with a sample, as written,
/// before any sample is read.
struct SfzCoverage {
    std::size_t regions = 0;
    std::size_t playedWhole = 0;
    /// Most regions first, then by name. One written only for regions
    /// without a sample is listed with none.
    std::vector<SfzOpcodeCount> notPlayed;
    /// Opcodes not played that change nothing at the standing controller
    /// values (`ccDefaults`): a modulation by a controller standing at 0 or
    /// by aftertouch, a depth of 0, the speed or shape of an LFO or envelope
    /// whose every depth is so. A region whose every opcode not played is
    /// idle counts as played whole. Same order as `notPlayed`.
    std::vector<SfzOpcodeCount> idle;
    std::vector<SfzIgnoredOpcode> ignored; ///< by name
};

/// An SFZ instrument as written: its regions, in file order.
struct SfzProgram {
    std::vector<SfzRegion> regions;
    Attack defaultAttack = Attack::Auto;
    bool percussion = false;
    /// Controller values before any is sent (`set_ccN`), 0 when unset.
    std::array<int, core::kMidiValues> ccDefaults{};
    /// Controller names (`label_ccN`), empty when unnamed.
    std::array<std::string, core::kMidiValues> ccLabels{};
    /// The names it gives its keys (`label_keyN`), empty for one it does not
    /// name: a kit's strokes, by their names in core::drumSound().
    std::array<std::string, core::kMidiValues> keyLabels{};
    /// What of the file Ghostnote plays. A bank keeps it as the file was
    /// written, whichever samples it could read.
    SfzCoverage coverage;
    /// Headers Ghostnote skips with what they hold ("curve", "effect"), sorted.
    std::vector<std::string> skippedHeaders;
};

/// Reads the text of an `#include`d file by the path the file writes.
using SfzIncludeReader = std::function<std::expected<std::string, std::string>(std::string_view)>;

/// Parses SFZ text: `<control>`, `<global>`, `<master>`, `<group>` and
/// `<region>` headers, opcodes (values may hold spaces: a sample path runs to
/// the next opcode), `//` and `/* */` comments, `#define $NAME value` and
/// `#include "file"`. Regions without a sample are left out. Fails with a
/// message for an include that cannot be read or nests too deep.
[[nodiscard]] std::expected<SfzProgram, std::string> parseSfz(std::string_view text,
                                                              const SfzIncludeReader& include);

/// Reads and parses an .sfz file; includes are found from its folder.
[[nodiscard]] std::expected<SfzProgram, std::string> readSfz(const std::filesystem::path& path);

/// A key as SFZ writes it: a MIDI number ("60") or a note name with its
/// octave, middle C being "c4" ("c#4", "db4", "C-1" for key 0). Empty for
/// anything else or a key outside 0-127.
[[nodiscard]] std::optional<int> sfzKey(std::string_view text);

} // namespace ghostnote::audio
