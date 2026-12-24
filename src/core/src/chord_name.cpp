// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/chord_name.hpp>

#include <cstddef>
#include <cstdlib>
#include <utility>

namespace ghostnote::core {

namespace {

constexpr std::string_view kLetters = "CDEFGAB";

constexpr bool isDigit(char ch) noexcept {
    return ch >= '0' && ch <= '9';
}

/// An accidental at the start of `text` as one of the four ways a name writes
/// it ('#', 'b', U+266F, U+266D): +1 or -1, and the bytes it takes; 0 for none.
std::pair<int, std::size_t> accidentalAtStart(std::string_view text) noexcept {
    if (text.starts_with('#')) {
        return {1, 1};
    }
    if (text.starts_with('b')) {
        return {-1, 1};
    }
    if (text.starts_with("\xE2\x99\xAF")) { // U+266F sharp
        return {1, 3};
    }
    if (text.starts_with("\xE2\x99\xAD")) { // U+266D flat
        return {-1, 3};
    }
    return {0, 0};
}

} // namespace

std::optional<ChordPitchRead> readChordPitch(std::string_view text) noexcept {
    const std::size_t index = text.empty() ? std::string_view::npos : kLetters.find(text[0]);
    if (index == std::string_view::npos) {
        return std::nullopt;
    }
    ChordPitchRead read{.pitch = {.step = static_cast<Step>(index), .alter = 0}, .length = 1};
    int kind = 0;
    for (;;) {
        const auto [sign, bytes] = accidentalAtStart(text.substr(read.length));
        if (bytes == 0) {
            return read;
        }
        // One kind of accidental, twice at most: "C#b7" and "C###" are no names.
        if ((kind != 0 && sign != kind) || std::abs(read.pitch.alter) == 2) {
            return std::nullopt;
        }
        kind = sign;
        read.pitch.alter += sign;
        read.length += bytes;
    }
}

std::string normalizeChordSymbols(std::string_view text) {
    std::string out;
    out.reserve(text.size() + 8);
    std::size_t i = 0;
    // "Δ" and "∆" are a major seventh, or "maj" before a number ("Δ9").
    const auto delta = [&](std::size_t bytes) {
        i += bytes;
        out.append(i < text.size() && isDigit(text[i]) ? "maj" : "maj7");
    };
    while (i < text.size()) {
        const std::string_view rest = text.substr(i);
        const char after = rest.size() > 2 ? rest[2] : '\0'; // two letters
        if (rest.starts_with("\xE2\x99\xAF")) {              // U+266F sharp
            out.push_back('#');
            i += 3;
        } else if (rest.starts_with("\xE2\x99\xAD")) { // U+266D flat
            out.push_back('b');
            i += 3;
        } else if (rest.starts_with("\xC2\xB0")) { // U+00B0 degree: diminished
            out.append("dim");
            i += 2;
        } else if (rest.starts_with("\xC3\xB8") || rest.starts_with("\xC3\x98")) {
            // U+00F8, U+00D8 half-diminished, with its seventh ("ø7") or without.
            out.append("m7b5");
            i += (rest.size() > 2 && rest[2] == '7') ? std::size_t{3} : std::size_t{2};
        } else if (rest.starts_with("\xCE\x94")) { // U+0394 Greek capital delta
            delta(2);
        } else if (rest.starts_with("\xE2\x88\x86")) { // U+2206 increment
            delta(3);
        } else if ((rest.starts_with("ma") || rest.starts_with("Ma")) && isDigit(after)) {
            // "ma7" is "maj7"; only before a number, which leaves "maj" and
            // "madd9" alone.
            out.append("maj");
            i += 2;
        } else if (rest.starts_with("mi") && after != 'n' && after != 't') { // not "min", "omit"
            out.push_back('m');
            i += 2;
        } else {
            out.push_back(text[i]);
            ++i;
        }
    }
    return out;
}

std::string ChordPitch::toString() const {
    std::string text(1, kLetters[static_cast<std::size_t>(step)]);
    text.append(static_cast<std::size_t>(std::abs(alter)), alter < 0 ? 'b' : '#');
    return text;
}

std::optional<ChordNameParts> splitChordName(std::string_view name) {
    const auto root = readChordPitch(name);
    if (!root) {
        return std::nullopt;
    }
    ChordNameParts parts{.root = root->pitch, .suffix = name.substr(root->length), .bass = {}};
    if (const std::size_t slash = parts.suffix.rfind('/'); slash != std::string_view::npos) {
        const std::string_view after = parts.suffix.substr(slash + 1);
        if (const auto bass = readChordPitch(after); bass && bass->length == after.size()) {
            parts.bass = bass->pitch;
            parts.suffix = parts.suffix.substr(0, slash);
        }
    }
    return parts;
}

} // namespace ghostnote::core
