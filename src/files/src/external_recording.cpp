// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/files/external_recording.hpp>
#include <ghostnote/files/file_name.hpp>

#include <algorithm>
#include <cctype>
#include <system_error>

namespace ghostnote::files {

namespace {

bool isFile(const std::filesystem::path& path) {
    std::error_code ec;
    return std::filesystem::is_regular_file(path, ec);
}

std::optional<std::filesystem::path> findByName(const std::filesystem::path& name,
                                                std::span<const std::filesystem::path> searchDirs) {
    if (name.empty() || name == "." || name == "..") {
        return std::nullopt;
    }
    for (const std::filesystem::path& dir : searchDirs) {
        if (!dir.empty() && isFile(dir / name)) {
            return dir / name;
        }
    }
    return std::nullopt;
}

} // namespace

std::string_view crossPlatformBasename(std::string_view rawPath) noexcept {
    const std::size_t sep = rawPath.find_last_of("/\\");
    if (sep != std::string_view::npos) {
        return rawPath.substr(sep + 1);
    }
    if (rawPath.size() >= 2 && std::isalpha(static_cast<unsigned char>(rawPath[0])) != 0 &&
        rawPath[1] == ':') {
        return rawPath.substr(2);
    }
    return rawPath;
}

ExternalRecordingPath parseExternalRecordingPath(std::string_view rawPath) {
    ExternalRecordingPath parsed;
    if (rawPath.empty()) {
        return parsed;
    }
    std::string portable(rawPath);
    std::ranges::replace(portable, '\\', '/');
    parsed.portablePath = pathFromUtf8(portable);
    const bool drivePath = portable.size() >= 2 && portable[1] == ':' &&
                           std::isalpha(static_cast<unsigned char>(portable.front())) != 0;
    parsed.relative = !parsed.portablePath.has_root_path() && !drivePath;
    parsed.explicitFolder = parsed.relative && parsed.portablePath.has_parent_path();
    parsed.basename = std::string(crossPlatformBasename(rawPath));
    return parsed;
}

std::optional<std::filesystem::path>
findExternalRecordingFile(std::string_view originalPath, std::string_view suggestedFilename,
                          const std::filesystem::path& baseDir,
                          std::span<const std::filesystem::path> searchDirs) {
    const ExternalRecordingPath parsed = parseExternalRecordingPath(originalPath);
    if (!parsed.portablePath.empty()) {
        const std::filesystem::path candidate = (parsed.relative && !baseDir.empty())
                                                    ? (baseDir / parsed.portablePath)
                                                    : parsed.portablePath;
        if (isFile(candidate)) {
            return candidate;
        }
    }

    if (parsed.explicitFolder) {
        return std::nullopt;
    }

    if (!parsed.basename.empty()) {
        const std::filesystem::path basePath = pathFromUtf8(parsed.basename);
        if (auto found = findByName(basePath, searchDirs)) {
            return found;
        }
    }

    if (!suggestedFilename.empty() && suggestedFilename != "recording.audio") {
        const std::filesystem::path suggestedPath = pathFromUtf8(suggestedFilename);
        if (auto found = findByName(suggestedPath, searchDirs)) {
            return found;
        }
    }

    return std::nullopt;
}

} // namespace ghostnote::files
