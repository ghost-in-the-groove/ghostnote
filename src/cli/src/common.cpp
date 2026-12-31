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

#include <ghostnote/audio/meters.hpp>
#include <ghostnote/files/file_name.hpp>
#include <ghostnote/io/open.hpp>

#include <CLI/CLI.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <format>
#include <iostream>
#include <system_error>
#include <utility>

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

std::filesystem::path defaultFontMetadata() {
    return executableDirectory() / "fonts" / "Bravura.json";
}

std::expected<std::vector<audio::SfzLayerSpec>, std::string>
sfzLayers(const std::vector<std::string>& values) {
    std::vector<audio::SfzLayerSpec> layers;
    for (const std::string& value : values) {
        const auto equals = value.find('=');
        const std::string_view family(value.data(), equals == std::string::npos ? 0 : equals);
        if (family.empty() ||
            !std::ranges::all_of(family, [](char c) { return c >= 'a' && c <= 'z'; })) {
            layers.push_back({.path = files::pathFromUtf8(value)});
            continue;
        }
        const auto tracks = audio::sfzTracksFromName(family);
        if (!tracks) {
            return std::unexpected(std::format(
                "--sfz plays pitched, guitars, basses or percussion tracks, not {}", family));
        }
        layers.push_back(
            {.path = files::pathFromUtf8(value.substr(equals + 1)), .tracks = *tracks});
    }
    return layers;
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

std::optional<Failure> refusedOutput(const std::filesystem::path& out, bool force,
                                     const std::filesystem::path& input) {
    // Either path naming no file sets `error`: then they are not the same one.
    std::error_code error;
    if (!input.empty() && std::filesystem::equivalent(out, input, error)) {
        return Failure{.message = std::format("{} is the file being read: write to another one",
                                              files::utf8(out))};
    }
    if (!force && std::filesystem::exists(out, error)) {
        return Failure{.message = std::format("{} already exists (use --force to replace it)",
                                              files::utf8(out))};
    }
    return std::nullopt;
}

std::optional<Failure> refusedSongName(const std::filesystem::path& out) {
    const auto format = io::songFormatFor(out);
    if (!format || format->format == io::SongFormat::Native) {
        return std::nullopt;
    }
    return Failure{.message = std::format("{} names another format: a song is saved as a .ghost "
                                          "file",
                                          files::utf8(out))};
}

void requireFiniteNumbers(CLI::App& command) {
    const CLI::Validator finite(
        [](std::string& value) -> std::string {
            char* end = nullptr;
            const double number = std::strtod(value.c_str(), &end);
            const bool whole = !value.empty() && end == value.c_str() + value.size();
            if (whole && !std::isfinite(number)) {
                return std::format("Value {} is not a finite number", value);
            }
            return {};
        },
        "");
    for (CLI::Option* option : command.get_options()) {
        if (option->get_type_name().find("FLOAT") != std::string::npos) {
            option->check(finite);
        }
    }
    for (CLI::App* sub : command.get_subcommands([](CLI::App*) { return true; })) {
        requireFiniteNumbers(*sub);
    }
}

void declareWhenCalled(CLI::App& command, std::function<void()> declare) {
    command.preparse_callback(
        [&command, declare = std::move(declare), declared = false](std::size_t) mutable {
            if (!std::exchange(declared, true)) {
                declare();
                requireFiniteNumbers(command);
            }
        });
}

CLI::Option* addSongFile(CLI::App& command, std::string& file) {
    return command.add_option("file", file, "A .ghost file or any file import reads")->required();
}

std::expected<core::Song, Failure> openSong(const std::string& file) {
    const std::filesystem::path path(file);
    if (!io::songFormatFor(path)) {
        const auto read = io::openExtensions();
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
    for (const io::Loss& warning : opened->warnings) {
        std::cerr << std::format("warning: {}: {}\n", file, toString(warning));
    }
    return std::move(opened->song);
}

std::optional<core::ChainPlace> placeOf(std::string_view text, const core::Song& song) {
    const std::optional<core::ChainPlace> place =
        audio::parseChainPlace(text, audio::ChainSyntax::AllowBareTrack);
    if (!place || (place->track && *place->track >= song.trackCount())) {
        return std::nullopt;
    }
    return place;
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
