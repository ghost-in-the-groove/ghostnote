// SPDX-License-Identifier: AGPL-3.0-or-later
// Internal helpers shared by the readers and writers: zip archives and files.
#pragma once

#include <ghostnote/io/result.hpp>

#include "import_budget.hpp"
#include <miniz.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ghostnote::io::detail {

/// Largest entry read from an archive by default.
inline constexpr std::size_t kMaxEntryBytes = kDefaultImportBudget.maxEntryBytes;

/// True when `bytes` start with a zip local file header ("PK\3\4").
[[nodiscard]] bool looksLikeZip(std::span<const std::uint8_t> bytes) noexcept;

/// A zip archive read from memory; the bytes must outlive the reader.
class ZipReader {
public:
    explicit ZipReader(std::span<const std::uint8_t> bytes,
                       std::size_t archiveLimit = kDefaultImportBudget.maxArchiveBytes);
    ZipReader(const ZipReader&) = delete;
    ZipReader& operator=(const ZipReader&) = delete;
    ZipReader(ZipReader&&) = delete;
    ZipReader& operator=(ZipReader&&) = delete;
    ~ZipReader();

    [[nodiscard]] bool ok() const noexcept { return ok_; }

    /// The entry's content, followed by `padding` zero bytes that the string's
    /// size includes; nullopt when it is missing. Throws FormatError when it is
    /// damaged or when actual inflated bytes exceed `limit` or the archive budget.
    [[nodiscard]] std::optional<std::string>
    entry(const std::string& name, std::size_t limit = kMaxEntryBytes, std::size_t padding = 0);

    /// Names of the entries, in archive order.
    [[nodiscard]] std::vector<std::string> names();

private:
    std::span<const std::uint8_t> bytes_{};
    mz_zip_archive zip_{};
    std::size_t archiveLimit_ = kDefaultImportBudget.maxArchiveBytes;
    std::size_t totalInflated_ = 0;
    bool ok_ = false;
};

/// One file of an archive being written.
struct ZipEntry {
    std::string_view name{};
    std::string_view content{};
    /// The file's text in pieces, one after the other, in place of `content`:
    /// a file written in parts is packed without joining them first.
    std::span<const std::string_view> pieces{};
    /// Deflate level: 0 stores the entry, 1 is the fastest, 6 the default.
    int level = 6;
};

/// A zip archive holding `entries`, in that order, as `Bytes`
/// (std::vector<std::uint8_t> or std::string): written straight into the
/// result, with no copy of the archive. Throws std::runtime_error.
template <class Bytes = std::vector<std::uint8_t>>
[[nodiscard]] Bytes writeZip(std::span<const ZipEntry> entries);

extern template std::vector<std::uint8_t> writeZip(std::span<const ZipEntry> entries);
extern template std::string writeZip(std::span<const ZipEntry> entries);

/// How long a write waits for another writer of the same file to finish.
inline constexpr std::chrono::milliseconds kOtherWriterWait = std::chrono::seconds(30);

/// Writes `content` to `<path>.saving`, waits until the system has put it on
/// the disk, then renames it over `path` (and makes the rename survive a power
/// cut): a failure, or a power cut, never leaves a half-written file under
/// that name. One writer at a time holds the temporary file, from opening it
/// to renaming it (ADR-0291): another write of the same path, in this process
/// or another, waits its turn, up to kOtherWriterWait. Throws
/// std::runtime_error with the path.
void writeFileAtomically(const std::filesystem::path& path, std::string_view content);

/// The same, with the file's text in pieces, written one after the other: a
/// text made of parts goes to the disk without being joined in memory first.
/// `wait` is how long to wait for another writer of the same path.
void writeFileAtomically(const std::filesystem::path& path,
                         std::span<const std::string_view> pieces,
                         std::chrono::milliseconds wait = kOtherWriterWait);

/// The whole regular file, bounded by `maxBytes`. Errors: "cannot open the file",
/// "cannot read non-regular file", "file size (... bytes) exceeds limit of ... bytes",
/// "cannot read the file". Removes any stale `<path>.saving` sidecar that is a
/// regular file strictly older than `path` and not held by an active writer.
[[nodiscard]] std::expected<std::vector<std::uint8_t>, FormatError>
readFile(const std::filesystem::path& path,
         std::size_t maxBytes = kDefaultImportBudget.maxFileBytes);

} // namespace ghostnote::io::detail
