// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/chord_reverse.hpp>
#include <ghostnote/core/midi.hpp>

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <format>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace ghostnote::core {

namespace {

bool isAsciiSpace(char ch) noexcept {
    return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n';
}

bool isGeneralDelimiter(char ch) noexcept {
    return isAsciiSpace(ch) || ch == ',' || ch == '/';
}

std::string_view trimAscii(std::string_view text) noexcept {
    while (!text.empty() && isAsciiSpace(text.front())) {
        text.remove_prefix(1);
    }
    while (!text.empty() && isAsciiSpace(text.back())) {
        text.remove_suffix(1);
    }
    return text;
}

std::expected<int, std::string> parseFretToken(std::string_view token, bool allowDashMute) {
    if (token == "x" || token == "X" || (allowDashMute && token == "-")) {
        return -1;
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

std::string formatCanonicalShape(std::span<const int> relativeFrets) {
    const bool compact = std::ranges::all_of(relativeFrets, [](int f) { return f <= 9; });
    std::string out;
    if (compact) {
        out.reserve(relativeFrets.size());
        for (const int fret : relativeFrets) {
            out.push_back(fret < 0 ? 'x' : static_cast<char>('0' + fret));
        }
        return out;
    }
    for (std::size_t i = 0; i < relativeFrets.size(); ++i) {
        if (i > 0) {
            out.push_back('-');
        }
        out += relativeFrets[i] < 0 ? std::string("x") : std::to_string(relativeFrets[i]);
    }
    return out;
}

bool anyExactCandidate(const ChordMomentIdentification& identification) noexcept {
    return std::ranges::any_of(identification.candidates, &IdentifiedChordCandidate::exact);
}

} // namespace

std::expected<ParsedFretShape, std::string> parseFretShape(std::string_view text,
                                                           std::size_t expectedStrings) {
    if (expectedStrings == 0 || expectedStrings > static_cast<std::size_t>(Tuning::kMaxStrings)) {
        return std::unexpected("unsupported string count");
    }
    text = trimAscii(text);
    if (text.empty()) {
        return std::unexpected("empty fret shape");
    }

    ParsedFretShape parsed;
    parsed.relativeFrets.reserve(expectedStrings);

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

    if (parsed.relativeFrets.size() != expectedStrings) {
        return std::unexpected(std::format("expected {} string entries, got {}", expectedStrings,
                                           parsed.relativeFrets.size()));
    }
    parsed.canonical = formatCanonicalShape(parsed.relativeFrets);
    return parsed;
}

std::expected<ReverseChordSearchResult, std::string>
searchChordFromFretShape(const Tuning& tuning, std::span<const int> relativeFrets, int capo,
                         int maxPhysicalFret, SpellingPreference spelling,
                         const ChordIdentifyOptions& options) {
    const auto stringCount = static_cast<std::size_t>(tuning.stringCount());
    if (relativeFrets.size() != stringCount) {
        return std::unexpected(
            std::format("expected {} string entries, got {}", stringCount, relativeFrets.size()));
    }
    if (capo < 0 || capo > Tuning::kMaxFret) {
        return std::unexpected("capo out of neck range");
    }
    if (maxPhysicalFret < 0) {
        return std::unexpected("max physical fret must be non-negative");
    }
    const int effectiveMaxFret = std::min(maxPhysicalFret, Tuning::kMaxFret);

    ReverseChordSearchResult result;
    result.isKeyboard = false;
    result.capo = capo;
    std::vector<int> normalizedFrets;
    normalizedFrets.reserve(stringCount);
    result.strings.reserve(stringCount);

    std::vector<IdentifiedNote> soundingNotes;
    soundingNotes.reserve(stringCount);

    for (std::size_t i = 0; i < stringCount; ++i) {
        const int stringNumber = tuning.stringCount() - static_cast<int>(i);
        const int rel = relativeFrets[i];
        if (rel < 0) {
            normalizedFrets.push_back(-1);
            result.strings.push_back(ShapeStringPitch{
                .string = stringNumber,
                .relativeFret = -1,
                .physicalFret = -1,
                .pitch = std::nullopt,
                .midi = std::nullopt,
            });
            continue;
        }
        const int physical = capo + rel;
        if (physical > effectiveMaxFret) {
            return std::unexpected(std::format("string {} physical fret {} exceeds maximum {}",
                                               stringNumber, physical, effectiveMaxFret));
        }
        int midi = 0;
        try {
            midi = tuning.midiAt(stringNumber, rel, capo);
        } catch (const std::out_of_range& err) {
            return std::unexpected(err.what());
        }
        const Pitch pitch = Pitch::fromMidi(midi, spelling);
        normalizedFrets.push_back(rel);
        result.strings.push_back(ShapeStringPitch{
            .string = stringNumber,
            .relativeFret = rel,
            .physicalFret = physical,
            .pitch = pitch,
            .midi = midi,
        });
        soundingNotes.push_back(IdentifiedNote{
            .pitch = pitch,
            .midi = midi,
            .pitchClass = midi % kSemitonesPerOctave,
        });
    }

    result.shapeInput = formatCanonicalShape(normalizedFrets);
    if (soundingNotes.empty()) {
        result.silent = true;
        result.hasExactMatch = false;
        return result;
    }

    result.identification = identifyChordFromNotes(soundingNotes, options);
    result.hasExactMatch = anyExactCandidate(result.identification);
    return result;
}

std::expected<ReverseChordSearchResult, std::string>
searchChordFromFretShape(const Tuning& tuning, std::string_view shapeText, int capo,
                         int maxPhysicalFret, SpellingPreference spelling,
                         const ChordIdentifyOptions& options) {
    const auto parsed = parseFretShape(shapeText, static_cast<std::size_t>(tuning.stringCount()));
    if (!parsed) {
        return std::unexpected(parsed.error());
    }
    return searchChordFromFretShape(tuning, parsed->relativeFrets, capo, maxPhysicalFret, spelling,
                                    options);
}

ReverseChordSearchResult searchChordFromKeyboard(std::span<const Pitch> pitches,
                                                 const ChordIdentifyOptions& options) {
    ReverseChordSearchResult result;
    result.isKeyboard = true;
    result.keyboardPitches.assign(pitches.begin(), pitches.end());
    for (std::size_t i = 0; i < pitches.size(); ++i) {
        if (i > 0) {
            result.shapeInput.push_back(' ');
        }
        result.shapeInput += pitches[i].toString();
    }
    if (pitches.empty()) {
        result.silent = true;
        result.hasExactMatch = false;
        return result;
    }
    result.identification = identifyChordFromPitches(pitches, options);
    result.hasExactMatch = anyExactCandidate(result.identification);
    return result;
}

std::expected<ReverseChordSearchResult, std::string>
searchChordFromKeyboardMidi(std::span<const int> midiKeys, SpellingPreference spelling,
                            const ChordIdentifyOptions& options) {
    std::vector<Pitch> pitches;
    pitches.reserve(midiKeys.size());
    for (const int key : midiKeys) {
        if (!isMidi(key)) {
            return std::unexpected(std::format("MIDI key {} out of range (0..127)", key));
        }
        pitches.push_back(Pitch::fromMidi(key, spelling));
    }
    return searchChordFromKeyboard(pitches, options);
}

} // namespace ghostnote::core
