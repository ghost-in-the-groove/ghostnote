// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/ascii.hpp>
#include <ghostnote/core/fret_shape.hpp>
#include <ghostnote/core/tuning.hpp>

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <format>
#include <system_error>
#include <utility>
#include <vector>

namespace ghostnote::core {

namespace {

bool isGeneralDelimiter(char ch) noexcept {
    return isAsciiSpace(ch) || ch == ',' || ch == '/';
}

std::expected<int, std::string> parseFretToken(std::string_view token, bool allowDashMute) {
    if (token == "x" || token == "X" || (allowDashMute && token == "-")) {
        return -1;
    }
    if (token.empty()) {
        return std::unexpected("empty fret token");
    }
    int fret = 0;
    const auto* begin = token.data();
    const auto* end = token.data() + token.size();
    const auto [ptr, ec] = std::from_chars(begin, end, fret, 10);
    if (ec != std::errc{} || ptr != end || fret < 0 || fret > Tuning::kMaxFret) {
        return std::unexpected(std::format("invalid fret token '{}'", token));
    }
    return fret;
}

} // namespace

std::string formatFretShape(std::span<const int> relativeFrets) {
    if (relativeFrets.empty()) {
        return {};
    }
    bool compact = true;
    for (const int fret : relativeFrets) {
        if (fret > 9 || fret < -1) {
            compact = false;
            break;
        }
    }
    std::string text;
    if (compact) {
        text.reserve(relativeFrets.size());
    }
    for (auto it = relativeFrets.rbegin(); it != relativeFrets.rend(); ++it) {
        if (!compact && !text.empty()) {
            text.push_back('-');
        }
        const int fret = *it;
        if (fret < 0) {
            text.push_back('x');
        } else if (compact) {
            text.push_back(static_cast<char>('0' + fret));
        } else {
            text += std::to_string(fret);
        }
    }
    return text;
}

std::expected<FretShape, std::string> parseCanonicalFretShape(std::string_view text,
                                                              std::optional<int> expectedStrings) {
    if (expectedStrings && (*expectedStrings < 1 || *expectedStrings > Tuning::kMaxStrings)) {
        return std::unexpected("unsupported string count");
    }
    text = trimAscii(text);
    if (text.empty()) {
        return std::unexpected("empty fret shape");
    }

    FretShape parsed;
    if (expectedStrings) {
        parsed.relativeFrets.reserve(static_cast<std::size_t>(*expectedStrings));
    }

    const bool hasGeneralDelim = std::ranges::any_of(text, isGeneralDelimiter);
    const bool hasDash = text.find('-') != std::string_view::npos;

    if (hasGeneralDelim) {
        std::size_t pos = 0;
        while (pos < text.size()) {
            while (pos < text.size() && isGeneralDelimiter(text[pos])) {
                ++pos;
            }
            if (pos >= text.size()) {
                break;
            }
            const std::size_t start = pos;
            while (pos < text.size() && !isGeneralDelimiter(text[pos])) {
                ++pos;
            }
            const auto value = parseFretToken(text.substr(start, pos - start), true);
            if (!value) {
                return std::unexpected(value.error());
            }
            parsed.relativeFrets.push_back(*value);
        }
    } else if (hasDash) {
        std::size_t start = 0;
        while (start <= text.size()) {
            const std::size_t dash = text.find('-', start);
            const std::string_view token = dash == std::string_view::npos
                                               ? text.substr(start)
                                               : text.substr(start, dash - start);
            if (token.empty()) {
                return std::unexpected("empty fret token in dash-delimited shape");
            }
            const auto value = parseFretToken(token, false);
            if (!value) {
                return std::unexpected(value.error());
            }
            parsed.relativeFrets.push_back(*value);
            if (dash == std::string_view::npos) {
                break;
            }
            start = dash + 1;
        }
    } else {
        parsed.relativeFrets.reserve(text.size());
        for (const char ch : text) {
            if (ch == 'x' || ch == 'X') {
                parsed.relativeFrets.push_back(-1);
            } else if (ch >= '0' && ch <= '9') {
                parsed.relativeFrets.push_back(ch - '0');
            } else {
                return std::unexpected(std::format("invalid character '{}' in compact shape", ch));
            }
        }
    }

    const int count = static_cast<int>(parsed.relativeFrets.size());
    if (expectedStrings) {
        if (count != *expectedStrings) {
            return std::unexpected(
                std::format("expected {} string entries, got {}", *expectedStrings, count));
        }
    } else if (count < 1 || count > Tuning::kMaxStrings) {
        return std::unexpected(std::format("unsupported string count {}", count));
    }

    // Input notation runs low-to-high (string N down to string 1); store string 1 first.
    std::ranges::reverse(parsed.relativeFrets);
    parsed.canonical = formatFretShape(parsed.relativeFrets);
    return parsed;
}

std::optional<ChordDiagramError> validateDiagramFrets(std::span<const int> relativeFrets,
                                                      std::optional<int> expectedStrings) noexcept {
    if (relativeFrets.empty() ||
        relativeFrets.size() > static_cast<std::size_t>(Tuning::kMaxStrings)) {
        return ChordDiagramError{
            .issue = ChordDiagramIssue::EmptyOrTooManyStrings,
            .value = static_cast<int>(relativeFrets.size()),
        };
    }
    if (expectedStrings && static_cast<int>(relativeFrets.size()) != *expectedStrings) {
        return ChordDiagramError{
            .issue = ChordDiagramIssue::StringCountMismatch,
            .value = static_cast<int>(relativeFrets.size()),
            .expected = *expectedStrings,
        };
    }
    bool anySounding = false;
    for (const int fret : relativeFrets) {
        if (fret < ChordDiagram::kMuted || fret > Tuning::kMaxFret) {
            return ChordDiagramError{
                .issue = ChordDiagramIssue::FretOutOfRange,
                .value = fret,
            };
        }
        if (fret >= 0) {
            anySounding = true;
        }
    }
    if (!anySounding) {
        return ChordDiagramError{.issue = ChordDiagramIssue::AllMuted};
    }
    return std::nullopt;
}

std::optional<ChordDiagramError> validateDiagramBaseFret(std::span<const std::int8_t> frets,
                                                         int baseFret) noexcept {
    if (baseFret < 1 || baseFret > Tuning::kMaxFret) {
        return ChordDiagramError{
            .issue = ChordDiagramIssue::BaseFretOutOfRange,
            .value = baseFret,
        };
    }
    for (const std::int8_t fret : frets) {
        if (fret > 0 && fret < baseFret) {
            return ChordDiagramError{
                .issue = ChordDiagramIssue::StoppedFretBelowBaseFret,
                .value = fret,
                .expected = baseFret,
            };
        }
    }
    return std::nullopt;
}

std::expected<ChordDiagram, ChordDiagramError> buildChordDiagram(std::span<const int> relativeFrets,
                                                                 std::optional<int> expectedStrings,
                                                                 std::optional<int> baseFret) {
    if (const auto err = validateDiagramFrets(relativeFrets, expectedStrings)) {
        return std::unexpected(*err);
    }
    std::vector<std::int8_t> frets;
    frets.reserve(relativeFrets.size());
    for (const int fret : relativeFrets) {
        frets.push_back(static_cast<std::int8_t>(fret));
    }
    ChordDiagram diagram = ChordDiagram::ofFrets(std::move(frets));
    if (baseFret) {
        if (const auto err = validateDiagramBaseFret(diagram.frets, *baseFret)) {
            return std::unexpected(*err);
        }
        diagram.firstFret = static_cast<std::uint8_t>(*baseFret);
    }
    return diagram;
}

} // namespace ghostnote::core
