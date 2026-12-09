// SPDX-License-Identifier: AGPL-3.0-or-later
// Audio files through libsndfile (ADR-0251).
#include <ghostnote/audio/audio_files.hpp>
#include <ghostnote/files/file_name.hpp>

#if defined(_WIN32)
#define ENABLE_SNDFILE_WINDOWS_PROTOTYPES 1
#endif
#include <sndfile.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <limits>
#include <span>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace ghostnote::audio {

namespace {

constexpr double kFlacCompression = 5.0 / 8.0; // FLAC's level 5 of 0 to 8
constexpr std::array<std::uint32_t, 9> kMp3Rates{8000,  11025, 12000, 16000, 22050,
                                                 24000, 32000, 44100, 48000};

SNDFILE* openFile(const std::filesystem::path& path, int mode, SF_INFO& info) {
#if defined(_WIN32)
    return sf_wchar_open(path.c_str(), mode, &info);
#else
    return sf_open(path.c_str(), mode, &info);
#endif
}

std::string lastError(SNDFILE* file) {
    return sf_strerror(file);
}

// A file being encoded by libsndfile: FLAC from integers rounded as WAV's
// are, MP3 and Vorbis from floats.
class SndFileSink final : public AudioSink {
public:
    SndFileSink(SNDFILE* file, std::filesystem::path path, std::uint64_t samples,
                std::optional<PcmQuantizer> quantizer)
        : file_(file), path_(std::move(path)), samplesLeft_(samples),
          quantizer_(std::move(quantizer)) {}
    ~SndFileSink() override { close(); }
    SndFileSink(const SndFileSink&) = delete;
    SndFileSink& operator=(const SndFileSink&) = delete;
    SndFileSink(SndFileSink&&) = delete;
    SndFileSink& operator=(SndFileSink&&) = delete;

    std::expected<void, std::string> write(std::span<const float> interleaved) override {
        if (file_ == nullptr) {
            return std::unexpected("the file " + files::utf8(path_) + " is closed");
        }
        if (interleaved.size() > samplesLeft_) {
            return std::unexpected("more samples than were announced for " + files::utf8(path_));
        }
        const auto count = static_cast<sf_count_t>(interleaved.size());
        sf_count_t written = 0;
        if (quantizer_) {
            ints_.resize(interleaved.size());
            quantizer_->quantize(interleaved, ints_);
            // libsndfile scales a full 32-bit integer down to the file's bits.
            const int shift = quantizer_->bits() == 16 ? 16 : 8;
            for (std::int32_t& sample : ints_) {
                sample = static_cast<std::int32_t>(static_cast<std::uint32_t>(sample) << shift);
            }
            written = sf_write_int(file_, ints_.data(), count);
        } else {
            written = sf_write_float(file_, interleaved.data(), count);
        }
        if (written != count) {
            return std::unexpected("failed to write " + files::utf8(path_) + ": " +
                                   lastError(file_));
        }
        samplesLeft_ -= interleaved.size();
        return {};
    }

    std::expected<void, std::string> finish() override {
        if (samplesLeft_ != 0) {
            return std::unexpected("fewer samples than were announced for " + files::utf8(path_));
        }
        if (!close()) {
            return std::unexpected("failed to finish " + files::utf8(path_));
        }
        return {};
    }

private:
    bool close() {
        if (file_ == nullptr) {
            return true;
        }
        const int error = sf_close(file_);
        file_ = nullptr;
        return error == 0;
    }

    SNDFILE* file_ = nullptr;
    std::filesystem::path path_;
    std::uint64_t samplesLeft_ = 0;
    std::optional<PcmQuantizer> quantizer_;
    std::vector<std::int32_t> ints_;
};

constexpr std::size_t kMaxDecodedRecordingSamples = std::size_t{64} << 20U;

struct OpenedSndFile {
    SNDFILE* file = nullptr;
    RecordingInfo info{};
};

std::expected<OpenedSndFile, std::string>
openValidatedRecording(const std::filesystem::path& path) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec)) {
        return std::unexpected("cannot read " + files::utf8(path) + ": not a regular file");
    }
    SF_INFO sfInfo{};
    SNDFILE* file = openFile(path, SFM_READ, sfInfo);
    if (file == nullptr) {
        return std::unexpected("cannot read " + files::utf8(path) + ": " + lastError(nullptr));
    }
    if (sfInfo.samplerate < static_cast<int>(kMinRecordingSampleRate) ||
        sfInfo.samplerate > static_cast<int>(kMaxRecordingSampleRate)) {
        sf_close(file);
        return std::unexpected("cannot read " + files::utf8(path) + ": sample rate " +
                               std::to_string(sfInfo.samplerate) + " Hz is out of range");
    }
    if (sfInfo.channels <= 0 || sfInfo.channels > static_cast<int>(kMaxRecordingChannels)) {
        sf_close(file);
        return std::unexpected("cannot read " + files::utf8(path) + ": channel count " +
                               std::to_string(sfInfo.channels) + " is out of range");
    }
    if (sfInfo.frames < 0) {
        sf_close(file);
        return std::unexpected("cannot read " + files::utf8(path) + ": invalid frame count");
    }
    return OpenedSndFile{
        .file = file,
        .info =
            RecordingInfo{
                .sampleRate = static_cast<std::uint32_t>(sfInfo.samplerate),
                .channels = static_cast<std::uint16_t>(sfInfo.channels),
                .frames = static_cast<std::uint64_t>(sfInfo.frames),
            },
    };
}

class SndFileReader final : public RecordingReader {
public:
    SndFileReader(SNDFILE* file, std::filesystem::path path, RecordingInfo info) noexcept
        : file_(file), path_(std::move(path)), info_(info) {}

    ~SndFileReader() override {
        if (file_ != nullptr) {
            sf_close(file_);
            file_ = nullptr;
        }
    }

    SndFileReader(const SndFileReader&) = delete;
    SndFileReader& operator=(const SndFileReader&) = delete;
    SndFileReader(SndFileReader&&) = delete;
    SndFileReader& operator=(SndFileReader&&) = delete;

    [[nodiscard]] RecordingInfo info() const noexcept override { return info_; }

    [[nodiscard]] std::expected<void, std::string> seek(std::uint64_t frame) override {
        if (file_ == nullptr) {
            return std::unexpected("the file " + files::utf8(path_) + " is closed");
        }
        if (frame > static_cast<std::uint64_t>(std::numeric_limits<sf_count_t>::max())) {
            return std::unexpected("seek frame out of range for " + files::utf8(path_));
        }
        if (frame > info_.frames) {
            return std::unexpected("seek frame past end of " + files::utf8(path_));
        }
        if (frame == info_.frames) {
            eof_ = true;
            return {};
        }
        const sf_count_t pos = sf_seek(file_, static_cast<sf_count_t>(frame), SEEK_SET);
        if (pos < 0) {
            return std::unexpected("cannot seek " + files::utf8(path_) + ": " + lastError(file_));
        }
        eof_ = false;
        return {};
    }

    [[nodiscard]] std::expected<std::size_t, std::string>
    readFrames(std::span<float> dstInterleaved, std::size_t maxFrames) override {
        if (file_ == nullptr) {
            return std::unexpected("the file " + files::utf8(path_) + " is closed");
        }
        if (eof_ || maxFrames == 0) {
            return 0;
        }
        const std::size_t channels = info_.channels;
        if (channels == 0 || maxFrames > dstInterleaved.size() / channels) {
            return std::unexpected(std::string("recording read buffer too small"));
        }
        const std::size_t boundedFrames =
            std::min(maxFrames, static_cast<std::size_t>(std::numeric_limits<sf_count_t>::max()));
        const sf_count_t got =
            sf_readf_float(file_, dstInterleaved.data(), static_cast<sf_count_t>(boundedFrames));
        const int err = sf_error(file_);
        if (got < 0 || err != SF_ERR_NO_ERROR) {
            return std::unexpected("cannot read " + files::utf8(path_) + ": " +
                                   sf_error_number(err));
        }
        const auto framesRead = static_cast<std::size_t>(got);
        const std::size_t samplesRead = framesRead * channels;
        for (std::size_t i = 0; i < samplesRead; ++i) {
            if (!std::isfinite(dstInterleaved[i])) {
                return std::unexpected("cannot read " + files::utf8(path_) +
                                       ": file contains non-finite samples");
            }
        }
        if (framesRead == 0) {
            eof_ = true;
        }
        return framesRead;
    }

private:
    SNDFILE* file_ = nullptr;
    std::filesystem::path path_;
    RecordingInfo info_{};
    bool eof_ = false;
};

} // namespace

std::optional<AudioFileFormat> audioFileFormat(const std::filesystem::path& path) {
    std::string extension = files::utf8(path.extension());
    std::ranges::transform(extension, extension.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (extension == ".wav") {
        return AudioFileFormat::Wav;
    }
    if (extension == ".flac") {
        return AudioFileFormat::Flac;
    }
    if (extension == ".mp3") {
        return AudioFileFormat::Mp3;
    }
    if (extension == ".ogg") {
        return AudioFileFormat::OggVorbis;
    }
    return std::nullopt;
}

std::string_view extensionOf(AudioFileFormat format) noexcept {
    switch (format) {
    case AudioFileFormat::Wav:
        return ".wav";
    case AudioFileFormat::Flac:
        return ".flac";
    case AudioFileFormat::Mp3:
        return ".mp3";
    case AudioFileFormat::OggVorbis:
        return ".ogg";
    }
    return ".wav";
}

std::expected<std::unique_ptr<AudioSink>, std::string>
createAudioFile(const std::filesystem::path& path, const AudioFileSettings& settings,
                std::uint64_t frames) {
    if (settings.format == AudioFileFormat::Wav) {
        auto wav = WavFileWriter::create(path,
                                         {.sampleRate = settings.sampleRate,
                                          .channels = settings.channels,
                                          .encoding = settings.encoding},
                                         frames, settings.dither);
        if (!wav) {
            return std::unexpected(wav.error());
        }
        return std::make_unique<WavFileWriter>(std::move(*wav));
    }
    SF_INFO info{};
    info.samplerate = static_cast<int>(settings.sampleRate);
    info.channels = settings.channels;
    std::optional<PcmQuantizer> quantizer;
    double compression = 0.0;
    switch (settings.format) {
    case AudioFileFormat::Flac:
        if (settings.encoding == WavEncoding::Float32) {
            return std::unexpected(std::string("FLAC holds 16 or 24 bits, not floats"));
        }
        info.format = SF_FORMAT_FLAC | (settings.encoding == WavEncoding::Pcm24 ? SF_FORMAT_PCM_24
                                                                                : SF_FORMAT_PCM_16);
        quantizer.emplace(settings.encoding, settings.dither);
        compression = kFlacCompression;
        break;
    case AudioFileFormat::Mp3:
        // MPEG 1, 2 and 2.5 Layer III, and no more than two channels.
        if (!std::ranges::contains(kMp3Rates, settings.sampleRate) || settings.channels > 2) {
            return std::unexpected("MP3 cannot hold " + std::to_string(settings.sampleRate) +
                                   " Hz in " + std::to_string(settings.channels) +
                                   " channels: it takes 8000 to 48000 Hz, one or two channels");
        }
        info.format = SF_FORMAT_MPEG | SF_FORMAT_MPEG_LAYER_III;
        compression = 1.0 - settings.quality.value_or(kMp3Quality);
        break;
    case AudioFileFormat::OggVorbis:
        info.format = SF_FORMAT_OGG | SF_FORMAT_VORBIS;
        compression = 1.0 - settings.quality.value_or(kVorbisQuality);
        break;
    case AudioFileFormat::Wav:
        break;
    }
    if (sf_format_check(&info) == 0) {
        return std::unexpected("cannot write " + files::utf8(path) + " at " +
                               std::to_string(settings.sampleRate) + " Hz in " +
                               std::to_string(settings.channels) + " channels in this format");
    }
    SNDFILE* file = openFile(path, SFM_WRITE, info);
    if (file == nullptr) {
        std::string error =
            "cannot open " + files::utf8(path) + " for writing: " + lastError(nullptr);
        std::error_code ignored;
        std::filesystem::remove(path, ignored); // what libsndfile may have made of it
        return std::unexpected(std::move(error));
    }
    compression = std::clamp(compression, 0.0, 1.0);
    if (settings.format == AudioFileFormat::Mp3) {
        int mode = SF_BITRATE_MODE_VARIABLE;
        sf_command(file, SFC_SET_BITRATE_MODE, &mode, sizeof(mode));
    }
    sf_command(file, SFC_SET_COMPRESSION_LEVEL, &compression, sizeof(compression));
    if (!quantizer) {
        sf_command(file, SFC_SET_CLIPPING, nullptr, SF_TRUE);
    }
    return std::make_unique<SndFileSink>(file, path, frames * settings.channels,
                                         std::move(quantizer));
}

std::expected<WavAudio, std::string> readRecording(const std::filesystem::path& path) {
    const auto opened = openValidatedRecording(path);
    if (!opened) {
        return std::unexpected(opened.error());
    }
    SNDFILE* file = opened->file;
    WavAudio decoded;
    decoded.format = {.sampleRate = opened->info.sampleRate,
                      .channels = opened->info.channels,
                      .encoding = WavEncoding::Float32};
    std::vector<float> block(static_cast<std::size_t>(opened->info.channels) * 4096);
    std::string failure;
    while (true) {
        const sf_count_t read =
            sf_read_float(file, block.data(), static_cast<sf_count_t>(block.size()));
        if (read <= 0) {
            break;
        }
        const auto count = static_cast<std::size_t>(read);
        if (count > kMaxDecodedRecordingSamples - decoded.samples.size()) {
            failure = "cannot read " + files::utf8(path) + ": decoded audio exceeds sample limit";
            break;
        }
        for (std::size_t i = 0; i < count; ++i) {
            if (!std::isfinite(block[i])) {
                failure = "cannot read " + files::utf8(path) + ": file contains non-finite samples";
                break;
            }
        }
        if (!failure.empty()) {
            break;
        }
        decoded.samples.insert(decoded.samples.end(), block.begin(),
                               block.begin() + static_cast<std::ptrdiff_t>(count));
    }
    const int error = sf_error(file);
    sf_close(file);
    if (!failure.empty()) {
        return std::unexpected(std::move(failure));
    }
    if (error != SF_ERR_NO_ERROR) {
        return std::unexpected("cannot read " + files::utf8(path) + ": " + sf_error_number(error));
    }
    return decoded;
}

std::expected<std::unique_ptr<RecordingReader>, std::string>
openRecordingStream(const std::filesystem::path& path) {
    const auto opened = openValidatedRecording(path);
    if (!opened) {
        return std::unexpected(opened.error());
    }
    return std::make_unique<SndFileReader>(opened->file, path, opened->info);
}

} // namespace ghostnote::audio
