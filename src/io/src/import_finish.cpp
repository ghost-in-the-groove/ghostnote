// SPDX-License-Identifier: AGPL-3.0-or-later
#include "import_finish.hpp"

#include <ghostnote/core/well_formed.hpp>

#include <exception>
#include <format>
#include <new>
#include <optional>
#include <string>

namespace ghostnote::io::detail {

void validateImportedSong(const core::Song& song, std::string_view format) {
    if (const std::optional<std::string> what = core::malformation(song)) {
        throw FormatError{std::format("{}: invalid song invariant: {}", format, *what)};
    }
}

FormatError caughtFormatError(std::string_view format) {
    try {
        throw;
    } catch (const FormatError& error) {
        return error;
    } catch (const std::bad_alloc&) {
        throw;
    } catch (const std::exception& error) {
        return FormatError{std::format("{}: {}", format, error.what())};
    }
}

} // namespace ghostnote::io::detail
