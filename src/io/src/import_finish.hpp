// SPDX-License-Identifier: AGPL-3.0-or-later
// How every reader ends (ADR-0360): what its parsing throws becomes a
// FormatError named after the format, and the song it reads is held to
// core's invariants (well_formed.hpp, ADR-0399), once, here.
#pragma once

#include <ghostnote/core/song.hpp>
#include <ghostnote/io/result.hpp>

#include <concepts>
#include <cstdint>
#include <expected>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace ghostnote::io::detail {

/// How finishImport() handles text in an imported song that is not valid UTF-8.
enum class Utf8Policy : std::uint8_t {
    RepairWithWarning, ///< foreign formats: replace invalid bytes with U+FFFD and warn once
    Refuse,            ///< native format: reject invalid UTF-8 in validateImportedSong()
};

/// Replaces invalid UTF-8 bytes in `song` with U+FFFD across every text field
/// checked by core::malformation(), appending one warning if any byte changed.
void repairInvalidUtf8(core::Song& song, std::vector<Loss>& warnings);

/// Gives the notes read without a string one of their staff's tuning
/// (core::giveStrings()), with a warning for each track where some fit none.
void giveMissingStrings(core::Song& song, std::vector<Loss>& warnings);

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

/// What `parse` reads, finished the same way for every format: invalid UTF-8 is
/// repaired with U+FFFD (with one warning) or refused per `utf8`, notes of a
/// foreign format without a string are given one, a song that
/// breaks an invariant, a FormatError and any std::exception but
/// std::bad_alloc are an error named after `format` (caughtFormatError).
/// `parse` returns an ImportResult or an expected one; an error it returns is
/// kept as it is. A reader names no path: whoever asked for the file does.
template <typename Parse>
    requires std::invocable<Parse&>
[[nodiscard]] std::expected<ImportResult, FormatError>
finishImport(std::string_view format, Parse&& parse,
             Utf8Policy utf8 = Utf8Policy::RepairWithWarning) {
    try {
        std::expected<ImportResult, FormatError> read = parse();
        if (read) {
            if (utf8 == Utf8Policy::RepairWithWarning) {
                repairInvalidUtf8(read->song, read->warnings);
                giveMissingStrings(read->song, read->warnings);
            }
            validateImportedSong(read->song, format);
        }
        return read;
    } catch (...) {
        return std::unexpected(caughtFormatError(format));
    }
}

} // namespace ghostnote::io::detail
