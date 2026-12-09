// SPDX-License-Identifier: AGPL-3.0-or-later
// How every reader ends (ADR-0360): what its parsing throws becomes a
// FormatError named after the format, and the song it reads is held to
// core's invariants (well_formed.hpp, ADR-0399), once, here.
#pragma once

#include <ghostnote/core/song.hpp>
#include <ghostnote/io/result.hpp>

#include <concepts>
#include <expected>
#include <string_view>
#include <type_traits>
#include <utility>

namespace ghostnote::io::detail {

/// Throws the FormatError "<format>: invalid song invariant: <what>" when
/// `song` is not well formed (core::malformation()): a song that passes saves
/// to .ghost and opens again.
void validateImportedSong(const core::Song& song, std::string_view format);

/// The error for the exception being handled; call it only inside a catch
/// block. A FormatError is kept as it is; any other std::exception becomes
/// "<format>: <what>", a fault of the file the reader could not tell apart.
/// std::bad_alloc, and what is not a std::exception, are thrown again:
/// running out of memory is not the file's fault.
[[nodiscard]] FormatError caughtFormatError(std::string_view format);

/// What `parse` reads, finished the same way for every format: a song that
/// breaks an invariant, a FormatError and any std::exception but
/// std::bad_alloc are an error named after `format` (caughtFormatError).
/// `parse` returns an ImportResult or an expected one; an error it returns is
/// kept as it is. A reader names no path: whoever asked for the file does.
template <typename Parse>
    requires std::invocable<Parse&>
[[nodiscard]] std::expected<ImportResult, FormatError> finishImport(std::string_view format,
                                                                    Parse&& parse) {
    try {
        std::expected<ImportResult, FormatError> read = parse();
        if (read) {
            validateImportedSong(read->song, format);
        }
        return read;
    } catch (...) {
        return std::unexpected(caughtFormatError(format));
    }
}

} // namespace ghostnote::io::detail
