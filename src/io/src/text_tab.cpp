// SPDX-License-Identifier: AGPL-3.0-or-later
// Text tablature import (ADR-0209): staves found among prose, read column by
// column in one pass over the lines.
#include <ghostnote/core/chord_name.hpp>
#include <ghostnote/core/duration_split.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/lyrics.hpp>
#include <ghostnote/core/midi.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tempo.hpp>
#include <ghostnote/io/text_tab.hpp>

#include "archive.hpp"
#include "chord_pool.hpp"
#include "import_budget.hpp"
#include "import_finish.hpp"
#include "warnings.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <expected>
#include <filesystem>
#include <format>
#include <numeric>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ghostnote::io {

namespace {

constexpr std::size_t kMinStrings = 4;
constexpr std::size_t kMaxStrings = 8;
constexpr std::size_t kMaxTextBytes = std::size_t{64} << 20U;
constexpr std::size_t kNone = static_cast<std::size_t>(-1);
constexpr std::size_t kBarColumn = kNone - 1; // a column of a bar line, in eventsOf

bool isDigit(char c) noexcept {
    return c >= '0' && c <= '9';
}

char lowerOf(char c) noexcept {
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
}

std::string lowercase(std::string_view text) {
    std::string result(text);
    std::ranges::transform(result, result.begin(), lowerOf);
    return result;
}

std::string_view trimmed(std::string_view text) {
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) {
        text.remove_prefix(1);
    }
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t')) {
        text.remove_suffix(1);
    }
    return text;
}

bool blank(std::string_view line) {
    return trimmed(line).empty();
}

// `text` with each tab as the spaces up to the next eighth column, as lines
// typed with tabs line up, and each no-break space, which a page copied from
// the web has, as a space.
std::string spaced(std::string_view text) {
    constexpr std::size_t kTabStop = 8;
    std::string result;
    result.reserve(text.size());
    std::size_t column = 0;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (c == '\t') {
            // A file of tabs alone would grow eightfold: past the limit, one.
            const std::size_t width =
                result.size() < kMaxTextBytes ? kTabStop - column % kTabStop : 1;
            result.append(width, ' ');
            column += width;
        } else if (c == '\xC2' && i + 1 < text.size() && text[i + 1] == '\xA0') {
            result += ' ';
            ++column;
            ++i;
        } else {
            result += c;
            column = c == '\n' || c == '\r' ? 0 : column + 1;
        }
    }
    return result;
}

// A note name written in a tab: a letter and an optional sharp or flat.
struct Letter {
    core::Step step = core::Step::E;
    int alter = 0;
    bool operator==(const Letter&) const = default;
};

// The letter at `at`, and how many characters it takes.
std::optional<std::pair<Letter, std::size_t>> letterAt(std::string_view text, std::size_t at) {
    if (at >= text.size()) {
        return std::nullopt;
    }
    constexpr std::string_view kSteps = "cdefgab";
    const std::size_t step = kSteps.find(lowerOf(text[at]));
    if (step == std::string_view::npos) {
        return std::nullopt;
    }
    Letter letter{.step = static_cast<core::Step>(step)};
    std::size_t length = 1;
    if (at + 1 < text.size() && (text[at + 1] == '#' || text[at + 1] == 'b')) {
        letter.alter = text[at + 1] == '#' ? 1 : -1;
        length = 2;
    }
    return std::pair(letter, length);
}

// A word and the column it starts at.
struct Token {
    std::size_t column = 0;
    std::string_view text{};
};

// How many times a passage is played, as "x2", "2x", "(x3)", "x 4" and "4 times"
// say.
std::optional<int> timesOf(std::string_view token) {
    std::string text = lowercase(token);
    std::erase_if(text, [](char c) { return c == '(' || c == ')' || c == ' '; });
    if (text.ends_with("times")) {
        text.resize(text.size() - 4); // "4t", read as "4x"
        text.back() = 'x';
    }
    if (text.size() < 2 || text.size() > 4) {
        return std::nullopt;
    }
    std::string_view digits;
    if (text.front() == 'x') {
        digits = std::string_view(text).substr(1);
    } else if (text.back() == 'x') {
        digits = std::string_view(text).substr(0, text.size() - 1);
    } else {
        return std::nullopt;
    }
    if (digits.empty() || digits.find_first_not_of("0123456789") != std::string_view::npos) {
        return std::nullopt;
    }
    const int times = std::stoi(std::string(digits));
    return times >= 2 && times <= 255 ? std::optional(times) : std::nullopt;
}

// The words of a line; how many times to play is one of them, "x 4" too.
std::vector<Token> tokensOf(std::string_view line) {
    std::vector<Token> tokens;
    std::size_t i = 0;
    while (i < line.size()) {
        if (line[i] == ' ' || line[i] == '\t' || line[i] == '|') {
            ++i;
            continue;
        }
        const std::size_t start = i;
        while (i < line.size() && line[i] != ' ' && line[i] != '\t' && line[i] != '|') {
            ++i;
        }
        if (!tokens.empty() && (isDigit(line[start]) || lowerOf(line[start]) == 't') &&
            tokens.back().column + tokens.back().text.size() + 1 == start) {
            const std::size_t before = tokens.back().column;
            const std::string_view both = line.substr(before, i - before);
            if (timesOf(both) && !timesOf(tokens.back().text)) {
                tokens.back().text = both;
                continue;
            }
        }
        tokens.push_back(Token{start, line.substr(start, i - start)});
    }
    return tokens;
}

// One line of a staff: a string, its label and where its music is.
struct StringLine {
    std::optional<Letter> label{};
    std::size_t body = 0; // column where the music starts
    std::size_t end = 0;  // column after it; trailing text ("x2") may follow
};

// Characters a staff line holds besides dashes, bar lines and frets.
bool staffMark(char c) noexcept {
    return std::string_view("hpbrst/\\~xX<>[]()*:.=^v ").find(c) != std::string_view::npos;
}

// What follows the last bar line of `music` is not of the staff: a repeat
// count ("| x4", "|x4"), or words a space after it ("| <- let it ring").
bool trailingText(std::string_view music, std::size_t bar) {
    const std::string_view after = music.substr(bar + 1);
    const std::string_view text = trimmed(after);
    if (const auto words = tokensOf(text); !words.empty() && timesOf(words.front().text)) {
        return true;
    }
    const auto isLetter = [](char c) {
        return lowerOf(c) >= 'a' && lowerOf(c) <= 'z';
    };
    return after.starts_with(' ') && std::ranges::any_of(text, isLetter) &&
           text.find("--") == std::string_view::npos &&
           music.substr(0, bar).find("--") != std::string_view::npos;
}

// A labelled line with a bar line and dashes: a string of a staff, when
// stringLine() does not take it, lost rather than prose.
bool nearlyString(std::string_view line) {
    std::size_t at = line.find_first_not_of(' ');
    const auto letter = at == std::string_view::npos ? std::nullopt : letterAt(line, at);
    if (!letter) {
        return false;
    }
    at += letter->second;
    return at < line.size() && line[at] == '|' && line.find("--", at) != std::string_view::npos;
}

// A line of tablature: dashes, bar lines and frets, after an optional
// string label ("e|", "Eb|", "B-"), up to two spaces, or the words or repeat
// count after the last bar line, or the end.
std::optional<StringLine> stringLine(std::string_view line) {
    std::size_t at = 0;
    while (at < line.size() && line[at] == ' ') {
        ++at;
    }
    StringLine result{.body = at};
    if (const auto letter = letterAt(line, at)) {
        std::size_t next = at + letter->second;
        if (next < line.size() && line[next] == ':' && next + 1 < line.size() &&
            (line[next + 1] == '|' || line[next + 1] == '-')) {
            ++next;
        }
        while (next < line.size() && line[next] == ' ') {
            ++next;
        }
        if (next < line.size() && (line[next] == '|' || line[next] == '-')) {
            result.label = letter->first;
            result.body = next;
        }
    }
    const std::size_t gap = line.find("  ", result.body);
    std::size_t end = gap == std::string_view::npos ? line.size() : gap;
    while (end > result.body && line[end - 1] == ' ') {
        --end;
    }
    const std::string_view music = line.substr(result.body, end - result.body);
    if (const std::size_t bar = music.rfind('|');
        bar != std::string_view::npos && trailingText(music, bar)) {
        end = result.body + bar + 1;
    }
    result.end = end;
    // A line with a label or a bar line first is meant as a string: its marks
    // may be in capitals ("3H5P3"), and words it does not know are told as
    // marks not understood, not read as a reason to leave the string out.
    const bool strung = result.label || (result.body < line.size() && line[result.body] == '|');
    std::size_t dashes = 0;
    std::size_t bars = 0;
    std::size_t known = 0;
    std::size_t letters = 0;
    for (std::size_t i = result.body; i < end; ++i) {
        const char c = line[i];
        dashes += c == '-' ? 1 : 0;
        bars += c == '|' ? 1 : 0;
        const bool mark = staffMark(c) || (strung && staffMark(lowerOf(c)));
        known += c == '-' || c == '|' || isDigit(c) || mark ? 1U : 0U;
        letters += !mark && ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')) ? 1 : 0;
    }
    const std::size_t total = end - result.body;
    if (total < 4 || dashes + bars < 3 || (dashes + bars) * 5 < total || known * 10 < total * 9 ||
        (letters > 1 && !strung)) {
        return std::nullopt;
    }
    return result;
}

// --------------------------------------------------------------------------- prose

std::optional<core::TimeSignature> timeSignatureOf(std::string_view line) {
    std::string text = lowercase(trimmed(line));
    for (const std::string_view prefix : {"time signature", "time", "meter"}) {
        if (text.starts_with(prefix)) {
            text.erase(0, prefix.size());
            break;
        }
    }
    std::string_view rest = trimmed(text);
    if (!rest.empty() && (rest.front() == ':' || rest.front() == '=')) {
        rest = trimmed(rest.substr(1));
    }
    const std::size_t slash = rest.find('/');
    if (slash == std::string_view::npos || slash == 0 || slash > 2 || rest.size() - slash < 2 ||
        rest.size() - slash > 3) {
        return std::nullopt;
    }
    int numerator = 0;
    int denominator = 0;
    for (std::size_t i = 0; i < rest.size(); ++i) {
        if (i == slash) {
            continue;
        }
        if (!isDigit(rest[i])) {
            return std::nullopt;
        }
        int& value = i < slash ? numerator : denominator;
        value = value * 10 + (rest[i] - '0');
    }
    const bool powerOfTwo = denominator > 0 && (denominator & (denominator - 1)) == 0;
    if (numerator < 1 || numerator > core::TimeSignature::kMaxNumerator || !powerOfTwo ||
        denominator > 32) {
        return std::nullopt;
    }
    return core::TimeSignature(numerator, denominator);
}

// The first number in `text`, if it starts within `within` characters.
std::optional<int> numberIn(std::string_view text, std::size_t within) {
    for (std::size_t i = 0; i < text.size() && i < within; ++i) {
        if (isDigit(text[i])) {
            int value = 0;
            for (std::size_t j = i; j < text.size() && isDigit(text[j]) && j < i + 4; ++j) {
                value = value * 10 + (text[j] - '0');
            }
            return value;
        }
    }
    return std::nullopt;
}

std::optional<int> capoOf(std::string_view line) {
    const std::string text = lowercase(line);
    const std::size_t at = text.find("capo");
    if (at == std::string::npos) {
        return std::nullopt;
    }
    if (text.find("no capo") != std::string::npos) {
        return 0;
    }
    const std::string_view rest = std::string_view(text).substr(at + 4);
    // Roman numerals, as capo positions are often written.
    constexpr std::array<std::string_view, 12> kRoman{"i",   "ii",   "iii", "iv", "v",  "vi",
                                                      "vii", "viii", "ix",  "x",  "xi", "xii"};
    std::string_view word = trimmed(rest);
    if (!word.empty() && (word.front() == ':' || word.front() == '-')) {
        word = trimmed(word.substr(1));
    }
    word = word.substr(0, word.find_first_of(" ,.;)"));
    const auto found = std::ranges::find(kRoman, word);
    if (found != kRoman.end()) {
        return static_cast<int>(found - kRoman.begin()) + 1;
    }
    if (const auto fret = numberIn(rest, 16)) {
        return *fret <= core::Tuning::kMaxFret ? fret : std::nullopt;
    }
    return std::nullopt;
}

// The words of a lowercase line, without their punctuation.
std::vector<std::string_view> wordsOf(std::string_view text) {
    constexpr std::string_view kBetween = " \t,.;:()[]=-/\"'!";
    std::vector<std::string_view> words;
    for (std::size_t start = text.find_first_not_of(kBetween); start != std::string_view::npos;) {
        const std::size_t end = std::min(text.find_first_of(kBetween, start), text.size());
        words.push_back(text.substr(start, end - start));
        start = text.find_first_not_of(kBetween, end);
    }
    return words;
}

// A note named in a lowercase word: "d", "eb", "f#".
bool namesNote(std::string_view word) {
    return !word.empty() && word.front() >= 'a' && word.front() <= 'g' &&
           (word.size() == 1 || (word.size() == 2 && (word[1] == 'b' || word[1] == '#')));
}

// The note names `names` starts with, taken off it.
std::vector<Letter> leadingLetters(std::string_view& names) {
    std::vector<Letter> letters;
    while (!names.empty()) {
        if (names.front() == ' ' || names.front() == ',' || names.front() == '-') {
            names.remove_prefix(1);
            continue;
        }
        const auto letter = letterAt(names, 0);
        if (!letter) {
            break;
        }
        letters.push_back(letter->first);
        names.remove_prefix(letter->second);
    }
    return letters;
}

// Whether word `i` says how far a tuning is moved: "step by step" does not.
bool isStep(const std::vector<std::string_view>& words, std::size_t i) {
    const auto by = [&words](std::size_t first) {
        return first + 2 < words.size() && words[first] == "step" && words[first + 1] == "by" &&
               words[first + 2] == "step";
    };
    return words[i].find("step") != std::string_view::npos && !by(i) && !(i >= 2 && by(i - 2));
}

// Whether a step in a lowercase line may be about more than the lowest string,
// which drop D lowers by one itself. It is that string's own only when its
// clause names the string before the step and says nothing else.
bool stepsWholeGuitar(std::string_view text) {
    constexpr auto kOfOneString = std::to_array<std::string_view>(
        {"drop",    "d",   "tuning", "with", "tune", "tuned", "lower",  "lowered",
         "dropped", "the", "low",    "e",    "6th",  "sixth", "string", "is",
         "down",    "by",  "a",      "one",  "1",    "whole", "full"});
    while (!text.empty()) {
        const std::size_t end = std::min(text.find_first_of(",.;:"), text.size());
        const std::vector<std::string_view> words = wordsOf(text.substr(0, end));
        text.remove_prefix(std::min(end + 1, text.size()));
        bool lowest = false;
        bool alone = true;
        for (std::size_t i = 0; i < words.size(); ++i) {
            if (isStep(words, i)) {
                if (!lowest || !alone) {
                    return true;
                }
                continue;
            }
            lowest = lowest || words[i] == "6th" || words[i] == "sixth" ||
                     (words[i] == "e" && i > 0 && words[i - 1] == "low");
            alone = alone && std::ranges::contains(kOfOneString, words[i]);
        }
    }
    return false;
}

// A tuning written in prose, from the lowest string: "Tuning: D A D G B E",
// "Tuning: DADGAD", "Drop D", "half step down". Empty: written, but not one of
// these, so that a tuning named for another note is never read as another.
std::optional<std::vector<Letter>> tuningOf(std::string_view line) {
    const std::string text = lowercase(line);
    const std::size_t at = text.find("tuning");
    if (at == std::string::npos) {
        return std::nullopt;
    }
    const auto lettersOf = [](std::string_view names) {
        return leadingLetters(names);
    };
    const auto enough = [](const std::vector<Letter>& letters) {
        return letters.size() >= kMinStrings && letters.size() <= kMaxStrings;
    };
    const std::vector<std::string_view> words = wordsOf(text);
    bool stepped = false;
    for (std::size_t i = 0; i < words.size(); ++i) {
        stepped = stepped || isStep(words, i);
    }
    // Standard's letters beside a step are the shapes: the step says the pitch.
    const auto told = [&](const std::vector<Letter>& letters) {
        return enough(letters) && !(stepped && letters == lettersOf("E A D G B E"));
    };
    // Strings listed in brackets say the most: "Drop D (D A D G B E)".
    if (const std::size_t open = line.find('('); open != std::string_view::npos) {
        const std::size_t close = line.find(')', open);
        if (close != std::string_view::npos) {
            std::string_view inside = line.substr(open + 1, close - open - 1);
            const std::vector<Letter> listed = leadingLetters(inside);
            if (inside.empty() && told(listed)) {
                return listed;
            }
        }
    }
    // Then the letters after "tuning" (and a colon), in the original case: "b"
    // after a letter is a flat.
    std::string_view rest = trimmed(line.substr(at + 6));
    if (!rest.empty() && (rest.front() == ':' || rest.front() == '=' || rest.front() == '-')) {
        rest = trimmed(rest.substr(1));
    }
    if (std::vector<Letter> letters = leadingLetters(rest); told(letters)) {
        return letters;
    }
    bool dropD = false;
    bool dropOther = false; // "drop c", "drop db"
    bool up = false;
    for (std::size_t i = 0; i < words.size(); ++i) {
        const std::string_view next = i + 1 < words.size() ? words[i + 1] : std::string_view();
        if (words[i] == "drop" && namesNote(next)) {
            (next == "d" ? dropD : dropOther) = true;
        }
        up = up || words[i] == "up";
    }
    const bool half = text.find("half step") != std::string::npos ||
                      text.find("half-step") != std::string::npos ||
                      text.find("1/2 step") != std::string::npos;
    // A step of another size or upwards, or a drop on top of one, is not read.
    // In brackets after "drop D", a step is about the one string it lowers.
    const std::string_view unbracketed = std::string_view(text).substr(0, text.find('('));
    const bool whole = !half && (dropD ? stepsWholeGuitar(unbracketed) : stepped);
    if (dropOther || whole || (half && (up || dropD))) {
        return std::vector<Letter>{};
    }
    if (dropD) {
        return lettersOf("D A D G B E");
    }
    if (half) {
        return lettersOf("Eb Ab Db Gb Bb Eb");
    }
    const auto standard = std::ranges::find(words, std::string_view("standard"));
    if (standard == words.end()) {
        return std::vector<Letter>{}; // written, but not understood
    }
    // A bare "a" is the article or a pitch reference ("A = 440") unless it is
    // written as a note: in capitals, with no number after it. The note of
    // "key: Eb" or "key of Eb" is the song's, not the tuning's; that of
    // "tuning/key: Eb" is both.
    const auto isNote = [&](auto word) {
        const auto before = word - words.begin();
        if (!namesNote(*word) ||
            (before > 0 && word[-1] == "key" && !(before > 1 && word[-2] == "tuning")) ||
            (before > 1 && word[-1] == "of" && word[-2] == "key")) {
            return false;
        }
        const auto next = word + 1;
        return *word != "a" || (line[static_cast<std::size_t>(word->data() - text.data())] == 'A' &&
                                (next == words.end() || !isDigit(next->front())));
    };
    std::string_view note;
    if (standard != words.begin() && isNote(standard - 1)) {
        note = standard[-1];
    } else if (standard + 1 != words.end() && isNote(standard + 1)) {
        note = standard[1];
    }
    if (note.empty() || note == "e") {
        return lettersOf("E A D G B E");
    }
    if (note == "eb") {
        return lettersOf("Eb Ab Db Gb Bb Eb");
    }
    // The lowest strings of seven and eight: a staff with fewer strings takes
    // the standard tuning of its own number, said.
    if (note == "b") {
        return lettersOf("B E A D G B E");
    }
    if (note == "f#") {
        return lettersOf("F# B E A D G B E");
    }
    return std::vector<Letter>{};
}

std::optional<double> tempoOf(std::string_view line) {
    const std::string text = lowercase(line);
    const std::size_t bpm = text.find("bpm");
    const std::size_t tempo = text.find("tempo");
    if (bpm == std::string::npos && tempo == std::string::npos) {
        return std::nullopt;
    }
    std::optional<int> value;
    if (tempo != std::string::npos) {
        value = numberIn(std::string_view(text).substr(tempo + 5), 12);
    }
    if (!value && bpm != std::string::npos) {
        const std::size_t from = bpm > 8 ? bpm - 8 : 0;
        value = numberIn(std::string_view(text).substr(from, bpm - from), 8);
    }
    if (!value || !core::Tempo::inRange(*value)) {
        return std::nullopt;
    }
    return static_cast<double>(*value);
}

// "Title: Song" and the like: the credit a label names, and its text.
bool readCredit(std::string_view line, core::SongInfo& info) {
    const std::string_view text = trimmed(line);
    const std::size_t colon = text.find(':');
    if (colon == std::string_view::npos || colon > 16) {
        return false;
    }
    const std::string label = lowercase(trimmed(text.substr(0, colon)));
    const std::string value(trimmed(text.substr(colon + 1)));
    if (value.empty()) {
        return false;
    }
    std::string* field = nullptr;
    if (label == "title" || label == "song") {
        field = &info.title;
    } else if (label == "artist" || label == "band" || label == "by") {
        field = &info.artist;
    } else if (label == "album") {
        field = &info.album;
    } else if (label == "tabbed by" || label == "tab by" || label == "transcribed by") {
        field = &info.transcriber;
    }
    if (field == nullptr || !field->empty()) {
        return false;
    }
    *field = std::string(value);
    return true;
}

// --------------------------------------------------------------------------- tunings

// The open strings of `letters`, from the lowest string: the lowest one in the
// octave a guitar's (or with four or five strings a bass's) lowest string sits
// in, each next one the nearest above the one before.
std::optional<core::Tuning> tuningFromLetters(const std::vector<Letter>& letters) {
    if (letters.size() < kMinStrings || letters.size() > kMaxStrings) {
        return std::nullopt;
    }
    constexpr std::array<int, 7> kSemitones{0, 2, 4, 5, 7, 9, 11};
    const int lowest = letters.size() <= 5 ? 18 : 30; // F#0 for basses, F#1 for guitars
    std::vector<core::Pitch> pitches;
    int previous = lowest - 1;
    for (const Letter& letter : letters) {
        const int base = kSemitones.at(static_cast<std::size_t>(letter.step)) + letter.alter;
        int octave = -1;
        while ((octave + 1) * core::kSemitonesPerOctave + base <= previous) {
            ++octave;
        }
        previous = (octave + 1) * core::kSemitonesPerOctave + base;
        if (previous > core::kMidiMax) {
            return std::nullopt;
        }
        pitches.emplace_back(letter.step, letter.alter, octave);
    }
    std::ranges::reverse(pitches); // string 1 is the highest
    return core::Tuning(std::span<const core::Pitch>(pitches));
}

core::Tuning standardTuning(std::size_t strings) {
    constexpr std::array<std::string_view, 5> kPresets{"bass", "bass-5", "guitar", "guitar-7",
                                                       "guitar-8"};
    return *core::Tuning::preset(kPresets.at(strings - kMinStrings));
}

const core::InstrumentPreset& presetFor(std::size_t strings) {
    switch (strings) {
    case 4:
        return *core::findInstrumentPreset("electric-bass");
    case 5:
        return *core::findInstrumentPreset("five-string-bass");
    case 7:
    case 8:
        return *core::findInstrumentPreset("seven-string-guitar");
    default:
        break;
    }
    return *core::findInstrumentPreset("electric-guitar");
}

// --------------------------------------------------------------------------- durations

std::optional<core::Duration> rhythmLetter(std::string_view token) {
    if (token.empty() || token.size() > 3) {
        return std::nullopt;
    }
    constexpr std::string_view kLetters = "whqest";
    const std::size_t value = kLetters.find(lowerOf(token.front()));
    if (value == std::string_view::npos) {
        return std::nullopt;
    }
    const std::size_t dots = token.size() - 1;
    if (token.substr(1).find_first_not_of('.') != std::string_view::npos) {
        return std::nullopt;
    }
    return core::Duration(static_cast<core::NoteValue>(value + 1), static_cast<int>(dots));
}

bool chordName(std::string_view token) {
    const auto parts = core::splitChordName(token);
    if (!parts || token.size() > 12) {
        return false;
    }
    return token.substr(1).find_first_not_of("#b0123456789majindugsMA+-()/ABCDEFG") ==
           std::string_view::npos;
}

// --------------------------------------------------------------------------- the reader

struct Span {
    std::size_t first = 0;
    std::size_t last = 0; // inclusive
    bool letRing = false;
};

// A note read from a string line, before the rhythm puts it on a beat.
struct Event {
    std::size_t column = 0;
    std::size_t width = 1;   // columns its fret takes, with an opening bracket
    std::size_t segment = 0; // the measure of the block it is in
    int string = 1;
    int fret = 0;
    core::NoteEffects effects{};
    bool tap = false;
    enum class Bend : std::uint8_t {
        None,
        Bend,
        BendRelease,
        PreBend,
        PreBendRelease
    } bend = Bend::None;
    int bendTarget = -1;
    bool bendGuessed = false; // no higher fret after the bend: a full step
};

// What is written over and under a run of staves: a rhythm line, palm mutes
// and let ring, chord names, how many times to play, and lines of words that
// may be lyrics.
struct Annotations {
    std::vector<Token> rhythm{};
    std::vector<Token> chords{};
    std::vector<Span> spans{};
    std::vector<Token> times{};
    std::vector<std::string_view> words{};
};

// The staves a run of lines is read as, one after the other: the tracks they
// went to (each staff of a run is another part sounding with the first), and
// the measure the first one starts at.
struct Run {
    std::vector<std::size_t> tracks{};
    std::size_t start = 0;
};

// A beat with notes, and the column of its first note.
struct NoteBeat {
    std::size_t measure = 0;
    std::size_t beat = 0;
    std::size_t column = 0;
};

// The marks a bar line carries.
struct BarLine {
    std::size_t first = 0;
    std::size_t last = 0; // inclusive
    bool repeatStart = false;
    bool repeatEnd = false;
    bool doubleBar = false;
};

struct HeaderMarks {
    std::optional<core::TimeSignature> time{};
    bool repeatStart = false;
    int repeatTimes = 0;
    bool doubleBar = false;
};

struct TrackData {
    core::Tuning tuning;
    int capo = 0;
    std::string name;
    const core::InstrumentPreset* preset = nullptr;
    core::Staff shape; // tuning and capo, for the pitches of frets
    core::SpellingPreference spelling = core::SpellingPreference::Sharps;
    std::vector<core::Measure> measures{};
};

class Reader {
public:
    Reader(std::string_view text, const TextTabOptions& options,
           const detail::ImportBudget& budget = detail::kDefaultImportBudget)
        : options_(options), budget_(budget, "Text tablature"), time_(options.time),
          timeWritten_(options.time.has_value()) {
        splitLines(text);
    }

    std::expected<ImportResult, FormatError> read();

private:
    void splitLines(std::string_view text);
    void readProse(std::string_view line, std::size_t lineIndex);
    void readRun(std::size_t first, std::size_t count);
    std::vector<std::size_t> partsOf(std::size_t first, std::size_t count) const;
    Annotations annotationsOf(std::size_t first, std::size_t end) const;
    void readBlock(std::size_t first, std::size_t count, const Annotations& notes, Run& run);
    TrackData& trackFor(const std::vector<StringLine>& strings, std::size_t first, Run& run);
    std::vector<Event> eventsOf(std::size_t string, std::span<const std::size_t> segmentOf,
                                std::vector<std::uint8_t>& unknown);
    void sing(TrackData& track, std::span<const std::string_view> words,
              std::span<const NoteBeat> beats, std::size_t measure);
    char at(std::size_t string, std::size_t column) const;

    const TextTabOptions& options_;
    detail::BudgetCounter budget_;
    std::string spaced_;                  // the text with its tabs and no-break spaces as spaces
    std::vector<std::string_view> lines_; // into the text, or into spaced_
    // The block being read: its lines, and their music from column origin_.
    std::vector<StringLine> strings_;
    std::vector<std::string_view> music_;
    std::size_t origin_ = 0;

    std::vector<TrackData> tracks_;
    std::vector<HeaderMarks> headers_;
    core::SongInfo info_{};
    std::optional<double> tempo_{};
    std::optional<core::TimeSignature> time_{};
    bool timeWritten_ = false;
    bool timeAssumed_ = false; // a measure read before any time signature
    std::optional<std::vector<Letter>> writtenTuning_{};
    int capo_ = 0;
    detail::ChordPool chords_;
    detail::Warnings warnings_;
};

void Reader::splitLines(std::string_view text) {
    if (text.starts_with("\xEF\xBB\xBF")) {
        text.remove_prefix(3);
    }
    if (text.find('\t') != std::string_view::npos ||
        text.find("\xC2\xA0") != std::string_view::npos) {
        spaced_ = spaced(text);
        text = spaced_;
    }
    std::size_t start = 0;
    while (start <= text.size()) {
        std::size_t end = text.find_first_of("\r\n", start);
        if (end == std::string_view::npos) {
            end = text.size();
        }
        lines_.push_back(text.substr(start, end - start));
        if (end == text.size()) {
            break;
        }
        start = end + (text[end] == '\r' && end + 1 < text.size() && text[end + 1] == '\n' ? 2 : 1);
    }
}

void Reader::readProse(std::string_view line, std::size_t lineIndex) {
    if (blank(line)) {
        return;
    }
    if (const auto time = timeSignatureOf(line)) {
        if (!options_.time) {
            time_ = time;
            timeWritten_ = true;
        }
        return;
    }
    if (readCredit(line, info_)) {
        return;
    }
    // One line may say several: "Standard tuning, capo 2, 96 bpm".
    if (const auto tuning = tuningOf(line)) {
        if (tuning->empty()) {
            warnings_.add({}, "tuning not understood",
                          detail::Warnings::Location::atLine(lineIndex));
        } else {
            writtenTuning_ = tuning;
        }
    }
    if (const auto capo = capoOf(line)) {
        capo_ = *capo;
    }
    if (const auto tempo = tempoOf(line); tempo && !tempo_) {
        tempo_ = tempo;
    }
}

char Reader::at(std::size_t string, std::size_t column) const {
    const std::string_view music = music_[string];
    const std::size_t index = column - origin_; // wraps round before the music
    return index < music.size() ? music[index] : ' ';
}

// The track of a staff: the first with its tuning that no staff of the same
// run went to, or a new one. A staff beside another in a run starts where that
// one does; any other new track starts at the first measure, said.
TrackData& Reader::trackFor(const std::vector<StringLine>& strings, std::size_t first, Run& run) {
    std::optional<core::Tuning> tuning;
    bool flats = false;
    // A tuning the options give for as many strings wins over the letters.
    const auto given = std::ranges::find_if(options_.tunings, [&](const core::Tuning& t) {
        return std::cmp_equal(t.stringCount(), strings.size());
    });
    if (given != options_.tunings.end()) {
        tuning = *given;
        for (int s = 1; s <= given->stringCount(); ++s) {
            flats = flats || given->openString(s).alter() < 0;
        }
    } else {
        std::vector<Letter> letters;
        for (const StringLine& line : strings) {
            if (line.label) {
                letters.push_back(*line.label);
            }
        }
        std::ranges::reverse(letters);
        flats = std::ranges::any_of(letters, [](const Letter& l) { return l.alter < 0; });
        if (letters.size() == strings.size()) {
            tuning = tuningFromLetters(letters);
        }
    }
    bool assumed = false;
    if (!tuning && writtenTuning_ && writtenTuning_->size() == strings.size()) {
        tuning = tuningFromLetters(*writtenTuning_);
        flats = std::ranges::any_of(*writtenTuning_, [](const Letter& l) { return l.alter < 0; });
    }
    if (!tuning) {
        tuning = standardTuning(strings.size());
        assumed = true;
    }
    for (std::size_t t = 0; t < tracks_.size(); ++t) {
        if (tracks_[t].tuning == *tuning && std::ranges::find(run.tracks, t) == run.tracks.end()) {
            run.tracks.push_back(t);
            return tracks_[t];
        }
    }
    const core::InstrumentPreset& preset = presetFor(strings.size());
    std::size_t same = 1;
    for (const TrackData& track : tracks_) {
        same += track.preset == &preset ? 1 : 0;
    }
    std::string name(preset.name);
    if (same > 1) {
        name += std::format(" {}", same);
    }
    TrackData track{.tuning = *tuning,
                    .capo = capo_,
                    .name = name,
                    .preset = &preset,
                    .shape = core::Staff(preset.clefs.front(), *tuning, capo_),
                    .spelling =
                        flats ? core::SpellingPreference::Flats : core::SpellingPreference::Sharps};
    if (assumed) {
        warnings_.add(name, "no tuning written: standard tuning assumed");
    }
    if (!tracks_.empty() && run.tracks.empty()) {
        warnings_.add(name, "staves with another tuning read as another track, from measure 1",
                      detail::Warnings::Location::atLine(first));
    }
    budget_.checkTracks(tracks_.size() + 1);
    budget_.checkTrackStaffMeasures(tracks_.size() + 1, headers_.size());
    run.tracks.push_back(tracks_.size());
    tracks_.push_back(std::move(track));
    return tracks_.back();
}

// The notes of one string of the block, read in one pass over its columns.
// `segmentOf` gives each column's measure, kBarColumn for a bar line's and
// kNone for columns outside every measure (not read). A technique written
// against a bar line carries over it: "5h|7", "7/|9", "5|h7", and "7b|9",
// whose target after the bar line is the bent note held into the measure.
// `unknown` marks the measures with marks not understood.
std::vector<Event> Reader::eventsOf(std::size_t string, std::span<const std::size_t> segmentOf,
                                    std::vector<std::uint8_t>& unknown) {
    const std::size_t end = origin_ + segmentOf.size();
    const auto segmentAt = [&](std::size_t column) {
        return column >= origin_ && column < end ? segmentOf[column - origin_] : kNone;
    };
    std::vector<Event> events;
    std::size_t last = kNone;     // the string's last note in `events`
    std::size_t chainEnd = kNone; // the column after it and its techniques
    bool legato = false;
    bool tapNext = false;
    core::SlideIn slideIn = core::SlideIn::None;
    enum class Await : std::uint8_t { None, BendTarget, ReleaseTarget, Slide } await = Await::None;
    char slide = '/';
    enum class Bracket : std::uint8_t { None, Natural, Artificial, Ghost } bracket = Bracket::None;
    std::size_t bracketColumn = kNone;

    const auto settle = [&] {
        if (await == Await::Slide && last != kNone) {
            events[last].effects.slideOut =
                slide == '/' ? core::SlideOut::Upwards : core::SlideOut::Downwards;
        }
        await = Await::None;
        legato = false;
    };
    const auto adjacent = [&](std::size_t column) {
        return last != kNone && column == chainEnd;
    };

    for (std::size_t c = origin_; c < end; ++c) {
        const std::size_t segment = segmentOf[c - origin_];
        if (segment == kNone) {
            settle();
            continue;
        }
        const char ch = at(string, c);
        if (segment == kBarColumn) {
            if ((ch == '|' || ch == ':' || ch == '*') && adjacent(c)) {
                chainEnd = c + 1;
            } else {
                settle();
            }
            continue;
        }
        // The next column, when it is in the same measure.
        const auto next = [&] {
            return segmentAt(c + 1) == segment ? at(string, c + 1) : ' ';
        };
        if (isDigit(ch) || ch == 'x' || ch == 'X') {
            int value = 0;
            std::size_t length = 1;
            const bool dead = !isDigit(ch);
            if (!dead) {
                value = ch - '0';
                const char second = next();
                if (isDigit(second) && value * 10 + (second - '0') <= core::Tuning::kMaxFret) {
                    value = value * 10 + (second - '0');
                    length = 2;
                }
            }
            if (!dead && (await == Await::BendTarget || await == Await::ReleaseTarget) &&
                adjacent(c)) {
                if (await == Await::BendTarget) {
                    events[last].bendTarget = value;
                    if (events[last].segment != segment) {
                        Event held{.column = c,
                                   .width = length,
                                   .segment = segment,
                                   .string = events[last].string,
                                   .fret = events[last].fret,
                                   .bend = Event::Bend::PreBend,
                                   .bendTarget = value};
                        held.effects.tiedFromPrevious = true;
                        events.push_back(held);
                        last = events.size() - 1;
                    }
                }
                chainEnd = c + length;
                await = Await::None;
                c += length - 1;
                continue;
            }
            Event event{.column =
                            bracket != Bracket::None && bracketColumn + 1 == c ? bracketColumn : c,
                        .segment = segment,
                        .string = static_cast<int>(string) + 1,
                        .fret = value,
                        .tap = tapNext};
            event.width = c + length - event.column;
            event.effects.deadNote = dead;
            event.effects.legatoFromPrevious = legato && adjacent(c);
            event.effects.slideIn = slideIn;
            if (bracket == Bracket::Natural) {
                event.effects.harmonic = {.kind = core::HarmonicKind::Natural,
                                          .fretTenths = static_cast<std::int16_t>(value * 10)};
            } else if (bracket == Bracket::Artificial) {
                event.effects.harmonic = {.kind = core::HarmonicKind::Artificial,
                                          .fretTenths = 120};
            } else if (bracket == Bracket::Ghost) {
                event.effects.ghost = true;
            }
            if (await == Await::Slide && adjacent(c)) {
                events[last].effects.slideOut = core::SlideOut::Legato;
            } else if (await == Await::BendTarget || await == Await::Slide) {
                settle();
            }
            events.push_back(event);
            last = events.size() - 1;
            chainEnd = c + length;
            legato = false;
            tapNext = false;
            slideIn = core::SlideIn::None;
            await = Await::None;
            c += length - 1;
            continue;
        }
        switch (lowerOf(ch)) {
        case 'h':
        case 'p':
            if (adjacent(c)) {
                settle();
                legato = true;
                chainEnd = c + 1;
            } else {
                unknown[segment] = 1;
            }
            break;
        case 'b':
            if (adjacent(c)) {
                Event& event = events[last];
                // "(7)b9": the fret in brackets is bent before it is struck.
                if (event.effects.ghost && at(string, c - 1) == ')') {
                    event.effects.ghost = false;
                    event.bend = Event::Bend::PreBend;
                } else {
                    event.bend = Event::Bend::Bend;
                }
                await = Await::BendTarget;
                chainEnd = c + 1;
            } else {
                unknown[segment] = 1;
            }
            break;
        case 'r':
            if (adjacent(c) && events[last].bend != Event::Bend::None) {
                Event& event = events[last];
                event.bend =
                    event.bend == Event::Bend::PreBend || event.bend == Event::Bend::PreBendRelease
                        ? Event::Bend::PreBendRelease
                        : Event::Bend::BendRelease;
                await = Await::ReleaseTarget;
                chainEnd = c + 1;
            } else {
                unknown[segment] = 1;
            }
            break;
        case '/':
        case '\\':
        case 's':
            if (adjacent(c)) {
                await = Await::Slide;
                slide = lowerOf(ch) == 's' ? '\\' : ch;
                chainEnd = c + 1;
            } else if (isDigit(next())) {
                slideIn = ch == '\\' ? core::SlideIn::FromAbove : core::SlideIn::FromBelow;
            } else {
                unknown[segment] = 1;
            }
            break;
        case '~':
            if (adjacent(c)) {
                settle();
                events[last].effects.vibrato = core::Vibrato::Slight;
                chainEnd = c + 1;
            }
            break;
        case 't':
            if (isDigit(next())) {
                tapNext = true;
            } else if (adjacent(c)) {
                events[last].tap = true;
                chainEnd = c + 1;
            } else {
                unknown[segment] = 1;
            }
            break;
        case '(':
            // "7b(9)", "7b9r(7)": the fret a bend or its release reaches, in
            // brackets.
            if ((await == Await::BendTarget || await == Await::ReleaseTarget) && adjacent(c) &&
                isDigit(next()) &&
                (at(string, c + 2) == ')' ||
                 (isDigit(at(string, c + 2)) && at(string, c + 3) == ')'))) {
                chainEnd = c + 1;
                break;
            }
            [[fallthrough]];
        case '<':
        case '[':
            settle();
            bracket = ch == '<'   ? Bracket::Natural
                      : ch == '[' ? Bracket::Artificial
                                  : Bracket::Ghost;
            bracketColumn = c;
            break;
        case '>':
        case ']':
        case ')':
            bracket = Bracket::None;
            if (last != kNone && chainEnd == c) {
                chainEnd = c + 1;
            }
            break;
        case '-':
        case '|':
        case ' ':
        case '*':
        case ':':
        case '.':
        case '=':
            settle();
            break;
        default:
            settle();
            unknown[segment] = 1;
            break;
        }
    }
    settle();
    for (Event& event : events) {
        if (event.bend == Event::Bend::None) {
            continue;
        }
        int cents = (event.bendTarget - event.fret) * 100;
        if (event.bendTarget < 0 || cents <= 0) {
            event.bendGuessed = true;
            cents = 200;
        }
        cents = std::min(cents, core::BendCurve::kMaxCents);
        switch (event.bend) {
        case Event::Bend::Bend:
            event.effects.bend = core::BendCurve::bend(cents);
            break;
        case Event::Bend::BendRelease:
            event.effects.bend = core::BendCurve::bendRelease(cents);
            break;
        case Event::Bend::PreBend:
            event.effects.bend = core::BendCurve::preBend(cents);
            break;
        case Event::Bend::PreBendRelease:
            event.effects.bend = core::BendCurve::preBendRelease(cents);
            break;
        case Event::Bend::None:
            break;
        }
    }
    return events;
}

// Where the notes of a measure fall: the slots of a grid, from the spacing of
// their columns. `columns` are the onsets in order, the measure spans [from, to).
// On a grid of triplets (a third of a plain value) every three slots from the
// start are a group: what lies inside one is a triplet, what spans whole
// groups a plain value.
struct Placement {
    core::Fraction grid{};
    std::vector<std::int64_t> slots{};
    std::int64_t count = 0; // slots in the measure
    bool triplets = false;
};

// The durations of slots [from, to) of a placement.
std::vector<core::Duration> spanOf(const Placement& placement, std::int64_t from, std::int64_t to) {
    if (!placement.triplets) {
        return core::splitIntoDurations(placement.grid * core::Fraction(to - from));
    }
    std::vector<core::Duration> durations;
    while (from < to) {
        const std::int64_t group = (from / 3 + 1) * 3; // where the group of `from` ends
        if (from % 3 == 0 && to >= group) {
            const std::int64_t whole = (to - from) / 3 * 3;
            for (const core::Duration duration :
                 core::splitIntoDurations(placement.grid * core::Fraction(whole))) {
                durations.push_back(duration);
            }
            from += whole;
            continue;
        }
        const std::int64_t until = std::min(to, group);
        // A triplet is written as the value half as long again as it sounds.
        const core::Fraction written =
            placement.grid * core::Fraction(until - from) * core::Fraction(3, 2);
        core::NoteValue value = core::NoteValue::Eighth;
        for (int v = static_cast<int>(core::NoteValue::Whole);
             v <= static_cast<int>(core::NoteValue::HundredTwentyEighth); ++v) {
            if (core::Duration(static_cast<core::NoteValue>(v)).length() == written) {
                value = static_cast<core::NoteValue>(v);
            }
        }
        durations.emplace_back(value, 0, core::Tuplet(3, 2));
        from = until;
    }
    return durations;
}

// Whether every note of a placement on triplets lies inside a group or over
// whole groups (rests are split as they fall).
bool fitsTriplets(const Placement& placement) {
    for (std::size_t k = 0; k < placement.slots.size(); ++k) {
        const std::int64_t from = placement.slots[k];
        const std::int64_t to =
            k + 1 < placement.slots.size() ? placement.slots[k + 1] : placement.count;
        const bool whole = from % 3 == 0 && to % 3 == 0;
        if (!whole && from / 3 != (to - 1) / 3) {
            return false;
        }
    }
    return true;
}

// The fallback: each column the same time, the coarsest grid that puts every
// note within a column of where it is written, or the finest.
Placement placeByProportion(const std::vector<std::size_t>& columns, std::size_t from,
                            std::size_t to, const core::Fraction& length) {
    const std::size_t lead = columns.front() - from;
    std::size_t gap = to - columns.back();
    for (std::size_t i = 1; i < columns.size(); ++i) {
        gap = std::min(gap, columns[i] - columns[i - 1]);
    }
    // A short lead is the dashes tabs put after a bar line: the first note is
    // on the downbeat. A long one is a rest.
    const std::size_t origin = lead <= gap ? columns.front() : from;
    const double span = static_cast<double>(std::max<std::size_t>(to - origin, 1));
    Placement best;
    for (const std::int64_t denominator : {4, 8, 16, 32, 64}) {
        const core::Fraction grid(1, denominator);
        const core::Fraction count = length / grid;
        if (count.denominator() != 1) {
            continue;
        }
        Placement placement{.grid = grid, .count = count.numerator()};
        const double perSlot = span / static_cast<double>(placement.count);
        bool fits = true;
        for (const std::size_t column : columns) {
            const double at = static_cast<double>(column - origin);
            const auto slot = static_cast<std::int64_t>(std::lround(at / perSlot));
            if (std::abs(static_cast<double>(slot) * perSlot - at) > 1.0 ||
                slot >= placement.count ||
                (!placement.slots.empty() && slot <= placement.slots.back())) {
                fits = false;
            }
            placement.slots.push_back(std::clamp<std::int64_t>(slot, 0, placement.count - 1));
        }
        best = std::move(placement);
        if (fits) {
            return best;
        }
    }
    // None fits within a column: the finest grid, the notes kept in order.
    std::int64_t next = 0;
    for (std::int64_t& slot : best.slots) {
        slot = std::max(slot, next);
        next = slot + 1;
    }
    for (std::size_t i = best.slots.size(); i-- > 0;) {
        const auto latest = best.count - static_cast<std::int64_t>(best.slots.size() - i);
        best.slots[i] = std::min(best.slots[i], latest);
    }
    return best;
}

// The rhythm a measure's spacing suggests. The smallest gap between two notes
// is the unit, and every gap a whole number of units; dashes before the first
// note are padding unless there are more than a unit of them (then a rest),
// and the space after the last note is its length. The measure is then the
// grid whose slots come nearest that count of units, the last note taking
// what is left.
Placement placeBySpacing(const std::vector<std::size_t>& columns, std::size_t from, std::size_t to,
                         const core::Fraction& length) {
    std::vector<core::Fraction> grids; // the grids the measure divides into, coarsest first
    for (const std::int64_t denominator : {1, 2, 4, 8, 16, 32, 64}) {
        if ((length / core::Fraction(1, denominator)).denominator() == 1) {
            grids.emplace_back(1, denominator);
        }
    }
    const auto slotsOf = [&length](const core::Fraction& grid) {
        return (length / grid).numerator();
    };
    const std::size_t lead = columns.front() - from;
    const std::size_t trail = to - columns.back();
    if (columns.size() == 1) {
        if (lead <= std::max<std::size_t>(2, trail)) {
            return Placement{.grid = length, .slots = {0}, .count = 1};
        }
        const auto grid =
            std::ranges::find_if(grids, [&](const auto& g) { return slotsOf(g) >= 4; });
        const core::Fraction chosen = grid == grids.end() ? grids.back() : *grid;
        const std::int64_t count = slotsOf(chosen);
        const auto slot = std::lround(static_cast<double>(lead) * static_cast<double>(count) /
                                      static_cast<double>(to - from));
        return Placement{.grid = chosen,
                         .slots = {std::clamp<std::int64_t>(slot, 0, count - 1)},
                         .count = count};
    }
    std::size_t smallest = to - from;
    for (std::size_t i = 1; i < columns.size(); ++i) {
        smallest = std::min(smallest, columns[i] - columns[i - 1]);
    }
    std::size_t unit = smallest;
    std::vector<std::int64_t> units;
    for (;;) {
        units.clear();
        bool clean = true;
        for (std::size_t i = 1; i < columns.size(); ++i) {
            const double ratio =
                static_cast<double>(columns[i] - columns[i - 1]) / static_cast<double>(unit);
            const auto rounded = std::max<std::int64_t>(1, std::lround(ratio));
            clean = clean && std::abs(ratio - static_cast<double>(rounded)) <= 0.34;
            units.push_back(rounded);
        }
        if (clean || unit == 1) {
            break;
        }
        unit /= 2;
    }
    const double perUnit = static_cast<double>(unit);
    const std::int64_t rest =
        lead > smallest ? std::lround((static_cast<double>(lead) - 1.0) / perUnit) : 0;
    std::int64_t inner = 0;
    for (const std::int64_t u : units) {
        inner += u;
    }
    const std::int64_t total =
        rest + inner + std::max<std::int64_t>(1, std::lround(static_cast<double>(trail) / perUnit));
    // Triplets: when no plain grid has as many slots as there are units and a
    // grid of triplets has, the notes go on that one if they fit its groups.
    if (std::ranges::none_of(grids,
                             [&](const core::Fraction& grid) { return slotsOf(grid) == total; })) {
        for (const std::int64_t denominator : {6, 12, 24, 48}) {
            const core::Fraction count = length / core::Fraction(1, denominator);
            if (count.denominator() != 1 || count.numerator() != total || total % 3 != 0) {
                continue;
            }
            Placement placement{.grid = core::Fraction(1, denominator),
                                .slots = {rest},
                                .count = total,
                                .triplets = true};
            for (const std::int64_t u : units) {
                placement.slots.push_back(placement.slots.back() + u);
            }
            if (fitsTriplets(placement)) {
                return placement;
            }
        }
    }
    std::optional<core::Fraction> chosen;
    for (const core::Fraction& grid : grids) {
        const std::int64_t count = slotsOf(grid);
        if (count < rest + inner + 1) {
            continue;
        }
        if (!chosen || std::abs(count - total) <= std::abs(slotsOf(*chosen) - total)) {
            chosen = grid;
        }
    }
    if (!chosen) {
        return placeByProportion(columns, from, to, length);
    }
    Placement placement{.grid = *chosen, .slots = {rest}, .count = slotsOf(*chosen)};
    for (const std::int64_t u : units) {
        placement.slots.push_back(placement.slots.back() + u);
    }
    return placement;
}

// The rhythm a measure's columns give when a beat takes `beatColumns` of them
// (ADR-0256): each column is that part of a beat. Some of the dashes before
// the first note may be padding (tabs put one or two after a bar line): as
// many as put the notes on the coarsest grid, and among those as leave the
// beats ending nearest the next bar line, the fewest on a tie. Notes inside a
// beat of three or six columns are triplets. std::nullopt when no padding
// keeps every note inside the measure's beats, or no value can be written on
// the grid.
std::optional<Placement> placeByColumns(const std::vector<std::size_t>& columns, std::size_t from,
                                        std::size_t to, const core::TimeSignature& time,
                                        int beatColumns) {
    const core::Fraction column(1, std::int64_t{time.denominator()} * beatColumns);
    const std::int64_t count = (time.measureLength() / column).numerator();
    const auto width = static_cast<std::int64_t>(to - from);
    const auto lead = static_cast<std::int64_t>(columns.front() - from);
    const auto last = static_cast<std::int64_t>(columns.back() - from);
    std::optional<std::int64_t> padding;
    std::int64_t step = 0;
    for (std::int64_t p = std::max<std::int64_t>(0, last - count + 1); p <= lead; ++p) {
        std::int64_t grid = count;
        for (const std::size_t at : columns) {
            grid = std::gcd(grid, static_cast<std::int64_t>(at - from) - p);
        }
        const auto miss = [&](std::int64_t q) {
            return std::abs(width - q - count);
        };
        if (!padding || grid > step || (grid == step && miss(p) < miss(*padding))) {
            padding = p;
            step = grid;
        }
    }
    if (!padding) {
        return std::nullopt;
    }
    // The notes on the coarsest grid they lie on: plain values, or triplets.
    std::vector<std::int64_t> slots;
    slots.reserve(columns.size());
    for (const std::size_t at : columns) {
        slots.push_back((static_cast<std::int64_t>(at - from) - *padding) / step);
    }
    Placement placement{
        .grid = column * core::Fraction(step), .slots = std::move(slots), .count = count / step};
    const auto d = static_cast<std::uint64_t>(placement.grid.denominator());
    if (std::has_single_bit(d)) {
        return d <= 64 ? std::optional(std::move(placement)) : std::nullopt;
    }
    placement.triplets = true;
    const bool written = d % 3 == 0 && std::has_single_bit(d / 3) && d <= 96;
    return written && placement.count % 3 == 0 && fitsTriplets(placement)
               ? std::optional(std::move(placement))
               : std::nullopt;
}

// A letter of a word: ASCII letters, and any byte of a UTF-8 sequence.
bool wordLetter(char c) noexcept {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           static_cast<unsigned char>(c) >= 0x80;
}

// Whether a line's words may be sung: no digits, no label ending in ":", a
// word of two letters or more, letters at least half the marks, and not only
// chord names. "x2" is how many times to play, not a word.
bool wordsToSing(std::span<const Token> tokens) {
    std::size_t letters = 0;
    std::size_t others = 0;
    bool word = false;
    bool chords = true;
    for (const Token& token : tokens) {
        if (timesOf(token.text)) {
            continue;
        }
        if (token.text.back() == ':') {
            return false;
        }
        chords = chords && chordName(token.text);
        std::size_t run = 0;
        for (const char c : token.text) {
            if (isDigit(c)) {
                return false;
            }
            if (wordLetter(c)) {
                ++letters;
                ++run;
                word = word || run >= 2;
            } else {
                ++others;
                run = 0;
            }
        }
    }
    return word && !chords && letters >= others;
}

// What is written over a run of staves (up to three lines, up to a blank or
// another staff) and under it (likewise): see Annotations.
Annotations Reader::annotationsOf(std::size_t first, std::size_t end) const {
    Annotations notes;
    const auto annotate = [&notes](std::string_view line, bool above) {
        const std::vector<Token> tokens = tokensOf(line);
        if (tokens.empty()) {
            return;
        }
        const bool rhythmLine =
            std::ranges::all_of(tokens,
                                [](const Token& t) { return rhythmLetter(t.text).has_value(); }) &&
            std::ranges::any_of(tokens, [](const Token& t) { return t.text != "E"; });
        if (rhythmLine) {
            notes.rhythm = tokens;
            return;
        }
        if (above &&
            std::ranges::all_of(tokens, [](const Token& t) { return chordName(t.text); })) {
            notes.chords = tokens;
            return;
        }
        const std::string text = lowercase(line);
        const std::size_t spans = notes.spans.size();
        for (const std::string_view mark : {"p.m.", "pm", "let ring", "l.r."}) {
            for (std::size_t at = text.find(mark); at != std::string::npos;
                 at = text.find(mark, at + mark.size())) {
                const auto letter = [&text](std::size_t i) {
                    return i < text.size() && text[i] >= 'a' && text[i] <= 'z';
                };
                if ((at > 0 && letter(at - 1)) || letter(at + mark.size())) {
                    continue; // "bpm", "pmd": a word, not the mark
                }
                Span span{.first = at, .last = at + mark.size() - 1};
                span.letRing = mark.front() == 'l';
                for (std::size_t i = at + mark.size(); i < text.size(); ++i) {
                    if (text[i] == '-' || text[i] == '.' || text[i] == '_' || text[i] == '|' ||
                        text[i] == '=') {
                        span.last = i;
                    } else if (text[i] != ' ' || (i + 1 < text.size() && text[i + 1] == ' ')) {
                        break;
                    }
                }
                notes.spans.push_back(span);
            }
        }
        for (const Token& token : tokens) {
            if (timesOf(token.text)) {
                notes.times.push_back(token);
            }
        }
        if (!above && notes.spans.size() == spans && wordsToSing(tokens)) {
            notes.words.push_back(line);
        }
    };
    for (std::size_t i = first, n = 0; i-- > 0 && n < 3; ++n) {
        if (blank(lines_[i]) || stringLine(lines_[i])) {
            break;
        }
        annotate(lines_[i], true);
    }
    for (std::size_t i = end; i < lines_.size() && i < end + 3; ++i) {
        if (blank(lines_[i]) || stringLine(lines_[i])) {
            break;
        }
        annotate(lines_[i], false);
    }
    return notes;
}

// The time signature a measure's rhythm letters fill: x/4, else x/8 or x/16.
std::optional<core::TimeSignature> meterOf(const core::Fraction& length) {
    if (length <= core::Fraction(0)) {
        return std::nullopt;
    }
    for (const std::int64_t denominator : {4, 8, 16}) {
        const core::Fraction beats = length * core::Fraction(denominator);
        if (beats.denominator() == 1 && beats.numerator() <= core::TimeSignature::kMaxNumerator) {
            return core::TimeSignature(static_cast<int>(beats.numerator()),
                                       static_cast<int>(denominator));
        }
    }
    return std::nullopt;
}

struct SpanGroup {
    std::vector<Span> palmMute{};
    std::vector<Span> letRing{};
};

SpanGroup splitAndMergeSpans(std::span<const Span> spans) {
    SpanGroup group;
    for (const Span& span : spans) {
        (span.letRing ? group.letRing : group.palmMute).push_back(span);
    }
    const auto merge = [](std::vector<Span>& list) {
        if (list.size() <= 1) {
            return;
        }
        std::ranges::sort(list, {}, &Span::first);
        std::size_t out = 0;
        for (std::size_t i = 1; i < list.size(); ++i) {
            if (list[i].first <= list[out].last) {
                list[out].last = std::max(list[out].last, list[i].last);
            } else {
                list[++out] = list[i];
            }
        }
        list.resize(out + 1);
    };
    merge(group.palmMute);
    merge(group.letRing);
    return group;
}

void Reader::readBlock(std::size_t first, std::size_t count, const Annotations& notes, Run& run) {
    strings_.clear();
    music_.clear();
    std::size_t body = 0;
    for (std::size_t i = first; i < first + count; ++i) {
        strings_.push_back(*stringLine(lines_[i]));
        body = std::max(body, strings_.back().body);
    }
    // Each line's music, shifted so that all start in column `body` when
    // their labels differ in width.
    origin_ = body;
    std::size_t end = 0;
    for (std::size_t s = 0; s < count; ++s) {
        const StringLine& line = strings_[s];
        music_.push_back(lines_[first + s].substr(line.body, line.end - line.body));
        end = std::max(end, body + music_.back().size());
    }
    const bool top = run.tracks.empty();
    TrackData& track = trackFor(strings_, first, run);
    if (top) {
        run.start = track.measures.size();
    } else if (track.measures.size() < run.start) {
        budget_.checkMeasures(run.start);
        budget_.checkTrackStaffMeasures(tracks_.size(), std::max(headers_.size(), run.start));
        track.measures.resize(run.start); // measure rests until the staff beside it starts
    }
    const std::string_view who = track.name;

    // What each column holds, counted once over the strings.
    struct Column {
        std::uint8_t bars = 0;
        bool dots = false;
        bool frets = false;
        bool music = false; // a dash or a fret
    };
    std::vector<Column> columns(end - body);
    for (const std::string_view music : music_) {
        for (std::size_t i = 0; i < music.size(); ++i) {
            const char c = music[i];
            Column& column = columns[i];
            if (c == '|') {
                ++column.bars;
            }
            column.dots = column.dots || c == '*' || c == ':';
            column.frets = column.frets || isDigit(c);
            column.music = column.music || c == '-' || isDigit(c);
        }
    }

    // Bar lines: columns where half the strings or more have a '|', with the
    // repeat dots beside them.
    std::vector<BarLine> bars;
    const auto isBar = [&](std::size_t column) {
        return std::size_t{columns[column - body].bars} * 2 >= count;
    };
    const auto isDots = [&](std::size_t column) {
        return columns[column - body].dots && !columns[column - body].frets;
    };
    for (std::size_t c = body; c < end; ++c) {
        if (!isBar(c)) {
            continue;
        }
        BarLine bar{.first = c, .last = c};
        if (c > body && isDots(c - 1) && (bars.empty() || bars.back().last + 1 < c - 1)) {
            bar.first = c - 1;
            bar.repeatEnd = true;
        }
        std::size_t lines = 1;
        while (bar.last + 1 < end && (isBar(bar.last + 1) || isDots(bar.last + 1))) {
            ++bar.last;
            if (isBar(bar.last)) {
                ++lines;
            } else if (bar.last + 1 >= end || !isBar(bar.last + 1)) {
                bar.repeatStart = true;
            } else {
                bar.repeatEnd = true; // dots between bar lines close what is before
            }
        }
        bar.doubleBar = lines >= 2 && !bar.repeatStart && !bar.repeatEnd;
        bars.push_back(bar);
        c = bar.last;
    }

    // The measures: what lies between bar lines, and before the first or
    // after the last when notes or dashes are there.
    struct Segment {
        std::size_t from = 0;
        std::size_t to = 0;
        std::size_t barBefore = kNone;
        std::size_t barAfter = kNone;
    };
    std::vector<Segment> segments;
    const auto worth = [&](std::size_t from, std::size_t to) {
        std::size_t marks = 0;
        for (std::size_t c = from; c < to; ++c) {
            marks += columns[c - body].music ? 1U : 0U;
        }
        return marks >= 2;
    };
    std::size_t from = body;
    std::size_t before = kNone;
    for (std::size_t b = 0; b <= bars.size(); ++b) {
        const std::size_t to = b < bars.size() ? bars[b].first : end;
        if (to > from && worth(from, to)) {
            segments.push_back(Segment{from, to, before, b < bars.size() ? b : kNone});
        }
        if (b < bars.size()) {
            from = bars[b].last + 1;
            before = b;
        }
    }

    const std::size_t newMeasures = track.measures.size() + segments.size();
    budget_.checkMeasures(newMeasures);
    budget_.checkTrackStaffMeasures(tracks_.size(), std::max(headers_.size(), newMeasures));

    // Each column's measure, or a bar line's, or neither; then the notes of
    // every string, read once across the whole staff.
    std::vector<std::size_t> segmentOf(end - body, kNone);
    for (const BarLine& bar : bars) {
        std::fill(segmentOf.begin() + static_cast<std::ptrdiff_t>(bar.first - body),
                  segmentOf.begin() + static_cast<std::ptrdiff_t>(bar.last + 1 - body), kBarColumn);
    }
    for (std::size_t k = 0; k < segments.size(); ++k) {
        std::fill(segmentOf.begin() + static_cast<std::ptrdiff_t>(segments[k].from - body),
                  segmentOf.begin() + static_cast<std::ptrdiff_t>(segments[k].to - body), k);
    }
    std::vector<std::vector<Event>> eventsByString;
    std::vector<std::vector<std::uint8_t>> unknownByString;
    for (std::size_t s = 0; s < strings_.size(); ++s) {
        unknownByString.emplace_back(segments.size(), std::uint8_t{0});
        eventsByString.push_back(eventsOf(s, segmentOf, unknownByString.back()));
    }
    std::vector<std::size_t> cursors(strings_.size(), 0);

    std::vector<Token> times = notes.times;
    for (std::size_t s = 0; s < strings_.size(); ++s) {
        const std::string_view line = lines_[first + s];
        const std::string_view tail = line.substr(strings_[s].end);
        const std::size_t shift = body - strings_[s].body;
        for (const Token& token : tokensOf(tail)) {
            if (timesOf(token.text)) {
                times.push_back(Token{token.column + strings_[s].end + shift, token.text});
            }
        }
    }
    std::vector<int> barRepeatTimes;
    if (!bars.empty() && !times.empty()) {
        barRepeatTimes.assign(bars.size(), 0);
        for (const Token& token : times) {
            const auto next = std::ranges::upper_bound(bars, token.column + 2, {}, &BarLine::first);
            if (next != bars.begin()) {
                const auto barIndex = static_cast<std::size_t>(std::prev(next) - bars.begin());
                barRepeatTimes[barIndex] = *timesOf(token.text);
            }
        }
    }
    const SpanGroup spanGroup = splitAndMergeSpans(notes.spans);
    std::size_t rhythmCursor = 0;
    std::size_t pmCursor = 0;
    std::size_t lrCursor = 0;
    std::size_t chordCursor = 0;

    const std::size_t firstMeasure = track.measures.size();
    std::vector<NoteBeat> noteBeats;

    for (std::size_t k = 0; k < segments.size(); ++k) {
        const Segment& segment = segments[k];
        const std::size_t m = track.measures.size();
        if (headers_.size() <= m) {
            headers_.resize(m + 1);
        }

        // The rhythm letters over the measure; with no time signature
        // written, the meter they fill is the measure's.
        std::vector<Token> letters;
        core::Fraction filled;
        while (rhythmCursor < notes.rhythm.size() &&
               notes.rhythm[rhythmCursor].column < segment.from) {
            ++rhythmCursor;
        }
        while (rhythmCursor < notes.rhythm.size() &&
               notes.rhythm[rhythmCursor].column < segment.to) {
            const Token& token = notes.rhythm[rhythmCursor++];
            letters.push_back(token);
            filled = filled + rhythmLetter(token.text)->length();
        }
        bool meterFromLetters = false;
        if (!timeWritten_ && !letters.empty()) {
            if (const auto meter = meterOf(filled)) {
                if (time_ != meter) {
                    warnings_.add({}, "no time signature written: taken from the rhythm line", m);
                }
                time_ = meter;
                meterFromLetters = true;
            }
        }
        timeAssumed_ = timeAssumed_ || !time_;
        const core::TimeSignature time = time_.value_or(core::TimeSignature{});
        const core::Fraction length = time.measureLength();

        HeaderMarks& header = headers_[m];
        if (!header.time || m == firstMeasure || meterFromLetters) {
            header.time = time;
        }
        if (segment.barBefore != kNone && bars[segment.barBefore].repeatStart) {
            header.repeatStart = true;
        }
        if (segment.barAfter != kNone) {
            const BarLine& bar = bars[segment.barAfter];
            if (bar.repeatEnd) {
                header.repeatTimes = std::max(header.repeatTimes, 2);
            }
            header.doubleBar = header.doubleBar || bar.doubleBar;
            if (!barRepeatTimes.empty() && barRepeatTimes[segment.barAfter] > 0) {
                header.repeatTimes = barRepeatTimes[segment.barAfter];
            }
        }

        // The notes of every string, then the beats they start together.
        std::vector<Event> events;
        for (std::size_t s = 0; s < strings_.size(); ++s) {
            if (unknownByString[s][k] != 0) {
                warnings_.add(who, "marks not understood ignored", m);
            }
            const std::vector<Event>& found = eventsByString[s];
            std::size_t& cursor = cursors[s];
            for (; cursor < found.size() && found[cursor].segment == k; ++cursor) {
                if (found[cursor].bendGuessed) {
                    warnings_.add(who, "bend without a higher fret after it: a full step assumed",
                                  m);
                }
                events.push_back(found[cursor]);
            }
        }
        std::ranges::stable_sort(events, {}, &Event::column);
        for (Event& event : events) {
            while (pmCursor < spanGroup.palmMute.size() &&
                   spanGroup.palmMute[pmCursor].last < event.column) {
                ++pmCursor;
            }
            if (pmCursor < spanGroup.palmMute.size() &&
                event.column >= spanGroup.palmMute[pmCursor].first) {
                event.effects.palmMute = true;
            }
            while (lrCursor < spanGroup.letRing.size() &&
                   spanGroup.letRing[lrCursor].last < event.column) {
                ++lrCursor;
            }
            if (lrCursor < spanGroup.letRing.size() &&
                event.column >= spanGroup.letRing[lrCursor].first) {
                event.effects.letRing = true;
            }
        }
        // A note that starts inside another's fret ("10" over "8") is played
        // with it: tabs align two-digit frets either way.
        struct Cluster {
            std::size_t column = 0;
            std::size_t end = 0;
            std::vector<const Event*> events{};
        };
        std::vector<Cluster> clusters;
        for (const Event& event : events) {
            const bool join = !clusters.empty() && event.column < clusters.back().end &&
                              std::ranges::none_of(
                                  clusters.back().events,
                                  [&](const Event* e) { return e->string == event.string; });
            if (!join) {
                clusters.push_back(Cluster{event.column, event.column + event.width});
            }
            clusters.back().end = std::max(clusters.back().end, event.column + event.width);
            clusters.back().events.push_back(&event);
        }

        // Beats: from the rhythm line when it fills the measure, else from
        // the spacing.
        struct Planned {
            core::Duration duration{};
            std::vector<const Event*> events{};
            std::size_t column = kNone;
        };
        std::vector<Planned> planned;
        if (!letters.empty()) {
            for (const Token& letter : letters) {
                planned.push_back(Planned{*rhythmLetter(letter.text), {}, letter.column});
            }
            if (filled == length) {
                std::size_t letterCursor = 0;
                for (const Cluster& cluster : clusters) {
                    while (letterCursor + 1 < letters.size() &&
                           letters[letterCursor + 1].column <= cluster.column + 1) {
                        ++letterCursor;
                    }
                    const std::size_t beat = letterCursor;
                    for (const Event* event : cluster.events) {
                        auto& into = planned[beat].events;
                        if (std::ranges::any_of(
                                into, [&](const Event* e) { return e->string == event->string; })) {
                            warnings_.add(who,
                                          "two notes on a string in one beat of the rhythm "
                                          "line: the later dropped",
                                          m);
                        } else {
                            into.push_back(event);
                        }
                    }
                }
            } else {
                planned.clear();
                warnings_.add(who,
                              "rhythm line does not fill the measure: rhythm guessed from the "
                              "spacing",
                              m);
            }
        }
        const std::int64_t finest = (length / core::Fraction(1, 64)).numerator();
        if (std::cmp_greater(clusters.size(), finest)) {
            clusters.resize(static_cast<std::size_t>(finest));
            warnings_.add(who, "more notes than 64ths in the measure: the last dropped", m);
        }
        if (planned.empty() && !clusters.empty()) {
            std::vector<std::size_t> onsets;
            for (const Cluster& cluster : clusters) {
                onsets.push_back(cluster.column);
            }
            std::optional<Placement> placed;
            if (options_.beatColumns > 0) {
                placed =
                    placeByColumns(onsets, segment.from, segment.to, time, options_.beatColumns);
            }
            const bool guessed = !placed;
            const Placement placement =
                placed ? std::move(*placed)
                       : placeBySpacing(onsets, segment.from, segment.to, length);
            if (letters.empty() && guessed) {
                warnings_.add(who, "rhythm guessed from the spacing", m);
            }
            if (placement.slots.front() > 0) {
                for (const core::Duration rest : spanOf(placement, 0, placement.slots.front())) {
                    planned.push_back(Planned{rest});
                }
            }
            for (std::size_t c = 0; c < clusters.size(); ++c) {
                const std::int64_t endSlot =
                    c + 1 < clusters.size() ? placement.slots[c + 1] : placement.count;
                const auto parts = spanOf(placement, placement.slots[c], endSlot);
                for (std::size_t p = 0; p < parts.size(); ++p) {
                    planned.push_back(Planned{parts[p]});
                    if (p == 0) {
                        planned.back().events = clusters[c].events;
                        planned.back().column = clusters[c].column;
                    }
                }
            }
        }

        core::Measure measure;
        core::Voice& voice = measure.voices.front();
        for (const Planned& plan : planned) {
            budget_.checkBeatsPerVoice(voice.beats.size() + 1);
            budget_.addBeats(1);
            core::Beat beat{.duration = plan.duration};
            for (const Event* event : plan.events) {
                try {
                    core::Note note =
                        track.shape.frettedNote(event->string, event->fret, track.spelling);
                    note.effects = event->effects;
                    budget_.checkNotesPerBeat(beat.notes.size() + 1);
                    budget_.addNotes(1);
                    beat.notes.push_back(note);
                    if (event->tap) {
                        beat.effects.bassTechnique = core::BassTechnique::Tap;
                    }
                } catch (const std::exception&) {
                    warnings_.add(who, "frets past the neck dropped", m);
                }
            }
            std::ranges::sort(beat.notes, {}, [](const core::Note& note) {
                return note.position ? note.position->string : 0;
            });
            const bool sung =
                plan.column != kNone && std::ranges::any_of(beat.notes, [](const core::Note& n) {
                    return !n.effects.tiedFromPrevious;
                });
            if (sung) {
                noteBeats.push_back(NoteBeat{m, voice.beats.size(), plan.column});
            }
            voice.beats.push_back(std::move(beat));
        }

        // Chord names over the measure go on the beat under them.
        while (chordCursor < notes.chords.size() &&
               notes.chords[chordCursor].column + 1 < segment.from) {
            ++chordCursor;
        }
        std::size_t plannedCursor = 0;
        std::size_t chordBeat = 0;
        for (; chordCursor < notes.chords.size() && notes.chords[chordCursor].column < segment.to;
             ++chordCursor) {
            const Token& chord = notes.chords[chordCursor];
            if (voice.beats.empty()) {
                for (const core::Duration rest : core::splitIntoDurations(length)) {
                    budget_.checkBeatsPerVoice(voice.beats.size() + 1);
                    budget_.addBeats(1);
                    voice.beats.push_back(core::Beat{.duration = rest});
                }
            }
            while (plannedCursor < planned.size()) {
                if (planned[plannedCursor].column == kNone) {
                    ++plannedCursor;
                    continue;
                }
                if (planned[plannedCursor].column <= chord.column + 1) {
                    chordBeat = plannedCursor;
                    ++plannedCursor;
                    continue;
                }
                break;
            }
            if (voice.beats[chordBeat].chord) {
                warnings_.add(who, "two chord names over one beat: the later dropped", m);
                continue;
            }
            voice.beats[chordBeat].chord =
                chords_.share(core::ChordSymbol{std::string(chord.text)});
        }
        track.measures.push_back(std::move(measure));
    }

    // "x2" with no start repeat before it repeats from the block's first measure.
    for (std::size_t m = firstMeasure; m < track.measures.size(); ++m) {
        if (headers_[m].repeatTimes < 2) {
            continue;
        }
        bool open = false;
        std::size_t start = firstMeasure;
        for (std::size_t k = m + 1; k-- > firstMeasure;) {
            if (headers_[k].repeatStart) {
                open = true;
                break;
            }
            if (k < m && headers_[k].repeatTimes >= 2) {
                start = k + 1; // the repeat before ends there
                break;
            }
        }
        if (!open) {
            headers_[start].repeatStart = true;
            warnings_.add(who,
                          "repeat with no start written: repeated from the first measure of its "
                          "staff",
                          m);
        }
    }

    if (!notes.words.empty() && !noteBeats.empty()) {
        sing(track, notes.words, noteBeats, firstMeasure);
    }
}

// Lines of words under a staff that start no further left than its first note
// are verses, one per line: each syllable on the last beat with notes that
// starts at or before it, and never on or before the syllable before it (so
// "lit-tle" written as one word takes two notes). A hyphen parts the syllables
// of a word and joins them, an underscore after one holds it, [words] in
// brackets are comments.
void Reader::sing(TrackData& track, std::span<const std::string_view> words,
                  std::span<const NoteBeat> beats, std::size_t measure) {
    struct Sung {
        std::size_t column = 0;
        core::Syllable syllable{};
    };
    std::size_t verse = 0;
    std::size_t dropped = 0;
    for (const std::string_view line : words) {
        const std::vector<Token> tokens = tokensOf(line);
        if (tokens.empty() || tokens.front().column + 1 < beats.front().column ||
            verse >= core::kMaxVerses) {
            continue;
        }
        std::vector<Sung> sung;
        for (const Token& token : tokens) {
            const std::string_view text = token.text;
            if (timesOf(text) || text.front() == '[' || text.back() == ']') {
                continue;
            }
            for (std::size_t at = 0;;) {
                const std::size_t dash = text.find('-', at);
                std::string_view part = text.substr(
                    at, dash == std::string_view::npos ? std::string_view::npos : dash - at);
                bool extend = false;
                while (!part.empty() && part.back() == '_') {
                    part.remove_suffix(1);
                    extend = true;
                }
                if (!part.empty()) {
                    sung.push_back(Sung{token.column + at,
                                        core::Syllable{.text = std::string(part),
                                                       .hyphen = dash != std::string_view::npos,
                                                       .extend = extend}});
                } else if (!sung.empty()) {
                    // "-lo", "__": the syllable before goes on, or is held.
                    sung.back().syllable.hyphen =
                        sung.back().syllable.hyphen || dash != std::string_view::npos;
                    sung.back().syllable.extend = sung.back().syllable.extend || extend;
                }
                if (dash == std::string_view::npos) {
                    break;
                }
                at = dash + 1;
            }
        }
        std::size_t free = 0;  // the first beat this verse has not sung on
        std::size_t under = 0; // the last beat at or before the syllable
        for (const Sung& syllable : sung) {
            while (under + 1 < beats.size() && beats[under + 1].column <= syllable.column + 1) {
                ++under;
            }
            const std::size_t target =
                beats[under].column <= syllable.column + 1 ? std::max(under, free) : free;
            if (target >= beats.size()) {
                ++dropped;
                continue;
            }
            const NoteBeat& at = beats[target];
            core::Beat& beat = track.measures[at.measure].voices.front().beats[at.beat];
            std::vector<core::Syllable> verses =
                beat.lyrics ? *beat.lyrics : std::vector<core::Syllable>{};
            if (verses.size() <= verse) {
                verses.resize(verse + 1);
            }
            verses[verse] = syllable.syllable;
            beat.lyrics = core::SharedOptional<std::vector<core::Syllable>>(std::move(verses));
            free = target + 1;
        }
        ++verse;
    }
    if (verse > 0) {
        warnings_.add(track.name, "words under the staff read as lyrics", measure);
    }
    if (dropped > 0) {
        warnings_.add(track.name, "syllables with no note above them dropped", measure);
    }
}

// The pitch classes of the open strings of the tunings tabs are written in,
// from the lowest string, to tell where the staves of a run part.
bool knownTuning(std::span<const int> classes) {
    static const std::vector<std::vector<int>> kKnown = [] {
        std::vector<std::vector<int>> known;
        for (const std::string_view name : core::Tuning::presetNames()) {
            const core::Tuning tuning = *core::Tuning::preset(name);
            std::vector<int> open;
            for (int string = tuning.stringCount(); string >= 1; --string) {
                open.push_back(tuning.openString(string).midiNumber() % core::kSemitonesPerOctave);
            }
            known.push_back(std::move(open));
        }
        return known;
    }();
    return std::ranges::any_of(
        kKnown, [&](const std::vector<int>& open) { return std::ranges::equal(open, classes); });
}

// How a run of more lines than a staff has parts into staves of four to eight
// lines: the sizes whose letters spell known tunings, else six lines (a
// guitar) and four (a bass) before the others, and a shorter staff after a
// longer one when that is all that decides.
std::vector<std::size_t> Reader::partsOf(std::size_t first, std::size_t count) const {
    // The pitch class of each line's letter, -1 without one.
    std::vector<int> labels;
    for (std::size_t i = first; i < first + count; ++i) {
        const auto label = stringLine(lines_[i])->label;
        constexpr std::array<int, 7> kSemitones{0, 2, 4, 5, 7, 9, 11};
        labels.push_back(label ? (kSemitones.at(static_cast<std::size_t>(label->step)) +
                                  label->alter + core::kSemitonesPerOctave) %
                                     core::kSemitonesPerOctave
                               : -1);
    }
    std::vector<int> classes;
    const auto score = [&labels, &classes](std::size_t from, std::size_t to) {
        const std::size_t size = to - from;
        int points = size == 6 ? 2 : (size == 4 ? 1 : 0);
        classes.clear();
        for (std::size_t i = to; i-- > from && labels[i] >= 0;) {
            classes.push_back(labels[i]);
        }
        if (classes.size() == size && knownTuning(classes)) {
            points += 4;
        }
        return points;
    };
    // best[i]: the best score of the first i lines (-1: they cannot be parted).
    std::vector<int> best(count + 1, -1);
    std::vector<std::size_t> size(count + 1, 0);
    best[0] = 0;
    for (std::size_t i = kMinStrings; i <= count; ++i) {
        for (std::size_t n = kMinStrings; n <= kMaxStrings && n <= i; ++n) {
            if (best[i - n] < 0) {
                continue;
            }
            const int points = best[i - n] + score(i - n, i);
            if (points > best[i]) {
                best[i] = points;
                size[i] = n;
            }
        }
    }
    std::vector<std::size_t> parts;
    for (std::size_t i = count; i > 0 && size[i] > 0; i -= size[i]) {
        parts.push_back(size[i]);
    }
    std::ranges::reverse(parts);
    return parts;
}

// A run of string lines: one staff, or several written with no blank line
// between (a guitar over a bass), each a part sounding with the first. The
// first gets what is written over and under the run, the others its rhythm
// line.
void Reader::readRun(std::size_t first, std::size_t count) {
    const Annotations notes = annotationsOf(first, first + count);
    Run run;
    if (count <= kMaxStrings) {
        readBlock(first, count, notes, run);
        return;
    }
    const std::vector<std::size_t> parts = partsOf(first, count);
    std::string sizes;
    for (std::size_t p = 0; p < parts.size(); ++p) {
        sizes +=
            std::format("{}{}", p == 0 ? "" : (p + 1 == parts.size() ? " and " : ", "), parts[p]);
    }
    const Annotations rhythm{.rhythm = notes.rhythm};
    std::size_t line = first;
    for (const std::size_t part : parts) {
        readBlock(line, part, line == first ? notes : rhythm, run);
        if (line == first) {
            warnings_.addWith({}, "{} lines with no blank line between read as staves of {} lines",
                              {std::to_string(count), sizes},
                              detail::Warnings::Location::atMeasure(run.start));
        }
        line += part;
    }
}

std::expected<ImportResult, FormatError> Reader::read() {
    std::size_t staves = 0;
    std::size_t i = 0;
    while (i < lines_.size()) {
        if (!stringLine(lines_[i])) {
            if (nearlyString(lines_[i])) {
                warnings_.add({},
                              "a line like a string of a staff, with much else in it, "
                              "read as text",
                              detail::Warnings::Location::atLine(i));
            }
            readProse(lines_[i], i);
            ++i;
            continue;
        }
        std::size_t count = 1;
        while (i + count < lines_.size() && stringLine(lines_[i + count])) {
            ++count;
        }
        if (count >= kMinStrings) {
            readRun(i, count);
            ++staves;
        } else if (count >= 2) {
            warnings_.addWith({}, "{} lines of tablature read as text, not a staff",
                              {std::to_string(count)}, detail::Warnings::Location::atLine(i));
        }
        i += count;
    }
    if (staves == 0 || headers_.empty()) {
        return std::unexpected(
            FormatError{"no tablature found: no block of four to eight lines of dashes and frets",
                        FormatProblem::NoTablature});
    }

    ImportResult result;
    core::Song& song = result.song;
    song.info() = info_;
    if (tempo_) {
        song.setStartTempo(core::Tempo(*tempo_));
    }
    song.appendMeasures(headers_.size());
    core::TimeSignature time;
    for (std::size_t m = 0; m < headers_.size(); ++m) {
        const HeaderMarks& marks = headers_[m];
        time = marks.time.value_or(time);
        core::MeasureHeader& header = song.measureHeader(m);
        header.timeSignature = time;
        header.repeatStart = marks.repeatStart;
        header.repeatTimes = static_cast<std::uint8_t>(marks.repeatTimes);
        header.doubleBar = marks.doubleBar && marks.repeatTimes < 2;
    }
    if (timeAssumed_) {
        warnings_.add({}, "no time signature written: 4/4 assumed");
    }
    for (TrackData& data : tracks_) {
        core::Track track = core::Track::fromPreset(*data.preset);
        track.setName(data.name);
        track.staff(0).setTuning(data.tuning, data.capo);
        const std::size_t t = song.addTrack(std::move(track));
        core::Staff& staff = song.track(t).staff(0);
        for (std::size_t m = 0; m < data.measures.size(); ++m) {
            staff.measure(m) = std::move(data.measures[m]);
        }
    }
    result.warnings = warnings_.losses();
    return result;
}

} // namespace

std::expected<ImportResult, FormatError> importTextTab(std::string_view text,
                                                       const TextTabOptions& options) {
    const std::size_t maxTextBytes =
        std::min(kMaxTextBytes, detail::kDefaultImportBudget.maxFileBytes);
    if (text.size() > maxTextBytes) {
        return std::unexpected(
            detail::limitExceededError("Text tablature", "bytes", text.size(), maxTextBytes));
    }
    if (options.beatColumns != 0 &&
        std::ranges::find(TextTabOptions::kBeatColumns, options.beatColumns) ==
            TextTabOptions::kBeatColumns.end()) {
        return std::unexpected(
            FormatError{"text tablature: a beat takes 1, 2, 3, 4, 6, 8, 12 or 16 columns"});
    }
    return detail::finishImport("Text tablature", [&] {
        return Reader(text, options, detail::kDefaultImportBudget).read();
    });
}

std::expected<ImportResult, FormatError> importTextTabFile(const std::filesystem::path& path,
                                                           const TextTabOptions& options) {
    const std::size_t maxTextBytes =
        std::min(kMaxTextBytes, detail::kDefaultImportBudget.maxFileBytes);
    return detail::readFile(path, maxTextBytes)
        .and_then([&options](const std::vector<std::uint8_t>& bytes) {
            return importTextTab(
                std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()),
                options);
        });
}

} // namespace ghostnote::io
