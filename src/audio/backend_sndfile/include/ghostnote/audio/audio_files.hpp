// SPDX-License-Identifier: AGPL-3.0-or-later
// Audio files through libsndfile (ADR-0251): renders encoded as FLAC, MP3 or
// Ogg Vorbis as they are made, and the formats a recording comes in decoded.
// Plain C++: libsndfile stays in the source.
#pragma once

#include <ghostnote/audio/audio_sink.hpp>
#include <ghostnote/audio/recording_stream.hpp>
#include <ghostnote/audio/sample_rate.hpp>
#include <ghostnote/audio/wav_reader.hpp>
#include <ghostnote/audio/wav_writer.hpp>

#include <cstdint>
#include <expected>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ghostnote::audio {

/// The formats a render is written in.
enum class AudioFileFormat : std::uint8_t {
    Wav,       ///< ghostnote_audio's own writer (ADR-0210)
    Flac,      ///< lossless, 16 or 24 bits, rounded as WAV is
    Mp3,       ///< LAME, variable bit rate
    OggVorbis, ///< libvorbis, variable bit rate
};

/// The format a file's extension names (".wav", ".flac", ".mp3", ".ogg",
/// in any case); none for another.
[[nodiscard]] std::optional<AudioFileFormat> audioFileFormat(const std::filesystem::path& path);

/// The extension of `format`, with its dot: ".wav", ".flac", ".mp3", ".ogg".
[[nodiscard]] std::string_view extensionOf(AudioFileFormat format) noexcept;

/// The quality MP3 and Ogg Vorbis are written at when none is asked for: about
/// 190 and 160 kb/s for music (variable bit rate).
inline constexpr double kMp3Quality = 0.8;
inline constexpr double kVorbisQuality = 0.6;

/// How a render is written.
struct AudioFileSettings {
    AudioFileFormat format = AudioFileFormat::Wav;
    std::uint32_t sampleRate = kDefaultSampleRate;
    std::uint16_t channels = 2;
    /// WAV: 16 or 24 bits or floats; FLAC: 16 or 24 bits (floats are refused).
    WavEncoding encoding = WavEncoding::Pcm16;
    /// WAV and FLAC in integers.
    Dither dither = Dither::Triangular;
    /// MP3 and Ogg Vorbis: from 0 (smallest) to 1 (best); the format's
    /// default when empty, 0.8 for MP3 and 0.6 for Vorbis.
    std::optional<double> quality{};
};

/// Opens `path` to be written in `settings`, `frames` frames long, as an
/// AudioSink renderInto() writes a block at a time. An error when the file
/// cannot be made or the format cannot hold the settings (MP3 takes 8 to
/// 48 kHz, one or two channels).
[[nodiscard]] std::expected<std::unique_ptr<AudioSink>, std::string>
createAudioFile(const std::filesystem::path& path, const AudioFileSettings& settings,
                std::uint64_t frames);

/// Decodes a WAV, FLAC, MP3, Ogg Vorbis or Opus file whole, told apart by
/// its contents, into floats (Milestone 6: a recording played under the
/// score). readAudioFile() reads WAV and FLAC without libsndfile, for SFZ
/// samples. An error when it cannot be read.
[[nodiscard]] std::expected<WavAudio, std::string> readRecording(const std::filesystem::path& path);

/// Opens a WAV, FLAC, MP3, Ogg Vorbis or Opus recording as a chunked,
/// seekable RecordingReader without decoding the whole file into memory
/// (Milestone 6, ADR-0380).
[[nodiscard]] std::expected<std::unique_ptr<RecordingReader>, std::string>
openRecordingStream(const std::filesystem::path& path);

} // namespace ghostnote::audio
