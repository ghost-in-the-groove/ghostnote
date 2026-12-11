// SPDX-License-Identifier: AGPL-3.0-or-later
// A decimal number read by hand, for the toolchains without a floating-point
// std::from_chars (Apple's libc++).
#pragma once

#include <cctype>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string_view>

namespace ghostnote::audio::detail {

// A decimal such as "-12.5" or ".25", read by hand: from_chars for floating
// point is not on every toolchain yet, and strtod follows the locale, which
// the app sets from the system's.
inline std::optional<double> parseDecimal(std::string_view text) noexcept {
    double sign = 1.0;
    if (!text.empty() && (text.front() == '+' || text.front() == '-')) {
        sign = text.front() == '-' ? -1.0 : 1.0;
        text.remove_prefix(1);
    }
    // The digits as one whole number and a power of ten, divided once at the
    // end, so "0.3" is the double nearest 0.3.
    std::uint64_t mantissa = 0;
    double scale = 1.0;
    bool digits = false;
    bool fraction = false;
    int droppedWholeDigits = 0;
    for (const char c : text) {
        if (c == '.' && !fraction) {
            fraction = true;
            continue;
        }
        if (std::isdigit(static_cast<unsigned char>(c)) == 0) {
            break;
        }
        digits = true;
        if (mantissa < 100'000'000'000'000'000ULL) {
            mantissa = mantissa * 10 + static_cast<std::uint64_t>(c - '0');
            if (fraction) {
                scale *= 10.0;
            }
        } else if (!fraction) {
            ++droppedWholeDigits;
            if (droppedWholeDigits > 300) {
                return std::nullopt;
            }
            scale /= 10.0; // a whole part too long to hold: drop its last digits
        }
    }
    if (!digits || scale == 0.0) {
        return std::nullopt;
    }
    const double value = sign * static_cast<double>(mantissa) / scale;
    if (!std::isfinite(value)) {
        return std::nullopt;
    }
    return value;
}

} // namespace ghostnote::audio::detail
