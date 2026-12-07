// SPDX-License-Identifier: AGPL-3.0-or-later
#include "sfz_path.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <format>
#include <system_error>
#include <utility>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#endif

namespace ghostnote::audio::detail {
namespace {

bool isAsciiAlpha(char c) noexcept {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}

bool hasNul(std::string_view text) noexcept {
    return text.find('\0') != std::string_view::npos;
}

bool hasNul(const std::filesystem::path& path) noexcept {
    return path.native().find(static_cast<std::filesystem::path::value_type>(0)) !=
           std::filesystem::path::string_type::npos;
}

std::string utf8FromPath(const std::filesystem::path& path) {
    const std::u8string text = path.u8string();
    return {text.begin(), text.end()};
}

std::filesystem::path pathFromUtf8(std::string_view utf8) {
    const std::u8string_view view(reinterpret_cast<const char8_t*>(utf8.data()), utf8.size());
    return std::filesystem::path(view);
}

std::filesystem::path normalizedRoot(std::filesystem::path path) {
    while (path.has_relative_path() && path.filename().empty()) {
        path = path.parent_path();
    }
    return path;
}

bool isStrictSubpath(const std::filesystem::path& root, const std::filesystem::path& candidate) {
    auto rootIt = root.begin();
    auto candIt = candidate.begin();
    for (; rootIt != root.end(); ++rootIt, ++candIt) {
        if (candIt == candidate.end() || *rootIt != *candIt) {
            return false;
        }
    }
    return candIt != candidate.end();
}

template <typename Buffer>
std::expected<Buffer, std::string> readRegularFile(const std::filesystem::path& path,
                                                   std::size_t maxBytes) {
    if (path.empty() || hasNul(path)) {
        return std::unexpected(std::string("invalid file path"));
    }
    std::error_code error;
    const auto status = std::filesystem::status(path, error);
    if (error || !std::filesystem::is_regular_file(status)) {
        return std::unexpected(std::format("{} is not a regular file", utf8FromPath(path)));
    }
    const auto reportedSize = std::filesystem::file_size(path, error);
    if (error) {
        return std::unexpected(std::format("cannot inspect {}", utf8FromPath(path)));
    }
    if (reportedSize > maxBytes) {
        return std::unexpected(
            std::format("{} exceeds the {} byte limit", utf8FromPath(path), maxBytes));
    }

#if defined(_WIN32)
    struct HandleGuard {
        HANDLE handle = INVALID_HANDLE_VALUE;
        HandleGuard() = default;
        explicit HandleGuard(HANDLE h) : handle(h) {}
        ~HandleGuard() {
            if (handle != INVALID_HANDLE_VALUE) {
                CloseHandle(handle);
            }
        }
        HandleGuard(const HandleGuard&) = delete;
        HandleGuard& operator=(const HandleGuard&) = delete;
    };

    const HandleGuard guard(CreateFileW(
        path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr));
    if (guard.handle == INVALID_HANDLE_VALUE) {
        return std::unexpected(std::format("cannot open {}", utf8FromPath(path)));
    }
    if (GetFileType(guard.handle) != FILE_TYPE_DISK) {
        return std::unexpected(std::format("{} is not a regular file", utf8FromPath(path)));
    }
    LARGE_INTEGER fileSize{};
    if (GetFileSizeEx(guard.handle, &fileSize) == 0 || fileSize.QuadPart < 0 ||
        static_cast<std::uint64_t>(fileSize.QuadPart) > maxBytes) {
        return std::unexpected(
            std::format("{} exceeds the {} byte limit", utf8FromPath(path), maxBytes));
    }

    Buffer buffer;
    buffer.resize(static_cast<std::size_t>(fileSize.QuadPart));
    std::size_t total = 0;
    while (total < buffer.size()) {
        const auto chunk =
            static_cast<DWORD>(std::min<std::size_t>(buffer.size() - total, std::size_t{1} << 20U));
        DWORD got = 0;
        if (ReadFile(guard.handle, buffer.data() + total, chunk, &got, nullptr) == 0) {
            return std::unexpected(std::format("cannot read {}", utf8FromPath(path)));
        }
        if (got == 0) {
            break;
        }
        total += got;
    }
    buffer.resize(total);
    if (total == maxBytes) {
        std::array<char, 1> extra{};
        DWORD extraGot = 0;
        if (ReadFile(guard.handle, extra.data(), 1, &extraGot, nullptr) != 0 && extraGot > 0) {
            return std::unexpected(
                std::format("{} exceeds the {} byte limit", utf8FromPath(path), maxBytes));
        }
    }
    return buffer;
#else
    struct FdGuard {
        int fd = -1;
        FdGuard() = default;
        explicit FdGuard(int opened) : fd(opened) {}
        ~FdGuard() {
            if (fd >= 0) {
                ::close(fd);
            }
        }
        FdGuard(const FdGuard&) = delete;
        FdGuard& operator=(const FdGuard&) = delete;
    };

    const FdGuard guard(::open(path.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC));
    if (guard.fd < 0) {
        return std::unexpected(std::format("cannot open {}", utf8FromPath(path)));
    }
    struct stat st{};
    if (::fstat(guard.fd, &st) != 0 || !S_ISREG(st.st_mode)) {
        return std::unexpected(std::format("{} is not a regular file", utf8FromPath(path)));
    }
    if (st.st_size < 0 || static_cast<std::uintmax_t>(st.st_size) > maxBytes) {
        return std::unexpected(
            std::format("{} exceeds the {} byte limit", utf8FromPath(path), maxBytes));
    }

    Buffer buffer;
    buffer.reserve(static_cast<std::size_t>(st.st_size));
    std::array<std::byte, 65536> chunk{};
    for (;;) {
        const ssize_t got = ::read(guard.fd, chunk.data(), chunk.size());
        if (got < 0) {
            if (errno == EINTR) {
                continue;
            }
            return std::unexpected(std::format("cannot read {}", utf8FromPath(path)));
        }
        if (got == 0) {
            break;
        }
        const auto count = static_cast<std::size_t>(got);
        if (count > maxBytes - buffer.size()) {
            return std::unexpected(
                std::format("{} exceeds the {} byte limit", utf8FromPath(path), maxBytes));
        }
        const std::size_t oldSize = buffer.size();
        buffer.resize(oldSize + count);
        std::memcpy(buffer.data() + oldSize, chunk.data(), count);
    }
    return buffer;
#endif
}

} // namespace

bool hasRootOrDrivePrefix(std::string_view path) noexcept {
    if (path.empty()) {
        return false;
    }
    if (path.front() == '/' || path.front() == '\\') {
        return true;
    }
    return path.size() >= 2 && isAsciiAlpha(path[0]) && path[1] == ':';
}

std::string normalizeLexicalSamplePath(std::string_view relativePath) {
    if (relativePath.empty() || hasNul(relativePath) || hasRootOrDrivePrefix(relativePath)) {
        return std::string(relativePath);
    }
    std::string slashNormalized(relativePath);
    std::ranges::replace(slashNormalized, '\\', '/');
    if (slashNormalized.back() == '/') {
        return slashNormalized;
    }
    const std::u8string generic =
        pathFromUtf8(slashNormalized).lexically_normal().generic_u8string();
    return {generic.begin(), generic.end()};
}

std::expected<SfzRoot, std::string> SfzRoot::open(const std::filesystem::path& folder) {
    if (folder.empty() || hasNul(folder)) {
        return std::unexpected(std::string("no bank folder"));
    }
    std::error_code error;
    const auto status = std::filesystem::status(folder, error);
    if (error || !std::filesystem::is_directory(status)) {
        return std::unexpected(std::format("{} is not a folder", utf8FromPath(folder)));
    }
    std::filesystem::path canonicalFolder = std::filesystem::canonical(folder, error);
    if (error) {
        return std::unexpected(std::format("cannot resolve {}", utf8FromPath(folder)));
    }
    canonicalFolder = normalizedRoot(std::move(canonicalFolder));

    if (!canonicalFolder.has_relative_path()) {
        // The bank folder itself is a filesystem root; do not allow `..` to climb.
        return SfzRoot(canonicalFolder, canonicalFolder, false);
    }

    const std::filesystem::path parent = normalizedRoot(canonicalFolder.parent_path());
    if (parent.empty() || parent == canonicalFolder ||
        !std::filesystem::is_directory(parent, error)) {
        return SfzRoot(canonicalFolder, canonicalFolder, false);
    }
    std::filesystem::path canonicalParent = std::filesystem::canonical(parent, error);
    if (error) {
        return SfzRoot(canonicalFolder, canonicalFolder, false);
    }
    canonicalParent = normalizedRoot(std::move(canonicalParent));
    return SfzRoot(std::move(canonicalFolder), std::move(canonicalParent), true);
}

std::expected<std::filesystem::path, std::string>
SfzRoot::resolve(std::string_view relativePath) const {
    if (relativePath.empty()) {
        return std::unexpected(std::string("empty SFZ path"));
    }
    if (hasNul(relativePath)) {
        return std::unexpected(std::string("NUL byte in SFZ path"));
    }
    if (hasRootOrDrivePrefix(relativePath)) {
        return std::unexpected(std::string("absolute or rooted SFZ path is not allowed"));
    }

    std::string normalized(relativePath);
    std::ranges::replace(normalized, '\\', '/');
    if (normalized.back() == '/') {
        return std::unexpected(std::string("SFZ path names a folder, not a file"));
    }

    int depth = 0;
    const int minDepth = hasParent_ ? -1 : 0;
    std::string_view lastSegment;
    std::size_t pos = 0;
    while (pos < normalized.size()) {
        const std::size_t slash = normalized.find('/', pos);
        const std::string_view segment =
            slash == std::string_view::npos ? std::string_view(normalized).substr(pos)
                                            : std::string_view(normalized).substr(pos, slash - pos);
        pos = slash == std::string_view::npos ? normalized.size() : slash + 1;
        if (segment.empty() || segment == ".") {
            continue;
        }
        if (segment == "..") {
            --depth;
            if (depth < minDepth) {
                return std::unexpected(
                    std::string("SFZ path escapes the bank folder or its parent"));
            }
        } else {
            ++depth;
        }
        lastSegment = segment;
    }
    if (lastSegment.empty() || lastSegment == "." || lastSegment == "..") {
        return std::unexpected(std::string("SFZ path does not name a file"));
    }

    const std::filesystem::path relPath = pathFromUtf8(normalized);
    if (relPath.empty() || relPath.is_absolute() || relPath.has_root_name() ||
        relPath.has_root_directory() || relPath.has_root_path()) {
        return std::unexpected(std::string("absolute or rooted SFZ path is not allowed"));
    }

    const std::filesystem::path candidate = folder_ / relPath;
    std::error_code error;
    // canonical() checks existence and resolves symlinks/junctions without opening
    // the target file (so FIFOs and devices do not block).
    std::filesystem::path resolved = std::filesystem::canonical(candidate, error);
    if (error) {
        return std::unexpected(std::format("cannot resolve {}", relativePath));
    }
    resolved = normalizedRoot(std::move(resolved));
    if (!isStrictSubpath(allowedRoot_, resolved)) {
        return std::unexpected(std::string("SFZ path escapes the bank folder or its parent"));
    }
    const auto status = std::filesystem::symlink_status(resolved, error);
    if (error || !std::filesystem::is_regular_file(status)) {
        return std::unexpected(std::format("{} is not a regular file", relativePath));
    }
    return resolved;
}

std::expected<std::string, std::string> readRegularTextFile(const std::filesystem::path& path,
                                                            std::size_t maxBytes) {
    return readRegularFile<std::string>(path, maxBytes);
}

std::expected<std::vector<std::byte>, std::string>
readRegularBinaryFile(const std::filesystem::path& path, std::size_t maxBytes) {
    return readRegularFile<std::vector<std::byte>>(path, maxBytes);
}

} // namespace ghostnote::audio::detail
