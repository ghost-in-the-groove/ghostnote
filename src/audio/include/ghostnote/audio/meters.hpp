// SPDX-License-Identifier: AGPL-3.0-or-later
// The meters (ADR-0386): loudness, peaks, stereo correlation and a spectrum
// of a point of the mix, worked out away from the audio thread from frames it
// copies into a ring only while a meter reads them.
#pragma once

#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/rig.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace ghostnote::audio {

namespace detail {
class MeterTaps;
}

/// Where a meter listens.
struct MeterPoint {
    enum class Kind : std::uint8_t {
        Master, ///< the mix after the master's chain, before the clicks and the last guard
        Reverb, ///< what the reverb bus returns into the mix
        Delay,  ///< what the delay bus returns into the mix
        Track,  ///< a track after its chain, before its fader and pan
    };
    /// Where in the chain of its kind it listens (ADR-0424): after the whole
    /// chain, as each kind says, or before or after one of its effects; in a
    /// rig (`rig`), before or after the rig or one of its blocks.
    enum class Inside : std::uint8_t {
        No,     ///< after the chain
        Before, ///< before effect `effect` runs
        After,  ///< after effect `effect` ran, before the next
    };
    Kind kind = Kind::Master;
    std::size_t track = 0; ///< the song's track, for Kind::Track
    Inside inside = Inside::No;
    /// The effect it listens around, by its identifier in the chain
    /// (ADR-0415), for Inside::Before and Inside::After; 0 otherwise. The
    /// player finds its place in the song it plays, block by block, so that
    /// the point follows the effect when the chain changes.
    core::EffectId effect = 0;
    /// The rig of the track it listens in, by its identifier, for
    /// Kind::Track (ADR-0448); 0 for none, the points above. With no block,
    /// Inside::Before is the rig's input, after its trim, and Inside::After
    /// its output.
    core::RigId rig = 0;
    /// The block of that rig it listens around, by its identifier; 0 for the
    /// rig itself. Never an effect of the track's chain: a block's identifier
    /// and an effect's may be the same number.
    core::RigBlockId block = 0;

    [[nodiscard]] static MeterPoint master() noexcept { return {}; }
    /// The reverb's or the delay's bus; the master for core::Bus::Master.
    [[nodiscard]] static MeterPoint ofBus(core::Bus bus) noexcept;
    [[nodiscard]] static MeterPoint ofTrack(std::size_t track) noexcept {
        return {.kind = Kind::Track, .track = track};
    }
    /// After the chain at `place`: its track's or its bus's point.
    [[nodiscard]] static MeterPoint of(const core::ChainPlace& place) noexcept;
    /// Before or after effect `effect` of the chain at `place`.
    [[nodiscard]] static MeterPoint before(const core::ChainPlace& place,
                                           core::EffectId effect) noexcept;
    [[nodiscard]] static MeterPoint after(const core::ChainPlace& place,
                                          core::EffectId effect) noexcept;
    /// What reaches the first block of rig `rig` of track `track`: its share
    /// of the track's sound after the probe's gain and the player's trim.
    [[nodiscard]] static MeterPoint rigInput(std::size_t track, core::RigId rig) noexcept {
        return {.kind = Kind::Track, .track = track, .inside = Inside::Before, .rig = rig};
    }
    /// What that rig gives, before the track's other rigs and its chain. A
    /// reading of it carries the gain reduction of each of its blocks
    /// (MeterReading::blocks).
    [[nodiscard]] static MeterPoint rigOutput(std::size_t track, core::RigId rig) noexcept {
        return {.kind = Kind::Track, .track = track, .inside = Inside::After, .rig = rig};
    }
    /// What block `block` of that rig is given, on whichever of its paths it
    /// is, at the width it runs at: mono frames read the same on both sides.
    /// Before a mix, its inputs together, before their levels and pans.
    [[nodiscard]] static MeterPoint beforeBlock(std::size_t track, core::RigId rig,
                                                core::RigBlockId block) noexcept {
        return {.kind = Kind::Track,
                .track = track,
                .inside = Inside::Before,
                .rig = rig,
                .block = block};
    }
    /// What it gives; after a split, what its first output gives.
    [[nodiscard]] static MeterPoint afterBlock(std::size_t track, core::RigId rig,
                                               core::RigBlockId block) noexcept {
        return {.kind = Kind::Track,
                .track = track,
                .inside = Inside::After,
                .rig = rig,
                .block = block};
    }
    /// Whether it listens inside its chain.
    [[nodiscard]] bool insideChain() const noexcept { return inside != Inside::No && rig == 0; }
    /// Whether it listens in a rig: at its input, at its output or around one
    /// of its blocks.
    [[nodiscard]] bool insideRig() const noexcept { return inside != Inside::No && rig != 0; }
    /// The chain the point comes after, or inside: its track's, its bus's
    /// or the master's (the one whose effects a reading's gainReduction
    /// names).
    [[nodiscard]] core::ChainPlace place() const noexcept;

    friend bool operator==(const MeterPoint&, const MeterPoint&) = default;
};

/// How a track chain may be written when parsing a chain place or meter point.
enum class ChainSyntax : std::uint8_t {
    Canonical,      ///< "master", "reverb", "delay", "track:<n>"
    AllowBareTrack, ///< canonical forms plus bare "<n>" for a track (CLI)
};

/// Which part of a meter-point string failed to parse.
enum class MeterPointError : std::uint8_t {
    Chain,       ///< unknown chain name, missing track index, or invalid track index
    Rig,         ///< invalid rig point syntax, or a rig point on a non-track chain
    InsideChain, ///< invalid ":before:<id>" or ":after:<id>", or effect id out of range
};

/// Parses a chain place ("master", "reverb", "delay", "track:<n>", and bare
/// "<n>" with ChainSyntax::AllowBareTrack); nullopt for anything else.
[[nodiscard]] std::optional<core::ChainPlace>
parseChainPlace(std::string_view text, ChainSyntax syntax = ChainSyntax::Canonical) noexcept;

/// Formats `place` in canonical form ("master", "reverb", "delay", "track:<n>").
[[nodiscard]] std::string formatChainPlace(const core::ChainPlace& place);

/// Parses a meter point: a chain place, optionally followed by ":before:<id>"
/// or ":after:<id>" (1 <= id <= core::kMaxEffectId), or on a track by
/// ":rig:<rig>:in", ":rig:<rig>:out", ":rig:<rig>:before:<block>" or
/// ":rig:<rig>:after:<block>" (identifiers from 1).
[[nodiscard]] std::expected<MeterPoint, MeterPointError>
parseMeterPoint(std::string_view text, ChainSyntax syntax = ChainSyntax::Canonical) noexcept;

/// Formats `point` in canonical form, matching parseMeterPoint(); empty if any
/// field violates MeterPoint invariants.
[[nodiscard]] std::string formatMeterPoint(const MeterPoint& point);

/// The most effects of a chain, or blocks of a rig, whose gain reduction a
/// reading carries (core's longest of either).
inline constexpr std::size_t kMeteredEffects = core::kMaxRigBlocks;
static_assert(kMeteredEffects >= core::kMaxEffects);

/// The most bands of an effect whose gain reduction a reading carries one by
/// one (multiband dynamics, ADR-0389).
inline constexpr std::size_t kMeteredBands = 3;

/// The gain reduction of one effect, band by band, in dB.
using BandReductions = std::array<float, kMeteredBands>;

/// What a meter listens for besides levels: the followers of a transient
/// shaper (ADR-0449), run over the frames it reads with core's own detector
/// (core::TransientFollowers) and the shaper's values, so that what a window
/// draws of them is what the processor has. Worked out on the reader's thread
/// and only while set (Meter::follow()); the audio thread does nothing for it.
struct FollowerSettings {
    double speed = 100.0; ///< %, as the shaper's `speed`
    double link = 100.0;  ///< %, as its `link`
    double attack = 0.0;  ///< dB, its `attack`
    double sustain = 0.0; ///< dB, its `sustain`

    friend bool operator==(const FollowerSettings&, const FollowerSettings&) = default;
};

/// What the followers did over the frames since the last reading, in dB full
/// scale: the highest each reached, and the gain the shaper asks for at the
/// moment it asked the most, in either direction. Silence reads -120 dB and 0.
struct FollowerReading {
    bool listening = false; ///< a meter set to follow produced it
    double fast = 0.0;
    double slow = 0.0;
    double gain = 0.0;
    /// How far above the slow follower the fast one stood then, in dB: the
    /// frame of that gain's, or the last frame's when none was asked.
    double difference = 0.0;
};

/// What a meter reads. Levels in dB (LUFS for loudness, dBFS for the sample
/// peak, dBTP for the true peak); -inf where there is nothing to measure.
struct MeterReading {
    double momentary = 0.0;  ///< over the last 400 ms (EBU R 128's M)
    double shortTerm = 0.0;  ///< over the last 3 s (S)
    double integrated = 0.0; ///< since the meter began, gated (I)
    double peak = 0.0;       ///< the largest sample since the last reading
    double leftPeak = 0.0;   ///< sample peaks of the two channels over the same interval
    double rightPeak = 0.0;
    double truePeak = 0.0; ///< the largest point between samples since then
    double peakHeld = 0.0; ///< the largest sample since the meter began
    double truePeakHeld = 0.0;
    /// The two sides' correlation over the last 400 ms: +1 the same, 0
    /// unrelated, -1 opposed; 0 while either is silent.
    double correlation = 0.0;
    std::uint64_t frames = 0;  ///< frames measured since the meter began
    std::uint64_t dropped = 0; ///< frames it missed because it read too late
    /// The most each effect of the point's chain took off since the last
    /// reading, in dB (EffectChain::gainReduction()), for the first
    /// `effects` of them; none for a point with no chain of its own, or one
    /// inside a chain. At a rig's output, the same of each of its blocks, in
    /// the rig's order (0 for a split or a mix).
    std::array<float, kMeteredEffects> gainReduction{};
    std::size_t effects = 0;
    /// The same band by band, for the first `bands[e]` bands of effect e
    /// (EffectChain::bandReduction()): an effect without bands has one, its
    /// gainReduction; multiband dynamics two or three (ADR-0389).
    std::array<BandReductions, kMeteredEffects> bandReduction{};
    std::array<std::size_t, kMeteredEffects> bands{};
    /// At a rig's output, the identifier of the block each of those is of, as
    /// the rig was when it played; 0 at any other point, whose effects
    /// Player::effectIds() names.
    std::array<core::RigBlockId, kMeteredEffects> blocks{};
    /// The transient shaper's followers over the frames of this reading, when
    /// the meter was set to follow them (Meter::follow()).
    FollowerReading followers;
};

/// The bands of a spectrum: third octaves (IEC 61260) centred from 20 Hz to
/// 20 kHz.
inline constexpr std::size_t kSpectrumBands = 31;

/// The centre of band `band` of a spectrum, in Hz: 1000 times 2 to the
/// (band - 17) / 3.
[[nodiscard]] double spectrumCentre(std::size_t band) noexcept;

/// Works out the readings from stereo frames given to it, on whatever thread
/// reads them: the loudness as the export measures it (LoudnessMeter, ITU-R
/// BS.1770-4), the true peak (TruePeakMeter), the correlation and, when
/// asked, the spectrum of the sides' mean. It keeps one number for every
/// 100 ms and the last spectrum's worth of frames, not the audio. Not
/// real-time safe: it allocates as the loudness's history grows.
class MeterAnalysis {
public:
    explicit MeterAnalysis(double sampleRate);
    ~MeterAnalysis();
    MeterAnalysis(MeterAnalysis&&) noexcept;
    MeterAnalysis& operator=(MeterAnalysis&&) noexcept;
    MeterAnalysis(const MeterAnalysis&) = delete;
    MeterAnalysis& operator=(const MeterAnalysis&) = delete;

    /// Adds interleaved stereo frames, any number at a time.
    void add(std::span<const float> interleaved);

    /// Runs a transient shaper's followers over the frames added from now
    /// on, `settings` its values, or none at all (ADR-0449). New settings
    /// keep the followers where they are; the first start them from silence.
    void follow(const std::optional<FollowerSettings>& settings);

    /// Counts `frames` that never came (a reader too late, ADR-0386): the
    /// readings go on from the frames after them.
    void missed(std::uint64_t frames) noexcept;

    /// The readings as they stand; the peaks since the last call start again.
    [[nodiscard]] MeterReading take() noexcept;

    /// The spectrum of the last frames added (a Hann window of about 170
    /// ms: 8192 frames at 48 kHz), as kSpectrumBands levels in dB where a
    /// full-scale sine reads 0 dB, written to `bands`; -inf for a band with
    /// nothing in it. Its tables are made at the first call.
    void spectrum(std::span<float, kSpectrumBands> bands);

private:
    struct Parts;
    std::unique_ptr<Parts> parts_;
};

/// A meter reading one point of a player's mix (Player::meter()). The audio
/// thread copies the point's frames into a ring it alone fills; read() takes
/// them on the caller's thread and works the readings out. A meter is used
/// by one thread at a time; the player's audio thread pays nothing for it
/// once it is gone.
class Meter {
public:
    ~Meter();
    Meter(Meter&&) noexcept;
    Meter& operator=(Meter&&) noexcept;
    Meter(const Meter&) = delete;
    Meter& operator=(const Meter&) = delete;

    [[nodiscard]] MeterPoint point() const noexcept { return point_; }

    /// Takes every frame the audio thread copied since the last call and
    /// returns the readings. Frames the ring had no room for, because the
    /// last call was too long ago, are missed and counted (`dropped`).
    [[nodiscard]] MeterReading read();

    /// The spectrum of the last frames read (MeterAnalysis::spectrum()).
    void spectrum(std::span<float, kSpectrumBands> bands);

    /// Has the readings carry a transient shaper's followers from now on
    /// (MeterAnalysis::follow()); none for `std::nullopt`.
    void follow(const std::optional<FollowerSettings>& settings);

private:
    friend class detail::MeterTaps;
    Meter(std::shared_ptr<detail::MeterTaps> taps, std::size_t tap, MeterPoint point,
          double sampleRate, std::uint64_t want, std::size_t dropped);

    std::shared_ptr<detail::MeterTaps> taps_;
    std::size_t tap_ = 0;
    MeterPoint point_{};
    std::unique_ptr<MeterAnalysis> analysis_;
    std::uint64_t want_ = 0;    // what it asked the audio thread for
    std::uint64_t dropped_ = 0; // the ring's drops when it began, in samples
    bool served_ = false;       // the audio thread has begun copying for it
};

} // namespace ghostnote::audio
