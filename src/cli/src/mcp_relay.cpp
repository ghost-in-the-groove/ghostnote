// SPDX-License-Identifier: AGPL-3.0-or-later
#include "mcp_relay.hpp"

#include "common.hpp"

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <thread>
#else
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <cerrno>
#include <csignal>
#endif

#include <algorithm>
#include <array>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>

namespace ghostnote::cli {
namespace {

constexpr std::size_t kBuffer = 16384;

std::string variable(const char* key) {
#if defined(_WIN32)
    std::array<char, 4096> value{};
    const DWORD size = GetEnvironmentVariableA(key, value.data(), static_cast<DWORD>(value.size()));
    return size && size < value.size() ? std::string(value.data(), size) : std::string();
#else
    const auto* value = std::getenv(key);
    return value ? value : "";
#endif
}

std::filesystem::path discovery() {
#if defined(_WIN32)
    auto root = std::filesystem::path(variable("LOCALAPPDATA"));
#elif defined(__APPLE__)
    auto root = std::filesystem::path(variable("HOME")) / "Library/Application Support";
#else
    auto root = std::filesystem::path(variable("XDG_DATA_HOME"));
    if (root.empty()) {
        root = std::filesystem::path(variable("HOME")) / ".local/share";
    }
#endif
    return root.is_absolute() ? root / "Ghost in the Groove/Ghostnote/mcp"
                              : std::filesystem::path{};
}

#if defined(_WIN32)

// A synchronous read on a named pipe can hold up the write of the very
// request it is waiting to hear back about. Give each direction its own
// event. Standard pipes inherited from the caller can be overlapped too.
bool completed(HANDLE handle, BOOL ok, OVERLAPPED* pending, DWORD& count) {
    if (!pending) {
        return ok && count;
    }
    return (ok || GetLastError() == ERROR_IO_PENDING) &&
           GetOverlappedResult(handle, pending, &count, TRUE) && count;
}

bool writeAll(HANDLE to, std::string_view bytes, HANDLE event) {
    while (!bytes.empty()) {
        DWORD written = 0;
        OVERLAPPED operation{};
        operation.hEvent = event;
        auto* pending = event ? &operation : nullptr;
        const auto ok =
            WriteFile(to, bytes.data(), static_cast<DWORD>(bytes.size()), &written, pending);
        if (!completed(to, ok, pending, written)) {
            return false;
        }
        bytes.remove_prefix(written);
    }
    return true;
}

// Standard handles can be synchronous pipes. Interrupt the other direction
// when either closes, even if the caller is still holding its stdin open.
void forward(std::stop_token stop, HANDLE from, HANDLE to, HANDLE readEvent, HANDLE writeEvent) {
    std::array<char, kBuffer> buffer;
    while (!stop.stop_requested()) {
        OVERLAPPED operation{};
        operation.hEvent = readEvent;
        auto* pending = readEvent ? &operation : nullptr;
        DWORD count = 0;
        const auto ok =
            ReadFile(from, buffer.data(), static_cast<DWORD>(buffer.size()), &count, pending);
        if (!completed(from, ok, pending, count) || stop.stop_requested() ||
            !writeAll(to, {buffer.data(), count}, writeEvent)) {
            return;
        }
    }
}

bool relay(const std::string& name, const std::string& handshake) {
    if (!name.starts_with(R"(\\.\pipe\ghostnote-)")) {
        return false;
    }
    const HANDLE pipe = CreateFileA(
        name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
        FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr);
    if (pipe == INVALID_HANDLE_VALUE) {
        return false;
    }
    const HANDLE readEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    const HANDLE writeEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    const bool ready = readEvent && writeEvent && writeAll(pipe, handshake, writeEvent);
    if (ready) {
        const HANDLE in = GetStdHandle(STD_INPUT_HANDLE);
        const HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
        // Each worker finishes reading before writing, so it can reuse its
        // event. Keep normal file offsets when streams are redirected to disk.
        const HANDLE inEvent = GetFileType(in) == FILE_TYPE_PIPE ? writeEvent : nullptr;
        const HANDLE outEvent = GetFileType(out) == FILE_TYPE_PIPE ? readEvent : nullptr;
        std::jthread input(forward, in, pipe, inEvent, writeEvent);
        std::jthread output(forward, pipe, out, readEvent, outEvent);
        HANDLE threads[] = {input.native_handle(), output.native_handle()};
        WaitForMultipleObjects(2, threads, FALSE, INFINITE);
        input.request_stop();
        output.request_stop();
        // A read may start between the stop check and the cancellation.
        // CancelSynchronousIo alone cannot wake an overlapped stdin read
        // when the server exits while the caller still owns the write end.
        do {
            CancelIoEx(pipe, nullptr);
            CancelSynchronousIo(threads[0]);
            CancelSynchronousIo(threads[1]);
            if (inEvent) {
                CancelIoEx(in, nullptr);
            }
            if (outEvent) {
                CancelIoEx(out, nullptr);
            }
        } while (WaitForMultipleObjects(2, threads, TRUE, 10) == WAIT_TIMEOUT);
    }
    if (readEvent) {
        CloseHandle(readEvent);
    }
    if (writeEvent) {
        CloseHandle(writeEvent);
    }
    CloseHandle(pipe);
    return ready;
}

#else

bool writeAll(int to, std::string_view bytes) {
    while (!bytes.empty()) {
        const auto written = ::write(to, bytes.data(), bytes.size());
        if (written == -1 && errno == EINTR) {
            continue;
        }
        if (written <= 0) {
            return false;
        }
        bytes.remove_prefix(static_cast<std::size_t>(written));
    }
    return true;
}

bool forward(int from, int to) {
    std::array<char, kBuffer> data;
    const auto count = ::read(from, data.data(), data.size());
    if (count < 0 && errno == EINTR) {
        return true;
    }
    return count > 0 && writeAll(to, {data.data(), static_cast<std::size_t>(count)});
}

bool relay(const std::string& name, const std::string& handshake) {
    sockaddr_un address{};
    if (name.empty() || name.front() != '/' || name.size() >= sizeof(address.sun_path)) {
        return false;
    }
    address.sun_family = AF_UNIX;
    std::copy(name.begin(), name.end(), address.sun_path);
    const int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) {
        return false;
    }
    std::signal(SIGPIPE, SIG_IGN);
    const bool ready = ::connect(fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0 &&
                       writeAll(fd, handshake);
    pollfd ends[] = {{STDIN_FILENO, POLLIN, 0}, {fd, POLLIN, 0}};
    while (ready) {
        if (::poll(ends, 2, -1) < 0) {
            if (errno == EINTR) {
                continue;
            }
            break;
        }
        if ((ends[1].revents && !forward(fd, STDOUT_FILENO)) ||
            (ends[0].revents && !forward(STDIN_FILENO, fd))) {
            break;
        }
    }
    ::close(fd);
    return ready;
}
#endif

} // namespace

int runMcpRelay() {
    std::string name = variable("GHOSTNOTE_MCP_SOCKET");
    std::string token = variable("GHOSTNOTE_MCP_TOKEN");
    if (name.empty() && token.empty()) {
        std::ifstream file(discovery(), std::ios::binary);
        if (file) {
            std::array<char, 512> line{};
            if (file.getline(line.data(), static_cast<std::streamsize>(line.size()))) {
                name = line.data();
            }
            if (file.getline(line.data(), static_cast<std::streamsize>(line.size()))) {
                token = line.data();
            }
        }
    }
    if (token.size() != 64 || token.find_first_not_of("0123456789abcdef") != std::string::npos ||
        !relay(name, token + '\n')) {
        return fail(
            "No local tool server. Enable outside tools in the window or use mcp --in SONG");
    }
    return kExitOk;
}

} // namespace ghostnote::cli
