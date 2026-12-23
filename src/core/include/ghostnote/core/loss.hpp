// SPDX-License-Identifier: AGPL-3.0-or-later
// What reading or writing a file lost, as facts: the English phrase that names
// it, the values that go in the phrase and where it happened, so that a window
// can word it in another language and the command line in English.
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ghostnote::core {

/// Where the first instance of a loss happened (0-based index).
struct LossPlace {
    enum class Kind : std::uint8_t { None, Measure, Line, Track };

    Kind kind = Kind::None;
    std::size_t index = 0;

    [[nodiscard]] static constexpr LossPlace none() noexcept { return {}; }
    [[nodiscard]] static constexpr LossPlace atMeasure(std::size_t measure) noexcept {
        return {.kind = Kind::Measure, .index = measure};
    }
    [[nodiscard]] static constexpr LossPlace atLine(std::size_t line) noexcept {
        return {.kind = Kind::Line, .index = line};
    }
    [[nodiscard]] static constexpr LossPlace atTrack(std::size_t track) noexcept {
        return {.kind = Kind::Track, .index = track};
    }

    friend bool operator==(const LossPlace&, const LossPlace&) = default;
};

/// One thing lost or changed.
struct Loss {
    /// A part, track or place in the file, or empty for the whole of it.
    std::string who{};
    /// The English phrase, which is also the key of its translations. It views
    /// static text, with `{}` for each of `args`.
    std::string_view what{};
    std::vector<std::string> args{};
    LossPlace first{};
    std::size_t count = 1;

    friend bool operator==(const Loss&, const Loss&) = default;
};

/// A sound a song template asks for and this computer does not have.
inline constexpr std::string_view kMissingSoundPhrase = "Missing optional sound: {}";

/// Where a loss happened, after its phrase: once in a place, or several times,
/// the first of them there.
inline constexpr std::string_view kLossTimes = " ({} times)";
inline constexpr std::string_view kLossInMeasure = " (measure {})";
inline constexpr std::string_view kLossFirstInMeasure = " ({} times, first in measure {})";
inline constexpr std::string_view kLossOnLine = " (line {})";
inline constexpr std::string_view kLossFirstOnLine = " ({} times, first on line {})";
inline constexpr std::string_view kLossInTrack = " (track {})";
inline constexpr std::string_view kLossFirstInTrack = " ({} times, first in track {})";

/// `phrase` with each `{}` replaced by the next of `args`; a `{}` beyond them
/// stays.
[[nodiscard]] inline std::string fillPhrase(std::string_view phrase,
                                            std::span<const std::string> args) {
    std::string filled;
    std::size_t from = 0;
    for (const std::string& arg : args) {
        const std::size_t at = phrase.find("{}", from);
        if (at == std::string_view::npos) {
            break;
        }
        filled.append(phrase.substr(from, at - from)).append(arg);
        from = at + 2;
    }
    filled.append(phrase.substr(from));
    return filled;
}

/// The phrase of where `loss` happened and the values that go in it; empty for
/// one loss with no place.
struct LossWhere {
    std::string_view phrase{};
    std::vector<std::string> args{};
};

[[nodiscard]] inline LossWhere whereOf(const Loss& loss) {
    const bool once = loss.count == 1;
    std::string_view phrase;
    switch (loss.first.kind) {
    case LossPlace::Kind::None:
        return once ? LossWhere{}
                    : LossWhere{.phrase = kLossTimes, .args = {std::to_string(loss.count)}};
    case LossPlace::Kind::Measure:
        phrase = once ? kLossInMeasure : kLossFirstInMeasure;
        break;
    case LossPlace::Kind::Line:
        phrase = once ? kLossOnLine : kLossFirstOnLine;
        break;
    case LossPlace::Kind::Track:
        phrase = once ? kLossInTrack : kLossFirstInTrack;
        break;
    }
    LossWhere where{.phrase = phrase, .args = {}};
    if (!once) {
        where.args.push_back(std::to_string(loss.count));
    }
    where.args.push_back(std::to_string(loss.first.index + 1));
    return where;
}

/// The English sentence: "Part: feature (measure N)", "Part: feature (K times,
/// first in measure N)", likewise for lines and tracks, or without a place
/// "Part: feature" or "Part: feature (K times)".
[[nodiscard]] inline std::string toString(const Loss& loss) {
    std::string sentence;
    if (!loss.who.empty()) {
        sentence.append(loss.who).append(": ");
    }
    sentence.append(fillPhrase(loss.what, loss.args));
    const LossWhere where = whereOf(loss);
    sentence.append(fillPhrase(where.phrase, where.args));
    return sentence;
}

/// The sentences of `losses`, in order.
[[nodiscard]] inline std::vector<std::string> toStrings(std::span<const Loss> losses) {
    std::vector<std::string> sentences;
    sentences.reserve(losses.size());
    for (const Loss& loss : losses) {
        sentences.push_back(toString(loss));
    }
    return sentences;
}

} // namespace ghostnote::core
