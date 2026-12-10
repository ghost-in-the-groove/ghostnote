// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/files/file_name.hpp>
#include <ghostnote/files/publication.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <format>
#include <thread>

#if defined(_WIN32)
#include <process.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace ghostnote::files {

namespace {

std::uint64_t processId() noexcept {
#if defined(_WIN32)
    return static_cast<std::uint64_t>(_getpid());
#else
    return static_cast<std::uint64_t>(::getpid());
#endif
}

} // namespace

std::filesystem::path temporaryBeside(const std::filesystem::path& target,
                                      std::string_view suffix) {
    static std::atomic<std::uint64_t> next{1};
    const std::uint64_t id = next.fetch_add(1, std::memory_order_relaxed);
    const std::string tag = std::format(".{}-{}{}", processId(), id, suffix);
    const auto tail = pathFromUtf8(tag);
    // Leave room for secondary suffixes such as the export's .f32 and .previous.
    constexpr std::size_t kReadableName = 251;
    if (target.filename().native().size() + tail.native().size() > kReadableName) {
        return target.parent_path() / pathFromUtf8(".ghostnote" + tag);
    }
    auto name = target;
    name += tail.native();
    return name;
}

std::error_code renameOver(const std::filesystem::path& from, const std::filesystem::path& to) {
    std::error_code error;
    std::filesystem::rename(from, to, error);
#if defined(_WIN32)
    constexpr auto kRenameWait = std::chrono::seconds(2);
    constexpr auto kLookAgain = std::chrono::milliseconds(10);
    const auto until = std::chrono::steady_clock::now() + kRenameWait;
    while (error == std::errc::permission_denied && std::chrono::steady_clock::now() < until) {
        std::this_thread::sleep_for(kLookAgain);
        error.clear();
        std::filesystem::rename(from, to, error);
    }
#else
    if (!error) {
        const std::filesystem::path folder =
            to.has_parent_path() ? to.parent_path() : std::filesystem::path(".");
        if (const int dir = ::open(folder.c_str(), O_RDONLY | O_CLOEXEC); dir >= 0) {
            static_cast<void>(::fsync(dir)); // not every file system syncs folders
            ::close(dir);
        }
    }
#endif
    return error;
}

} // namespace ghostnote::files
