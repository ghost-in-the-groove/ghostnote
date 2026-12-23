// SPDX-License-Identifier: AGPL-3.0-or-later
#include "archive.hpp"

#include <ghostnote/files/file_name.hpp>
#include <ghostnote/io/write_file.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstring>
#include <ctime>
#include <format>
#include <limits>
#include <stdexcept>
#include <system_error>
#include <thread>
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
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#endif

namespace ghostnote::io::detail {

namespace {

using Clock = std::chrono::steady_clock;

// How long a writer that finds the temporary file held waits before it looks
// again.
constexpr std::chrono::milliseconds kLookAgain{10};

// How long, at most, a rename waits for a file it replaces that is held for a
// moment (below, on Windows): long enough for a scanner or an indexer to let
// go, short enough that a save which cannot work says so.
constexpr std::chrono::milliseconds kHeldDestinationWait{2000};

// `<path>.saving`, held by one writer from the moment it opens it until it has
// renamed it over the file it saves, or removed it (ADR-0291): two writers of
// one file, in one process or in two, never write it at the same time, and a
// writer renames or removes only the file it wrote. A file a crash left there
// is taken over and emptied.
class TemporaryFile {
public:
    // Opens the file, waiting until `until` while another writer holds it.
    TemporaryFile(std::filesystem::path name, Clock::time_point until);
    TemporaryFile(const TemporaryFile&) = delete;
    TemporaryFile& operator=(const TemporaryFile&) = delete;
    TemporaryFile(TemporaryFile&&) = delete;
    TemporaryFile& operator=(TemporaryFile&&) = delete;
    // Removes the file unless it was renamed, then lets it go.
    ~TemporaryFile();

    [[nodiscard]] bool isOpen() const noexcept;
    // Not open because another writer still held the file at `until`.
    [[nodiscard]] bool busy() const noexcept { return busy_; }

    // Writes `pieces`, one after the other, and returns once the system has
    // put them on the disk: renaming a file whose data still sits in a cache
    // can, after a power cut, leave the new name over an empty or partial file
    // on some file systems. False on any failure.
    [[nodiscard]] bool write(std::span<const std::string_view> pieces);

    // Renames the file over `path`, replacing it, and returns once the rename
    // itself would survive a power cut. On Windows a file being replaced that
    // somebody else holds open (a scanner, an indexer, a sync client, the
    // previous save's own handle still closing) refuses the rename for a
    // moment: it is tried again for up to `heldWait`, never for a file that
    // may not be replaced at all (read-only) or a folder that may not be
    // written.
    [[nodiscard]] std::error_code renameOver(const std::filesystem::path& path,
                                             std::chrono::milliseconds heldWait);

private:
    std::filesystem::path name_;
#if defined(_WIN32)
    HANDLE file_ = INVALID_HANDLE_VALUE;
#else
    int file_ = -1;
#endif
    bool busy_ = false;
    bool renamed_ = false;
};

#if defined(_WIN32)

TemporaryFile::TemporaryFile(std::filesystem::path name, Clock::time_point until)
    : name_(std::move(name)) {
    // Not shared: while this handle is open nobody else can open the file,
    // which is what makes another writer wait. DELETE lets the handle rename
    // or remove the file, so that it is never closed before then.
    for (;;) {
        file_ = CreateFileW(name_.c_str(), GENERIC_WRITE | DELETE, 0, nullptr, CREATE_ALWAYS,
                            FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file_ != INVALID_HANDLE_VALUE || GetLastError() != ERROR_SHARING_VIOLATION) {
            return;
        }
        if (Clock::now() >= until) {
            busy_ = true;
            return;
        }
        std::this_thread::sleep_for(kLookAgain);
    }
}

TemporaryFile::~TemporaryFile() {
    if (file_ == INVALID_HANDLE_VALUE) {
        return;
    }
    if (!renamed_) {
        FILE_DISPOSITION_INFO removal{TRUE};
        static_cast<void>(
            SetFileInformationByHandle(file_, FileDispositionInfo, &removal, sizeof removal));
    }
    CloseHandle(file_);
}

bool TemporaryFile::isOpen() const noexcept {
    return file_ != INVALID_HANDLE_VALUE;
}

bool TemporaryFile::write(std::span<const std::string_view> pieces) {
    bool ok = true;
    for (const std::string_view content : pieces) {
        for (std::size_t done = 0; ok && done < content.size();) {
            const auto chunk =
                static_cast<DWORD>(std::min<std::size_t>(content.size() - done, 1U << 30U));
            DWORD written = 0;
            ok = WriteFile(file_, content.data() + done, chunk, &written, nullptr) != 0 &&
                 written > 0;
            done += written;
        }
    }
    return ok && FlushFileBuffers(file_) != 0;
}

// Whether the rename over `target` that failed with `code` may work in a
// moment: the file is held by someone, not refused to us for good.
bool heldForAMoment(DWORD code, const std::filesystem::path& target) {
    if (code != ERROR_ACCESS_DENIED && code != ERROR_SHARING_VIOLATION &&
        code != ERROR_LOCK_VIOLATION) {
        return false;
    }
    const DWORD attributes = GetFileAttributesW(target.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES &&
           (attributes & (FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_DIRECTORY)) == 0;
}

std::error_code TemporaryFile::renameOver(const std::filesystem::path& path,
                                          std::chrono::milliseconds heldWait) {
    std::error_code error;
    const std::filesystem::path target = std::filesystem::absolute(path, error);
    if (error) {
        return error;
    }
    // Through the handle, still open: no other writer can take the file
    // between the write and the rename, as one could between closing it and
    // MoveFileExW().
    const std::wstring& name = target.native();
    const std::size_t nameBytes = name.size() * sizeof(wchar_t);
    std::vector<std::byte> buffer(
        std::max(sizeof(FILE_RENAME_INFO),
                 offsetof(FILE_RENAME_INFO, FileName) + nameBytes + sizeof(wchar_t)));
    auto* info = reinterpret_cast<FILE_RENAME_INFO*>(buffer.data());
    info->ReplaceIfExists = TRUE;
    info->FileNameLength = static_cast<DWORD>(nameBytes);
    std::memcpy(info->FileName, name.data(), nameBytes);
    const Clock::time_point until = Clock::now() + heldWait;
    while (SetFileInformationByHandle(file_, FileRenameInfo, info,
                                      static_cast<DWORD>(buffer.size())) == 0) {
        const DWORD code = GetLastError();
        if (!heldForAMoment(code, target) || Clock::now() >= until) {
            return {static_cast<int>(code), std::system_category()};
        }
        std::this_thread::sleep_for(kLookAgain);
    }
    renamed_ = true;
    // Returns once the rename is on the disk, as MOVEFILE_WRITE_THROUGH did.
    static_cast<void>(FlushFileBuffers(file_));
    return {};
}

#else

TemporaryFile::TemporaryFile(std::filesystem::path name, Clock::time_point until)
    : name_(std::move(name)) {
    for (;;) {
        // Not emptied yet: the file may still be another writer's.
        const int file = ::open(name_.c_str(), O_WRONLY | O_CREAT | O_CLOEXEC, 0666);
        if (file < 0) {
            return;
        }
        int locked = 0;
        do {
            locked = ::flock(file, LOCK_EX | LOCK_NB);
        } while (locked != 0 && errno == EINTR);
        // On a file system without locks (another error) the write goes on,
        // alone or not, as it did before ADR-0291.
        const bool held = locked != 0 && errno == EWOULDBLOCK;
        // The writer waited for may have renamed the file over the one it
        // saved, or removed it, after this one opened it: the name then leads
        // elsewhere, and the file locked is no longer the temporary one.
        struct stat byHandle{};
        struct stat byName{};
        if (!held && ::fstat(file, &byHandle) == 0 && ::stat(name_.c_str(), &byName) == 0 &&
            byHandle.st_dev == byName.st_dev && byHandle.st_ino == byName.st_ino) {
            if (::ftruncate(file, 0) == 0) {
                file_ = file;
            } else {
                ::close(file);
            }
            return;
        }
        ::close(file);
        if (Clock::now() >= until) {
            busy_ = true;
            return;
        }
        std::this_thread::sleep_for(kLookAgain);
    }
}

TemporaryFile::~TemporaryFile() {
    if (file_ < 0) {
        return;
    }
    if (!renamed_) {
        // The name still leads to this writer's file, whose lock it holds.
        static_cast<void>(::unlink(name_.c_str()));
    }
    ::close(file_); // lets the lock go, after the rename
}

bool TemporaryFile::isOpen() const noexcept {
    return file_ >= 0;
}

bool TemporaryFile::write(std::span<const std::string_view> pieces) {
    bool ok = true;
    for (const std::string_view content : pieces) {
        for (std::size_t done = 0; ok && done < content.size();) {
            const ssize_t written = ::write(file_, content.data() + done, content.size() - done);
            if (written < 0 && errno == EINTR) {
                continue;
            }
            ok = written > 0;
            if (ok) {
                done += static_cast<std::size_t>(written);
            }
        }
    }
#if defined(__APPLE__)
    // fsync() leaves the data in the drive's cache on macOS; F_FULLFSYNC
    // flushes it, where the file system supports it.
    return ok && (::fcntl(file_, F_FULLFSYNC) == 0 || ::fsync(file_) == 0);
#else
    return ok && ::fsync(file_) == 0;
#endif
}

std::error_code TemporaryFile::renameOver(const std::filesystem::path& path,
                                          std::chrono::milliseconds /*heldWait*/) {
    std::error_code error;
    std::filesystem::rename(name_, path, error);
    if (error) {
        return error;
    }
    renamed_ = true;
    // The rename itself survives a power cut once the folder is synced.
    const std::filesystem::path folder =
        path.has_parent_path() ? path.parent_path() : std::filesystem::path(".");
    if (const int dir = ::open(folder.c_str(), O_RDONLY | O_CLOEXEC); dir >= 0) {
        static_cast<void>(::fsync(dir)); // not every file system syncs folders
        ::close(dir);
    }
    return {};
}

#endif

std::filesystem::path temporarySavingPath(const std::filesystem::path& path) {
    std::filesystem::path temporary = path;
    temporary += ".saving";
    return temporary;
}

#if defined(_WIN32)

struct HandleGuard {
    HANDLE handle = INVALID_HANDLE_VALUE;
    explicit HandleGuard(HANDLE h) noexcept : handle(h) {}
    ~HandleGuard() {
        if (handle != INVALID_HANDLE_VALUE) {
            CloseHandle(handle);
        }
    }
    HandleGuard(const HandleGuard&) = delete;
    HandleGuard& operator=(const HandleGuard&) = delete;
};

[[nodiscard]] std::uint64_t fileTimeToUint64(const FILETIME& ft) noexcept {
    return (static_cast<std::uint64_t>(ft.dwHighDateTime) << 32U) |
           static_cast<std::uint64_t>(ft.dwLowDateTime);
}

// Removes a stray `<path>.saving` left behind by an interrupted write when it
// is a regular file strictly older than `path` and no active writer holds it.
void removeStaleTemporary(const std::filesystem::path& path, HANDLE openFile) {
    const std::filesystem::path temporary = temporarySavingPath(path);
    const DWORD attrs = GetFileAttributesW(temporary.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES ||
        (attrs & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) != 0) {
        return;
    }

    FILETIME fileWriteTime{};
    if (GetFileTime(openFile, nullptr, nullptr, &fileWriteTime) == 0) {
        return;
    }

    // Open exclusively with DELETE (as TemporaryFile does): an active writer
    // holds the file without sharing, so CreateFileW fails immediately with
    // ERROR_SHARING_VIOLATION and its temporary file stays untouched.
    const HandleGuard tempGuard(
        CreateFileW(temporary.c_str(), FILE_READ_ATTRIBUTES | DELETE, 0, nullptr, OPEN_EXISTING,
                    FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    if (tempGuard.handle == INVALID_HANDLE_VALUE) {
        return;
    }

    BY_HANDLE_FILE_INFORMATION tempInfo{};
    if (GetFileInformationByHandle(tempGuard.handle, &tempInfo) == 0 ||
        (tempInfo.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) !=
            0) {
        return;
    }
    if (fileTimeToUint64(tempInfo.ftLastWriteTime) >= fileTimeToUint64(fileWriteTime)) {
        return;
    }

    FILE_DISPOSITION_INFO removal{TRUE};
    static_cast<void>(SetFileInformationByHandle(tempGuard.handle, FileDispositionInfo, &removal,
                                                 sizeof removal));
}

#else

struct FdGuard {
    int fd = -1;
    explicit FdGuard(int opened) noexcept : fd(opened) {}
    ~FdGuard() {
        if (fd >= 0) {
            ::close(fd);
        }
    }
    FdGuard(const FdGuard&) = delete;
    FdGuard& operator=(const FdGuard&) = delete;
};

// Removes a stray `<path>.saving` left behind by an interrupted write when it
// is a regular file strictly older than `path` and no active writer holds it.
void removeStaleTemporary(const std::filesystem::path& path) {
    const std::filesystem::path temporary = temporarySavingPath(path);
    struct stat initialStat{};
    if (::lstat(temporary.c_str(), &initialStat) != 0 || !S_ISREG(initialStat.st_mode)) {
        return;
    }

    std::error_code ec;
    const auto initialTempTime = std::filesystem::last_write_time(temporary, ec);
    if (ec) {
        return;
    }
    const auto fileTime = std::filesystem::last_write_time(path, ec);
    if (ec || !(initialTempTime < fileTime)) {
        return;
    }

    // Open without creating or truncating, and without following symlinks.
    const FdGuard tempGuard(
        ::open(temporary.c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC));
    if (tempGuard.fd < 0) {
        return;
    }
    int locked = 0;
    do {
        locked = ::flock(tempGuard.fd, LOCK_EX | LOCK_NB);
    } while (locked != 0 && errno == EINTR);
    if (locked != 0) {
        // Another writer holds the lock (EWOULDBLOCK) or locking is unsupported.
        return;
    }

    // Confirm the name still leads to the regular file we locked and its write
    // time is still strictly older before unlinking.
    struct stat byHandle{};
    struct stat byName{};
    if (::fstat(tempGuard.fd, &byHandle) != 0 || ::lstat(temporary.c_str(), &byName) != 0 ||
        !S_ISREG(byName.st_mode) || byHandle.st_dev != byName.st_dev ||
        byHandle.st_ino != byName.st_ino) {
        return;
    }
    const auto lockedTempTime = std::filesystem::last_write_time(temporary, ec);
    if (ec || !(lockedTempTime < fileTime)) {
        return;
    }

    static_cast<void>(::unlink(temporary.c_str()));
}

#endif

[[noreturn]] void throwArchiveLimit(const std::string& name, std::size_t limit,
                                    std::size_t archiveLimit, std::size_t totalInflated,
                                    std::size_t archiveRemaining, bool exactSize,
                                    std::size_t bytes) {
    if (limit <= archiveRemaining) {
        const std::string countText =
            exactSize ? std::format("{}", bytes) : std::format(">{}", bytes);
        throw FormatError{
            std::format("archive entry \"{}\" ({} bytes) exceeds limit of {} bytes per entry", name,
                        countText, limit)};
    }
    const std::size_t total = saturatingAdd(totalInflated, bytes);
    const std::string countText = exactSize ? std::format("{}", total) : std::format(">{}", total);
    throw FormatError{std::format(
        "archive inflated size ({} bytes) exceeds limit of {} bytes across archive entries",
        countText, archiveLimit)};
}

} // namespace

bool looksLikeZip(std::span<const std::uint8_t> bytes) noexcept {
    return bytes.size() >= 4 && bytes[0] == 'P' && bytes[1] == 'K' && bytes[2] == 3 &&
           bytes[3] == 4;
}

ZipReader::ZipReader(std::span<const std::uint8_t> bytes, std::size_t archiveLimit)
    : bytes_(bytes), archiveLimit_(archiveLimit) {
    ok_ = mz_zip_reader_init_mem(&zip_, bytes.data(), bytes.size(), 0) != 0;
}

ZipReader::~ZipReader() {
    if (ok_) {
        mz_zip_reader_end(&zip_);
    }
}

std::optional<std::string> ZipReader::entry(const std::string& name, std::size_t limit,
                                            std::size_t padding) {
    const int index = mz_zip_reader_locate_file(&zip_, name.c_str(), nullptr, 0);
    if (index < 0) {
        return std::nullopt;
    }
    const auto file = static_cast<mz_uint>(index);
    mz_zip_archive_file_stat stat{};
    if (mz_zip_reader_file_stat(&zip_, file, &stat) == 0 || !stat.m_is_supported ||
        stat.m_is_encrypted) {
        throw FormatError{std::format("{} is damaged", name)};
    }

    constexpr std::size_t kLocalHeaderSize = 30;
    if (stat.m_local_header_ofs > bytes_.size() ||
        bytes_.size() - static_cast<std::size_t>(stat.m_local_header_ofs) < kLocalHeaderSize) {
        throw FormatError{std::format("{} is damaged", name)};
    }
    const auto localOfs = static_cast<std::size_t>(stat.m_local_header_ofs);
    const auto readLe16 = [&](std::size_t at) -> std::size_t {
        return static_cast<std::size_t>(bytes_[at]) |
               (static_cast<std::size_t>(bytes_[at + 1]) << 8U);
    };
    const std::uint32_t sig = static_cast<std::uint32_t>(bytes_[localOfs]) |
                              (static_cast<std::uint32_t>(bytes_[localOfs + 1]) << 8U) |
                              (static_cast<std::uint32_t>(bytes_[localOfs + 2]) << 16U) |
                              (static_cast<std::uint32_t>(bytes_[localOfs + 3]) << 24U);
    if (sig != 0x04034B50U) {
        throw FormatError{std::format("{} is damaged", name)};
    }
    const std::size_t headerTail = readLe16(localOfs + 26) + readLe16(localOfs + 28);
    const std::size_t dataOfs = localOfs + kLocalHeaderSize;
    if (headerTail > bytes_.size() - dataOfs ||
        stat.m_comp_size > bytes_.size() - (dataOfs + headerTail)) {
        throw FormatError{std::format("{} is damaged", name)};
    }
    const std::span<const std::uint8_t> src =
        bytes_.subspan(dataOfs + headerTail, static_cast<std::size_t>(stat.m_comp_size));

    if (stat.m_is_directory || src.empty()) {
        if (!stat.m_is_directory && (stat.m_method != 0 || stat.m_crc32 != MZ_CRC32_INIT)) {
            throw FormatError{std::format("{} is damaged", name)};
        }
        return std::string(padding, '\0');
    }

    const std::size_t archiveRemaining = archiveLimit_ - totalInflated_;
    const std::size_t maxOut =
        std::min({limit, archiveRemaining, std::numeric_limits<std::size_t>::max() - padding});

    if (stat.m_method == 0) {
        if (src.size() > maxOut) {
            throwArchiveLimit(name, limit, archiveLimit_, totalInflated_, archiveRemaining, true,
                              src.size());
        }
        std::string content(src.size() + padding, '\0');
        std::memcpy(content.data(), src.data(), src.size());
#ifndef MINIZ_DISABLE_ZIP_READER_CRC32_CHECKS
        if (mz_crc32(MZ_CRC32_INIT, src.data(), src.size()) != stat.m_crc32) {
            throw FormatError{std::format("{} is damaged", name)};
        }
#endif
        totalInflated_ += src.size();
        return content;
    }

    if (stat.m_method != MZ_DEFLATED) {
        throw FormatError{std::format("{} is damaged", name)};
    }

    // Cap the initial buffer by a safe multiple of compressed bytes so forged
    // headers cannot force giant allocations, while honest entries avoid copies.
    constexpr std::size_t kMaxInitialReserve = std::size_t{2} << 20U;
    constexpr std::size_t kMinGrow = std::size_t{64} << 10U;
    const std::size_t compBound =
        src.size() > kMaxInitialReserve / 128U ? kMaxInitialReserve : src.size() * 128U;
    const std::size_t safeCeiling = std::min<std::size_t>(
        std::max<std::size_t>(compBound, std::size_t{4096}), kMaxInitialReserve);
    const std::size_t declaredHint =
        static_cast<std::size_t>(std::min<mz_uint64>(stat.m_uncomp_size, maxOut));
    std::size_t initialCap = std::min(declaredHint, safeCeiling);
    if (initialCap == 0 && maxOut > 0) {
        initialCap = std::min<std::size_t>(maxOut, std::size_t{4096});
    }

    std::string content(initialCap + padding, '\0');
    tinfl_decompressor inflator;
    tinfl_init(&inflator);
    std::size_t inOfs = 0;
    std::size_t outOfs = 0;
    for (;;) {
        std::size_t inSize = src.size() - inOfs;
        std::size_t outSize = (content.size() - padding) - outOfs;
        const tinfl_status status = tinfl_decompress(
            &inflator, src.data() + inOfs, &inSize, reinterpret_cast<mz_uint8*>(content.data()),
            reinterpret_cast<mz_uint8*>(content.data() + outOfs), &outSize,
            TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF);
        inOfs += inSize;
        outOfs += outSize;
        if (status < 0 || status == TINFL_STATUS_NEEDS_MORE_INPUT) {
            throw FormatError{std::format("{} is damaged", name)};
        }
        if (status == TINFL_STATUS_DONE) {
            break;
        }
        const std::size_t currentCap = content.size() - padding;
        if (currentCap >= maxOut) {
            throwArchiveLimit(name, limit, archiveLimit_, totalInflated_, archiveRemaining, false,
                              outOfs);
        }
        const std::size_t nextCap =
            std::min(std::max<std::size_t>(kMinGrow, currentCap * 2U), maxOut);
        content.resize(nextCap + padding);
    }

#ifndef MINIZ_DISABLE_ZIP_READER_CRC32_CHECKS
    if (mz_crc32(MZ_CRC32_INIT, reinterpret_cast<const mz_uint8*>(content.data()), outOfs) !=
        stat.m_crc32) {
        throw FormatError{std::format("{} is damaged", name)};
    }
#endif
    totalInflated_ += outOfs;
    if (outOfs != content.size() - padding) {
        content.resize(outOfs);
        content.append(padding, '\0');
    }
    return content;
}

std::vector<std::string> ZipReader::names() {
    std::vector<std::string> result;
    const mz_uint count = mz_zip_reader_get_num_files(&zip_);
    result.reserve(count);
    for (mz_uint i = 0; i < count; ++i) {
        mz_zip_archive_file_stat stat{};
        if (mz_zip_reader_file_stat(&zip_, i, &stat) != 0) {
            result.emplace_back(stat.m_filename);
        }
    }
    return result;
}

namespace {

// miniz writes the archive through this, at any offset: it goes back to fill
// in an entry's header once the entry's sizes are known.
// Nothing is thrown through miniz: a failure to grow writes nothing, and
// miniz fails the entry.
template <class Bytes>
std::size_t writeAt(void* opaque, mz_uint64 offset, const void* data, std::size_t size) noexcept {
    Bytes& bytes = *static_cast<Bytes*>(opaque);
    const auto at = static_cast<std::size_t>(offset);
    try {
        if (bytes.size() < at + size) {
            bytes.resize(at + size);
        }
    } catch (...) {
        return 0;
    }
    std::memcpy(bytes.data() + at, data, size);
    return size;
}

// An entry's pieces read as one text, from any offset (miniz reads them in
// order, so the piece a read starts in is kept from one read to the next).
class PieceReader {
public:
    explicit PieceReader(std::span<const std::string_view> pieces) : pieces_(pieces) {}

    static std::size_t read(void* opaque, mz_uint64 offset, void* out, std::size_t size) {
        return static_cast<PieceReader*>(opaque)->readAt(static_cast<std::size_t>(offset),
                                                         static_cast<char*>(out), size);
    }

private:
    std::size_t readAt(std::size_t offset, char* out, std::size_t size) {
        if (offset < start_) {
            piece_ = 0;
            start_ = 0;
        }
        std::size_t done = 0;
        while (done < size && piece_ < pieces_.size()) {
            const std::string_view piece = pieces_[piece_];
            const std::size_t at = offset + done - start_;
            if (at >= piece.size()) {
                start_ += piece.size();
                ++piece_;
                continue;
            }
            const std::size_t count = std::min(size - done, piece.size() - at);
            std::memcpy(out + done, piece.data() + at, count);
            done += count;
        }
        return done;
    }

    std::span<const std::string_view> pieces_;
    std::size_t piece_ = 0; // the piece that starts at start_
    std::size_t start_ = 0;
};

MZ_TIME_T fixedEntryTime() {
    std::tm local{};
    local.tm_year = 80;
    local.tm_mon = 0;
    local.tm_mday = 1;
    local.tm_isdst = -1;
    return std::mktime(&local);
}

} // namespace

template <class Bytes>
Bytes writeZip(std::span<const ZipEntry> entries) {
    std::size_t total = 0;
    for (const ZipEntry& entry : entries) {
        total += entry.content.size();
        for (const std::string_view piece : entry.pieces) {
            total += piece.size();
        }
    }
    // Deflate packs a score or a song far below a quarter of its text (the
    // huge song's 165 MB of MusicXML into 3.8 MB): the buffer starts at a
    // 32nd and grows if it must.
    Bytes bytes;
    bytes.reserve(total / 32 + 4096);
    mz_zip_archive zip{};
    zip.m_pWrite = &writeAt<Bytes>;
    zip.m_pIO_opaque = &bytes;
    if (mz_zip_writer_init(&zip, 0) == 0) {
        throw std::runtime_error("cannot create the zip archive");
    }
    // Every entry is read through the same callback, with its sizes in its
    // header (no data descriptor after it), and dated 1980-01-01 00:00:00, the
    // earliest date a zip holds: a clock date would make two saves of one song
    // differ (ADR-0447). miniz turns the time into local time, so the time
    // comes from mktime() with the same fields: the zone cannot move it.
    const MZ_TIME_T now = fixedEntryTime();
    bool written = true;
    for (const ZipEntry& entry : entries) {
        const std::string name(entry.name);
        const std::span<const std::string_view> pieces =
            entry.pieces.empty() ? std::span(&entry.content, 1) : entry.pieces;
        std::size_t size = 0;
        for (const std::string_view piece : pieces) {
            size += piece.size();
        }
        PieceReader reader(pieces);
        const auto flags = static_cast<mz_uint>(entry.level) | MZ_ZIP_FLAG_WRITE_HEADER_SET_SIZE;
        written = written && mz_zip_writer_add_read_buf_callback(
                                 &zip, name.c_str(), &PieceReader::read, &reader, size, &now,
                                 nullptr, 0, flags, nullptr, 0, nullptr, 0) != 0;
    }
    written = written && mz_zip_writer_finalize_archive(&zip) != 0;
    mz_zip_writer_end(&zip);
    if (!written) {
        throw std::runtime_error("cannot write the zip archive");
    }
    return bytes;
}

template std::vector<std::uint8_t> writeZip(std::span<const ZipEntry> entries);
template std::string writeZip(std::span<const ZipEntry> entries);

void writeFileAtomically(const std::filesystem::path& path, std::string_view content) {
    writeFileAtomically(path, std::span(&content, 1));
}

void writeFileAtomically(const std::filesystem::path& path,
                         std::span<const std::string_view> pieces, std::chrono::milliseconds wait) {
    // On any failure the file removes its temporary copy as it goes.
    TemporaryFile file(temporarySavingPath(path), Clock::now() + wait);
    if (file.busy()) {
        throw std::runtime_error(std::format(
            "cannot write {}: another save of the same file has not finished", files::utf8(path)));
    }
    if (!file.isOpen() || !file.write(pieces)) {
        throw std::runtime_error(std::format("cannot write {}", files::utf8(path)));
    }
    if (const std::error_code error = file.renameOver(path, std::min(wait, kHeldDestinationWait))) {
        throw std::runtime_error(
            std::format("cannot replace {}: {}", files::utf8(path), error.message()));
    }
}

std::expected<std::vector<std::uint8_t>, FormatError> readFile(const std::filesystem::path& path,
                                                               std::size_t maxBytes) {
    if (path.empty() || path.native().find(static_cast<std::filesystem::path::value_type>(0)) !=
                            std::filesystem::path::string_type::npos) {
        return std::unexpected(FormatError{"cannot open the file", FormatProblem::Unreadable});
    }

#if defined(_WIN32)
    std::error_code error;
    const auto status = std::filesystem::status(path, error);
    if (error) {
        return std::unexpected(FormatError{"cannot open the file", FormatProblem::Unreadable});
    }
    if (!std::filesystem::is_regular_file(status)) {
        return std::unexpected(
            FormatError{"cannot read non-regular file", FormatProblem::Unreadable});
    }

    const HandleGuard guard(CreateFileW(
        path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr));
    if (guard.handle == INVALID_HANDLE_VALUE) {
        return std::unexpected(FormatError{"cannot open the file", FormatProblem::Unreadable});
    }
    if (GetFileType(guard.handle) != FILE_TYPE_DISK) {
        return std::unexpected(
            FormatError{"cannot read non-regular file", FormatProblem::Unreadable});
    }
    LARGE_INTEGER fileSize{};
    if (GetFileSizeEx(guard.handle, &fileSize) == 0 || fileSize.QuadPart < 0) {
        return std::unexpected(FormatError{"cannot read the file", FormatProblem::Unreadable});
    }
    if (static_cast<std::uint64_t>(fileSize.QuadPart) > maxBytes) {
        return std::unexpected(
            FormatError{std::format("file size ({} bytes) exceeds limit of {} bytes",
                                    static_cast<std::uint64_t>(fileSize.QuadPart), maxBytes)});
    }

    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(fileSize.QuadPart));
    std::size_t total = 0;
    while (total < bytes.size()) {
        const auto chunk =
            static_cast<DWORD>(std::min<std::size_t>(bytes.size() - total, std::size_t{1} << 20U));
        DWORD got = 0;
        if (ReadFile(guard.handle, bytes.data() + total, chunk, &got, nullptr) == 0) {
            return std::unexpected(FormatError{"cannot read the file", FormatProblem::Unreadable});
        }
        if (got == 0) {
            break;
        }
        total += got;
    }
    bytes.resize(total);
    if (total == maxBytes) {
        std::array<std::uint8_t, 1> extra{};
        DWORD extraGot = 0;
        if (ReadFile(guard.handle, extra.data(), 1, &extraGot, nullptr) != 0 && extraGot > 0) {
            return std::unexpected(FormatError{std::format(
                "file size (>{} bytes) exceeds limit of {} bytes", maxBytes, maxBytes)});
        }
    }
    removeStaleTemporary(path, guard.handle);
    return bytes;
#else
    const FdGuard guard(::open(path.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC));
    if (guard.fd < 0) {
        return std::unexpected(
            FormatError{errno == EISDIR ? "cannot read non-regular file" : "cannot open the file",
                        FormatProblem::Unreadable});
    }
    struct stat st{};
    if (::fstat(guard.fd, &st) != 0) {
        return std::unexpected(FormatError{"cannot read the file", FormatProblem::Unreadable});
    }
    if (!S_ISREG(st.st_mode)) {
        return std::unexpected(
            FormatError{"cannot read non-regular file", FormatProblem::Unreadable});
    }
    if (st.st_size < 0) {
        return std::unexpected(FormatError{"cannot read the file", FormatProblem::Unreadable});
    }
    if (static_cast<std::uintmax_t>(st.st_size) > maxBytes) {
        return std::unexpected(
            FormatError{std::format("file size ({} bytes) exceeds limit of {} bytes",
                                    static_cast<std::uintmax_t>(st.st_size), maxBytes)});
    }

    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(st.st_size));
    std::size_t total = 0;
    while (total < bytes.size()) {
        const ssize_t got = ::read(guard.fd, bytes.data() + total, bytes.size() - total);
        if (got < 0) {
            if (errno == EINTR) {
                continue;
            }
            return std::unexpected(FormatError{"cannot read the file", FormatProblem::Unreadable});
        }
        if (got == 0) {
            break;
        }
        total += static_cast<std::size_t>(got);
    }
    bytes.resize(total);
    if (total == maxBytes) {
        std::uint8_t extra = 0;
        for (;;) {
            const ssize_t got = ::read(guard.fd, &extra, 1);
            if (got < 0 && errno == EINTR) {
                continue;
            }
            if (got > 0) {
                return std::unexpected(FormatError{std::format(
                    "file size (>{} bytes) exceeds limit of {} bytes", maxBytes, maxBytes)});
            }
            break;
        }
    }
    removeStaleTemporary(path);
    return bytes;
#endif
}

} // namespace ghostnote::io::detail

namespace ghostnote::io {

void writeFile(const std::filesystem::path& path, std::string_view content) {
    detail::writeFileAtomically(path, content);
}

} // namespace ghostnote::io
