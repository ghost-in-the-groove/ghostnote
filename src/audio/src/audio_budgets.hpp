// SPDX-License-Identifier: AGPL-3.0-or-later
// Preprocessing, decoder, and sound-bank resource budgets for SFZ loading and
// audio decoding (SEC-7, SEC-8, SEC-9).
#pragma once

#include <ghostnote/audio/sfz.hpp>
#include <ghostnote/audio/sfz_bank.hpp>
#include <ghostnote/audio/wav_reader.hpp>

#include "sfz_path.hpp"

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

/// Preprocessing, parsing, and sample-loading limits for SFZ instruments (SEC-7, SEC-8).
struct SfzBudget {
    int maxIncludeDepth = 16;
    /// Distinct files reached; the full drum kits of ADR-0473's reference set
    /// reach 309 and 388.
    std::size_t maxIncludeFiles = 1024;
    /// `#include` lines followed, a file included twice counting twice; those
    /// kits follow 528 and 677.
    std::size_t maxIncludeLines = 4096;
    std::size_t maxPreprocessedBytes = std::size_t{32} << 20U; // 32 MiB
    std::size_t maxLineLength = 65536;                         // 64 KiB
    std::size_t maxDefines = 4096;
    std::size_t maxRegions = 65536;
    std::size_t maxSamples = 16384;
    /// The samples of one instrument as they are held, in 16 bits or floats and
    /// with both sides of a stereo one: 1 GiB, over which the sides are averaged
    /// into one. All those open together share kSampleMemory.
    std::size_t maxBytes = std::size_t{1} << 30U;
};

using SfzParseBudget = SfzBudget;
using SfzBankBudget = SfzBudget;

/// Result of reading and parsing an `.sfz` file together with its canonicalized root.
struct SfzReadResult {
    SfzProgram program;
    SfzRoot root;
};

[[nodiscard]] std::expected<WavAudio, std::string>
decodeWavBounded(std::span<const std::byte> bytes, std::size_t maxSamples);

[[nodiscard]] std::expected<WavAudio, std::string>
decodeFlacBounded(std::span<const std::byte> bytes, std::size_t maxSamples);

[[nodiscard]] std::expected<SfzProgram, std::string>
parseSfzBounded(std::string_view text, const SfzIncludeReader& include, const SfzBudget& budget);

[[nodiscard]] std::expected<SfzReadResult, std::string>
readSfzWithRoot(const std::filesystem::path& path, const SfzBudget& budget = {});

[[nodiscard]] std::expected<std::shared_ptr<const SfzBank>, std::string>
loadSfzBankBounded(SfzProgram program, const std::filesystem::path& folder, std::string name,
                   const SfzBudget& budget, const LoadLimits& limits = {});

[[nodiscard]] std::expected<std::shared_ptr<const SfzBank>, std::string>
openSfzBankBounded(const std::filesystem::path& path, const SfzBudget& budget,
                   const LoadLimits& limits = {});

} // namespace ghostnote::audio::detail
