// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <ghostnote/core/utf8.hpp>

#include <cstddef>
#include <string>
#include <string_view>

namespace ghostnote::io::detail {

// The check is core's (core/utf8.hpp); readers repair what fails it.
using core::isValidUtf8;
using core::utf8SequenceLength;

/// Replaces invalid UTF-8 bytes in `text` with U+FFFD in place. Leaves valid
/// UTF-8 untouched without allocating.
inline void sanitizeUtf8InPlace(std::string& text) {
    if (isValidUtf8(text)) {
        return;
    }
    std::string clean;
    clean.reserve(text.size());
    for (std::size_t i = 0; i < text.size();) {
        if (static_cast<unsigned char>(text[i]) < 0x80U) {
            clean += text[i++];
            continue;
        }
        const std::size_t length = utf8SequenceLength(text, i);
        if (length == 0) {
            clean.append("\xEF\xBF\xBD");
            ++i;
            continue;
        }
        clean.append(text, i, length);
        i += length;
    }
    text = std::move(clean);
}

[[nodiscard]] inline std::string sanitizeUtf8(std::string_view text) {
    std::string out(text);
    sanitizeUtf8InPlace(out);
    return out;
}

} // namespace ghostnote::io::detail
