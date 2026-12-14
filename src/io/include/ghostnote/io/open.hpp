// SPDX-License-Identifier: AGPL-3.0-or-later
// Opening any file Ghostnote reads, chosen by its extension.
#pragma once

#include <ghostnote/io/result.hpp>
#include <ghostnote/io/text_tab.hpp>

#include <cstdint>
#include <expected>
#include <filesystem>
#include <optional>
#include <span>
#include <string_view>

namespace ghostnote::io {

/// Song file formats supported by Ghostnote, ordered from native to imports.
enum class SongFormat : std::uint8_t {
    Native,
    MusicXml,
    Midi,
    GuitarPro,
    TextTab,
};

/// Metadata describing one supported song format and its extensions.
struct SongFormatInfo {
    SongFormat format = SongFormat::Native;
    std::string_view id;
    std::string_view name;
    std::span<const std::string_view> extensions;
};

/// Options forwarded to format readers when opening a song file.
struct OpenOptions {
    TextTabOptions textTab{};
};

/// All song formats Ghostnote reads, declared once as the single source of truth.
[[nodiscard]] std::span<const SongFormatInfo> songFormats() noexcept;

/// Format matching `path`'s extension case-insensitively, or nullopt if unknown.
[[nodiscard]] std::optional<SongFormatInfo>
songFormatFor(const std::filesystem::path& path) noexcept;

/// Reads a song from a native .ghost file (with a warning when a newer Ghostnote
/// saved it, ADR-0139) or imports it from MusicXML (.musicxml, .xml, .mxl), MIDI
/// (.mid, .midi, .smf, .kar), Guitar Pro (.gp, .gpx, .gp5, .gp4, .gp3) or text
/// tablature (.txt, ADR-0209), by the file's extension in any case. An unknown
/// extension is an "unsupported file type" error.
[[nodiscard]] std::expected<ImportResult, FormatError> openFile(const std::filesystem::path& path);
[[nodiscard]] std::expected<ImportResult, FormatError> openFile(const std::filesystem::path& path,
                                                                const OpenOptions& options);

/// The extensions openFile() reads, lower case with their dot.
[[nodiscard]] std::span<const std::string_view> openExtensions() noexcept;

} // namespace ghostnote::io
