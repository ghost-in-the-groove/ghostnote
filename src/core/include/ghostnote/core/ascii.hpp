// SPDX-License-Identifier: AGPL-3.0-or-later
// Text folded and compared by its ASCII letters only, as names, ids and
// keywords are: every other byte, UTF-8 included, stays as it is, and the
// locale plays no part.
#pragma once

#include <cstddef>
#include <string>
#include <string_view>

namespace ghostnote::core {

[[nodiscard]] constexpr bool isAsciiSpace(char ch) noexcept {
    return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n' || ch == '\f' || ch == '\v';
}

[[nodiscard]] constexpr char asciiLower(char ch) noexcept {
    return (ch >= 'A' && ch <= 'Z') ? static_cast<char>(ch + ('a' - 'A')) : ch;
}

[[nodiscard]] constexpr char asciiUpper(char ch) noexcept {
    return (ch >= 'a' && ch <= 'z') ? static_cast<char>(ch - ('a' - 'A')) : ch;
}

/// `text` with its ASCII capitals made small.
[[nodiscard]] inline std::string asciiLower(std::string_view text) {
    std::string out(text);
    for (char& ch : out) {
        ch = asciiLower(ch);
    }
    return out;
}

/// `text` without the ASCII white space at either end.
[[nodiscard]] constexpr std::string_view trimAscii(std::string_view text) noexcept {
    while (!text.empty() && isAsciiSpace(text.front())) {
        text.remove_prefix(1);
    }
    while (!text.empty() && isAsciiSpace(text.back())) {
        text.remove_suffix(1);
    }
    return text;
}

/// Whether `a` and `b` are the same once ASCII case is ignored.
[[nodiscard]] constexpr bool equalsIgnoringAsciiCase(std::string_view a,
                                                     std::string_view b) noexcept {
    if (a.size() != b.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (asciiLower(a[i]) != asciiLower(b[i])) {
            return false;
        }
    }
    return true;
}

/// Whether `haystack` holds `needle` once ASCII case is ignored.
[[nodiscard]] constexpr bool containsIgnoringAsciiCase(std::string_view haystack,
                                                       std::string_view needle) noexcept {
    if (needle.size() > haystack.size()) {
        return false;
    }
    for (std::size_t at = 0; at + needle.size() <= haystack.size(); ++at) {
        if (equalsIgnoringAsciiCase(haystack.substr(at, needle.size()), needle)) {
            return true;
        }
    }
    return false;
}

} // namespace ghostnote::core
