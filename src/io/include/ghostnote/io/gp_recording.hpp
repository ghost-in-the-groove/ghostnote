// SPDX-License-Identifier: AGPL-3.0-or-later
// Guitar Pro 7-8 recording track, embedded assets, and sync points import (ADR-0385).
#pragma once

#include <ghostnote/io/result.hpp>

#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ghostnote::io {

/// A synchronization anchor parsed from `<MasterTrack><Automations>`
/// `<Type>SyncPoint</Type>` in a Guitar Pro 7-8 score.
struct GpSyncPoint {
    std::size_t measure = 0;
    double position = 0.0;
    int barOccurrence = 0;
    double recordingSeconds = 0.0;
    double modifiedTempo = 0.0;
    double originalTempo = 0.0;

    friend bool operator==(const GpSyncPoint&, const GpSyncPoint&) = default;
};

/// Backing track metadata, sync points, and optional embedded audio extracted
/// from a Guitar Pro 7-8 (`.gp`) archive or GPIF document.
struct GpRecordingInfo {
    std::string name{};
    std::string originalFilePath{};
    std::string originalFileSha1{};
    std::string embeddedArchivePath{};
    std::string suggestedFilename{};
    std::string source{};
    double framePaddingSeconds = 0.0;
    double volume = 0.8;
    bool muted = false;
    bool solo = false;
    bool enabled = true;
    std::vector<GpSyncPoint> syncPoints{};
    std::vector<std::uint8_t> embeddedAudioBytes{};
    std::vector<std::string> warnings{};

    friend bool operator==(const GpRecordingInfo&, const GpRecordingInfo&) = default;
};

/// Bounds and decoding options for `importGpRecording()` and `importGpRecordingFile()`.
struct GpRecordingOptions {
    bool loadEmbeddedAudio = true;
    std::size_t maxAssetBytes = std::size_t{256} << 20u;
    std::size_t maxArchiveBytes = std::size_t{512} << 20u;
    double referenceFrameRateHz = 44100.0;
};

/// Reads `<BackingTrack>`, `<Assets>`, and `SyncPoint` automations from a Guitar Pro
/// 7-8 `.gp` zip archive. Returns `std::nullopt` when the score has no backing
/// track, asset, or sync point data.
[[nodiscard]] std::expected<std::optional<GpRecordingInfo>, FormatError>
importGpRecording(std::span<const std::uint8_t> gpBytes, const GpRecordingOptions& options = {});

/// Reads a `.gp` file from disk and extracts its backing-track metadata, sync
/// points, and optional embedded audio asset.
[[nodiscard]] std::expected<std::optional<GpRecordingInfo>, FormatError>
importGpRecordingFile(const std::filesystem::path& path, const GpRecordingOptions& options = {});

/// Reads `<BackingTrack>`, `<Assets>`, and `SyncPoint` automations directly from
/// GPIF XML without opening a zip archive (`embeddedAudioBytes` stays empty).
[[nodiscard]] std::expected<std::optional<GpRecordingInfo>, FormatError>
importGpRecordingFromGpif(std::string_view xml, double referenceFrameRateHz = 44100.0);

/// Reduces `rawPathOrName` to a single safe filename component free of directory
/// prefixes, traversal segments, NUL/control bytes, invalid UTF-8, forbidden
/// filename characters, and Windows reserved device names.
[[nodiscard]] std::string sanitizeRecordingFilename(std::string_view rawPathOrName);

/// Atomically writes `info.embeddedAudioBytes` as a sanitized single-component
/// filename strictly inside existing `directory`, returning the written path.
[[nodiscard]] std::expected<std::filesystem::path, FormatError>
writeGpRecordingAudioFile(const GpRecordingInfo& info, const std::filesystem::path& directory);

} // namespace ghostnote::io
