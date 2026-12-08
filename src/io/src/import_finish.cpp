// SPDX-License-Identifier: AGPL-3.0-or-later
#include "import_finish.hpp"

#include <exception>
#include <format>
#include <new>

namespace ghostnote::io::detail {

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
