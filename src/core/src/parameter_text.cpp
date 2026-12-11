// SPDX-License-Identifier: AGPL-3.0-or-later
// An effect parameter's value as a person types it (ADR-0413).
#include <ghostnote/core/parameter_text.hpp>

#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace ghostnote::core {

namespace {

// `text` in lower case (ASCII), the signs a keyboard or the window writes in
// other ways as plain ones: "∞" as "inf", "−" as "-", "♯" as "#", "♭" as "b";
// without its spaces when `spaces` is false.
std::string normalised(std::string_view text, bool spaces) {
    std::string out;
    out.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) {
        const auto c = static_cast<unsigned char>(text[i]);
        if (c == 0xE2 && i + 2 < text.size()) {
            const auto b = static_cast<unsigned char>(text[i + 1]);
            const auto d = static_cast<unsigned char>(text[i + 2]);
            const char* plain = nullptr;
            if (b == 0x88 && d == 0x9E) {
                plain = "inf";
            } else if (b == 0x88 && d == 0x92) {
                plain = "-";
            } else if (b == 0x99 && d == 0xAF) {
                plain = "#";
            } else if (b == 0x99 && d == 0xAD) {
                plain = "b";
            }
            if (plain != nullptr) {
                out += plain;
                i += 2;
                continue;
            }
        }
        if (c == ' ' || c == '\t' || c == 0xA0) {
            if (spaces) {
                out += ' ';
            }
            continue;
        }
        out += (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : static_cast<char>(c);
    }
    if (spaces) {
        const std::size_t first = out.find_first_not_of(' ');
        const std::size_t last = out.find_last_not_of(' ');
        return first == std::string::npos ? std::string() : out.substr(first, last - first + 1);
    }
    return out;
}

// A number at the start of `text` and the text after it: an optional sign,
// digits, and a point or a comma with more digits; at least one digit. Read
// digit by digit, whatever the locale.
struct Leading {
    double value = 0.0;
    std::string_view rest;
};

std::optional<Leading> leadingNumber(std::string_view text) noexcept {
    std::size_t i = 0;
    double sign = 1.0;
    if (i < text.size() && (text[i] == '-' || text[i] == '+')) {
        sign = text[i] == '-' ? -1.0 : 1.0;
        ++i;
    }
    double value = 0.0;
    bool digits = false;
    while (i < text.size() && text[i] >= '0' && text[i] <= '9') {
        value = (value * 10.0) + static_cast<double>(text[i] - '0');
        digits = true;
        ++i;
    }
    if (i < text.size() && (text[i] == '.' || text[i] == ',')) {
        // A point not followed by a digit belongs to what comes after (a
        // dotted note value never reaches here; "1." is 1).
        ++i;
        double scale = 0.1;
        while (i < text.size() && text[i] >= '0' && text[i] <= '9') {
            value += scale * static_cast<double>(text[i] - '0');
            scale *= 0.1;
            digits = true;
            ++i;
        }
    }
    if (!digits) {
        return std::nullopt;
    }
    return Leading{.value = sign * value, .rest = text.substr(i)};
}

// A number alone, with nothing after it.
std::optional<double> wholeNumber(std::string_view text) noexcept {
    const std::optional<Leading> read = leadingNumber(text);
    if (!read || !read->rest.empty()) {
        return std::nullopt;
    }
    return read->value;
}

// A number followed by one of the `units`, each with the factor it stands
// for; the first unit is the one a bare number is in.
struct Unit {
    std::string_view written;
    double factor = 1.0;
};

std::optional<double> numberIn(std::string_view text, std::span<const Unit> units) noexcept {
    const std::optional<Leading> read = leadingNumber(text);
    if (!read) {
        return std::nullopt;
    }
    for (const Unit& unit : units) {
        if (read->rest == unit.written) {
            return read->value * unit.factor;
        }
    }
    return std::nullopt;
}

// A note value: "1/8", dotted with "." (each dot adding half of what the
// last added), a triplet with "t", as whole notes.
std::optional<double> noteValue(std::string_view text) noexcept {
    const std::size_t slash = text.find('/');
    if (slash == std::string_view::npos) {
        return std::nullopt;
    }
    const std::optional<double> top = wholeNumber(text.substr(0, slash));
    std::string_view below = text.substr(slash + 1);
    std::size_t digits = 0;
    while (digits < below.size() && below[digits] >= '0' && below[digits] <= '9') {
        ++digits;
    }
    const std::optional<double> bottom = wholeNumber(below.substr(0, digits));
    if (!top || !bottom || *top <= 0.0 || *bottom <= 0.0) {
        return std::nullopt;
    }
    double whole = *top / *bottom;
    const std::string_view mark = below.substr(digits);
    if (mark == "t") {
        return whole * 2.0 / 3.0;
    }
    double added = whole;
    for (const char c : mark) {
        if (c != '.') {
            return std::nullopt;
        }
        added *= 0.5;
        whole += added;
    }
    return whole;
}

// A note name with an optional sharp or flat and octave ("a4", "c#3",
// "bb2", "e-1"; octave 4 when none) as its pitch in Hz, A4 at `a4`.
std::optional<double> noteFrequency(std::string_view text, double a4) noexcept {
    static constexpr std::string_view kNames = "cdefgab";
    static constexpr std::array kSteps = {0, 2, 4, 5, 7, 9, 11};
    if (text.empty()) {
        return std::nullopt;
    }
    const std::size_t name = kNames.find(text.front());
    if (name == std::string_view::npos) {
        return std::nullopt;
    }
    int semitone = kSteps.at(name);
    std::string_view rest = text.substr(1);
    if (!rest.empty() && (rest.front() == '#' || rest.front() == 'b')) {
        semitone += rest.front() == '#' ? 1 : -1;
        rest.remove_prefix(1);
    }
    double octave = 4.0;
    if (!rest.empty()) {
        const std::optional<double> written = wholeNumber(rest);
        if (!written || *written != std::floor(*written) ||
            rest.find_first_of(".,") != std::string_view::npos) {
            return std::nullopt;
        }
        octave = *written;
    }
    const double midi = ((octave + 1.0) * 12.0) + static_cast<double>(semitone);
    return a4 * std::exp2((midi - 69.0) / 12.0);
}

std::optional<double> onOrOff(std::string_view text) noexcept {
    for (const std::string_view on : {"on", "1", "yes", "true"}) {
        if (text == on) {
            return 1.0;
        }
    }
    for (const std::string_view off : {"off", "0", "no", "false"}) {
        if (text == off) {
            return 0.0;
        }
    }
    return std::nullopt;
}

std::optional<double> choiceOf(const EffectParameter& parameter, std::string_view spaced) {
    for (std::size_t c = 0; c < parameter.choices.size(); ++c) {
        if (normalised(parameter.choices[c], true) == spaced) {
            return static_cast<double>(c);
        }
    }
    const std::optional<double> place = wholeNumber(spaced);
    if (place && *place >= 0.0 && *place == std::floor(*place) &&
        *place < static_cast<double>(parameter.choices.size())) {
        return *place;
    }
    return std::nullopt;
}

} // namespace

std::optional<double> parseParameterValue(const EffectParameter& parameter, std::string_view text,
                                          const ValueReading& reading) {
    const std::string spaced = normalised(text, true);
    if (spaced.empty()) {
        return std::nullopt;
    }
    if (parameter.unit == ParameterUnit::Choice) {
        return choiceOf(parameter, spaced);
    }
    const std::string word = normalised(text, false);
    switch (parameter.unit) {
    case ParameterUnit::Decibels: {
        static constexpr std::array kUnits = {Unit{"", 1.0}, Unit{"db", 1.0}};
        return numberIn(word, kUnits);
    }
    case ParameterUnit::Percent: {
        static constexpr std::array kUnits = {Unit{"", 1.0}, Unit{"%", 1.0}};
        return numberIn(word, kUnits);
    }
    case ParameterUnit::Semitones: {
        static constexpr std::array kUnits = {Unit{"", 1.0}, Unit{"st", 1.0}, Unit{"oct", 12.0}};
        return numberIn(word, kUnits);
    }
    case ParameterUnit::Switch:
        return onOrOff(word);
    case ParameterUnit::Hertz: {
        if ((word == "off" || word == "none") && parameter.min == 0.0) {
            return 0.0;
        }
        if (const std::optional<double> note = noteFrequency(word, reading.a4)) {
            return note;
        }
        static constexpr std::array kUnits = {Unit{"", 1.0}, Unit{"hz", 1.0}, Unit{"k", 1000.0},
                                              Unit{"khz", 1000.0}};
        return numberIn(word, kUnits);
    }
    case ParameterUnit::Quality: {
        const std::string_view number =
            word.starts_with('q') ? std::string_view(word).substr(1) : std::string_view(word);
        return wholeNumber(number);
    }
    case ParameterUnit::Milliseconds:
    case ParameterUnit::Seconds: {
        const bool inMs = parameter.unit == ParameterUnit::Milliseconds;
        if (const std::optional<double> whole = noteValue(word)) {
            return *whole * reading.secondsPerWhole * (inMs ? 1000.0 : 1.0);
        }
        const std::array units = inMs
                                     ? std::array{Unit{"", 1.0}, Unit{"ms", 1.0}, Unit{"s", 1000.0}}
                                     : std::array{Unit{"", 1.0}, Unit{"s", 1.0}, Unit{"ms", 0.001}};
        return numberIn(word, units);
    }
    case ParameterUnit::Ratio: {
        if (word == "inf" || word == "inf:1" || word == "+inf" || word == "infinity") {
            return std::numeric_limits<double>::infinity();
        }
        static constexpr std::array kUnits = {Unit{"", 1.0}, Unit{":1", 1.0}};
        return numberIn(word, kUnits);
    }
    case ParameterUnit::Choice:
        break;
    }
    return std::nullopt;
}

} // namespace ghostnote::core
