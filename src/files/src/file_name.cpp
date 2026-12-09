// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/files/file_name.hpp>

#include <algorithm>
#include <cstddef>
#include <utility>

namespace ghostnote::files {

#if defined(_WIN32)

namespace {

constexpr char32_t kReplacement = 0xFFFD;

void appendUtf8(std::string& out, char32_t c) {
    const auto byte = [](char32_t bits) {
        return static_cast<char>(static_cast<unsigned char>(bits));
    };
    if (c < 0x80) {
        out.push_back(byte(c));
    } else if (c < 0x800) {
        out.push_back(byte(0xC0 | (c >> 6)));
        out.push_back(byte(0x80 | (c & 0x3F)));
    } else if (c < 0x10000) {
        out.push_back(byte(0xE0 | (c >> 12)));
        out.push_back(byte(0x80 | ((c >> 6) & 0x3F)));
        out.push_back(byte(0x80 | (c & 0x3F)));
    } else {
        out.push_back(byte(0xF0 | (c >> 18)));
        out.push_back(byte(0x80 | ((c >> 12) & 0x3F)));
        out.push_back(byte(0x80 | ((c >> 6) & 0x3F)));
        out.push_back(byte(0x80 | (c & 0x3F)));
    }
}

void appendUtf16(std::wstring& out, char32_t c) {
    if (c < 0x10000) {
        out.push_back(static_cast<wchar_t>(c));
        return;
    }
    const char32_t above = c - 0x10000;
    out.push_back(static_cast<wchar_t>(0xD800 + (above >> 10)));
    out.push_back(static_cast<wchar_t>(0xDC00 + (above & 0x3FF)));
}

bool isHighSurrogate(char32_t c) noexcept {
    return c >= 0xD800 && c <= 0xDBFF;
}

bool isLowSurrogate(char32_t c) noexcept {
    return c >= 0xDC00 && c <= 0xDFFF;
}

// The code point the UTF-8 sequence at `at` holds and its length, or
// U+FFFD and 1 for a byte that does not start a whole, shortest, valid one.
std::pair<char32_t, std::size_t> decodeAt(std::string_view text, std::size_t at) noexcept {
    const auto lead = static_cast<unsigned char>(text[at]);
    if (lead < 0x80) {
        return {lead, 1};
    }
    std::size_t length = 0;
    char32_t c = 0;
    char32_t least = 0;
    if ((lead & 0xE0) == 0xC0) {
        length = 2;
        c = lead & 0x1FU;
        least = 0x80;
    } else if ((lead & 0xF0) == 0xE0) {
        length = 3;
        c = lead & 0x0FU;
        least = 0x800;
    } else if ((lead & 0xF8) == 0xF0) {
        length = 4;
        c = lead & 0x07U;
        least = 0x10000;
    } else {
        return {kReplacement, 1};
    }
    if (text.size() - at < length) {
        return {kReplacement, 1};
    }
    for (std::size_t i = 1; i < length; ++i) {
        const auto next = static_cast<unsigned char>(text[at + i]);
        if ((next & 0xC0) != 0x80) {
            return {kReplacement, 1};
        }
        c = (c << 6) | (next & 0x3FU);
    }
    if (c < least || c > 0x10FFFF || isHighSurrogate(c) || isLowSurrogate(c)) {
        return {kReplacement, 1};
    }
    return {c, length};
}

} // namespace

std::string utf8(const std::filesystem::path& path) {
    const std::wstring& wide = path.native();
    std::string out;
    out.reserve(wide.size());
    for (std::size_t i = 0; i < wide.size(); ++i) {
        char32_t c = wide[i];
        if (isHighSurrogate(c) && i + 1 < wide.size() && isLowSurrogate(wide[i + 1])) {
            c = 0x10000 + ((c - 0xD800) << 10) + (static_cast<char32_t>(wide[i + 1]) - 0xDC00);
            ++i;
        } else if (isHighSurrogate(c) || isLowSurrogate(c)) {
            c = kReplacement;
        }
        appendUtf8(out, c);
    }
    return out;
}

std::string genericUtf8(const std::filesystem::path& path) {
    std::string text = utf8(path);
    std::ranges::replace(text, '\\', '/');
    return text;
}

std::filesystem::path pathFromUtf8(std::string_view text) {
    std::wstring wide;
    wide.reserve(text.size());
    for (std::size_t at = 0; at < text.size();) {
        const auto [c, length] = decodeAt(text, at);
        appendUtf16(wide, c);
        at += length;
    }
    return std::filesystem::path(std::move(wide));
}

#else

std::string utf8(const std::filesystem::path& path) {
    return path.native();
}

std::string genericUtf8(const std::filesystem::path& path) {
    return path.native();
}

std::filesystem::path pathFromUtf8(std::string_view text) {
    return std::filesystem::path(std::string(text));
}

#endif

} // namespace ghostnote::files
