// SPDX-License-Identifier: AGPL-3.0-or-later
// A file's name as UTF-8 text, and back (ADR-0391).
#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace ghostnote::files {

/// `path` as UTF-8 text, whatever the system's code page: for messages, JSON,
/// settings and C libraries that take UTF-8 names. Never throws but for
/// memory: on Windows a lone surrogate (a name no UTF-8 can carry) comes out
/// as U+FFFD; elsewhere the name's bytes are kept as they are.
///
/// Use it instead of `path.string()`, which on Windows converts through the
/// ANSI code page and throws or garbles a name with letters outside it.
[[nodiscard]] std::string utf8(const std::filesystem::path& path);

/// utf8() with '/' between the folders on every system, as
/// `generic_u8string()` gives it: for URLs and names stored in files.
[[nodiscard]] std::string genericUtf8(const std::filesystem::path& path);

/// UTF-8 text as a path. Never throws but for memory: on Windows a byte that
/// is not part of a UTF-8 sequence becomes U+FFFD; elsewhere the bytes are
/// the name.
///
/// Use it instead of `std::filesystem::path(std::string)`, which reads the
/// text in the ANSI code page on Windows.
[[nodiscard]] std::filesystem::path pathFromUtf8(std::string_view text);

} // namespace ghostnote::files
