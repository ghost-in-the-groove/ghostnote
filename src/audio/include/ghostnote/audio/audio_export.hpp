// SPDX-License-Identifier: AGPL-3.0-or-later
// Export as audio (ADR-0210): an offline render written to a file as it is
// made.
#pragma once

#include <ghostnote/audio/audio_sink.hpp>
#include <ghostnote/audio/offline_renderer.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/audio/synth.hpp>
#include <ghostnote/audio/wav_writer.hpp>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ghostnote::core {
class Song;
}

namespace ghostnote::audio {

/// What renderInto() rendered.
struct RenderedAudio {
    std::int64_t frames = 0;          ///< frames rendered (and written)
    float peak = 0.0f;                ///< the largest magnitude of any sample
    double rms = 0.0;                 ///< the root mean square of every sample, both channels
    std::optional<double> loudness{}; ///< LUFS, when measured (ADR-0252); exports always do
    float truePeak = 0.0f; ///< the largest between the samples too (ADR-0348), when measured
    double gain = 1.0;     ///< the factor written samples were scaled by
};

/// Frames rendered at a time by default: one second at 48 kHz, enough for the
/// tracks to render in parallel inside each block.
inline constexpr std::size_t kExportBlockFrames = 48000;

/// Renders every frame `renderer` has left into `writer` (when not null): a
/// WavFileWriter or a file another backend encodes (ADR-0251),
/// `blockFrames` at a time. Each block is written on a thread of its own
/// while the next renders, so that an encoder costs little more time than
/// the render; two blocks are held, and memory does not grow with the song.
/// `writer` is used by one thread at a time, and by none once this returns.
/// `keepGoing(position)`, when given, is asked after each block with the
/// renderer's position(); false stops, the file then left short of what its
/// header announces. An error when the file cannot be written.
[[nodiscard]] std::expected<RenderedAudio, std::string>
renderInto(OfflineRenderer& renderer, AudioSink* writer,
           std::size_t blockFrames = kExportBlockFrames,
           const std::function<bool(std::int64_t)>& keepGoing = {});

/// Where the stem of a track goes when the mix would go to `mix`: beside it,
/// its name followed by the track's number (from 1) and name, with the
/// characters a file name cannot hold replaced by `_`. "song.wav", 2,
/// "Lead: left" gives "song-2-Lead_ left.wav".
[[nodiscard]] std::filesystem::path stemPath(const std::filesystem::path& mix, std::size_t number,
                                             std::string_view name);

/// How an export is normalised (ADR-0252).
struct Normalisation {
    enum class Kind : std::uint8_t {
        Off,      ///< as rendered
        Peak,     ///< the largest sample at `target` dBFS
        Loudness, ///< `target` LUFS, the true peak kept at `ceiling` at most
    };
    Kind kind = Kind::Off;
    double target = 0.0;
    double ceiling = -1.0; ///< dBTP, for Loudness (ADR-0348)
};

/// The gain, as a factor, that `normalisation` asks of audio rendered as
/// `rendered` says (its peak; its loudness and true peak for Loudness); 1
/// when Off.
[[nodiscard]] double normalisationGain(const Normalisation& normalisation,
                                       const RenderedAudio& rendered) noexcept;

/// One file an export writes: the mix, or one track's stem (ADR-0210).
struct ExportFile {
    std::filesystem::path path{};       ///< where it goes; empty: rendered, not written
    std::optional<std::size_t> track{}; ///< the stem's track; none for the mix
    std::string name{};                 ///< the stem's track name
    RenderedAudio rendered{};           ///< what was written, once it was
    std::size_t eventCount = 0;         ///< events its render dispatched
    std::vector<LoggedEvent> log{};     ///< those events, when RenderOptions::logEvents
    std::vector<std::string> sounds{};  ///< what each track played through
    std::vector<Timbre> timbres{};      ///< the built-in timbre of each track
    std::vector<RigClips> rigClips{};   ///< what each rig clipped (ADR-0410, section 12)
};

/// The files an export of `song` writes: the mix at `mix`; or, with `stems`,
/// each track heard (mute and solo) and the metronome when `sequence` has
/// one, beside it (stemPath()).
[[nodiscard]] std::vector<ExportFile> exportFiles(const core::Song& song, const Sequence& sequence,
                                                  const std::filesystem::path& mix, bool stems);

/// How far an export got, shared with the thread that shows it; a stop is
/// heard after the block being rendered or written.
struct ExportProgress {
    std::atomic<std::int64_t> done{0};  ///< frames rendered or written so far
    std::atomic<std::int64_t> total{0}; ///< frames to render and write, 0 until known
    /// Returns true if Stop was accepted before publication.
    bool requestStop() noexcept;
    [[nodiscard]] bool stopRequested() const noexcept;
    [[nodiscard]] bool canStop() const noexcept;

    /// Called by the worker once it can publish. Stop and publication are
    /// mutually exclusive.
    [[nodiscard]] bool beginPublication() noexcept;

    /// done / total, from 0 to 1.
    [[nodiscard]] double fraction() const noexcept;

private:
    enum class Phase : std::uint8_t { Rendering, Stopped, Publishing };
    std::atomic<Phase> phase_{Phase::Rendering};
};

/// Opens the file at `path` for `frames` frames: a WAV file of
/// ghostnote_audio's or one another backend encodes (ADR-0251).
using SinkMaker = std::function<std::expected<std::unique_ptr<AudioSink>, std::string>(
    const std::filesystem::path& path, std::uint64_t frames)>;

/// What exportAudio() did.
struct ExportReport {
    bool whole = false; ///< every file written; false when it was stopped
    /// The mix as written, after any gain: the one file's when the mix is
    /// written, or, beside stems normalised, the mix rendered only to be
    /// measured. None for stems not normalised, which no mix is rendered for.
    std::optional<RenderedAudio> mix{};
};

/// Renders `song` as `sequence` plays it into each of `files`, as `options`
/// say (each stem its track alone), normalised as `normalisation` says, a
/// block at a time, through sinks `makeSink` opens. Each file is written
/// under a temporary name beside it and renamed once every one is whole: a
/// stop or an error leaves none. Normalised, each is rendered first into a
/// scratch file of floats, measured as it is made, then read back, scaled and
/// written, without a second render; stems take the mix's gain, the mix
/// measured alongside them, so that they keep their balance. Several files
/// render side by side, each its own track on one thread, as many at once as
/// there are cores (RenderOptions::threads, ADR-0253): `makeSink` is called
/// for one file at a time, from any of those threads. The report, whole
/// when every file was written, not when stopped; an error when a file could
/// not be.
[[nodiscard]] std::expected<ExportReport, std::string>
exportAudio(const core::Song& song, const Sequence& sequence, const RenderOptions& options,
            const Normalisation& normalisation, std::span<ExportFile> files,
            const SinkMaker& makeSink, ExportProgress& progress);

} // namespace ghostnote::audio
