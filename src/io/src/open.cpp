// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/io/guitar_pro.hpp>
#include <ghostnote/io/midi.hpp>
#include <ghostnote/io/musicxml.hpp>
#include <ghostnote/io/native_format.hpp>
#include <ghostnote/io/open.hpp>
#include <ghostnote/io/text_tab.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ghostnote::io {

namespace {

constexpr std::array<std::string_view, 1> kNativeExtensions{kNativeExtension};
constexpr std::array<std::string_view, 3> kMusicXmlExtensions{".musicxml", ".xml", ".mxl"};
constexpr std::array<std::string_view, 4> kMidiExtensions{".mid", ".midi", ".smf", ".kar"};
constexpr std::array<std::string_view, 5> kGuitarProExtensions{".gp", ".gpx", ".gp5", ".gp4",
                                                               ".gp3"};
constexpr std::array<std::string_view, 1> kTextTabExtensions{".txt"};

constexpr std::array<SongFormatInfo, 5> kFormats{{
    {.format = SongFormat::Native,
     .id = "ghostnote",
     .name = "Ghostnote",
     .extensions = kNativeExtensions},
    {.format = SongFormat::MusicXml,
     .id = "musicxml",
     .name = "MusicXML",
     .extensions = kMusicXmlExtensions},
    {.format = SongFormat::Midi, .id = "midi", .name = "MIDI", .extensions = kMidiExtensions},
    {.format = SongFormat::GuitarPro,
     .id = "guitarpro",
     .name = "Guitar Pro",
     .extensions = kGuitarProExtensions},
    {.format = SongFormat::TextTab,
     .id = "text",
     .name = "Text tablature",
     .extensions = kTextTabExtensions},
}};

bool equalsAsciiIgnoreCase(std::u8string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) {
        return false;
    }
    const auto lower = [](unsigned char c) noexcept {
        return (c >= 'A' && c <= 'Z') ? static_cast<unsigned char>(c + ('a' - 'A')) : c;
    };
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (lower(static_cast<unsigned char>(a[i])) != lower(static_cast<unsigned char>(b[i]))) {
            return false;
        }
    }
    return true;
}

std::vector<std::string_view> collectExtensions() {
    std::vector<std::string_view> out;
    for (const SongFormatInfo& info : kFormats) {
        out.insert(out.end(), info.extensions.begin(), info.extensions.end());
    }
    return out;
}

} // namespace

std::span<const SongFormatInfo> songFormats() noexcept {
    return kFormats;
}

std::optional<SongFormatInfo> songFormatFor(const std::filesystem::path& path) noexcept {
    const std::u8string extension = path.extension().u8string();
    for (const SongFormatInfo& info : kFormats) {
        if (std::ranges::any_of(info.extensions, [&extension](std::string_view candidate) {
                return equalsAsciiIgnoreCase(extension, candidate);
            })) {
            return info;
        }
    }
    return std::nullopt;
}

std::expected<ImportResult, FormatError> openFile(const std::filesystem::path& path) {
    return openFile(path, OpenOptions{});
}

std::expected<ImportResult, FormatError> openFile(const std::filesystem::path& path,
                                                  const OpenOptions& options) {
    const std::optional<SongFormatInfo> found = songFormatFor(path);
    if (!found) {
        return std::unexpected(FormatError{"unsupported file type", FormatProblem::UnknownType});
    }
    switch (found->format) {
    case SongFormat::Native:
        return openNative(path);
    case SongFormat::MusicXml:
        return importMusicXmlFile(path);
    case SongFormat::Midi:
        return importMidiFile(path);
    case SongFormat::GuitarPro:
        return importGuitarProFile(path);
    case SongFormat::TextTab:
        return importTextTabFile(path, options.textTab);
    }
    return std::unexpected(FormatError{"unsupported file type", FormatProblem::UnknownType});
}

std::span<const std::string_view> openExtensions() noexcept {
    static const std::vector<std::string_view> extensions = collectExtensions();
    return extensions;
}

} // namespace ghostnote::io
