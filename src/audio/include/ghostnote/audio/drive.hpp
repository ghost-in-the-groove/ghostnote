// SPDX-License-Identifier: AGPL-3.0-or-later
// An amplifier's drive for a clean sampled guitar (ADR-0203).
#pragma once

#include <ghostnote/audio/track_sound.hpp>

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string_view>

namespace ghostnote::core {
struct Instrument;
}

namespace ghostnote::audio {

namespace detail {
class SaturationCore;
}

/// How hard the amplifier is driven: General MIDI's overdriven guitar
/// (program 29, counting from 0) or distortion guitar (program 30).
enum class DriveKind { Overdrive, Distortion };

/// The drive a track of `instrument` is played through: its program's, for a
/// pitched track; none for any other program or for percussion.
[[nodiscard]] std::optional<DriveKind> driveFor(const core::Instrument& instrument) noexcept;

/// The drive's name as `ghostnote-cli` prints it: "overdrive" or "distortion".
[[nodiscard]] std::string_view driveName(DriveKind kind) noexcept;

/// Whether a library's name says it is already driven ("Crunch", "Hi-Gain
/// Lead", "Distortion"...), so that a drive would drive it twice.
[[nodiscard]] bool namesADrive(std::string_view name) noexcept;

/// An amplifier driven hard, for a sound that has no drive of its own: a
/// high-pass that keeps the low strings from muddying the clipping, gain into
/// a soft curve (biased for overdrive, which adds the even harmonics of a
/// valve; almost symmetric for distortion), then the low-pass of a guitar
/// cabinet, which takes the fizz off. It is two settings of the saturation
/// core (ADR-0344): the curve antialiased, at twice the rate. Its output
/// never goes past ±1.
///
/// Real-time safe once made: process() and reset() never allocate, lock,
/// log, throw or do I/O; the output depends only on the samples, not on how
/// they are split.
class Drive {
public:
    /// Not real-time safe: it allocates.
    Drive(DriveKind kind, double sampleRate);
    ~Drive();
    Drive(Drive&&) noexcept;
    Drive& operator=(Drive&&) noexcept;
    Drive(const Drive&) = delete;
    Drive& operator=(const Drive&) = delete;

    /// Drives `samples` in place.
    void process(std::span<float> samples) noexcept;

    /// Forgets the samples before: the next ones are driven as after silence.
    void reset() noexcept;

    [[nodiscard]] DriveKind kind() const noexcept { return kind_; }

private:
    DriveKind kind_;
    std::unique_ptr<detail::SaturationCore> core_;
    std::int64_t quiet_ = 0; // silent samples at the end of the input so far
    bool asleep_ = true;     // silent for longer than its tail: nothing to run
};

/// `sound` played through a Drive of `kind`: every call goes to `sound`, and
/// what it renders is driven before it is added. Real-time safe as TrackSound.
[[nodiscard]] std::unique_ptr<TrackSound> drivenSound(std::unique_ptr<TrackSound> sound,
                                                      DriveKind kind, double sampleRate);

} // namespace ghostnote::audio
