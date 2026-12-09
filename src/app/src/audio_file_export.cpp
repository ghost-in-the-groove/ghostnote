// SPDX-License-Identifier: AGPL-3.0-or-later
#include "audio_file_export.hpp"

#include <ghostnote/audio/audio_export.hpp>
#include <ghostnote/audio/audio_files.hpp>
#include <ghostnote/audio/offline_renderer.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/audio/sound_bank.hpp>
#include <ghostnote/audio/wav_writer.hpp>
#include <ghostnote/core/song.hpp>

#include <exception>
#include <format>
#include <utility>

namespace ghostnote::app {

namespace {

// The file settings `choice` asks for, in the format `path` names (WAV when
// it names none): the bits of `choice` when its format is the same.
audio::AudioFileSettings fileSettings(const AudioExportChoice& choice,
                                      const std::filesystem::path& path) {
    const audio::AudioFileFormat format =
        audio::audioFileFormat(path).value_or(audio::AudioFileFormat::Wav);
    audio::WavEncoding encoding = audio::WavEncoding::Pcm16;
    if (audioSuffix(choice.format) == audio::extensionOf(format).substr(1)) {
        if (choice.format.ends_with("24")) {
            encoding = audio::WavEncoding::Pcm24;
        } else if (choice.format == "wav32f") {
            encoding = audio::WavEncoding::Float32;
        }
    }
    const bool lossy =
        format == audio::AudioFileFormat::Mp3 || format == audio::AudioFileFormat::OggVorbis;
    return {.format = format,
            .sampleRate = choice.sampleRate,
            .channels = 2,
            .encoding = encoding,
            .dither = lossy || encoding == audio::WavEncoding::Float32 ? audio::Dither::Off
                                                                       : audio::Dither::Triangular,
            .quality = lossy ? choice.quality : std::nullopt};
}

} // namespace

std::string_view audioSuffix(std::string_view format) noexcept {
    if (format.starts_with("flac")) {
        return "flac";
    }
    if (format == "mp3" || format == "ogg") {
        return format;
    }
    return "wav";
}

std::expected<WrittenAudio, std::string>
writeSongAudio(const core::Song& song, std::shared_ptr<const audio::SoundBank> bank,
               const std::filesystem::path& path, const AudioExportChoice& choice,
               AudioExportProgress& progress) {
    WrittenAudio written;
    if (progress.stopRequested()) {
        return written;
    }
    try {
        const audio::Sequence sequence(song);
        audio::RenderOptions options{.sampleRate = static_cast<double>(choice.sampleRate),
                                     .bank = std::move(bank),
                                     .master = choice.master};
        if (choice.measures) {
            const auto [first, last] = *choice.measures;
            const auto passage = sequence.passage(first, last);
            if (!passage) {
                return std::unexpected(
                    std::format("measures {} to {} are never played", first + 1, last + 1));
            }
            options.range = *passage;
        } else if (choice.seconds && choice.playing) {
            // Where the loop is in the music, at the song's own tempo.
            options.range = std::pair{
                audio::carriedPosition(*choice.playing, choice.seconds->first, sequence),
                audio::carriedPosition(*choice.playing, choice.seconds->second, sequence)};
        }
        if (choice.recording && !choice.recording->path.empty() && !choice.stems) {
            options.recording = audio::RecordingRenderOptions{
                .openReader =
                    [recordingPath = choice.recording->path]() {
                        return audio::openRecordingStream(recordingPath);
                    },
                .syncPoints = choice.recording->syncPoints,
                .volume = choice.recording->volume,
                .muted = choice.recording->muted,
                .referenceA4Hz = choice.recording->referenceA4Hz,
            };
        }
        std::vector<audio::ExportFile> files =
            audio::exportFiles(song, sequence, path, choice.stems);
        if (files.empty()) {
            return std::unexpected("no audible tracks to export");
        }
        const audio::AudioFileSettings settings = fileSettings(choice, path);
        const audio::SinkMaker makeSink = [&settings](const std::filesystem::path& part,
                                                      std::uint64_t frames) {
            return audio::createAudioFile(part, settings, frames);
        };
        auto exported = audio::exportAudio(song, sequence, options, choice.normalisation, files,
                                           makeSink, progress);
        if (!exported) {
            return std::unexpected(exported.error());
        }
        written.whole = exported->whole;
        if (written.whole) {
            for (const audio::ExportFile& file : files) {
                written.files.push_back(file.path);
            }
            if (exported->mix) {
                written.rendered = *exported->mix;
            }
        }
    } catch (const std::exception& error) {
        return std::unexpected(std::string(error.what()));
    }
    return written;
}

} // namespace ghostnote::app
