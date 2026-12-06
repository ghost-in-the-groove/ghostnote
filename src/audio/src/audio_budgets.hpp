// SPDX-License-Identifier: AGPL-3.0-or-later
// Preprocessing, decoder, and sound-bank resource budgets for SFZ loading and
// audio decoding (SEC-7, SEC-8, SEC-9).
#pragma once

#include <ghostnote/audio/sfz.hpp>
#include <ghostnote/audio/sfz_bank.hpp>
#include <ghostnote/audio/wav_reader.hpp>

#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <string_view>

namespace ghostnote::audio::detail {

/// Valid sample-rate bounds accepted by WAV/FLAC decoders and SFZ playback.
inline constexpr std::uint32_t kMinAudioSampleRate = 1000;
inline constexpr std::uint32_t kMaxAudioSampleRate = 384000;

/// Per-file decoded sample cap (interleaved floats): 64M samples (256 MiB).
inline constexpr std::size_t kMaxDecodedSamples = std::size_t{64} << 20U;

/// Preprocessing limits for `parseSfz` / `readSfz` (SEC-7).
struct SfzParseBudget {
    int maxIncludeDepth = 16;
    std::size_t maxIncludeFiles = 256;
    std::size_t maxPreprocessedBytes = std::size_t{32} << 20U; // 32 MiB
    std::size_t maxLineLength = 65536;                         // 64 KiB
    std::size_t maxDefines = 4096;
    std::size_t maxRegions = 65536;
};

/// Bank-wide sample loading limits for `SfzBank` (SEC-8).
struct SfzBankBudget {
    std::size_t maxSamples = 16384;
    std::size_t maxBytes = std::size_t{1} << 30U; // 1 GiB decoded mono floats
};

[[nodiscard]] std::expected<WavAudio, std::string>
decodeWavBounded(std::span<const std::byte> bytes, std::size_t maxSamples);

[[nodiscard]] std::expected<WavAudio, std::string>
decodeFlacBounded(std::span<const std::byte> bytes, std::size_t maxSamples);

[[nodiscard]] std::expected<SfzProgram, std::string>
parseSfzBounded(std::string_view text, const SfzIncludeReader& include,
                const SfzParseBudget& budget);

[[nodiscard]] std::expected<std::shared_ptr<const SfzBank>, std::string>
loadSfzBankBounded(SfzProgram program, const std::filesystem::path& folder, std::string name,
                   std::shared_ptr<const SoundBank> others, SfzTracks tracks,
                   const SfzBankBudget& budget);

} // namespace ghostnote::audio::detail
