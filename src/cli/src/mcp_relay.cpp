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

bool writeAll(HANDLE to, std::string_view bytes) {
    while (!bytes.empty()) {
        DWORD written = 0;
        if (!WriteFile(to, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr) ||
            !written) {
            return false;
        }
        bytes.remove_prefix(written);
    }
    return true;
}

// Standard handles can be synchronous pipes. Interrupt the other direction
// when either closes, even if the caller is still holding its stdin open.
void forward(std::stop_token stop, HANDLE from, HANDLE to) {
    std::array<char, kBuffer> buffer;
    DWORD count = 0;
    while (!stop.stop_requested() &&
           ReadFile(from, buffer.data(), static_cast<DWORD>(buffer.size()), &count, nullptr) &&
           count && !stop.stop_requested() && writeAll(to, {buffer.data(), count})) {
    }
}

bool relay(const std::string& name, const std::string& handshake) {
    if (!name.starts_with(R"(\\.\pipe\ghostnote-)")) {
        return false;
    }
    const HANDLE pipe =
        CreateFileA(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                    SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr);
    if (pipe == INVALID_HANDLE_VALUE) {
        return false;
    }
    const bool ready = writeAll(pipe, handshake);
    if (ready) {
        std::jthread input(forward, GetStdHandle(STD_INPUT_HANDLE), pipe);
        std::jthread output(forward, pipe, GetStdHandle(STD_OUTPUT_HANDLE));
        HANDLE threads[] = {input.native_handle(), output.native_handle()};
        WaitForMultipleObjects(2, threads, FALSE, INFINITE);
        input.request_stop();
        output.request_stop();
        // A read may start between the stop check and the cancellation.
        do {
            CancelSynchronousIo(threads[0]);
            CancelSynchronousIo(threads[1]);
        } while (WaitForMultipleObjects(2, threads, TRUE, 10) == WAIT_TIMEOUT);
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
