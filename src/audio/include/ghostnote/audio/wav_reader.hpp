// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <ghostnote/audio/wav_writer.hpp>

#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

namespace ghostnote::audio {

/// Decoded audio: interleaved samples in [-1, 1].
struct WavAudio {
    WavFormat format{};
    std::vector<float> samples{};

    [[nodiscard]] std::size_t frames() const noexcept {
        return format.channels == 0 ? 0 : samples.size() / format.channels;
    }
    /// The channels averaged into one.
    [[nodiscard]] std::vector<float> mono() const;
    /// mono() made in the place of the samples, which it takes: nothing
    /// holds the channels besides the result once it returns.
    [[nodiscard]] std::vector<float> intoMono() &&;
};

/// What a WAV file holds, as its header says it.
struct WavInfo {
    std::uint32_t sampleRate = 0;
    std::uint16_t channels = 0;
    std::uint16_t bits = 0;  ///< of one sample
    std::size_t frames = 0;  ///< samples of each channel
    bool floating = false;   ///< stored as floats rather than integers

    [[nodiscard]] double seconds() const noexcept {
        return sampleRate == 0 ? 0.0
                               : static_cast<double>(frames) / static_cast<double>(sampleRate);
    }

    friend bool operator==(const WavInfo&, const WavInfo&) = default;
};

/// What `bytes` hold without decoding a sample: how a cabinet's impulse
/// response is described (ADR-0447). Refuses what decodeWav() refuses, but
/// for samples that are not numbers, which only decoding finds. Reads the
/// header alone and allocates nothing but its error.
[[nodiscard]] std::expected<WavInfo, std::string> wavInfo(std::span<const std::byte> bytes);

/// Decodes a RIFF/WAVE file: PCM of 8, 16, 24 or 32 bits, or 32- or 64-bit
/// float, plain or WAVE_FORMAT_EXTENSIBLE. Chunks it does not need are
/// skipped. An error message for anything else or a truncated file.
[[nodiscard]] std::expected<WavAudio, std::string> decodeWav(std::span<const std::byte> bytes);

/// Reads and decodes `path`.
[[nodiscard]] std::expected<WavAudio, std::string> readWav(const std::filesystem::path& path);

} // namespace ghostnote::audio
