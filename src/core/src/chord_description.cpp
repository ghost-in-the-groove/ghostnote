// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/chord_description.hpp>
#include <ghostnote/core/midi.hpp>
#include <ghostnote/core/pitch.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdlib>
#include <ranges>
#include <tuple>
#include <utility>

namespace ghostnote::core {

namespace {

constexpr std::string_view kStepLetters = "CDEFGAB";
constexpr std::array<int, 7> kNaturalSemitones{0, 2, 4, 5, 7, 9, 11};

constexpr int positiveMod(int value, int modulus) noexcept {
    const int rem = value % modulus;
    return rem < 0 ? rem + modulus : rem;
}

constexpr int pitchClassOf(const ChordPitch& pitch) noexcept {
    return positiveMod(kNaturalSemitones[static_cast<std::size_t>(pitch.step)] + pitch.alter,
                       kSemitonesPerOctave);
}

constexpr bool isAsciiDigit(char ch) noexcept {
    return ch >= '0' && ch <= '9';
}

constexpr bool isAsciiSpace(char ch) noexcept {
    return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n';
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

// Normalizes UTF-8 music symbols (#/sharp, b/flat, degree, half-diminished, delta)
// into ASCII tokens so splitChordName() and the suffix parser share one representation.
std::string normalizeChordText(std::string_view text) {
    std::string out;
    out.reserve(text.size() + 8);
    std::size_t i = 0;
    while (i < text.size()) {
        const std::string_view rest = text.substr(i);
        if (rest.starts_with("\xE2\x99\xAF")) { // U+266F sharp
            out.push_back('#');
            i += 3;
        } else if (rest.starts_with("\xE2\x99\xAD")) { // U+266D flat
            out.push_back('b');
            i += 3;
        } else if (rest.starts_with("\xC2\xB0")) { // U+00B0 degree (dim)
            out.append("dim");
            i += 2;
        } else if (rest.starts_with("\xC3\xB8"
                                    "7") ||
                   rest.starts_with("\xC3\x98"
                                    "7")) { // half-diminished with 7
            out.append("m7b5");
            i += 3;
        } else if (rest.starts_with("\xC3\xB8") ||
                   rest.starts_with("\xC3\x98")) { // half-diminished
            out.append("m7b5");
            i += 2;
        } else if (rest.starts_with("\xCE\x94")) { // U+0394 Greek capital delta
            i += 2;
            if (i < text.size() && isAsciiDigit(text[i])) {
                out.append("maj");
            } else {
                out.append("maj7");
            }
        } else if (rest.starts_with("\xE2\x88\x86")) { // U+2206 increment (delta)
            i += 3;
            if (i < text.size() && isAsciiDigit(text[i])) {
                out.append("maj");
            } else {
                out.append("maj7");
            }
        } else {
            out.push_back(text[i]);
            ++i;
        }
    }
    return out;
}

// Checks whether `text` starts with an ASCII chord pitch (A..G + up to 2 unmixed '#' or 'b')
// and returns the number of characters consumed when valid.
std::optional<std::size_t> validPitchLength(std::string_view text) noexcept {
    if (text.empty() || kStepLetters.find(text[0]) == std::string_view::npos) {
        return std::nullopt;
    }
    std::size_t pos = 1;
    char kind = '\0';
    while (pos < text.size() && (text[pos] == '#' || text[pos] == 'b')) {
        if (kind == '\0') {
            kind = text[pos];
        } else if (text[pos] != kind) {
            return std::nullopt; // mixed sharps and flats
        }
        ++pos;
        if (pos - 1 > std::size_t{2}) {
            return std::nullopt; // triple or more accidentals
        }
    }
    return pos;
}

// Collapses spaces directly around a trailing slash-bass separator (e.g. "C / E" -> "C/E")
// without disturbing "C6/9".
std::string normalizeSlashSpacing(std::string text) {
    const std::size_t slash = text.rfind('/');
    if (slash == std::string::npos) {
        return text;
    }
    const std::string_view after = trimAscii(std::string_view(text).substr(slash + 1));
    const auto len = validPitchLength(after);
    if (!len || *len != after.size()) {
        return text;
    }
    std::size_t beforeEnd = slash;
    while (beforeEnd > 0 && isAsciiSpace(text[beforeEnd - 1])) {
        --beforeEnd;
    }
    std::string compact;
    compact.reserve(beforeEnd + 1 + after.size());
    compact.append(text, 0, beforeEnd);
    compact.push_back('/');
    compact.append(after);
    return compact;
}

void addUniqueExtension(std::vector<int>& extensions, int degree) {
    if (std::ranges::find(extensions, degree) == extensions.end()) {
        extensions.push_back(degree);
    }
}

void addUniqueOmission(std::vector<int>& omissions, int degree) {
    if (std::ranges::find(omissions, degree) == omissions.end()) {
        omissions.push_back(degree);
    }
}

void addUniqueInterval(std::vector<ChordInterval>& list, ChordInterval interval) {
    if (std::ranges::find(list, interval) == list.end()) {
        list.push_back(interval);
    }
}

bool hasAltSet(const std::vector<ChordInterval>& alterations) noexcept {
    if (alterations.size() != 4) {
        return false;
    }
    constexpr std::array<ChordInterval, 4> kAlt{{
        {5, -1},
        {5, 1},
        {9, -1},
        {9, 1},
    }};
    return std::ranges::all_of(kAlt, [&](const ChordInterval& target) {
        return std::ranges::find(alterations, target) != alterations.end();
    });
}

bool matchAt(std::string_view text, std::size_t pos, std::string_view token) noexcept {
    return text.substr(pos).starts_with(token);
}

bool matchNotFollowedByDigit(std::string_view text, std::size_t pos,
                             std::string_view token) noexcept {
    if (!matchAt(text, pos, token)) {
        return false;
    }
    const std::size_t next = pos + token.size();
    return next >= text.size() || !isAsciiDigit(text[next]);
}

bool consumeAt(std::string_view text, std::size_t& pos, std::string_view token) noexcept {
    if (!matchAt(text, pos, token)) {
        return false;
    }
    pos += token.size();
    return true;
}

bool consumeNotFollowedByDigit(std::string_view text, std::size_t& pos,
                               std::string_view token) noexcept {
    if (!matchNotFollowedByDigit(text, pos, token)) {
        return false;
    }
    pos += token.size();
    return true;
}

std::optional<int> consumeDegreeFromList(std::string_view text, std::size_t& pos,
                                         std::span<const int> allowed) noexcept {
    for (const int deg : allowed) {
        const std::string_view token = [deg]() -> std::string_view {
            switch (deg) {
            case 13:
                return "13";
            case 11:
                return "11";
            case 9:
                return "9";
            case 7:
                return "7";
            case 6:
                return "6";
            case 5:
                return "5";
            case 4:
                return "4";
            case 3:
                return "3";
            case 2:
                return "2";
            default:
                return "";
            }
        }();
        if (!token.empty() && consumeNotFollowedByDigit(text, pos, token)) {
            return deg;
        }
    }
    return std::nullopt;
}

struct ModifierState {
    bool sawAlt = false;
    bool sawTrailingPlus = false;
};

bool parseOneModifier(std::string_view suffix, std::size_t& pos, bool inParens,
                      ChordDescription& desc, ModifierState& state) {
    if (consumeAt(suffix, pos, "alt")) {
        if (state.sawAlt || desc.quality != ChordQuality::Major) {
            return false;
        }
        if (desc.seventh == ChordSeventh::None) {
            desc.seventh = ChordSeventh::Minor7;
        }
        addUniqueInterval(desc.alterations, {5, -1});
        addUniqueInterval(desc.alterations, {5, 1});
        addUniqueInterval(desc.alterations, {9, -1});
        addUniqueInterval(desc.alterations, {9, 1});
        state.sawAlt = true;
        return true;
    }

    if (consumeAt(suffix, pos, "add")) {
        int alter = 0;
        if (pos < suffix.size()) {
            if (suffix[pos] == '#') {
                alter = 1;
                ++pos;
            } else if (suffix[pos] == 'b') {
                alter = -1;
                ++pos;
            }
        }
        static constexpr std::array<int, 6> kAddDegrees{13, 11, 9, 6, 4, 2};
        const std::optional<int> deg = consumeDegreeFromList(suffix, pos, kAddDegrees);
        if (!deg) {
            return false;
        }
        addUniqueInterval(desc.addedTones, {*deg, alter});
        return true;
    }

    if (consumeAt(suffix, pos, "no") || consumeAt(suffix, pos, "omit")) {
        static constexpr std::array<int, 2> kOmitDegrees{5, 3};
        const std::optional<int> deg = consumeDegreeFromList(suffix, pos, kOmitDegrees);
        if (!deg) {
            return false;
        }
        addUniqueOmission(desc.omissions, *deg);
        return true;
    }

    if (pos < suffix.size() &&
        (suffix[pos] == '#' || suffix[pos] == '+' || suffix[pos] == 'b' || suffix[pos] == '-')) {
        const char sign = suffix[pos];
        const int alter = (sign == '#' || sign == '+') ? 1 : -1;
        std::size_t probe = pos + 1;
        static constexpr std::array<int, 4> kAlterDegrees{13, 11, 9, 5};
        if (const std::optional<int> deg = consumeDegreeFromList(suffix, probe, kAlterDegrees)) {
            pos = probe;
            addUniqueInterval(desc.alterations, {*deg, alter});
            return true;
        }
        if (sign == '+' && !state.sawTrailingPlus && desc.quality == ChordQuality::Major &&
            desc.seventh != ChordSeventh::None &&
            (probe >= suffix.size() || !isAsciiDigit(suffix[probe]))) {
            pos = probe;
            addUniqueInterval(desc.alterations, {5, 1});
            state.sawTrailingPlus = true;
            return true;
        }
        return false;
    }

    if (inParens && desc.seventh != ChordSeventh::None) {
        static constexpr std::array<int, 4> kParenExtDegrees{13, 11, 9, 6};
        if (const std::optional<int> deg = consumeDegreeFromList(suffix, pos, kParenExtDegrees)) {
            if (*deg == 9 && desc.extensions.empty()) {
                addUniqueExtension(desc.extensions, 9);
            } else if (*deg == 11 && desc.extensions == std::vector<int>{9}) {
                addUniqueExtension(desc.extensions, 11);
            } else if (*deg == 13 && desc.extensions == std::vector<int>{9, 11}) {
                addUniqueExtension(desc.extensions, 13);
            } else {
                addUniqueInterval(desc.addedTones, {*deg, 0});
            }
            return true;
        }
    }

    return false;
}

bool parseSuffix(std::string_view suffix, ChordDescription& desc) {
    std::size_t pos = 0;
    const auto skipSpaces = [&]() {
        while (pos < suffix.size() && isAsciiSpace(suffix[pos])) {
            ++pos;
        }
    };

    skipSpaces();
    bool sawMajWord = false;

    // 1. Optional core quality prefix.
    if (consumeNotFollowedByDigit(suffix, pos, "5")) {
        desc.quality = ChordQuality::Power;
    } else if (consumeAt(suffix, pos, "dim") || consumeAt(suffix, pos, "DIM")) {
        desc.quality = ChordQuality::Diminished;
    } else if (suffix.substr(pos) == "o" || matchAt(suffix, pos, "o7") ||
               matchAt(suffix, pos, "o(") || matchAt(suffix, pos, "omaj") ||
               matchAt(suffix, pos, "oMaj") || matchAt(suffix, pos, "oM")) {
        ++pos;
        desc.quality = ChordQuality::Diminished;
    } else if (consumeAt(suffix, pos, "aug") || consumeAt(suffix, pos, "AUG") ||
               consumeAt(suffix, pos, "+")) {
        desc.quality = ChordQuality::Augmented;
    } else if (consumeAt(suffix, pos, "sus4")) {
        desc.quality = ChordQuality::Suspended4;
    } else if (consumeAt(suffix, pos, "sus2")) {
        desc.quality = ChordQuality::Suspended2;
    } else if (consumeAt(suffix, pos, "sus")) {
        desc.quality = ChordQuality::Suspended4;
    } else if (consumeAt(suffix, pos, "min") || consumeAt(suffix, pos, "Min") ||
               consumeAt(suffix, pos, "MIN") || consumeAt(suffix, pos, "-") ||
               (!matchAt(suffix, pos, "maj") && !matchAt(suffix, pos, "Maj") &&
                !matchAt(suffix, pos, "MAJ") && consumeAt(suffix, pos, "m"))) {
        desc.quality = ChordQuality::Minor;
    } else if (!matchNotFollowedByDigit(suffix, pos, "maj13") &&
               !matchNotFollowedByDigit(suffix, pos, "Maj13") &&
               !matchNotFollowedByDigit(suffix, pos, "MAJ13") &&
               !matchNotFollowedByDigit(suffix, pos, "M13") &&
               !matchNotFollowedByDigit(suffix, pos, "maj11") &&
               !matchNotFollowedByDigit(suffix, pos, "Maj11") &&
               !matchNotFollowedByDigit(suffix, pos, "MAJ11") &&
               !matchNotFollowedByDigit(suffix, pos, "M11") &&
               !matchNotFollowedByDigit(suffix, pos, "maj9") &&
               !matchNotFollowedByDigit(suffix, pos, "Maj9") &&
               !matchNotFollowedByDigit(suffix, pos, "MAJ9") &&
               !matchNotFollowedByDigit(suffix, pos, "M9") &&
               !matchNotFollowedByDigit(suffix, pos, "maj7") &&
               !matchNotFollowedByDigit(suffix, pos, "Maj7") &&
               !matchNotFollowedByDigit(suffix, pos, "MAJ7") &&
               !matchNotFollowedByDigit(suffix, pos, "M7") &&
               (consumeAt(suffix, pos, "maj") || consumeAt(suffix, pos, "Maj") ||
                consumeAt(suffix, pos, "MAJ") || consumeAt(suffix, pos, "M"))) {
        desc.quality = ChordQuality::Major;
        sawMajWord = true;
    }

    skipSpaces();

    // 2. Seventh, sixth, or extended stack.
    if (desc.quality != ChordQuality::Power) {
        const auto consumeParenMaj = [&](std::string_view token, int highestExt) -> bool {
            if (sawMajWord) {
                return false;
            }
            if (!consumeAt(suffix, pos, token)) {
                return false;
            }
            desc.seventh = ChordSeventh::Major7;
            if (highestExt >= 9) {
                addUniqueExtension(desc.extensions, 9);
            }
            if (highestExt >= 11) {
                addUniqueExtension(desc.extensions, 11);
            }
            if (highestExt >= 13) {
                addUniqueExtension(desc.extensions, 13);
            }
            return true;
        };

        const auto consumeMajExt = [&](std::string_view prefix, int highestExt) -> bool {
            if (sawMajWord || !consumeNotFollowedByDigit(suffix, pos, prefix)) {
                return false;
            }
            desc.seventh = ChordSeventh::Major7;
            if (highestExt >= 9) {
                addUniqueExtension(desc.extensions, 9);
            }
            if (highestExt >= 11) {
                addUniqueExtension(desc.extensions, 11);
            }
            if (highestExt >= 13) {
                addUniqueExtension(desc.extensions, 13);
            }
            return true;
        };

        if (consumeParenMaj("(maj13)", 13) || consumeParenMaj("(Maj13)", 13) ||
            consumeParenMaj("(M13)", 13) || consumeParenMaj("(maj11)", 11) ||
            consumeParenMaj("(Maj11)", 11) || consumeParenMaj("(M11)", 11) ||
            consumeParenMaj("(maj9)", 9) || consumeParenMaj("(Maj9)", 9) ||
            consumeParenMaj("(M9)", 9) || consumeParenMaj("(maj7)", 0) ||
            consumeParenMaj("(Maj7)", 0) || consumeParenMaj("(M7)", 0)) {
        } else if (consumeMajExt("maj13", 13) || consumeMajExt("Maj13", 13) ||
                   consumeMajExt("MAJ13", 13) || consumeMajExt("M13", 13) ||
                   consumeMajExt("maj11", 11) || consumeMajExt("Maj11", 11) ||
                   consumeMajExt("MAJ11", 11) || consumeMajExt("M11", 11) ||
                   consumeMajExt("maj9", 9) || consumeMajExt("Maj9", 9) ||
                   consumeMajExt("MAJ9", 9) || consumeMajExt("M9", 9) || consumeMajExt("maj7", 0) ||
                   consumeMajExt("Maj7", 0) || consumeMajExt("MAJ7", 0) || consumeMajExt("M7", 0)) {
        } else if (consumeNotFollowedByDigit(suffix, pos, "6/9") ||
                   consumeNotFollowedByDigit(suffix, pos, "69")) {
            desc.hasSixth = true;
            addUniqueExtension(desc.extensions, 9);
        } else if (consumeNotFollowedByDigit(suffix, pos, "6")) {
            desc.hasSixth = true;
        } else if (!sawMajWord && consumeNotFollowedByDigit(suffix, pos, "13")) {
            desc.seventh = ChordSeventh::Minor7;
            addUniqueExtension(desc.extensions, 9);
            addUniqueExtension(desc.extensions, 11);
            addUniqueExtension(desc.extensions, 13);
        } else if (!sawMajWord && consumeNotFollowedByDigit(suffix, pos, "11")) {
            desc.seventh = ChordSeventh::Minor7;
            addUniqueExtension(desc.extensions, 9);
            addUniqueExtension(desc.extensions, 11);
        } else if (!sawMajWord && consumeNotFollowedByDigit(suffix, pos, "9")) {
            desc.seventh = ChordSeventh::Minor7;
            addUniqueExtension(desc.extensions, 9);
        } else if (!sawMajWord && consumeNotFollowedByDigit(suffix, pos, "7")) {
            desc.seventh = desc.quality == ChordQuality::Diminished ? ChordSeventh::Diminished7
                                                                    : ChordSeventh::Minor7;
        }
    }

    skipSpaces();

    // 3. Optional trailing suspension (e.g. 7sus4, 9sus4, maj7sus4, 7sus, 7sus2).
    if (desc.quality == ChordQuality::Major && !sawMajWord) {
        if (consumeAt(suffix, pos, "sus4")) {
            desc.quality = ChordQuality::Suspended4;
        } else if (consumeAt(suffix, pos, "sus2")) {
            desc.quality = ChordQuality::Suspended2;
        } else if (consumeAt(suffix, pos, "sus")) {
            desc.quality = ChordQuality::Suspended4;
        }
    }

    // 4. Stacked and/or parenthesised modifiers (alterations, add, omissions, alt).
    ModifierState modState;
    while (pos < suffix.size()) {
        skipSpaces();
        if (pos >= suffix.size()) {
            break;
        }
        if (suffix[pos] == '(') {
            ++pos;
            skipSpaces();
            if (pos >= suffix.size() || suffix[pos] == ')') {
                return false;
            }
            while (true) {
                skipSpaces();
                if (!parseOneModifier(suffix, pos, true, desc, modState)) {
                    return false;
                }
                skipSpaces();
                if (pos >= suffix.size()) {
                    return false;
                }
                if (suffix[pos] == ')') {
                    ++pos;
                    break;
                }
                if (suffix[pos] == ',') {
                    ++pos;
                    skipSpaces();
                    if (pos >= suffix.size() || suffix[pos] == ')') {
                        return false;
                    }
                }
            }
        } else {
            if (!parseOneModifier(suffix, pos, false, desc, modState)) {
                return false;
            }
        }
    }

    auto byInterval = [](const ChordInterval& a, const ChordInterval& b) {
        return std::tie(a.degree, a.alter) < std::tie(b.degree, b.alter);
    };
    std::ranges::sort(desc.extensions);
    std::ranges::sort(desc.addedTones, byInterval);
    std::ranges::sort(desc.alterations, byInterval);
    std::ranges::sort(desc.omissions);
    return true;
}

ChordTone spellChordInterval(ChordPitch root, ChordInterval interval) {
    const int rootPc = pitchClassOf(root);
    const int expectedPc = positiveMod(rootPc + interval.semitones(), kSemitonesPerOctave);
    const int stepIdx = (static_cast<int>(root.step) + (interval.degree - 1)) % 7;
    const auto step = static_cast<Step>(stepIdx);

    int rawAlter = positiveMod(expectedPc - kNaturalSemitones[static_cast<std::size_t>(stepIdx)],
                               kSemitonesPerOctave);
    if (rawAlter > 5) {
        rawAlter -= kSemitonesPerOctave;
    }

    ChordPitch spelled{};
    if (rawAlter >= Pitch::kMinAlter && rawAlter <= Pitch::kMaxAlter) {
        spelled = ChordPitch{.step = step, .alter = rawAlter};
    } else {
        const SpellingPreference pref =
            rawAlter > 0 ? SpellingPreference::Sharps : SpellingPreference::Flats;
        const Pitch fallback = Pitch::fromMidi(60 + expectedPc, pref);
        spelled = ChordPitch{.step = fallback.step(), .alter = fallback.alter()};
    }

    return ChordTone{
        .pitch = spelled,
        .interval = interval,
        .pitchClass = expectedPc,
        .required = true,
        .doubled = false,
        .isBass = false,
        .outsideChord = false,
    };
}

std::optional<int> inversionForDegree(int degree) noexcept {
    switch (degree) {
    case 1:
        return 0;
    case 2:
    case 3:
    case 4:
        return 1;
    case 5:
        return 2;
    case 6:
    case 7:
        return 3;
    default:
        return std::nullopt;
    }
}

} // namespace

std::string ChordInterval::toString() const {
    std::string out;
    switch (alter) {
    case -2:
        out = "bb";
        break;
    case -1:
        out = "b";
        break;
    case 1:
        out = "#";
        break;
    case 2:
        out = "##";
        break;
    default:
        if (alter < -2) {
            out.assign(static_cast<std::size_t>(-alter), 'b');
        } else if (alter > 2) {
            out.assign(static_cast<std::size_t>(alter), '#');
        }
        break;
    }
    out += std::to_string(degree);
    return out;
}

int ChordInterval::semitones() const noexcept {
    if (degree <= 0) {
        return std::clamp(alter, 0, 23);
    }
    const int octaves = (degree - 1) / 7;
    const int stepIndex = (degree - 1) % 7;
    const int base =
        octaves * kSemitonesPerOctave + kNaturalSemitones[static_cast<std::size_t>(stepIndex)];
    return std::clamp(base + alter, 0, 23);
}

std::string ChordDescription::canonicalName() const {
    std::string suffix;

    std::vector<int> exts = extensions;
    std::ranges::sort(exts);
    exts.erase(std::unique(exts.begin(), exts.end()), exts.end());

    std::vector<ChordInterval> alts = alterations;
    std::ranges::sort(alts, [](const ChordInterval& a, const ChordInterval& b) {
        return std::tie(a.degree, a.alter) < std::tie(b.degree, b.alter);
    });
    alts.erase(std::unique(alts.begin(), alts.end()), alts.end());

    const auto appendIncompleteExts = [&](std::span<const int> values) {
        if (values.empty()) {
            return;
        }
        suffix += '(';
        for (std::size_t i = 0; i < values.size(); ++i) {
            if (i > 0) {
                suffix += ',';
            }
            suffix += std::to_string(values[i]);
        }
        suffix += ')';
    };

    const auto appendSeventhAndExts = [&](std::string_view prefix, std::string_view majOpen,
                                          std::string_view majClose, std::string_view susTag,
                                          bool allowAltShortcut, bool& outAltHandled) {
        if (seventh == ChordSeventh::None) {
            suffix += prefix;
            if (hasSixth) {
                if (exts == std::vector<int>{9}) {
                    suffix += "6/9";
                } else {
                    suffix += '6';
                    appendIncompleteExts(exts);
                }
            }
            suffix += susTag;
            if (!hasSixth) {
                if (quality == ChordQuality::Major && exts == std::vector<int>{9} &&
                    addedTones.empty()) {
                    suffix += "add9";
                } else {
                    appendIncompleteExts(exts);
                }
            }
            return;
        }

        if (seventh == ChordSeventh::Minor7) {
            if (allowAltShortcut && exts.empty() && hasAltSet(alts)) {
                suffix += prefix;
                suffix += "7alt";
                outAltHandled = true;
            } else if (exts == std::vector<int>{9}) {
                suffix += prefix;
                suffix += '9';
                suffix += susTag;
            } else if (exts == std::vector<int>{9, 11}) {
                suffix += prefix;
                suffix += "11";
                suffix += susTag;
            } else if (exts == std::vector<int>{9, 11, 13}) {
                suffix += prefix;
                suffix += "13";
                suffix += susTag;
            } else {
                suffix += prefix;
                suffix += '7';
                suffix += susTag;
                appendIncompleteExts(exts);
            }
        } else if (seventh == ChordSeventh::Major7) {
            suffix += prefix;
            suffix += majOpen;
            if (exts == std::vector<int>{9}) {
                suffix += "maj9";
            } else if (exts == std::vector<int>{9, 11}) {
                suffix += "maj11";
            } else if (exts == std::vector<int>{9, 11, 13}) {
                suffix += "maj13";
            } else {
                suffix += "maj7";
            }
            suffix += majClose;
            suffix += susTag;
            if (!exts.empty() && exts != std::vector<int>{9} && exts != std::vector<int>{9, 11} &&
                exts != std::vector<int>{9, 11, 13}) {
                appendIncompleteExts(exts);
            }
        } else { // Diminished7
            suffix += prefix;
            suffix += majOpen;
            suffix += "dim7";
            suffix += majClose;
            suffix += susTag;
            appendIncompleteExts(exts);
        }

        if (hasSixth) {
            suffix += "(add6)";
        }
    };

    bool altHandled = false;
    switch (quality) {
    case ChordQuality::Power:
        suffix = "5";
        break;
    case ChordQuality::Diminished:
        if (seventh == ChordSeventh::Diminished7) {
            suffix = "dim7";
        } else if (seventh == ChordSeventh::Minor7) {
            suffix = "dim(b7)";
        } else if (seventh == ChordSeventh::Major7) {
            suffix = "dim(maj7)";
        } else {
            suffix = "dim";
        }
        if (hasSixth) {
            suffix += "(add6)";
        }
        appendIncompleteExts(exts);
        break;
    case ChordQuality::Augmented:
        appendSeventhAndExts("aug", "(", ")", "", false, altHandled);
        break;
    case ChordQuality::Minor:
        appendSeventhAndExts("m", "(", ")", "", false, altHandled);
        break;
    case ChordQuality::Suspended2:
        appendSeventhAndExts("", "", "", "sus2", false, altHandled);
        break;
    case ChordQuality::Suspended4:
        appendSeventhAndExts("", "", "", "sus4", false, altHandled);
        break;
    case ChordQuality::Major:
        appendSeventhAndExts("", "", "", "", true, altHandled);
        break;
    }

    if (!altHandled && !alts.empty()) {
        if (alts.size() == 1 && !suffix.empty() && quality != ChordQuality::Power) {
            suffix += alts.front().toString();
        } else {
            suffix += '(';
            for (std::size_t i = 0; i < alts.size(); ++i) {
                if (i > 0) {
                    suffix += ',';
                }
                suffix += alts[i].toString();
            }
            suffix += ')';
        }
    }

    std::vector<ChordInterval> adds = addedTones;
    std::ranges::sort(adds, [](const ChordInterval& a, const ChordInterval& b) {
        return std::tie(a.degree, a.alter) < std::tie(b.degree, b.alter);
    });
    adds.erase(std::unique(adds.begin(), adds.end()), adds.end());
    if (adds.size() == 1 && suffix.empty()) {
        suffix += "add";
        suffix += adds.front().toString();
    } else {
        for (const ChordInterval& added : adds) {
            suffix += "(add";
            suffix += added.toString();
            suffix += ')';
        }
    }

    std::vector<int> omits = omissions;
    std::ranges::sort(omits);
    omits.erase(std::unique(omits.begin(), omits.end()), omits.end());
    for (const int deg : omits) {
        suffix += "(no";
        suffix += std::to_string(deg);
        suffix += ')';
    }

    std::string result = root.toString();
    result += suffix;
    if (bass) {
        result += '/';
        result += bass->toString();
    }
    return result;
}

std::string_view chordQualityName(ChordQuality quality) noexcept {
    switch (quality) {
    case ChordQuality::Major:
        return "major";
    case ChordQuality::Minor:
        return "minor";
    case ChordQuality::Diminished:
        return "diminished";
    case ChordQuality::Augmented:
        return "augmented";
    case ChordQuality::Suspended2:
        return "sus2";
    case ChordQuality::Suspended4:
        return "sus4";
    case ChordQuality::Power:
        return "power";
    }
    return "major";
}

std::string_view chordSeventhName(ChordSeventh seventh) noexcept {
    switch (seventh) {
    case ChordSeventh::None:
        return "none";
    case ChordSeventh::Minor7:
        return "minor7";
    case ChordSeventh::Major7:
        return "major7";
    case ChordSeventh::Diminished7:
        return "diminished7";
    }
    return "none";
}

std::optional<ChordDescription> parseChordDescription(std::string_view name) {
    const std::string_view trimmed = trimAscii(name);
    if (trimmed.empty()) {
        return std::nullopt;
    }

    std::string normalized = normalizeSlashSpacing(normalizeChordText(trimmed));
    const auto rootLen = validPitchLength(normalized);
    if (!rootLen) {
        return std::nullopt;
    }

    const std::optional<ChordNameParts> parts = splitChordName(normalized);
    if (!parts) {
        return std::nullopt;
    }
    if (parts->bass) {
        const std::size_t slash = normalized.rfind('/');
        const std::string_view bassText = std::string_view(normalized).substr(slash + 1);
        const auto bassLen = validPitchLength(bassText);
        if (!bassLen || *bassLen != bassText.size()) {
            return std::nullopt;
        }
    }

    ChordDescription desc;
    desc.root = parts->root;
    desc.bass = parts->bass;
    desc.writtenName = std::string(name);

    if (!parseSuffix(parts->suffix, desc)) {
        return std::nullopt;
    }
    return desc;
}

ChordAnalysis describeChord(const ChordDescription& description) {
    ChordAnalysis analysis;
    analysis.description = description;
    analysis.canonicalName = description.canonicalName();

    const auto hasAlterationFor = [&](int degree) {
        return std::ranges::any_of(description.alterations, [degree](const ChordInterval& alt) {
            return alt.degree == degree;
        });
    };
    const auto isOmitted = [&](int degree) {
        return std::ranges::find(description.omissions, degree) != description.omissions.end();
    };

    const bool fifthOptional = description.seventh != ChordSeventh::None || description.hasSixth ||
                               !description.extensions.empty() || !description.addedTones.empty();

    std::vector<ChordTone>& tones = analysis.tones;
    const auto addTone = [&](ChordInterval interval, bool required) {
        if (isOmitted(interval.degree)) {
            return;
        }
        const auto existing = std::ranges::find(tones, interval, &ChordTone::interval);
        if (existing != tones.end()) {
            existing->required = existing->required || required;
            return;
        }
        ChordTone tone = spellChordInterval(description.root, interval);
        tone.required = required;
        tones.push_back(tone);
    };

    // Root.
    addTone({1, 0}, true);

    // Third or suspension.
    switch (description.quality) {
    case ChordQuality::Major:
    case ChordQuality::Augmented:
        if (!hasAlterationFor(3)) {
            addTone({3, 0}, true);
        }
        break;
    case ChordQuality::Minor:
    case ChordQuality::Diminished:
        if (!hasAlterationFor(3)) {
            addTone({3, -1}, true);
        }
        break;
    case ChordQuality::Suspended2:
        if (!hasAlterationFor(2)) {
            addTone({2, 0}, true);
        }
        break;
    case ChordQuality::Suspended4:
        if (!hasAlterationFor(4)) {
            addTone({4, 0}, true);
        }
        break;
    case ChordQuality::Power:
        break;
    }

    const bool isAltChord = hasAltSet(description.alterations);

    // Fifth (or non-alt degree-5 alteration in-place so m7b5/7b5/7#5 order as 1, 3/b3, 5, b7).
    if (!hasAlterationFor(5)) {
        switch (description.quality) {
        case ChordQuality::Major:
        case ChordQuality::Minor:
        case ChordQuality::Suspended2:
        case ChordQuality::Suspended4:
            addTone({5, 0}, !fifthOptional);
            break;
        case ChordQuality::Power:
            addTone({5, 0}, true);
            break;
        case ChordQuality::Diminished:
            addTone({5, -1}, true);
            break;
        case ChordQuality::Augmented:
            addTone({5, 1}, true);
            break;
        }
    } else if (!isAltChord) {
        for (const ChordInterval& alt : description.alterations) {
            if (alt.degree == 5) {
                addTone(alt, true);
            }
        }
    }

    // Sixth.
    if (description.hasSixth && !hasAlterationFor(6)) {
        addTone({6, 0}, true);
    }

    // Seventh.
    if (!hasAlterationFor(7)) {
        switch (description.seventh) {
        case ChordSeventh::None:
            break;
        case ChordSeventh::Minor7:
            addTone({7, -1}, true);
            break;
        case ChordSeventh::Major7:
            addTone({7, 0}, true);
            break;
        case ChordSeventh::Diminished7:
            addTone({7, -2}, true);
            break;
        }
    }

    // Extensions: only the highest extension is required; lower ones are optional.
    if (!description.extensions.empty()) {
        const int maxExt = std::ranges::max(description.extensions);
        for (const int deg : description.extensions) {
            if (!hasAlterationFor(deg)) {
                addTone({deg, 0}, deg == maxExt);
            } else if (!isAltChord) {
                for (const ChordInterval& alt : description.alterations) {
                    if (alt.degree == deg) {
                        addTone(alt, true);
                    }
                }
            }
        }
    }

    // Explicit alterations (always required). For 7alt, keep b5, #5, b9, #9 after b7.
    if (isAltChord) {
        for (const ChordInterval& alt : {ChordInterval{5, -1}, ChordInterval{5, 1},
                                         ChordInterval{9, -1}, ChordInterval{9, 1}}) {
            addTone(alt, true);
        }
    } else {
        for (const ChordInterval& alt : description.alterations) {
            addTone(alt, true);
        }
    }

    // Added tones (always required).
    for (const ChordInterval& added : description.addedTones) {
        addTone(added, true);
    }

    // Bass and inversion resolution.
    if (description.bass) {
        analysis.bassPitch = *description.bass;
        const int bassPc = pitchClassOf(*description.bass);
        const auto match = std::ranges::find(tones, bassPc, &ChordTone::pitchClass);
        if (match != tones.end()) {
            match->isBass = true;
            match->required = true;
            match->doubled = true;
            match->outsideChord = false;
            analysis.bassOutsideChord = false;
            analysis.inversion = inversionForDegree(match->interval.degree);
        } else {
            analysis.bassOutsideChord = true;
            analysis.inversion = std::nullopt;
            const int degree = (static_cast<int>(description.bass->step) -
                                static_cast<int>(description.root.step) + 7) %
                                   7 +
                               1;
            const int semitoneDelta =
                positiveMod(bassPc - pitchClassOf(description.root), kSemitonesPerOctave);
            int alter =
                positiveMod(semitoneDelta - kNaturalSemitones[static_cast<std::size_t>(degree - 1)],
                            kSemitonesPerOctave);
            if (alter > 5) {
                alter -= kSemitonesPerOctave;
            }
            alter = std::clamp(alter, Pitch::kMinAlter, Pitch::kMaxAlter);
            tones.push_back(ChordTone{
                .pitch = *description.bass,
                .interval = ChordInterval{.degree = degree, .alter = alter},
                .pitchClass = bassPc,
                .required = true,
                .doubled = false,
                .isBass = true,
                .outsideChord = true,
            });
        }
    } else {
        analysis.bassPitch = description.root;
        analysis.inversion = 0;
        analysis.bassOutsideChord = false;
        const auto rootTone = std::ranges::find(tones, ChordInterval{1, 0}, &ChordTone::interval);
        if (rootTone != tones.end()) {
            rootTone->isBass = true;
        }
    }

    // Explicitly doubled intervals.
    for (ChordTone& tone : tones) {
        if (std::ranges::find(description.doubledTones, tone.interval) !=
            description.doubledTones.end()) {
            tone.doubled = true;
        }
    }

    return analysis;
}

std::optional<ChordAnalysis> describeChordName(std::string_view name) {
    const std::optional<ChordDescription> parsed = parseChordDescription(name);
    if (!parsed) {
        return std::nullopt;
    }
    return describeChord(*parsed);
}

std::span<const ChordVocabularyEntry> chordVocabulary() noexcept {
    static constexpr std::array<ChordVocabularyEntry, 49> kVocabulary{{
        {"triad", "Major", "", "maj, M", "C"},
        {"triad", "Minor", "m", "min, -", "Am"},
        {"triad", "Diminished", "dim", "\xC2\xB0", "Bdim"},
        {"triad", "Augmented", "aug", "+", "Caug"},
        {"triad", "Suspended 2nd", "sus2", "", "Csus2"},
        {"triad", "Suspended 4th", "sus4", "sus", "Csus4"},
        {"triad", "Power", "5", "", "C5"},
        {"sixth", "Major 6th", "6", "", "C6"},
        {"sixth", "Minor 6th", "m6", "min6, -6", "Am6"},
        {"sixth", "6/9", "6/9", "69", "C6/9"},
        {"sixth", "Minor 6/9", "m6/9", "min6/9, -6/9", "Am6/9"},
        {"seventh", "Dominant 7th", "7", "", "G7"},
        {"seventh", "Major 7th", "maj7",
         "M7, \xCE\x94"
         "7, \xCE\x94",
         "Cmaj7"},
        {"seventh", "Minor 7th", "m7", "min7, -7", "Dm7"},
        {"seventh", "Minor Major 7th", "m(maj7)",
         "mMaj7, minMaj7, mM7, m\xCE\x94"
         "7",
         "Am(maj7)"},
        {"seventh", "Diminished 7th", "dim7",
         "\xC2\xB0"
         "7",
         "Bdim7"},
        {"seventh", "Half-Diminished 7th", "m7b5",
         "\xC3\xB8, \xC3\xB8"
         "7, m7(b5)",
         "C#m7b5"},
        {"seventh", "Augmented 7th", "aug7", "7#5, +7, 7+5", "Caug7"},
        {"seventh", "Augmented Major 7th", "aug(maj7)", "maj7#5, +maj7", "Caug(maj7)"},
        {"seventh", "7th Suspended 4th", "7sus4", "7sus", "G7sus4"},
        {"seventh", "7th Suspended 2nd", "7sus2", "", "G7sus2"},
        {"added", "Add 9", "add9", "(add9)", "Cadd9"},
        {"added", "Minor Add 9", "m(add9)", "madd9", "Am(add9)"},
        {"added", "Add 2", "add2", "", "Cadd2"},
        {"added", "Add 4", "add4", "", "Cadd4"},
        {"added", "Add 6", "add6", "", "Cadd6"},
        {"added", "Add 11", "add11", "", "Cadd11"},
        {"added", "Add 13", "add13", "", "Cadd13"},
        {"extended", "Dominant 9th", "9", "", "G9"},
        {"extended", "Major 9th", "maj9",
         "M9, \xCE\x94"
         "9",
         "Cmaj9"},
        {"extended", "Minor 9th", "m9", "min9, -9", "Dm9"},
        {"extended", "9th Suspended 4th", "9sus4", "9sus", "G9sus4"},
        {"extended", "Dominant 11th", "11", "", "G11"},
        {"extended", "Major 11th", "maj11",
         "M11, \xCE\x94"
         "11",
         "Cmaj11"},
        {"extended", "Minor 11th", "m11", "min11, -11", "Dm11"},
        {"extended", "11th Suspended 4th", "11sus4", "11sus", "G11sus4"},
        {"extended", "Dominant 13th", "13", "", "G13"},
        {"extended", "Major 13th", "maj13",
         "M13, \xCE\x94"
         "13",
         "Cmaj13"},
        {"extended", "Minor 13th", "m13", "min13, -13", "Dm13"},
        {"extended", "13th Suspended 4th", "13sus4", "13sus", "G13sus4"},
        {"altered", "7th Flat 5", "7b5", "7(b5)", "G7b5"},
        {"altered", "7th Sharp 5", "7#5", "7(#5), 7+5, aug7", "G7#5"},
        {"altered", "7th Flat 9", "7b9", "7(b9)", "G7b9"},
        {"altered", "7th Sharp 9", "7#9", "7(#9)", "G7#9"},
        {"altered", "7th Sharp 11", "7#11", "7(#11)", "C7#11"},
        {"altered", "Major 7th Sharp 11", "maj7#11", "maj7(#11)", "Cmaj7#11"},
        {"altered", "7th Flat 13", "7b13", "7(b13)", "G7b13"},
        {"altered", "Altered Dominant", "7alt", "alt", "G7alt"},
        {"slash", "Slash Bass / Inversion", "/bass", "/3, /5", "C/E"},
    }};
    return kVocabulary;
}

} // namespace ghostnote::core
