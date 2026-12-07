// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>

namespace ghostnote::io::detail {

/// Length of the UTF-8 sequence starting at `at`, or 0 when invalid per RFC 3629
/// (no overlong forms, UTF-16 surrogates, or code points past U+10FFFF).
[[nodiscard]] inline std::size_t utf8SequenceLength(std::string_view text,
                                                    std::size_t at) noexcept {
    if (at >= text.size()) {
        return 0;
    }
    const auto byte = [&](std::size_t i) -> unsigned {
        return at + i < text.size() ? static_cast<unsigned char>(text[at + i]) : 0U;
    };
    const auto follows = [&](std::size_t i) {
        return (byte(i) & 0xC0U) == 0x80U;
    };
    const unsigned lead = byte(0);
    if (lead < 0x80U) {
        return 1;
    }
    const unsigned second = byte(1);
    if (lead >= 0xC2U && lead <= 0xDFU) {
        return follows(1) ? 2 : 0;
    }
    if (lead >= 0xE0U && lead <= 0xEFU) {
        const bool overlong = lead == 0xE0U && second < 0xA0U;
        const bool surrogate = lead == 0xEDU && second >= 0xA0U;
        return follows(1) && follows(2) && !overlong && !surrogate ? 3 : 0;
    }
    if (lead >= 0xF0U && lead <= 0xF4U) {
        const bool overlong = lead == 0xF0U && second < 0x90U;
        const bool beyond = lead == 0xF4U && second >= 0x90U;
        return follows(1) && follows(2) && follows(3) && !overlong && !beyond ? 4 : 0;
    }
    return 0;
}

/// True when every byte of `text` belongs to valid UTF-8.
[[nodiscard]] inline bool isValidUtf8(std::string_view text) noexcept {
    std::size_t i = 0;
    const std::size_t size = text.size();
    while (size - i >= sizeof(std::uint64_t)) {
        std::uint64_t word = 0;
        std::memcpy(&word, text.data() + i, sizeof(word));
        if ((word & std::uint64_t{0x8080'8080'8080'8080U}) != 0U) {
            break;
        }
        i += sizeof(std::uint64_t);
    }
    while (i < size) {
        if (static_cast<unsigned char>(text[i]) < 0x80U) {
            ++i;
            continue;
        }
        const std::size_t length = utf8SequenceLength(text, i);
        if (length == 0) {
            return false;
        }
        i += length;
    }
    return true;
}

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
