// SPDX-License-Identifier: AGPL-3.0-or-later
// Path resolution and regular-file guards for SFZ instruments (ADR-0066):
// keeps includes and samples inside the instrument's folder or its immediate
// parent, refuses absolute/rooted/UNC/drive paths and NUL bytes, resolves
// symlinks, and opens only regular files within per-file size limits.
#pragma once

#include <cstddef>
#include <expected>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace ghostnote::audio::detail {

/// Per-file byte limit for an `.sfz` instrument or `#include`d text file.
inline constexpr std::size_t kMaxSfzTextBytes = std::size_t{16} << 20U; // 16 MiB

/// Per-file byte limit for an SFZ audio sample file (`.wav` or `.flac`).
inline constexpr std::size_t kMaxSfzSampleBytes = std::size_t{128} << 20U; // 128 MiB

/// True when `path` starts with a directory separator (`/` or `\`) or a
/// Windows drive prefix (`C:` / `c:`).
[[nodiscard]] bool hasRootOrDrivePrefix(std::string_view path) noexcept;

/// Normalizes separators and `.` / `..` segments with `lexically_normal()` for
/// relative SFZ sample paths so equivalent spellings deduplicate; rooted,
/// drive-prefixed, NUL-containing, empty, or trailing-slash paths are kept
/// verbatim for `SfzRoot::resolve()` to refuse and report.
[[nodiscard]] std::string normalizeLexicalSamplePath(std::string_view relativePath);

/// Resolved anchor for one SFZ instrument's folder, constructed once per load
/// to avoid repeating directory canonicalization across every region/include.
class SfzRoot {
public:
    /// Canonicalizes `folder` once and records its immediate parent when
    /// `folder` is not itself a filesystem root.
    [[nodiscard]] static std::expected<SfzRoot, std::string>
    open(const std::filesystem::path& folder);

    /// Resolves a relative SFZ `#include` or `sample=` path inside `folder_` or
    /// its immediate parent (when not at a filesystem root). Refuses empty paths,
    /// NUL bytes, absolute/rooted/UNC/drive-prefixed paths, escapes above the
    /// parent (or above a root bank folder), symlinks escaping the allowed root,
    /// and non-regular files (directories, FIFOs, sockets, devices).
    [[nodiscard]] std::expected<std::filesystem::path, std::string>
    resolve(std::string_view relativePath) const;

    [[nodiscard]] const std::filesystem::path& folder() const noexcept { return folder_; }
    [[nodiscard]] bool hasParent() const noexcept { return hasParent_; }

private:
    SfzRoot(std::filesystem::path folder, std::filesystem::path allowedRoot, bool hasParent)
        : folder_(std::move(folder)), allowedRoot_(std::move(allowedRoot)), hasParent_(hasParent) {}

    std::filesystem::path folder_;
    std::filesystem::path allowedRoot_;
    bool hasParent_ = false;
};

/// Reads a regular file as UTF-8/raw text up to `maxBytes`, refusing
/// non-regular files (directories, FIFOs, sockets, devices) before opening so
/// FIFOs never block, and enforcing `maxBytes` during reading.
[[nodiscard]] std::expected<std::string, std::string>
readRegularTextFile(const std::filesystem::path& path, std::size_t maxBytes);

/// Reads a regular file as bytes up to `maxBytes` with the same guards as
/// `readRegularTextFile`.
[[nodiscard]] std::expected<std::vector<std::byte>, std::string>
readRegularBinaryFile(const std::filesystem::path& path, std::size_t maxBytes);

} // namespace ghostnote::audio::detail
