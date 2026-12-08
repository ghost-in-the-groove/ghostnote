// SPDX-License-Identifier: AGPL-3.0-or-later
#include "common.hpp"

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#elif defined(__APPLE__)
#include <mach-o/dyld.h>
#endif

#include <ghostnote/io/open.hpp>

#include <CLI/CLI.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <format>
#include <iostream>
#include <system_error>

namespace ghostnote::cli {

std::filesystem::path executableDirectory() {
#if defined(_WIN32)
    std::wstring buffer(260, L'\0');
    for (;;) {
        const DWORD length =
            GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
        if (length == 0) {
            return {};
        }
        if (length < buffer.size()) {
            buffer.resize(length);
            return std::filesystem::path(buffer).parent_path();
        }
        buffer.resize(buffer.size() * 2);
    }
#elif defined(__APPLE__)
    std::uint32_t size = 0;
    _NSGetExecutablePath(nullptr, &size);
    std::string buffer(size, '\0');
    if (_NSGetExecutablePath(buffer.data(), &size) != 0) {
        return {};
    }
    buffer.resize(std::char_traits<char>::length(buffer.c_str()));
    std::error_code error;
    const std::filesystem::path path = std::filesystem::weakly_canonical(buffer, error);
    return error ? std::filesystem::path{} : path.parent_path();
#else
    std::error_code error;
    const std::filesystem::path path = std::filesystem::read_symlink("/proc/self/exe", error);
    return error ? std::filesystem::path{} : path.parent_path();
#endif
}

std::string utf8(const std::filesystem::path& path) {
    const std::u8string text = path.u8string();
    std::string out;
    out.reserve(text.size());
    for (const char8_t c : text) {
        out.push_back(static_cast<char>(c));
    }
    return out;
}

std::filesystem::path defaultFontMetadata() {
    return executableDirectory() / "fonts" / "Bravura.json";
}

namespace {

bool failuresAsJson = false;

} // namespace

void printFailuresAsJson(bool json) noexcept {
    failuresAsJson = json;
}

int printFailure(const Failure& failure, int exitCode) {
    if (failuresAsJson) {
        JsonWriter out;
        out.beginObject().key("error").beginObject().field("message", failure.message).key("hint");
        if (failure.hint.empty()) {
            out.null();
        } else {
            out.string(failure.hint);
        }
        out.key("valid");
        if (failure.valid.empty()) {
            out.null();
        } else {
            out.beginArray();
            for (const std::string& name : failure.valid) {
                out.string(name);
            }
            out.endArray();
        }
        out.endObject().endObject();
        std::cout << out.text() << '\n';
        return exitCode;
    }
    std::cerr << "error: " << failure.message << '\n';
    if (!failure.hint.empty()) {
        std::cerr << "hint: " << failure.hint << '\n';
    }
    if (!failure.valid.empty()) {
        std::cerr << "valid:";
        std::string_view separator = " ";
        for (const std::string& name : failure.valid) {
            std::cerr << separator << name;
            separator = ", ";
        }
        std::cerr << '\n';
    }
    return exitCode;
}

std::optional<Failure> pageFailure(const PageOptions& options, std::size_t count,
                                   std::string_view items) {
    if (options.maxBytes < kLeastReplyBytes || options.maxBytes > kMostReplyBytes) {
        return Failure{.message = std::format("--max-bytes {}: a reply takes {} to {} bytes",
                                              options.maxBytes, kLeastReplyBytes, kMostReplyBytes),
                       .hint = std::format("{} when --max-bytes is not given", kReplyBytes)};
    }
    if (options.from > 0 && options.from >= count) {
        return Failure{
            .message = std::format("--from {}: the reply has {} {}", options.from, count, items),
            .hint = std::format("--from counts the {} from 0, as the line more: says", items)};
    }
    return std::nullopt;
}

std::string moreText(const ReplyPage& page, std::string_view items) {
    return std::format("more: {} {}, {} bytes: --from {}\n", page.more, items, page.moreBytes,
                       page.end);
}

void writeMore(JsonWriter& json, const ReplyPage& page) {
    if (page.more == 0) {
        return;
    }
    json.key("more")
        .beginObject()
        .field("count", page.more)
        .field("bytes", page.moreBytes)
        .field("from", page.end)
        .endObject();
}

CLI::Option* addSongFile(CLI::App& command, std::string& file) {
    return command.add_option("file", file, "A .ghost file or any file import reads")->required();
}

std::expected<core::Song, Failure> openSong(const std::string& file) {
    const std::filesystem::path path(file);
    const std::u8string extension = path.extension().u8string();
    std::string lower(extension.begin(), extension.end());
    std::ranges::transform(lower, lower.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    const auto read = io::openExtensions();
    if (std::ranges::find(read, lower) == read.end()) {
        return std::unexpected(
            Failure{.message = std::format("{}: unsupported file type", file),
                    .hint = "a song file is a .ghost file or one import reads",
                    .valid = std::vector<std::string>(read.begin(), read.end())});
    }
    // Said here, the same for every format: a reader says only that it
    // cannot open a file, never why or which (ADR-0360).
    std::error_code error;
    if (!std::filesystem::exists(path, error)) {
        return std::unexpected(Failure{.message = std::format("{}: no such file", file)});
    }
    auto opened = io::openFile(path);
    if (!opened) {
        return std::unexpected(
            Failure{.message = std::format("{}: {}", file, opened.error().message)});
    }
    for (const std::string& warning : opened->warnings) {
        std::cerr << std::format("warning: {}: {}\n", file, warning);
    }
    return std::move(opened->song);
}

int fail(const Failure& failure) {
    return printFailure(failure, kExitError);
}

int fail(std::string_view message) {
    return fail(Failure{.message = std::string(message)});
}

int usageError(const Failure& failure) {
    return printFailure(failure, kExitUsage);
}

int usageError(std::string_view message) {
    return usageError(Failure{.message = std::string(message)});
}

} // namespace ghostnote::cli
