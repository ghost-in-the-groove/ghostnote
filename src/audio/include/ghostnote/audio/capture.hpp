// SPDX-License-Identifier: AGPL-3.0-or-later
// Captures of real amps and pedals as the audio engine sees them (ADR-0410,
// section 9, ADR-0212): a network that plays a block in place, prepared on a
// worker by a source the player and the render are given, as a sound bank is.
#pragma once

#include <ghostnote/core/asset.hpp>

#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <span>
#include <string>

namespace ghostnote::audio {

/// The size a capture plays at (ADR-0212): a file that holds two (an A2
/// capture) plays the one asked for; a file with one plays it either way.
enum class CaptureSize : std::uint8_t { Light, Full };

/// What a capture's file says of itself; empty where it says nothing.
struct CaptureAbout {
    std::string name;
    std::string modeledBy;    ///< who captured it
    std::string gearMake;     ///< the maker of what was captured
    std::string gearModel;    ///< its model
    std::string gearType;     ///< "amp", "pedal", "amp_cab", ...
    std::string toneType;     ///< "clean", "crunch", "hi_gain", ...
    std::string architecture; ///< the network: "WaveNet", "LSTM", ...
    /// The rate it was trained at, which it runs at; 48 kHz when unknown.
    double rate = 48000.0;
    /// Whether the file holds two sizes (an A2 capture), so that it plays
    /// Light and Full; with one, it plays that one either way.
    bool twoSizes = false;

    friend bool operator==(const CaptureAbout&, const CaptureAbout&) = default;
};

/// A capture prepared to play: made by a CaptureSource on a worker, then run
/// by the audio thread alone. Mono, at the song's rate, any resampling
/// hidden inside.
class Capture {
public:
    virtual ~Capture() = default;

    /// Audio thread: runs `frames` (at most maxFrames()) through it in
    /// place. Its rest output is already taken off: silence that has lasted
    /// settleFrames() gives silence. Never allocates, locks or waits.
    virtual void process(std::span<float> frames) noexcept = 0;

    /// Audio thread: forgets the sound it holds, as after settleFrames() of
    /// silence: it runs silence through itself for as long as it has not had
    /// it, never resetting (which allocates). Nothing when it has settled.
    virtual void settle() noexcept = 0;

    /// The most frames process() takes at once.
    [[nodiscard]] virtual std::size_t maxFrames() const noexcept = 0;

    /// The song's frames of silence after which it gives silence again: its
    /// network's reach (a WaveNet's receptive field, measured for another
    /// kind) and its latency.
    [[nodiscard]] virtual std::int64_t settleFrames() const noexcept = 0;

    /// The song's frames by which its output lags its input: none at the
    /// rate it was trained at, the resamplers' around it at another
    /// (CaptureSource::latencyAt()).
    [[nodiscard]] virtual std::int64_t latencyFrames() const noexcept = 0;

    /// What its network gives for silence once settled, which process()
    /// takes off.
    [[nodiscard]] virtual float restOutput() const noexcept = 0;

    /// Its loudness in dB as its file gives it, to level it by; none when
    /// the file does not say.
    [[nodiscard]] virtual std::optional<double> loudness() const noexcept = 0;

    /// What its file says of it.
    [[nodiscard]] virtual const CaptureAbout& about() const noexcept = 0;
};

/// Where captures come from: given to the player and the render as the sound
/// bank is. Without one, a capture block passes the sound through.
class CaptureSource {
public:
    virtual ~CaptureSource() = default;

    /// A worker: the capture `file` holds, at `size`, prepared to play at
    /// `sampleRate` in blocks of at most `maxFrames`; or why it cannot be
    /// played. Not real-time safe.
    [[nodiscard]] virtual std::expected<std::unique_ptr<Capture>, std::string>
    prepare(const core::Asset& file, CaptureSize size, double sampleRate,
            std::size_t maxFrames) const = 0;

    /// Any thread: the frames a capture is late by at `sampleRate`, without
    /// reading its file (a rig's latency, ADR-0410 section 8). Cheap.
    [[nodiscard]] virtual std::int64_t latencyAt(double sampleRate) const = 0;
};

/// Output level a capture's loudness is brought to, in dB: the level its
/// maker's own plugin brings it to.
inline constexpr double kCaptureLoudness = -18.0;

/// The frames a capture block hands its capture at once.
inline constexpr std::size_t kCaptureFrames = 256;

} // namespace ghostnote::audio
