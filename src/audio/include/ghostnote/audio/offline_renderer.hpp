// SPDX-License-Identifier: AGPL-3.0-or-later
// Offline rendering (ADR-0018), through a sound bank (ADR-0043).
#pragma once

#include <ghostnote/audio/capture.hpp>
#include <ghostnote/audio/input_level.hpp>
#include <ghostnote/audio/recording_sync.hpp>
#include <ghostnote/audio/rig.hpp>
#include <ghostnote/audio/sample_rate.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/audio/sound_bank.hpp>
#include <ghostnote/audio/synth.hpp>

#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace ghostnote::core {
class Song;
}

namespace ghostnote::audio {

class RecordingReader;

namespace detail {
class Buses;
}

/// External recording attached to an offline mix render (never rendered into
/// individual instrument stems).
struct RecordingRenderOptions {
    /// Opens a fresh sequential reader for this render pass (called once per
    /// rendered mix).
    std::function<std::expected<std::unique_ptr<RecordingReader>, std::string>()> openReader{};
    std::vector<RecordingSyncPoint> syncPoints{};
    double volume = 0.8;
    bool muted = false;
    double referenceA4Hz = 440.0;
    bool followsPlayOrder = false; ///< As in RecordingSettings.
};

struct RenderOptions {
    double sampleRate = kDefaultSampleRate;
    double tail = 2.0;      ///< seconds after the last measure, for releases to ring out
    unsigned threads = 0;   ///< 0: every core when there is enough work
    bool logEvents = false; ///< record every dispatched event in log()
    /// Where the tracks get their sound; the built-in synthesizer when null.
    /// The metronome always clicks on the built-in drums.
    std::shared_ptr<const SoundBank> bank{};
    /// Where the rigs' capture blocks get their captures (ADR-0410, section
    /// 9); none, and they pass the sound through.
    std::shared_ptr<const CaptureSource> captures{};
    /// The probes of the instruments the rigs play, kept by bank and program
    /// (ADR-0410, section 12) to share across renders; fresh ones for this
    /// render when null.
    std::shared_ptr<InputLevels> levels{};
    /// The seconds rendered, from and to (ADR-0210): as playback plays them
    /// when it starts at the first and pauses at the second, the tail after
    /// it. Notes struck before the start are not heard, those still held at
    /// the end are let go there. The whole song when empty.
    std::optional<std::pair<double, double>> range{};
    /// Only this track, at its place in the mix: a stem (ADR-0210); the
    /// metronome's is Sequence::metronomeTrack(). Every track when empty.
    /// The other tracks' sounds and events are not made (ADR-0253).
    std::optional<std::size_t> track{};
    /// Through the master, as playback is: the song's master chain
    /// (ADR-0340), then the soft limiter every mix goes through. Off, the
    /// tracks and the buses summed and nothing else, a sample above full
    /// scale kept (ADR-0252).
    bool master = true;
    /// Optional synchronized external recording mixed into full-mix renders.
    std::optional<RecordingRenderOptions> recording{};
};

/// How many frames a renderer made of `sequence` with `options` renders in
/// all (OfflineRenderer::length()), known before one is made.
[[nodiscard]] std::int64_t renderedLength(const Sequence& sequence,
                                          const RenderOptions& options) noexcept;

/// A note event as the renderer dispatched it: at a sample frame.
struct LoggedEvent {
    std::int64_t frame = 0;
    std::size_t track = 0;
    float glide = 0.0f;     ///< Pitch events: seconds to reach `cents`
    std::int16_t cents = 0; ///< Pitch events: the offset to reach
    NoteStrike note{};      ///< as NoteEvent's
    EventKind kind = EventKind::NoteOn;
    friend bool operator==(const LoggedEvent&, const LoggedEvent&) = default;
};

/// Plays a sequence through one sound per track (RenderOptions::bank) into
/// interleaved stereo, call by call, so a whole song never has to be in memory
/// at once.
/// Each track sits in the stereo mix as the song's track mix says (ADR-0020).
///
/// An event at t seconds is dispatched at frame round(t x rate), and heard
/// there in the output: what the master's chain delays it by is made up for
/// (latency()). Tracks render
/// on separate threads and are mixed in track order, so the output does not
/// depend on the number of threads or on how the frames are split into calls.
class OfflineRenderer {
public:
    /// Takes what it needs from the song (instruments) and the sequence
    /// (events); neither has to outlive the renderer.
    OfflineRenderer(const core::Song& song, const Sequence& sequence, RenderOptions options = {});
    ~OfflineRenderer();
    OfflineRenderer(OfflineRenderer&&) noexcept;
    OfflineRenderer& operator=(OfflineRenderer&&) noexcept;
    OfflineRenderer(const OfflineRenderer&) = delete;
    OfflineRenderer& operator=(const OfflineRenderer&) = delete;

    [[nodiscard]] const RenderOptions& options() const noexcept { return options_; }

    /// The frame after the end of the tail, counted from the start of the
    /// song.
    [[nodiscard]] std::int64_t frames() const noexcept { return frames_; }

    /// The first frame rendered: the start of the range, 0 without one.
    [[nodiscard]] std::int64_t start() const noexcept { return start_; }

    /// The frame rendered next, counted from the start of the song.
    [[nodiscard]] std::int64_t position() const noexcept { return position_; }

    /// How many frames are rendered in all: frames() - start().
    [[nodiscard]] std::int64_t length() const noexcept { return frames_ - start_; }

    /// The frames by which the master's chain delays the mix as the render
    /// starts (a limiter's lookahead, ADR-0348), made up for: the song is
    /// rendered that far ahead of what comes out, so that a note is in the
    /// output where it is in the song. Playback plays it that much later.
    [[nodiscard]] std::int64_t latency() const noexcept { return latency_; }

    /// The built-in timbre of each track's instrument, in track order.
    [[nodiscard]] const std::vector<Timbre>& timbres() const noexcept { return timbres_; }

    /// The name of the sound each track plays, in track order
    /// (SoundChoice::title()).
    [[nodiscard]] const std::vector<std::string>& sounds() const noexcept { return sounds_; }

    /// Renders the next frames as interleaved stereo (left, right) into `out`:
    /// out.size() / 2 frames, fewer at the end. Returns the frames written.
    std::size_t render(std::span<float> out);

    /// Renders every frame left, as interleaved stereo.
    [[nodiscard]] std::vector<float> renderRest();

    /// The events dispatched so far, when options().logEvents is set: by frame,
    /// then track, each track's in the order they were dispatched.
    [[nodiscard]] const std::vector<LoggedEvent>& log() const noexcept { return log_; }

    /// What each track's rig has clipped so far (ADR-0410, section 12), for the
    /// tracks that play a rig, in track order.
    [[nodiscard]] std::vector<RigClips> rigClips() const;

    /// What each block of a rig took to render (ADR-0410, section 12).
    struct RigCosts {
        std::size_t track = 0; ///< the song's track
        core::RigId rig = 0;   ///< the rig's identifier
        MeasuredRig costs{};
    };

    /// Before it renders: each block of the rigs the tracks play is timed as
    /// it renders (Rig::measure()), with room for the readings of the whole
    /// song.
    void measureRigs();

    /// What each rig's blocks took so far, one per rig the tracks play, in
    /// track order; none unless measureRigs() was called. Not while render()
    /// runs.
    [[nodiscard]] std::vector<RigCosts> rigCosts() const;

    /// How many events were dispatched so far, logged or not.
    [[nodiscard]] std::size_t eventCount() const noexcept;

    /// Error encountered while opening or decoding an attached recording, if any.
    [[nodiscard]] const std::optional<std::string>& recordingError() const noexcept {
        return recordingError_;
    }

    struct TrackPlayer;

private:
    struct RecordingState;

    // Renders the song's next `count` frames, from engine_, into mix_: the
    // left channel, then the right.
    void mixBlock(std::size_t count);
    // Decodes/stretches the recording slice [engine_, engine_ + count) ahead of
    // buses_->end(), whose mixPast callback is noexcept.
    void prepareRecording(std::size_t count);

    RenderOptions options_;
    std::int64_t frames_ = 0;
    std::int64_t start_ = 0;
    std::int64_t position_ = 0;
    std::int64_t engine_ = 0;  // the song's frame rendered next, latency_ ahead of position_
    std::int64_t latency_ = 0; // what the master's chain delays the mix by
    std::int64_t held_ = 0;    // where playback pauses or stops: the mix holds from there
    double sequenceSpeed_ = 1.0;
    std::vector<Timbre> timbres_;
    std::vector<std::string> sounds_;
    std::vector<TrackPlayer> players_;
    std::unique_ptr<detail::Buses> buses_; // the buses and the master's chain
    std::unique_ptr<RecordingState> recording_;
    std::optional<std::string> recordingError_{};
    std::vector<float> mix_;
    std::vector<LoggedEvent> log_;
};

} // namespace ghostnote::audio
