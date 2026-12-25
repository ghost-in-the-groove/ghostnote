// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/audio/export_request.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/files/file_name.hpp>

#include <algorithm>
#include <exception>
#include <format>
#include <type_traits>

namespace ghostnote::audio {

namespace {

AudioFileFormat fileFormatOf(std::string_view format) noexcept {
    if (format.starts_with("flac")) {
        return AudioFileFormat::Flac;
    }
    if (format == "mp3") {
        return AudioFileFormat::Mp3;
    }
    return format == "ogg" ? AudioFileFormat::OggVorbis : AudioFileFormat::Wav;
}

WavEncoding encodingOf(std::string_view format) noexcept {
    if (format == "wav24" || format == "flac24") {
        return WavEncoding::Pcm24;
    }
    return format == "wav32f" ? WavEncoding::Float32 : WavEncoding::Pcm16;
}

ExportFormat formatNamed(std::string_view name) {
    const AudioFileFormat file = fileFormatOf(name);
    return {.name = std::string(name),
            .file = file,
            .encoding = encodingOf(name),
            .lossy = file == AudioFileFormat::Mp3 || file == AudioFileFormat::OggVorbis};
}

// The format `file` writes at its default bits.
ExportFormat defaultFormat(AudioFileFormat file) {
    switch (file) {
    case AudioFileFormat::Flac:
        return formatNamed("flac16");
    case AudioFileFormat::Mp3:
        return formatNamed("mp3");
    case AudioFileFormat::OggVorbis:
        return formatNamed("ogg");
    case AudioFileFormat::Wav:
        break;
    }
    return formatNamed("wav16");
}

ExportFailure neverPlayed(std::string subject, std::size_t first, std::size_t last) {
    return {.kind = ExportFailure::Kind::NeverPlayed,
            .message = subject.empty()
                           ? std::format("measures {} to {} are never played", first + 1, last + 1)
                           : std::format("the loop \"{}\" is never played", subject),
            .subject = std::move(subject),
            .first = first,
            .last = last};
}

// The seconds `range` is, in `song` as `sequence` plays it; none for the whole
// song.
std::expected<std::optional<std::pair<double, double>>, ExportFailure>
rangeSeconds(const core::Song& song, const Sequence& sequence, const ExportRange& range) {
    using Seconds = std::optional<std::pair<double, double>>;
    const auto passage = [&sequence](std::size_t first, std::size_t last,
                                     std::string loop) -> std::expected<Seconds, ExportFailure> {
        if (const auto span = sequence.passage(first, last)) {
            return Seconds(*span);
        }
        return std::unexpected(neverPlayed(std::move(loop), first, last));
    };
    if (const auto* measures = std::get_if<WrittenMeasures>(&range)) {
        return passage(measures->first, measures->last, {});
    }
    if (const auto* named = std::get_if<LoopNamed>(&range)) {
        const std::vector<core::NamedLoop>& loops = song.loops();
        const auto found = std::ranges::find(loops, named->name, &core::NamedLoop::name);
        if (found == loops.end()) {
            ExportFailure failure{.kind = ExportFailure::Kind::UnknownLoop,
                                  .message =
                                      std::format("the song has no loop named \"{}\"", named->name),
                                  .subject = named->name};
            for (const core::NamedLoop& loop : loops) {
                failure.valid.push_back(loop.name);
            }
            return std::unexpected(std::move(failure));
        }
        return passage(found->first, found->last, named->name);
    }
    if (const auto* seconds = std::get_if<PlayedSeconds>(&range)) {
        if (!seconds->playing) {
            return std::unexpected(ExportFailure{.message = "no sequence to carry the loop from"});
        }
        // Where the loop is in the music, at the song's own tempo.
        return Seconds(std::pair{carriedPosition(*seconds->playing, seconds->from, sequence),
                                 carriedPosition(*seconds->playing, seconds->to, sequence)});
    }
    return Seconds();
}

} // namespace

std::string_view formatSuffix(std::string_view format) noexcept {
    if (format.starts_with("flac")) {
        return "flac";
    }
    if (format == "mp3" || format == "ogg") {
        return format;
    }
    return "wav";
}

std::expected<ExportFormat, ExportFailure> chooseFormat(const std::filesystem::path& name,
                                                        std::string_view format, bool nameDecides) {
    const auto named = name.empty() ? std::nullopt : audioFileFormat(name);
    if (format.empty()) {
        return defaultFormat(named.value_or(AudioFileFormat::Wav));
    }
    if (named && *named != fileFormatOf(format)) {
        if (nameDecides) {
            return defaultFormat(*named);
        }
        return std::unexpected(ExportFailure{
            .kind = ExportFailure::Kind::FormatConflict,
            .message =
                std::format("format {} does not write {} files: name the file {}", format,
                            files::utf8(name.extension()), extensionOf(fileFormatOf(format)))});
    }
    return formatNamed(format);
}

AudioFileSettings fileSettings(const ExportFormat& format, const ExportRequest& request) {
    return {.format = format.file,
            .sampleRate = request.sampleRate,
            .channels = 2,
            .encoding = format.encoding,
            .dither = request.dither && !format.lossy && format.encoding != WavEncoding::Float32
                          ? Dither::Triangular
                          : Dither::Off,
            .quality = format.lossy ? request.quality : std::nullopt};
}

std::expected<ExportResult, ExportFailure> runExport(const core::Song& song,
                                                     const Sequence& sequence,
                                                     const ExportRequest& request,
                                                     ExportProgress& progress) {
    ExportResult result;
    if (progress.stopRequested()) {
        return result;
    }
    try {
        const auto format = chooseFormat(request.out, request.format, !request.strict);
        if (!format) {
            return std::unexpected(format.error());
        }
        if (request.strict && request.quality && !format->lossy) {
            return std::unexpected(
                ExportFailure{.kind = ExportFailure::Kind::QualityUnused,
                              .message = "a quality is for the formats mp3 and ogg"});
        }
        const auto range = rangeSeconds(song, sequence, request.range);
        if (!range) {
            return std::unexpected(range.error());
        }
        RenderOptions options{.sampleRate = static_cast<double>(request.sampleRate),
                              .tail = request.tail,
                              .logEvents = request.logEvents,
                              .bank = request.bank,
                              .captures = request.captures,
                              .range = *range,
                              .master = request.master};
        if (request.recording && !request.recording->path.empty() && !request.stems) {
            options.recording = RecordingRenderOptions{
                .openReader = [path =
                                   request.recording->path]() { return openRecordingStream(path); },
                .syncPoints = request.recording->syncPoints,
                .volume = request.recording->volume,
                .muted = request.recording->muted,
                .referenceA4Hz = request.recording->referenceA4Hz,
                .followsPlayOrder = request.recording->followsPlayOrder,
            };
        }
        // The mix, or each track heard (mute and solo) and the metronome on a
        // stem of its own.
        result.files = exportFiles(song, sequence, request.out, request.stems);
        if (result.files.empty()) {
            return std::unexpected(ExportFailure{.kind = ExportFailure::Kind::NoAudibleTracks,
                                                 .message = "no audible tracks to export"});
        }
        const AudioFileSettings settings = fileSettings(*format, request);
        const SinkMaker makeSink = [&settings](const std::filesystem::path& part,
                                               std::uint64_t frames) {
            return createAudioFile(part, settings, frames);
        };
        auto exported = exportAudio(song, sequence, options, request.normalisation, result.files,
                                    makeSink, progress);
        if (!exported) {
            return std::unexpected(ExportFailure{.message = std::move(exported.error())});
        }
        result.report = *exported;
        result.format = *format;
        result.dithered = settings.dither == Dither::Triangular;
        result.range = *range;
    } catch (const std::exception& error) {
        return std::unexpected(ExportFailure{.message = error.what()});
    }
    return result;
}

std::expected<ExportResult, ExportFailure>
runExport(const core::Song& song, const ExportRequest& request, ExportProgress& progress) {
    if (progress.stopRequested()) {
        return ExportResult{};
    }
    try {
        return runExport(song, Sequence(song), request, progress);
    } catch (const std::exception& error) {
        return std::unexpected(ExportFailure{.message = error.what()});
    }
}

} // namespace ghostnote::audio
