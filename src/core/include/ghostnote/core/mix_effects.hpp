// SPDX-License-Identifier: AGPL-3.0-or-later
// Mixing effects (ADR-0340): the chains of effects a song holds on its tracks,
// its reverb and delay buses and its master, and how much each track sends to
// the buses. Values only: playback turns them into processors.
#pragma once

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
    /// Gain, polarity, mono and stereo width: a channel strip's utility.
    Utility,
};
template <>
struct EnumNames<EffectKind> {
    static constexpr auto kNames = std::to_array<std::string_view>({"utility"});
};
static_assert(namesEnd(EffectKind::Utility));

/// How a parameter's value reads.
enum class ParameterUnit : std::uint8_t {
    Decibels, ///< a level in dB
    Percent,  ///< a share, 100 for all
    Switch,   ///< 0 for off, 1 for on
};
template <>
struct EnumNames<ParameterUnit> {
    static constexpr auto kNames = std::to_array<std::string_view>({"dB", "%", "switch"});
};
static_assert(namesEnd(ParameterUnit::Switch));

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

    /// Whether `value` may be this parameter's: a number in its range, and a
    /// whole number for a switch.
    [[nodiscard]] bool allows(double value) const noexcept;
};

/// The utility's parameters, by their place in its list.
struct UtilityParameter {
    static constexpr std::size_t kGain = 0;  ///< dB, -48 to +24
    static constexpr std::size_t kPhase = 1; ///< the polarity inverted
    static constexpr std::size_t kMono = 2;  ///< both sides their sum
    static constexpr std::size_t kWidth = 3; ///< %, 0 (mono) to 200; a stereo sound's
};

/// The parameters of `kind`, in order.
[[nodiscard]] std::span<const EffectParameter> effectParameters(EffectKind kind) noexcept;

/// The place of `kind`'s parameter named `name`, or nothing.
[[nodiscard]] std::optional<std::size_t> parameterIndex(EffectKind kind,
                                                        std::string_view name) noexcept;

/// One effect of a chain: its kind, whether it is bypassed (heard as if it
/// were not there) and one value per parameter of its kind, in order.
struct Effect {
    EffectKind kind = EffectKind::Utility;
    bool bypassed = false;
    std::vector<double> values{};

    /// An effect of `kind` with every parameter at its default.
    [[nodiscard]] static Effect of(EffectKind kind);

    friend bool operator==(const Effect&, const Effect&) = default;
};

/// The most effects one chain holds.
inline constexpr std::size_t kMaxEffects = 16;

/// Throws std::invalid_argument unless `chain` is one a song may hold: at most
/// kMaxEffects effects, each of a known kind with a value for each of its
/// parameters, each allowed (EffectParameter::allows()).
void checkEffects(std::span<const Effect> chain);

/// Whether `effect` changes the sound: not bypassed, and not at settings that
/// leave it as it is (a utility at 0 dB, not inverted, not mono, 100 % wide).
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
