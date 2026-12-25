// SPDX-License-Identifier: AGPL-3.0-or-later
// One audio export request (ADR-0401): what to write, from which part of the
// song, in which format, normalised how, with or without a recording; resolved
// by the audio module and run, so that the window and the command line cannot
// disagree about any of it. The window and the CLI only parse their own input
// into an ExportRequest and show the ExportResult or the ExportFailure.
#pragma once

#include <ghostnote/audio/audio_export.hpp>
#include <ghostnote/audio/audio_files.hpp>
#include <ghostnote/audio/capture.hpp>
#include <ghostnote/audio/offline_renderer.hpp>
#include <ghostnote/audio/recording_sync.hpp>
#include <ghostnote/audio/sample_rate.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/audio/sound_bank.hpp>
#include <ghostnote/audio/wav_writer.hpp>

#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace ghostnote::core {
class Song;
}

namespace ghostnote::audio {

/// The whole song, from its start to the end of the tail.
struct WholeSong {};

/// Written measures `first` to `last`, from 0, as they play the first time
/// (Sequence::passage()): a selection's.
struct WrittenMeasures {
    std::size_t first = 0;
    std::size_t last = 0;
};

/// The song's named loop of this name (ADR-0197), as they play the first
/// time. A name the song has none of is refused (ExportFailure::Kind::UnknownLoop),
/// not exported whole.
struct LoopNamed {
    std::string name{};
};

/// `from` to `to` seconds of `playing`, carried to the song as written (the
/// A-B loop, marked in what plays at the practice speed).
struct PlayedSeconds {
    double from = 0.0;
    double to = 0.0;
    std::shared_ptr<const Sequence> playing{};
};

/// The part of the song an export writes.
using ExportRange = std::variant<WholeSong, WrittenMeasures, LoopNamed, PlayedSeconds>;

/// An external recording mixed into a full-mix export (ignored for stems).
struct ExportRecording {
    std::filesystem::path path{};
    std::vector<RecordingSyncPoint> syncPoints{};
    double volume = 0.8;
    bool muted = false;
    double referenceA4Hz = 440.0;
    bool followsPlayOrder = false; ///< As in RecordingSettings.
};

/// The format a file is written in: one of the names the CLI gives to
/// --format.
struct ExportFormat {
    std::string name = "wav16"; ///< wav16, wav24, wav32f, flac16, flac24, mp3 or ogg
    AudioFileFormat file = AudioFileFormat::Wav;
    WavEncoding encoding = WavEncoding::Pcm16;
    bool lossy = false; ///< MP3 and Ogg Vorbis, which take a quality
};

/// Everything an export asks for. As it is made, the simple export: the whole
/// song as the mixer has it, through the master's chain, at 48 kHz, in the
/// format the file's name says (16 bits for WAV and FLAC).
struct ExportRequest {
    /// Where the mix goes; with stems, the stems go beside it (stemPath()).
    /// Empty: rendered and measured, not written.
    std::filesystem::path out{};
    /// wav16, wav24, wav32f, flac16, flac24, mp3 or ogg; empty: the one `out`
    /// names (wav16 for any other).
    std::string format{};
    /// A command line's request: a `format` the name of `out` does not
    /// agree with, and a `quality` for a format that has none, are refused.
    /// Otherwise (the window's remembered choice) the name of `out` decides
    /// the format, and a `quality` it cannot use is ignored.
    bool strict = false;
    std::optional<double> quality{}; ///< mp3 and ogg, from 0 to 1
    bool dither = true;              ///< WAV and FLAC in integers
    std::uint32_t sampleRate = kDefaultSampleRate;
    double tail = 2.0;                       ///< seconds after the last measure
    bool logEvents = false;                  ///< record the events dispatched, in ExportFile::log
    std::shared_ptr<const SoundBank> bank{}; ///< the built-in synthesizer when null
    /// Where the rigs' capture blocks get their captures; none, and they
    /// pass the sound through (RenderOptions::captures).
    std::shared_ptr<const CaptureSource> captures{};
    ExportRange range{};
    bool stems = false; ///< a file a track heard, named after the mix's
    bool master = true; ///< through the master's chain
    Normalisation normalisation{};
    std::optional<ExportRecording> recording{};
};

/// Why an export was refused or failed.
struct ExportFailure {
    enum class Kind : std::uint8_t {
        FormatConflict, ///< the format and the file's name disagree (strict)
        QualityUnused,  ///< a quality for a format that has none (strict)
        UnknownLoop,    ///< the song has no loop named `subject`; `valid` lists its loops
        NeverPlayed,    ///< the measures, or the loop `subject`, are never played
        NoAudibleTracks,
        Failed, ///< the files could not be written, or the render failed
    };
    Kind kind = Kind::Failed;
    std::string message{};            ///< in English, as the CLI prints it
    std::string subject{};            ///< the loop's name, for UnknownLoop and NeverPlayed
    std::vector<std::string> valid{}; ///< the names the song has, for UnknownLoop
    std::size_t first = 0;            ///< NeverPlayed: the measures, from 0
    std::size_t last = 0;
};

/// What an export did.
struct ExportResult {
    ExportReport report{};           ///< whole when every file was written; the mix's figures
    std::vector<ExportFile> files{}; ///< in the order written, each with what it rendered
    ExportFormat format{};           ///< as chosen
    bool dithered = false;           ///< as written
    std::optional<std::pair<double, double>> range{}; ///< the seconds rendered; none: all
};

/// The format a file `name` writes when `format` is given (empty: the one
/// `name` says, wav16 for any other). With `nameDecides` another format of
/// `name` wins, at its default bits; otherwise it is refused (FormatConflict).
[[nodiscard]] std::expected<ExportFormat, ExportFailure>
chooseFormat(const std::filesystem::path& name, std::string_view format, bool nameDecides);

/// The extension a format name writes, without its dot: "wav", "flac", "mp3"
/// or "ogg" ("wav" for a name that is none of them).
[[nodiscard]] std::string_view formatSuffix(std::string_view format) noexcept;

/// The file settings that write `format` as `request` asks.
[[nodiscard]] AudioFileSettings fileSettings(const ExportFormat& format,
                                             const ExportRequest& request);

/// Resolves `request` against `song` as `sequence` plays it: the format from
/// the file's name or the choice, the range into seconds, the recording into
/// the renderer's options; then renders and writes it a second at a time
/// through `request.bank` (exportAudio()), each file under a temporary name
/// beside it and renamed once every one is whole, so that a stopped or failed
/// export leaves none. Blocks: call it from a worker, never the audio
/// thread. Stopping is asked through `progress`. A stopped export is a result
/// that is not whole; a refusal is the failure.
[[nodiscard]] std::expected<ExportResult, ExportFailure> runExport(const core::Song& song,
                                                                   const Sequence& sequence,
                                                                   const ExportRequest& request,
                                                                   ExportProgress& progress);

/// The same for the song as written, at its own tempo and without the
/// metronome (the sequence is made here).
[[nodiscard]] std::expected<ExportResult, ExportFailure>
runExport(const core::Song& song, const ExportRequest& request, ExportProgress& progress);

} // namespace ghostnote::audio
