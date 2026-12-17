// SPDX-License-Identifier: AGPL-3.0-or-later
// Writes of one file at the same time, by several writers (ADR-0291).
#include "../temporary_path.hpp"
#include "archive.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <exception>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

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
#include <unistd.h>
#endif

using ghostnote::io::detail::readFile;
using ghostnote::io::detail::writeFileAtomically;
using ghostnote::testing::RemovedAfter;
using ghostnote::testing::temporaryPath;
using namespace std::chrono_literals;

namespace {

std::filesystem::path temporaryOf(const std::filesystem::path& path) {
    std::filesystem::path temporary = path;
    temporary += ".saving";
    return temporary;
}

std::string contentOf(const std::filesystem::path& path) {
    const auto bytes = readFile(path);
    return bytes ? std::string(bytes->begin(), bytes->end()) : std::string();
}

// The temporary file of a write, held as a writer holds it while it writes.
class HeldLikeAWriter {
public:
    explicit HeldLikeAWriter(const std::filesystem::path& temporary) {
#if defined(_WIN32)
        file_ = CreateFileW(temporary.c_str(), GENERIC_WRITE | DELETE, 0, nullptr, CREATE_ALWAYS,
                            FILE_ATTRIBUTE_NORMAL, nullptr);
        REQUIRE(file_ != INVALID_HANDLE_VALUE);
#else
        file_ = ::open(temporary.c_str(), O_WRONLY | O_CREAT | O_CLOEXEC, 0666);
        REQUIRE(file_ >= 0);
        REQUIRE(::flock(file_, LOCK_EX) == 0);
#endif
    }
    HeldLikeAWriter(const HeldLikeAWriter&) = delete;
    HeldLikeAWriter& operator=(const HeldLikeAWriter&) = delete;
    HeldLikeAWriter(HeldLikeAWriter&&) = delete;
    HeldLikeAWriter& operator=(HeldLikeAWriter&&) = delete;
    ~HeldLikeAWriter() { letGo(); }

    // As a writer that died: the file stays, nobody holds it.
    void letGo() {
#if defined(_WIN32)
        if (file_ != INVALID_HANDLE_VALUE) {
            CloseHandle(file_);
            file_ = INVALID_HANDLE_VALUE;
        }
#else
        if (file_ >= 0) {
            ::close(file_);
            file_ = -1;
        }
#endif
    }

private:
#if defined(_WIN32)
    HANDLE file_ = INVALID_HANDLE_VALUE;
#else
    int file_ = -1;
#endif
};

} // namespace

TEST_CASE("Atomic writes: writers of one file at once take turns, and it is one of theirs whole",
          "[io][save]") {
    const auto path = temporaryPath("ghostnote-test-writers.bin");
    const RemovedAfter removed(path);
    const RemovedAfter removedTemporary(temporaryOf(path));

    // Each writer's text is its own letter at a length of its own, so that a
    // file mixed from two of them shows in its bytes or in its size.
    constexpr std::size_t kWriters = 6;
    constexpr int kRounds = 5;
    std::vector<std::string> texts;
    for (std::size_t w = 0; w < kWriters; ++w) {
        texts.emplace_back((std::size_t{256} << 10U) + (w * 4096), static_cast<char>('a' + w));
    }
    std::vector<std::string> failures(kWriters);
    {
        std::vector<std::thread> writers;
        writers.reserve(kWriters);
        for (std::size_t w = 0; w < kWriters; ++w) {
            writers.emplace_back([&texts, &failures, &path, w] {
                try {
                    for (int round = 0; round < kRounds; ++round) {
                        writeFileAtomically(path, texts[w]);
                    }
                } catch (const std::exception& error) {
                    failures[w] = error.what();
                }
            });
        }
        for (std::thread& writer : writers) {
            writer.join();
        }
    }
    for (const std::string& failure : failures) {
        CHECK(failure == std::string()); // the expansion shows the message
    }
    const std::string written = contentOf(path);
    INFO("the file holds " << written.size() << " bytes");
    CHECK(std::ranges::find(texts, written) != texts.end());
    CHECK_FALSE(std::filesystem::exists(temporaryOf(path)));
}

TEST_CASE("Atomic writes: a write waits while another writer holds the temporary file",
          "[io][save]") {
    const auto path = temporaryPath("ghostnote-test-waiting-writer.bin");
    const RemovedAfter removed(path);
    const RemovedAfter removedTemporary(temporaryOf(path));
    std::filesystem::remove(path);

    HeldLikeAWriter other(temporaryOf(path));
    std::atomic<bool> done{false};
    std::string failure;
    std::thread writer([&path, &done, &failure] {
        try {
            writeFileAtomically(path, "the waiting writer's");
        } catch (const std::exception& error) {
            failure = error.what();
        }
        done = true;
    });
    std::this_thread::sleep_for(200ms);
    const bool waited = !done;
    const bool untouched = !std::filesystem::exists(path);
    // The other writer dies, leaving its file: the waiting one takes it over.
    other.letGo();
    writer.join();

    CHECK(waited);
    CHECK(untouched);
    CHECK(failure.empty());
    CHECK(contentOf(path) == "the waiting writer's");
    CHECK_FALSE(std::filesystem::exists(temporaryOf(path)));
}

TEST_CASE("Atomic writes: a write gives up, saying why, when the other writer never ends",
          "[io][save]") {
    const auto path = temporaryPath("ghostnote-test-given-up-writer.bin");
    const RemovedAfter removed(path);
    const RemovedAfter removedTemporary(temporaryOf(path));
    std::filesystem::remove(path);

    const HeldLikeAWriter other(temporaryOf(path));
    const std::string_view text = "too late";
    CHECK_THROWS_WITH(writeFileAtomically(path, std::span(&text, 1), 100ms),
                      Catch::Matchers::ContainsSubstring("another save of the same file"));
    CHECK_FALSE(std::filesystem::exists(path));
    // The other writer's file is left to it.
    CHECK(std::filesystem::exists(temporaryOf(path)));
}

TEST_CASE("Atomic writes: reading a file leaves an active writer's .saving sidecar alone",
          "[io][save]") {
    const auto path = temporaryPath("ghostnote-test-open-active-writer.bin");
    const RemovedAfter removed(path);
    const RemovedAfter removedTemporary(temporaryOf(path));
    writeFileAtomically(path, "saved content");

    HeldLikeAWriter active(temporaryOf(path));
    // Even if the target file looks newer, the active writer holds the lock.
    std::filesystem::last_write_time(path, std::filesystem::file_time_type::clock::now() + 10s);

    CHECK(contentOf(path) == "saved content");
    CHECK(std::filesystem::exists(temporaryOf(path)));

    // Once the writer is gone, opening the file cleans up the stale sidecar.
    active.letGo();
    CHECK(contentOf(path) == "saved content");
    CHECK_FALSE(std::filesystem::exists(temporaryOf(path)));
}

#if defined(_WIN32)

namespace {

// The file a save replaces, held open as an antivirus scanner, an indexer or a
// sync client holds it: read and written by others, but not to be deleted or
// renamed over while it is open.
class HeldLikeAScanner {
public:
    explicit HeldLikeAScanner(const std::filesystem::path& path) {
        file_ = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                            OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        REQUIRE(file_ != INVALID_HANDLE_VALUE);
    }
    HeldLikeAScanner(const HeldLikeAScanner&) = delete;
    HeldLikeAScanner& operator=(const HeldLikeAScanner&) = delete;
    HeldLikeAScanner(HeldLikeAScanner&&) = delete;
    HeldLikeAScanner& operator=(HeldLikeAScanner&&) = delete;
    ~HeldLikeAScanner() { letGo(); }

    void letGo() {
        if (file_ != INVALID_HANDLE_VALUE) {
            CloseHandle(file_);
            file_ = INVALID_HANDLE_VALUE;
        }
    }

private:
    HANDLE file_ = INVALID_HANDLE_VALUE;
};

void write(const std::filesystem::path& path, std::string_view text) {
    writeFileAtomically(path, text);
}

} // namespace

TEST_CASE("Atomic writes: a save waits for a file held for a moment and then replaces it",
          "[io][save]") {
    const auto path = temporaryPath("ghostnote-test-held-destination.bin");
    const RemovedAfter removed(path);
    const RemovedAfter removedTemporary(temporaryOf(path));
    write(path, "the old file");

    HeldLikeAScanner scanner(path);
    std::atomic<bool> done{false};
    std::string failure;
    std::thread writer([&path, &done, &failure] {
        try {
            write(path, "the new file");
        } catch (const std::exception& error) {
            failure = error.what();
        }
        done = true;
    });
    std::this_thread::sleep_for(300ms);
    const bool waited = !done;
    // Nothing is replaced while it is held, and the old file is whole.
    const std::string whileHeld = contentOf(path);
    scanner.letGo();
    writer.join();

    CHECK(waited);
    CHECK(whileHeld == "the old file");
    CHECK(failure.empty()); // the expansion shows the message
    CHECK(contentOf(path) == "the new file");
    CHECK_FALSE(std::filesystem::exists(temporaryOf(path)));
}

TEST_CASE("Atomic writes: a save that finds the file held for good fails, the old file whole",
          "[io][save]") {
    const auto path = temporaryPath("ghostnote-test-never-released.bin");
    const RemovedAfter removed(path);
    const RemovedAfter removedTemporary(temporaryOf(path));
    write(path, "the old file");

    const HeldLikeAScanner scanner(path);
    const auto began = std::chrono::steady_clock::now();
    CHECK_THROWS_WITH(write(path, "the new file"),
                      Catch::Matchers::ContainsSubstring("cannot replace"));
    const auto took = std::chrono::steady_clock::now() - began;

    // It tried for a short while, not for ever.
    CHECK(took < 10s);
    CHECK(contentOf(path) == "the old file");
    CHECK_FALSE(std::filesystem::exists(temporaryOf(path)));
}

TEST_CASE("Atomic writes: a file that may not be replaced fails at once, the old file whole",
          "[io][save]") {
    const auto path = temporaryPath("ghostnote-test-read-only.bin");
    const RemovedAfter removed(path);
    const RemovedAfter removedTemporary(temporaryOf(path));
    write(path, "the old file");
    REQUIRE(SetFileAttributesW(path.c_str(), FILE_ATTRIBUTE_READONLY) != 0);

    const auto began = std::chrono::steady_clock::now();
    CHECK_THROWS_WITH(write(path, "the new file"),
                      Catch::Matchers::ContainsSubstring("cannot replace"));
    const auto took = std::chrono::steady_clock::now() - began;
    SetFileAttributesW(path.c_str(), FILE_ATTRIBUTE_NORMAL);

    CHECK(took < 1s);
    CHECK(contentOf(path) == "the old file");
    CHECK_FALSE(std::filesystem::exists(temporaryOf(path)));
}

#endif
