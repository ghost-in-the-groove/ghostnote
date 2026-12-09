// SPDX-License-Identifier: AGPL-3.0-or-later
// Export as audio from the window (ADR-0210, ADR-0250, ADR-0252): the song
// rendered into a file, or a file a track, on a worker, its progress read and
// its stop asked for from the interface thread.
#pragma once

#include <ghostnote/audio/audio_export.hpp>
#include <ghostnote/audio/recording_sync.hpp>
#include <ghostnote/audio/sample_rate.hpp>

#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ghostnote::core {
class Song;
}

namespace ghostnote::audio {
class Sequence;
class SoundBank;
} // namespace ghostnote::audio

namespace ghostnote::app {

/// How far an audio export got, shared between the worker rendering it and
/// the interface thread showing it: the worker counts the frames, the
/// interface asks it to stop.
using AudioExportProgress = audio::ExportProgress;

/// External recording mixed into full-mix audio exports (ignored for stems).
struct RecordingExportChoice {
    std::filesystem::path path{};
    std::vector<audio::RecordingSyncPoint> syncPoints{};
    double volume = 0.8;
    bool muted = false;
    double referenceA4Hz = 440.0;
};

/// What an audio export writes (ADR-0252). As it is made, the simple export:
/// the whole song as the mixer has it, through the master's chain, at
/// 48 kHz, in the format the file's name says (16 bits for WAV and FLAC).
struct AudioExportChoice {
    /// wav16, wav24, wav32f, flac16, flac24, mp3 or ogg, as the CLI names
    /// them: the bits, when the file's name says the same format, which
    /// decides.
    std::string format = "wav16";
    std::optional<double> quality{}; ///< mp3 and ogg, from 0 to 1
    std::uint32_t sampleRate = audio::kDefaultSampleRate;
    /// Only these written measures, from 0, as they play the first time: the
    /// selection's or a saved loop's.
    std::optional<std::pair<std::size_t, std::size_t>> measures{};
    /// Or only these seconds of `playing`, carried to the song as written:
    /// the A-B loop, marked in what plays at the practice speed.
    std::optional<std::pair<double, double>> seconds{};
    std::shared_ptr<const audio::Sequence> playing{};
    bool stems = false; ///< a file a track heard, named after the mix's
    bool master = true; ///< through the master's chain
    audio::Normalisation normalisation{};
    std::optional<RecordingExportChoice> recording{};
};

/// The extension a format of AudioExportChoice::format writes: "wav",
/// "flac", "mp3" or "ogg".
[[nodiscard]] std::string_view audioSuffix(std::string_view format) noexcept;

/// What an audio export wrote.
struct WrittenAudio {
    bool whole = false;                       ///< false when it was stopped
    std::vector<std::filesystem::path> files; ///< in the order written
    audio::RenderedAudio rendered{};          ///< the mix's, beside stems normalised too
};

/// Renders `song` as written, at its own tempo and without the metronome,
/// with each track as its mix has it, through `bank` (the built-in
/// synthesizer when null) into `path` as `choice` says, a second at a time
/// (audio::exportAudio()), in stereo, in the format the extension of `path`
/// names (ADR-0251): WAV, FLAC, MP3 or Ogg Vorbis; WAV for any other. Each
/// file is written under a temporary name beside it and renamed once every
/// one is whole, so that a stopped or failed export leaves no file behind.
/// An error when it could not be written.
[[nodiscard]] std::expected<WrittenAudio, std::string>
writeSongAudio(const core::Song& song, std::shared_ptr<const audio::SoundBank> bank,
               const std::filesystem::path& path, const AudioExportChoice& choice,
               AudioExportProgress& progress);

} // namespace ghostnote::app
