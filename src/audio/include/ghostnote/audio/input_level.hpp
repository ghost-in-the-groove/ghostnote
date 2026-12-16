// SPDX-License-Identifier: AGPL-3.0-or-later
// The level into a rig (ADR-0410, section 12): an amp and a capture expect a
// guitar's level, and sound banks differ in loudness. Each instrument a rig
// plays is probed once, off the audio thread, and the rig's input gain is set
// so that a few loud notes of its range arrive at a reference level.
#pragma once

#include <ghostnote/audio/capture.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/audio/sound_bank.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <map>
#include <mutex>
#include <optional>
#include <span>
#include <tuple>
#include <vector>

namespace ghostnote::audio {

/// The level the loud notes of a rig's sound are brought to at its input,
/// in dB (a root mean square, 0 dB full scale). It is the level a capture
/// brings its own output to (kCaptureLoudness), so that a rig's amp or
/// capture takes in and gives out one level, and the one the amp's makeup is
/// tuned for (ADR-0416).
inline constexpr double kRigReferenceDb = kCaptureLoudness;

/// The rate the probe renders at, whatever the song's, so that playback and a
/// render at any rate agree.
inline constexpr double kProbeRate = 48000.0;

/// The most the probe's gain moves a sound, in dB either way.
inline constexpr double kMaxProbeGainDb = 30.0;

/// What probing one instrument found.
struct InputLevel {
    /// The linear gain that brings its loud notes to kRigReferenceDb; 1 for
    /// a sound that is silent.
    double gain = 1.0;
    /// What the loud notes measured before it, in dB (RMS below full scale);
    /// a very low figure for a silent sound.
    double measuredDb = -200.0;
    /// Whether the gain it wanted was past kMaxProbeGainDb, so that the sound
    /// does not arrive at the reference: too faint, or too loud.
    bool limited = false;
    /// Whether the sound is silent: nothing was measured and nothing set.
    bool silent = false;
};

/// The level into a rig a track plays (Player::rigLevels()).
struct RigLevel {
    std::size_t track = 0; ///< the song's track
    core::RigId rig = 0;
    /// What probing the track's instrument found, and the gain it set: the
    /// same for each rig the track plays.
    InputLevel probe{};
    double trimDb = 0.0; ///< the player's own trim (core::Rig::trim), added to it
};

/// Probes `instrument` as `bank` makes its sound without the bank's drive
/// (a rig supplies it), playing `programs`: four loud notes across its range,
/// rendered for half a second each at kProbeRate and measured. Deterministic.
/// Allocates and renders: not real-time safe.
[[nodiscard]] InputLevel probeInputLevel(const SoundBank& bank, const core::Instrument& instrument,
                                         std::span<const int> programs);

class InputLevels;

/// The level into the rig each track of `song` plays through, in track
/// order, as the player and the render find it; none for a track with no rig
/// to play. `kept` keeps the probes across calls when given. Not real-time
/// safe.
[[nodiscard]] std::vector<std::optional<InputLevel>> songInputLevels(const core::Song& song,
                                                                     const Sequence& sequence,
                                                                     const SoundBank& bank,
                                                                     InputLevels* kept = nullptr);

/// The probes kept by bank and program, so that a second track or song with
/// the same instrument does not probe again. Safe to call from any thread.
class InputLevels {
public:
    /// The level of `instrument` playing `programs` from `bank`: kept, or
    /// probed now and kept. A bank is known by its address: forget() what a
    /// freed bank left.
    [[nodiscard]] InputLevel of(const SoundBank& bank, const core::Instrument& instrument,
                                std::span<const int> programs);

    /// Forgets everything kept.
    void forget();

    /// How many probes ran, and how many answers came from what was kept.
    [[nodiscard]] std::size_t probes() const noexcept { return probes_.load(); }
    [[nodiscard]] std::size_t hits() const noexcept { return hits_.load(); }

private:
    struct Key {
        const SoundBank* bank = nullptr;
        core::InstrumentKind kind = core::InstrumentKind::Pitched;
        std::vector<int> programs{};
        std::vector<const void*> sources{};
        auto operator<=>(const Key&) const = default;
    };
    std::mutex mutex_;
    std::map<Key, InputLevel> kept_;
    std::atomic<std::size_t> probes_{0};
    std::atomic<std::size_t> hits_{0};
};

} // namespace ghostnote::audio
