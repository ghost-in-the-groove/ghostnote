// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/audio/wav_writer.hpp>
#include <ghostnote/files/file_name.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <fstream>
#include <string>
#include <string_view>
#include <utility>

namespace ghostnote::audio {

namespace {

constexpr std::uint32_t kHeaderBytes = 44;
constexpr std::uint16_t kFormatPcm = 1;
constexpr std::uint16_t kFormatFloat = 3;
// The dither's seed: a file rendered twice comes out the same.
constexpr std::uint64_t kNoiseSeed = 0x9E37'79B9'7F4A'7C15ULL;

void appendTag(std::vector<std::byte>& out, std::string_view tag) {
    for (const char c : tag) {
        out.push_back(static_cast<std::byte>(c));
    }
}

void appendU16(std::vector<std::byte>& out, std::uint16_t value) {
    out.push_back(static_cast<std::byte>(value & 0xFFu));
    out.push_back(static_cast<std::byte>((value >> 8u) & 0xFFu));
}

void appendU24(std::vector<std::byte>& out, std::uint32_t value) {
    for (unsigned shift = 0; shift < 24; shift += 8) {
        out.push_back(static_cast<std::byte>((value >> shift) & 0xFFu));
    }
}

void appendU32(std::vector<std::byte>& out, std::uint32_t value) {
    for (unsigned shift = 0; shift < 32; shift += 8) {
        out.push_back(static_cast<std::byte>((value >> shift) & 0xFFu));
    }
}

std::uint32_t bytesPerSample(WavEncoding encoding) noexcept {
    return bitsPerSample(encoding) / 8u;
}

// A sample rounded to 16 bits after `noise` steps are added: in single
// precision, as before there was a choice of bits, so files without dither
// keep their bytes.
std::int16_t toPcm16(float sample, float noise = 0.0f) noexcept {
    const auto clipped = std::clamp(sample, -1.0f, 1.0f);
    const long rounded = std::lround((clipped * 32767.0f) + noise);
    return static_cast<std::int16_t>(std::clamp(rounded, -32768L, 32767L));
}

// The same to 24 bits, in double precision: a float holds only 24 bits.
std::int32_t toPcm24(float sample, double noise = 0.0) noexcept {
    constexpr double kScale = 8388607.0;
    const double clipped = std::clamp(static_cast<double>(sample), -1.0, 1.0);
    const long rounded = std::lround((clipped * kScale) + noise);
    return static_cast<std::int32_t>(std::clamp(rounded, -8388608L, 8388607L));
}

// Uniform in [0, 1), from xorshift64* (Vigna).
double uniform(std::uint64_t& state) noexcept {
    state ^= state >> 12u;
    state ^= state << 25u;
    state ^= state >> 27u;
    const std::uint64_t value = state * 0x2545'F491'4F6C'DD1DULL;
    return static_cast<double>(value >> 11u) * 0x1.0p-53;
}

// Triangular noise in (-1, 1) steps: the difference of two uniform values.
double triangular(std::uint64_t& state) noexcept {
    const double a = uniform(state);
    return a - uniform(state);
}

void appendHeader(std::vector<std::byte>& out, WavFormat format, std::uint32_t dataBytes) {
    const std::uint16_t bits = bitsPerSample(format.encoding);
    const auto blockAlign = static_cast<std::uint16_t>(format.channels * (bits / 8));
    appendTag(out, "RIFF");
    appendU32(out, kHeaderBytes - 8 + dataBytes);
    appendTag(out, "WAVE");
    appendTag(out, "fmt ");
    appendU32(out, 16); // fmt chunk size
    appendU16(out, format.encoding == WavEncoding::Float32 ? kFormatFloat : kFormatPcm);
    appendU16(out, format.channels);
    appendU32(out, format.sampleRate);
    appendU32(out, format.sampleRate * blockAlign); // byte rate
    appendU16(out, blockAlign);
    appendU16(out, bits);
    appendTag(out, "data");
    appendU32(out, dataBytes);
}

// Appends `interleaved` as `encoding`, with triangular noise drawn from
// `noise` when it is not null.
void appendSamples(std::vector<std::byte>& out, std::span<const float> interleaved,
                   WavEncoding encoding, std::uint64_t* noise) {
    switch (encoding) {
    case WavEncoding::Pcm16:
        for (const auto sample : interleaved) {
            const float added = noise != nullptr ? static_cast<float>(triangular(*noise)) : 0.0f;
            appendU16(out, static_cast<std::uint16_t>(toPcm16(sample, added)));
        }
        break;
    case WavEncoding::Pcm24:
        for (const auto sample : interleaved) {
            const double added = noise != nullptr ? triangular(*noise) : 0.0;
            appendU24(out, static_cast<std::uint32_t>(toPcm24(sample, added)));
        }
        break;
    case WavEncoding::Float32:
        for (const auto sample : interleaved) {
            appendU32(out, std::bit_cast<std::uint32_t>(sample));
        }
        break;
    }
}

} // namespace

PcmQuantizer::PcmQuantizer(WavEncoding encoding, Dither dither) noexcept
    : encoding_(encoding == WavEncoding::Pcm16 ? WavEncoding::Pcm16 : WavEncoding::Pcm24),
      dither_(dither), noise_(kNoiseSeed) {}

void PcmQuantizer::quantize(std::span<const float> in, std::span<std::int32_t> out) noexcept {
    const std::size_t count = std::min(in.size(), out.size());
    const bool dithered = dither_ == Dither::Triangular;
    // As appendSamples() rounds them, sample by sample.
    if (encoding_ == WavEncoding::Pcm16) {
        for (std::size_t i = 0; i < count; ++i) {
            const float added = dithered ? static_cast<float>(triangular(noise_)) : 0.0f;
            out[i] = toPcm16(in[i], added);
        }
    } else {
        for (std::size_t i = 0; i < count; ++i) {
            const double added = dithered ? triangular(noise_) : 0.0;
            out[i] = toPcm24(in[i], added);
        }
    }
}

std::uint16_t bitsPerSample(WavEncoding encoding) noexcept {
    switch (encoding) {
    case WavEncoding::Pcm16:
        return 16;
    case WavEncoding::Pcm24:
        return 24;
    case WavEncoding::Float32:
        return 32;
    }
    return 16;
}

std::vector<std::byte> encodeWav(std::span<const float> interleaved, WavFormat format) {
    const auto dataBytes =
        static_cast<std::uint32_t>(interleaved.size() * bytesPerSample(format.encoding));
    std::vector<std::byte> out;
    out.reserve(kHeaderBytes + dataBytes);
    appendHeader(out, format, dataBytes);
    appendSamples(out, interleaved, format.encoding, nullptr);
    return out;
}

std::vector<std::byte> encodeWavPcm16(std::span<const float> interleaved, WavFormat format) {
    format.encoding = WavEncoding::Pcm16;
    return encodeWav(interleaved, format);
}

std::expected<void, std::string> writeWavPcm16(const std::filesystem::path& path,
                                               std::span<const float> interleaved,
                                               WavFormat format) {
    const auto bytes = encodeWavPcm16(interleaved, format);
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file) {
        return std::unexpected("cannot open " + files::utf8(path) + " for writing");
    }
    file.write(reinterpret_cast<const char*>(bytes.data()),
               static_cast<std::streamsize>(bytes.size()));
    if (!file) {
        return std::unexpected("failed to write " + files::utf8(path));
    }
    return {};
}

std::expected<WavFileWriter, std::string> WavFileWriter::create(const std::filesystem::path& path,
                                                                WavFormat format,
                                                                std::uint64_t frames,
                                                                Dither dither) {
    const std::uint64_t samples = frames * format.channels;
    const std::uint64_t dataBytes = samples * bytesPerSample(format.encoding);
    constexpr std::uint64_t kMaxDataBytes = 0xFFFFFFFFULL - kHeaderBytes;
    if (dataBytes > kMaxDataBytes) {
        return std::unexpected("too long for a WAV file: " + std::to_string(frames) + " frames");
    }
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file) {
        return std::unexpected("cannot open " + files::utf8(path) + " for writing");
    }
    std::vector<std::byte> header;
    appendHeader(header, format, static_cast<std::uint32_t>(dataBytes));
    file.write(reinterpret_cast<const char*>(header.data()),
               static_cast<std::streamsize>(header.size()));
    if (!file) {
        return std::unexpected("failed to write " + files::utf8(path));
    }
    return WavFileWriter(std::move(file), path, samples, format.encoding, dither);
}

WavFileWriter::WavFileWriter(std::ofstream file, std::filesystem::path path, std::uint64_t samples,
                             WavEncoding encoding, Dither dither)
    : file_(std::move(file)), path_(std::move(path)), samplesLeft_(samples), encoding_(encoding),
      dither_(dither), noise_(kNoiseSeed) {}

std::expected<void, std::string> WavFileWriter::write(std::span<const float> interleaved) {
    if (interleaved.size() > samplesLeft_) {
        return std::unexpected("more samples than the header of " + files::utf8(path_) +
                               " announces");
    }
    bytes_.clear();
    appendSamples(bytes_, interleaved, encoding_,
                  dither_ == Dither::Triangular ? &noise_ : nullptr);
    file_.write(reinterpret_cast<const char*>(bytes_.data()),
                static_cast<std::streamsize>(bytes_.size()));
    if (!file_) {
        return std::unexpected("failed to write " + files::utf8(path_));
    }
    samplesLeft_ -= interleaved.size();
    return {};
}

std::expected<void, std::string> WavFileWriter::finish() {
    file_.flush();
    if (!file_) {
        return std::unexpected("failed to write " + files::utf8(path_));
    }
    if (samplesLeft_ > 0) {
        return std::unexpected(std::to_string(samplesLeft_) + " samples missing from " +
                               files::utf8(path_));
    }
    return {};
}

} // namespace ghostnote::audio
