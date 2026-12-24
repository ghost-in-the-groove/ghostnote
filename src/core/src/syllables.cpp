// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/syllables.hpp>

#include <algorithm>
#include <array>
#include <optional>
#include <string>

namespace ghostnote::core {

namespace {

/// A character of a line, as far as Spanish spelling needs it.
struct Letter {
    char base = 0;      ///< in lower case and without its accent; 0 for any other letter
    bool acute = false; ///< it carries an accent that can mark the stress
    bool word = false;  ///< part of a word: a letter or a digit
    bool hyphen = false;
    std::size_t at = 0; ///< its first byte
    std::size_t end = 0;
};

/// The Latin letters of U+00C0 to U+00DF, and of the 32 after them, without
/// their accents and in lower case; 0 for those that are not one of ASCII's.
constexpr char kLatin[] = "aaaaaa\0ceeeeiiii\0nooooo\0ouuuuy\0\0";
static_assert(sizeof(kLatin) == 33);

/// Reads the character at `at` of UTF-8 `text`. A byte that starts none counts
/// as a letter of its own.
Letter letterAt(std::string_view text, std::size_t at) {
    const auto byte = [&](std::size_t i) {
        return i < text.size() ? static_cast<unsigned char>(text[i]) : 0U;
    };
    const unsigned first = byte(at);
    Letter letter{.at = at, .end = at + 1};
    if (first < 0x80) {
        const char c = static_cast<char>(first);
        const bool upper = c >= 'A' && c <= 'Z';
        const bool lower = c >= 'a' && c <= 'z';
        letter.base = upper ? static_cast<char>(c - 'A' + 'a') : lower ? c : '\0';
        letter.word = upper || lower || (c >= '0' && c <= '9');
        letter.hyphen = c == '-';
        return letter;
    }
    const std::size_t size = first >= 0xF0 ? 4 : first >= 0xE0 ? 3 : first >= 0xC0 ? 2 : 1;
    unsigned code = size == 1 ? 0xFFFDU : first & (0xFFU >> (size + 1));
    for (std::size_t i = 1; i < size; ++i) {
        code = (code << 6U) | (byte(at + i) & 0x3FU);
    }
    letter.end = std::min(at + size, text.size());
    if (code >= 0xC0 && code <= 0xFF) {
        const unsigned column = (code - 0xC0) % 32;
        letter.base = kLatin[column];
        // The grave and the acute accent; the others do not part a diphthong.
        letter.acute = column == 0 || column == 1 || column == 8 || column == 9 || column == 12 ||
                       column == 13 || column == 18 || column == 19 || column == 25 || column == 26;
        letter.word = code != 0xD7 && code != 0xF7;
        return letter;
    }
    // Signs: Latin-1's (« » ¿ ¡ ·) and general punctuation (dashes, quotes, "…").
    letter.word = !(code < 0xC0 || (code >= 0x2000 && code <= 0x206F));
    return letter;
}

/// The letters of `text`, a combining accent taken with the letter before it.
std::vector<Letter> lettersOf(std::string_view text) {
    std::vector<Letter> letters;
    letters.reserve(text.size());
    for (std::size_t at = 0; at < text.size();) {
        Letter letter = letterAt(text, at);
        const std::string_view bytes = text.substr(letter.at, letter.end - letter.at);
        at = letter.end;
        if (!letters.empty() && bytes.size() == 2 && (bytes[0] == '\xCC' || bytes[0] == '\xCD')) {
            letters.back().end = letter.end;
            letters.back().acute = letters.back().acute || bytes == "\xCC\x80" || // grave
                                   bytes == "\xCC\x81";                           // acute
            continue;
        }
        letters.push_back(letter);
    }
    return letters;
}

bool isStrong(const Letter& letter) {
    return letter.base == 'a' || letter.base == 'e' || letter.base == 'o';
}

/// "y" is a vowel at the end of a word: "rey", "muy" and "y" itself.
bool isVowel(const std::vector<Letter>& word, std::size_t i) {
    const char base = word[i].base;
    return isStrong(word[i]) || base == 'i' || base == 'u' || (base == 'y' && i + 1 == word.size());
}

/// Whether two vowels in a row belong to one syllable.
bool glides(const Letter& a, const Letter& b) {
    const bool weakA = !isStrong(a);
    const bool weakB = !isStrong(b);
    if (a.base == b.base && a.acute == b.acute) {
        return false;
    }
    if (weakA && weakB) {
        return true;
    }
    if (!weakA && !weakB) {
        return false;
    }
    return !(weakA ? a.acute : b.acute); // "tía", "país"
}

/// Two consonants that start a syllable together.
bool startsTogether(char a, char b) {
    if ((a == 'c' && b == 'h') || (a == 'l' && b == 'l') || (a == 'r' && b == 'r')) {
        return true;
    }
    constexpr std::string_view kBeforeR = "bcfgkptdv";
    constexpr std::string_view kBeforeL = "bcfgkpv";
    return (b == 'r' && kBeforeR.contains(a)) || (b == 'l' && kBeforeL.contains(a));
}

/// Where the syllables of a word start, as indexes of its letters.
std::vector<std::size_t> cutsOf(const std::vector<Letter>& word) {
    std::vector<std::size_t> cuts{0};
    std::size_t end = 0; // of the last group of vowels
    bool found = false;
    for (std::size_t i = 0; i < word.size();) {
        if (!isVowel(word, i)) {
            ++i;
            continue;
        }
        std::size_t next = i + 1;
        while (next < word.size() && isVowel(word, next) && glides(word[next - 1], word[next])) {
            ++next;
        }
        if (found) {
            const std::size_t between = i - end;
            if (between < 2) {
                cuts.push_back(end);
            } else if (between == 2) {
                cuts.push_back(startsTogether(word[end].base, word[end + 1].base) ? end : end + 1);
            } else {
                cuts.push_back(startsTogether(word[i - 2].base, word[i - 1].base) ? i - 2 : i - 1);
            }
        }
        found = true;
        end = next;
        i = next;
    }
    return cuts;
}

/// Words that lean on the next one and are not stressed.
constexpr auto kLeaning = std::to_array<std::string_view>(
    {"el",  "la",  "los", "las", "un",  "una", "unos", "unas", "de",    "del",
     "a",   "al",  "en",  "y",   "e",   "o",   "u",    "que",  "se",    "me",
     "te",  "lo",  "le",  "les", "nos", "os",  "mi",   "tu",   "su",    "mis",
     "tus", "sus", "por", "con", "sin", "si",  "como", "para", "desde", "entre"});

/// Which syllable of a word is stressed; none for a word that leans on the
/// next one. `starts` are indexes of its letters.
std::optional<std::size_t> stressOf(const std::vector<Letter>& word,
                                    const std::vector<std::size_t>& starts) {
    const auto accent =
        std::ranges::find_if(word, [](const Letter& letter) { return letter.acute; });
    if (accent != word.end()) {
        const auto at = static_cast<std::size_t>(accent - word.begin());
        return static_cast<std::size_t>(std::ranges::upper_bound(starts, at) - starts.begin()) - 1;
    }
    if (starts.size() == 1) {
        std::string plain;
        for (const Letter& letter : word) {
            plain += letter.base;
        }
        return std::ranges::contains(kLeaning, plain) ? std::nullopt
                                                      : std::optional<std::size_t>(0);
    }
    constexpr std::string_view kPlain = "aeiouns";
    const char last = word.back().base;
    return last != 0 && kPlain.contains(last) ? starts.size() - 2 : starts.size() - 1;
}

bool isPause(std::string_view text) {
    constexpr auto kSigns = std::to_array<std::string_view>(
        {".", ",", ";", ":", "!", "?", ")", "\"", "\u2026", "\u00BB", "\u201D"});
    return std::ranges::any_of(kSigns, [&](std::string_view sign) { return text.ends_with(sign); });
}

/// Adds the syllables of the word made of `letters`, [begin, end) of the line
/// with the signs around it.
void addWord(std::vector<LineSyllable>& out, const std::vector<Letter>& letters, std::size_t begin,
             std::size_t end, SyllableRule rule) {
    // The letters without the hyphens written between them, and where a
    // syllable starts among them.
    std::vector<Letter> word;
    std::vector<std::size_t> starts{0};
    std::vector<std::size_t> ends; // the byte each written syllable ends at
    bool written = false;
    for (std::size_t i = 0; i < letters.size(); ++i) {
        const Letter& letter = letters[i];
        if (letter.hyphen) {
            if (word.size() > starts.back()) {
                ends.push_back(letter.at);
                starts.push_back(word.size());
                written = true;
            }
            continue;
        }
        word.push_back(letter);
    }
    if (!written && rule == SyllableRule::Spanish) {
        starts = cutsOf(word);
    }
    const std::optional<std::size_t> stress = stressOf(word, starts);
    const bool leadingH = word.front().base == 'h' && word.size() > 1;
    for (std::size_t k = 0; k < starts.size(); ++k) {
        const std::size_t from = starts[k];
        const std::size_t to = k + 1 < starts.size() ? starts[k + 1] : word.size();
        LineSyllable syllable{.begin = k == 0 ? begin : word[from].at,
                              .end = k + 1 == starts.size() ? end
                                     : written              ? ends[k]
                                                            : word[to].at,
                              .wordStart = k == 0,
                              .wordEnd = k + 1 == starts.size()};
        syllable.closes = isVowel(word, to - 1) && word[to - 1].base != 'y';
        if (k == 0) {
            // "hora" opens with a vowel; "hierba", "hueso" and "ya" do not.
            const std::size_t sound = leadingH ? 1 : 0;
            const bool semivowel = !isStrong(word[sound]) && sound + 1 < word.size() &&
                                   isStrong(word[sound + 1]) && !word[sound].acute;
            syllable.opens = isVowel(word, sound) && !semivowel;
            if (word.size() == 1 && word.front().base == 'y') { // "y"
                syllable.opens = syllable.closes = true;
            }
        } else {
            syllable.opens = isVowel(word, from);
        }
        syllable.stressed = stress == k;
        out.push_back(syllable);
    }
}

} // namespace

bool speltAsSpanish(std::string_view word) {
    std::string bare; // its letters, 0 for one that is not of ASCII's
    for (const Letter& letter : lettersOf(word)) {
        if (letter.word) {
            bare += letter.base;
        } else if (!bare.empty() && letter.end < word.size() &&
                   (word[letter.at] == '\'' || word.substr(letter.at).starts_with("\u2019"))) {
            return false; // "don't"
        }
    }
    constexpr auto kNever =
        std::to_array<std::string_view>({"k", "w", "th", "sh", "ck", "gh", "ph", "oo", "bb", "dd",
                                         "ff", "gg", "mm", "pp", "ss", "tt", "zz"});
    if (std::ranges::any_of(kNever, [&](std::string_view part) { return bare.contains(part); })) {
        return false;
    }
    const std::string_view vowels = "aeiou";
    const auto consonant = [&](std::size_t i) {
        return bare[i] != 0 && bare[i] != 'y' && !vowels.contains(bare[i]);
    };
    const std::size_t size = bare.size();
    if (size < 2) {
        return true;
    }
    const bool endsWell =
        !consonant(size - 1) ||
        (std::string_view("dlnrszxj").contains(bare[size - 1]) && !consonant(size - 2));
    return endsWell && !(bare[0] == 's' && consonant(1));
}

std::vector<std::size_t> spanishSyllables(std::string_view word) {
    const std::vector<Letter> letters = lettersOf(word);
    if (letters.empty()) {
        return {0};
    }
    std::vector<std::size_t> cuts = cutsOf(letters);
    std::ranges::transform(cuts, cuts.begin(), [&](std::size_t i) { return letters[i].at; });
    return cuts;
}

std::vector<LineSyllable> lineSyllables(std::string_view line, SyllableRule rule) {
    std::vector<LineSyllable> out;
    std::optional<std::size_t> waiting; // where a sign before the first word starts
    const auto isSpace = [&](std::size_t at) {
        const char c = line[at];
        return c == ' ' || c == '\t' || c == '\n' || c == '\r' ||
               line.substr(at).starts_with(kTieSign);
    };
    std::size_t at = 0;
    while (at < line.size()) {
        if (isSpace(at)) {
            at += line.substr(at).starts_with(kTieSign) ? kTieSign.size() : 1;
            continue;
        }
        if (line[at] == '[') { // a comment
            const std::size_t close = line.find(']', at);
            at = close == std::string_view::npos ? line.size() : close + 1;
            continue;
        }
        std::size_t end = at;
        while (end < line.size() && !isSpace(end) && line[end] != '[') {
            ++end;
        }
        std::vector<Letter> letters = lettersOf(line.substr(at, end - at));
        for (Letter& letter : letters) {
            letter.at += at;
            letter.end += at;
        }
        const auto isWord = [](const Letter& letter) {
            return letter.word;
        };
        const auto first = std::ranges::find_if(letters, isWord);
        if (first == letters.end()) {
            // A sign alone goes with the syllable before it. A hyphen alone
            // says nothing.
            const bool hyphen =
                line.substr(at, end - at).find_first_not_of('-') == std::string_view::npos;
            if (!hyphen && !out.empty()) {
                out.back().end = end;
                out.back().pause = out.back().pause || isPause(line.substr(at, end - at));
            } else if (!hyphen && !waiting) {
                waiting = at;
            }
            at = end;
            continue;
        }
        const auto last = std::find_if(letters.rbegin(), letters.rend(), isWord).base();
        // Hyphens after the last letter: the word goes on.
        std::size_t wordEnd = end;
        bool open = false;
        if (last != letters.end() && last->hyphen) {
            wordEnd = last->at;
            open = true;
        }
        addWord(out, std::vector<Letter>(first, last), waiting.value_or(at), wordEnd, rule);
        waiting.reset();
        out.back().wordEnd = !open;
        out.back().pause = !open && isPause(line.substr(at, end - at));
        at = end;
    }
    return out;
}

SyllableBond bondOf(const LineSyllable& first, const LineSyllable& second) noexcept {
    if (!first.closes || !second.opens) {
        return SyllableBond::None;
    }
    return second.wordStart ? (first.wordEnd ? SyllableBond::Elision : SyllableBond::None)
                            : SyllableBond::Hiatus;
}

} // namespace ghostnote::core
