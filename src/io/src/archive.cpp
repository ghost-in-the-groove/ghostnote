// SPDX-License-Identifier: AGPL-3.0-or-later
#include "archive.hpp"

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
    // itself would survive a power cut.
    [[nodiscard]] std::error_code renameOver(const std::filesystem::path& path);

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

std::error_code TemporaryFile::renameOver(const std::filesystem::path& path) {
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
    if (SetFileInformationByHandle(file_, FileRenameInfo, info,
                                   static_cast<DWORD>(buffer.size())) == 0) {
        return {static_cast<int>(GetLastError()), std::system_category()};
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

std::error_code TemporaryFile::renameOver(const std::filesystem::path& path) {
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

} // namespace

bool looksLikeZip(std::span<const std::uint8_t> bytes) noexcept {
    return bytes.size() >= 4 && bytes[0] == 'P' && bytes[1] == 'K' && bytes[2] == 3 &&
           bytes[3] == 4;
}

ZipReader::ZipReader(std::span<const std::uint8_t> bytes, std::size_t archiveLimit)
    : archiveLimit_(archiveLimit) {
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
    if (mz_zip_reader_file_stat(&zip_, file, &stat) == 0) {
        throw FormatError{std::format("{} is damaged", name)};
    }

    struct IterGuard {
        mz_zip_reader_extract_iter_state* state = nullptr;
        ~IterGuard() {
            if (state != nullptr) {
                mz_zip_reader_extract_iter_free(state);
            }
        }
        IterGuard(const IterGuard&) = delete;
        IterGuard& operator=(const IterGuard&) = delete;
        explicit IterGuard(mz_zip_reader_extract_iter_state* opened) : state(opened) {}
        bool finish() {
            auto* opened = std::exchange(state, nullptr);
            return opened != nullptr && mz_zip_reader_extract_iter_free(opened) != 0;
        }
    };

    IterGuard iter(mz_zip_reader_extract_iter_new(&zip_, file, 0));
    if (iter.state == nullptr) {
        throw FormatError{std::format("{} is damaged", name)};
    }

    // Never allocate a buffer from the untrusted declared uncompressed size:
    // cap the initial reserve and grow as decompressed bytes actually arrive.
    constexpr std::size_t kChunkBytes = std::size_t{64} << 10U;
    constexpr std::size_t kMaxInitialReserve = std::size_t{64} << 10U;
    std::string content;
    const mz_uint64 hinted = std::min<mz_uint64>(stat.m_uncomp_size, limit);
    const std::size_t initialReserve =
        std::min<std::size_t>(static_cast<std::size_t>(hinted), kMaxInitialReserve);
    if (padding <= std::numeric_limits<std::size_t>::max() - initialReserve) {
        content.reserve(initialReserve + padding);
    }

    std::vector<char> chunk(kChunkBytes);
    for (;;) {
        const std::size_t got =
            mz_zip_reader_extract_iter_read(iter.state, chunk.data(), chunk.size());
        if (got == 0) {
            break;
        }
        if (got > limit - content.size()) {
            throw FormatError{std::format("archive entry \"{}\" ({} bytes) exceeds limit of {} "
                                          "bytes per entry",
                                          name, saturatingAdd(content.size(), got), limit)};
        }
        if (got > archiveLimit_ - totalInflated_) {
            throw FormatError{std::format(
                "archive inflated size ({} bytes) exceeds limit of {} bytes across archive entries",
                saturatingAdd(totalInflated_, got), archiveLimit_)};
        }
        totalInflated_ += got;
        content.append(chunk.data(), got);
    }

    const bool isStored = iter.state->file_stat.m_method == 0;
    const bool streamDone =
        isStored ? (iter.state->comp_remaining == 0 && iter.state->status == TINFL_STATUS_DONE)
                 : (iter.state->status == TINFL_STATUS_DONE && iter.state->out_blk_remain == 0);
#ifdef MINIZ_DISABLE_ZIP_READER_CRC32_CHECKS
    const bool crcMatch = true;
#else
    const bool crcMatch = iter.state->file_crc32 == iter.state->file_stat.m_crc32;
#endif
    if (!iter.finish()) {
        // If only the header's declared uncompressed size was inflated beyond
        // the actual CRC-verified payload, accept the actual decompressed bytes.
        if (!streamDone || !crcMatch ||
            mz_zip_get_last_error(&zip_) != MZ_ZIP_UNEXPECTED_DECOMPRESSED_SIZE) {
            throw FormatError{std::format("{} is damaged", name)};
        }
        mz_zip_clear_last_error(&zip_);
    }

    content.append(padding, '\0');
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
    // Every entry is read through the same callback, dated now as
    // mz_zip_writer_add_mem() dates its entries, with its sizes in its header
    // (no data descriptor after it).
    const MZ_TIME_T now = std::time(nullptr);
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
    std::filesystem::path temporary = path;
    temporary += ".saving";
    // On any failure the file removes its temporary copy as it goes.
    TemporaryFile file(std::move(temporary), Clock::now() + wait);
    if (file.busy()) {
        throw std::runtime_error(std::format(
            "cannot write {}: another save of the same file has not finished", displayPath(path)));
    }
    if (!file.isOpen() || !file.write(pieces)) {
        throw std::runtime_error(std::format("cannot write {}", displayPath(path)));
    }
    if (const std::error_code error = file.renameOver(path)) {
        throw std::runtime_error(
            std::format("cannot replace {}: {}", displayPath(path), error.message()));
    }
}

std::expected<std::vector<std::uint8_t>, FormatError> readFile(const std::filesystem::path& path,
                                                               std::size_t maxBytes) {
    if (path.empty() || path.native().find(static_cast<std::filesystem::path::value_type>(0)) !=
                            std::filesystem::path::string_type::npos) {
        return std::unexpected(FormatError{"cannot open the file"});
    }
    std::error_code error;
    const auto status = std::filesystem::status(path, error);
    if (error) {
        return std::unexpected(FormatError{"cannot open the file"});
    }
    if (!std::filesystem::is_regular_file(status)) {
        return std::unexpected(FormatError{"cannot read non-regular file"});
    }
    const auto reportedSize = std::filesystem::file_size(path, error);
    if (error) {
        return std::unexpected(FormatError{"cannot read the file"});
    }
    if (reportedSize > maxBytes) {
        return std::unexpected(FormatError{
            std::format("file size ({} bytes) exceeds limit of {} bytes", reportedSize, maxBytes)});
    }

#if defined(_WIN32)
    struct HandleGuard {
        HANDLE handle = INVALID_HANDLE_VALUE;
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
        return std::unexpected(FormatError{"cannot open the file"});
    }
    if (GetFileType(guard.handle) != FILE_TYPE_DISK) {
        return std::unexpected(FormatError{"cannot read non-regular file"});
    }
    LARGE_INTEGER fileSize{};
    if (GetFileSizeEx(guard.handle, &fileSize) == 0 || fileSize.QuadPart < 0) {
        return std::unexpected(FormatError{"cannot read the file"});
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
            return std::unexpected(FormatError{"cannot read the file"});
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
    return bytes;
#else
    struct FdGuard {
        int fd = -1;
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
        return std::unexpected(FormatError{"cannot open the file"});
    }
    struct stat st{};
    if (::fstat(guard.fd, &st) != 0) {
        return std::unexpected(FormatError{"cannot read the file"});
    }
    if (!S_ISREG(st.st_mode)) {
        return std::unexpected(FormatError{"cannot read non-regular file"});
    }
    if (st.st_size < 0) {
        return std::unexpected(FormatError{"cannot read the file"});
    }
    if (static_cast<std::uintmax_t>(st.st_size) > maxBytes) {
        return std::unexpected(
            FormatError{std::format("file size ({} bytes) exceeds limit of {} bytes",
                                    static_cast<std::uintmax_t>(st.st_size), maxBytes)});
    }

    std::vector<std::uint8_t> bytes;
    bytes.reserve(static_cast<std::size_t>(st.st_size));
    std::array<std::uint8_t, 65536> chunk{};
    for (;;) {
        const ssize_t got = ::read(guard.fd, chunk.data(), chunk.size());
        if (got < 0) {
            if (errno == EINTR) {
                continue;
            }
            return std::unexpected(FormatError{"cannot read the file"});
        }
        if (got == 0) {
            break;
        }
        const auto count = static_cast<std::size_t>(got);
        if (count > maxBytes - bytes.size()) {
            return std::unexpected(
                FormatError{std::format("file size ({} bytes) exceeds limit of {} bytes",
                                        saturatingAdd(bytes.size(), count), maxBytes)});
        }
        bytes.insert(bytes.end(), chunk.data(), chunk.data() + count);
    }
    return bytes;
#endif
}

std::string displayPath(const std::filesystem::path& path) {
    const std::u8string text = path.u8string();
    return {reinterpret_cast<const char*>(text.data()), text.size()};
}

} // namespace ghostnote::io::detail
