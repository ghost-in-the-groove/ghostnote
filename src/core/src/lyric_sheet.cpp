// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/chord_name.hpp>
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/edit_names.hpp>
#include <ghostnote/core/lyric_sheet.hpp>
#include <ghostnote/core/lyrics.hpp>
#include <ghostnote/core/validation.hpp>

#include "note_edits.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <memory>
#include <ranges>
#include <stdexcept>
#include <utility>

namespace ghostnote::core {

namespace {

// ---- Placing syllables ------------------------------------------------------------
//
// What each thing costs a line. The order matters, not the numbers: a note a
// syllable, then a note held where it is slurred, then two words on one note,
// then a gap, and only then a syllable without a note.

constexpr std::int64_t kNever = std::numeric_limits<std::int64_t>::max() / 4;
constexpr std::int64_t kNoNoteLeft = 1200;
constexpr std::int64_t kOnSlurred = 150;
constexpr std::int64_t kStressOnBeat = -20;
constexpr std::int64_t kHeldNote = 300;
constexpr std::int64_t kNoteBefore = 250;
constexpr std::int64_t kNoteAfter = 100;

/// Two syllables in a row on one note.
std::int64_t shareCost(const LineSyllable& a, const LineSyllable& b) {
    switch (bondOf(a, b)) {
    case SyllableBond::Elision:
        return 100 + (a.pause ? 40 : 0) + (b.stressed ? 20 : 0) + (a.stressed ? 10 : 0);
    case SyllableBond::Hiatus:
        return 1300;
    case SyllableBond::None:
        break;
    }
    return 1500;
}

// ---- Headings and chord names -----------------------------------------------------

/// `text` without accents, in lower case, letters and digits only.
std::string plainName(std::string_view text) {
    constexpr auto kAccents = std::to_array<std::pair<std::string_view, char>>({{"\u00E1", 'a'},
                                                                                {"\u00C1", 'a'},
                                                                                {"\u00E9", 'e'},
                                                                                {"\u00C9", 'e'},
                                                                                {"\u00ED", 'i'},
                                                                                {"\u00CD", 'i'},
                                                                                {"\u00F3", 'o'},
                                                                                {"\u00D3", 'o'},
                                                                                {"\u00FA", 'u'},
                                                                                {"\u00DA", 'u'}});
    std::string out;
    for (std::size_t i = 0; i < text.size();) {
        const auto accent = std::ranges::find_if(
            kAccents, [&](const auto& pair) { return text.substr(i).starts_with(pair.first); });
        if (accent != kAccents.end()) {
            out += accent->second;
            i += accent->first.size();
            continue;
        }
        const char c = text[i++];
        if (c >= 'A' && c <= 'Z') {
            out += static_cast<char>(c - 'A' + 'a');
        } else if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) {
            out += c;
        }
    }
    return out;
}

/// What a section is, whatever language names it; empty for a name of its own.
std::string_view sectionKind(std::string_view name) {
    constexpr auto kKinds = std::to_array<std::pair<std::string_view, std::string_view>>({
        {"estrofa", "verse"},
        {"verso", "verse"},
        {"verse", "verse"},
        {"preestribillo", "prechorus"},
        {"precoro", "prechorus"},
        {"prechorus", "prechorus"},
        {"estribillo", "chorus"},
        {"coro", "chorus"},
        {"chorus", "chorus"},
        {"refrain", "chorus"},
        {"puente", "bridge"},
        {"bridge", "bridge"},
        {"intro", "intro"},
        {"introduccion", "intro"},
        {"final", "outro"},
        {"outro", "outro"},
        {"coda", "outro"},
    });
    std::string plain = plainName(name);
    while (!plain.empty() && plain.back() >= '0' && plain.back() <= '9') {
        plain.pop_back();
    }
    const auto kind =
        std::ranges::find(kKinds, plain, &std::pair<std::string_view, std::string_view>::first);
    return kind == kKinds.end() ? std::string_view{} : kind->second;
}

bool isChordName(std::string_view word) {
    if (word.starts_with('(') && word.ends_with(')')) {
        word = word.substr(1, word.size() - 2);
    }
    const std::optional<ChordNameParts> parts = splitChordName(word);
    if (!parts) {
        return false;
    }
    constexpr auto kPieces = std::to_array<std::string_view>(
        {"maj", "min", "dim", "aug", "sus", "add", "omit", "alt", "no",     "m",      "M",
         "+",   "-",   "#",   "b",   "/",   "(",   ")",    ",",   "\u00B0", "\u00F8", "\u0394",
         "0",   "1",   "2",   "3",   "4",   "5",   "6",    "7",   "8",      "9"});
    std::string_view rest = parts->suffix;
    while (!rest.empty()) {
        const auto piece = std::ranges::find_if(
            kPieces, [&](std::string_view known) { return rest.starts_with(known); });
        if (piece == kPieces.end()) {
            return false;
        }
        rest.remove_prefix(piece->size());
    }
    return true;
}

std::string_view trimmed(std::string_view text) {
    constexpr std::string_view kSpace = " \t\r";
    const std::size_t from = text.find_first_not_of(kSpace);
    return from == std::string_view::npos
               ? std::string_view{}
               : text.substr(from, text.find_last_not_of(kSpace) - from + 1);
}

std::vector<std::string_view> wordsOf(std::string_view line) {
    std::vector<std::string_view> words;
    while (!(line = trimmed(line)).empty()) {
        const std::size_t end = std::min(line.find_first_of(" \t"), line.size());
        words.push_back(line.substr(0, end));
        line.remove_prefix(end);
    }
    return words;
}

/// Whether `word` says how many times a line is sung: "x2", "(2x)", "bis".
bool isTimes(std::string_view word) {
    if (word.starts_with('(') && word.ends_with(')')) {
        word = word.substr(1, word.size() - 2);
    }
    const auto digit = [](char c) {
        return c >= '0' && c <= '9';
    };
    return word == "bis" || word == "Bis" || word == "BIS" ||
           (word.size() == 2 &&
            ((word[0] == 'x' && digit(word[1])) || (word[1] == 'x' && digit(word[0]))));
}

// ---- Beats ------------------------------------------------------------------------

bool slurredFrom(const Beat* before, const Beat& beat) {
    return before != nullptr && !before->notes.empty() &&
           (std::ranges::any_of(beat.notes,
                                [](const Note& note) { return note.effects.legatoFromPrevious; }) ||
            std::ranges::any_of(before->notes, [](const Note& note) {
                return note.effects.slideOut == SlideOut::Legato;
            }));
}

const Beat& beatAt(const Staff& staff, const LyricBeat& place) {
    return staff.measure(place.measure).voices[0].beats[place.beat];
}

const Syllable* syllableAt(const Staff& staff, const LyricBeat& place, std::size_t verse) {
    const Beat& beat = beatAt(staff, place);
    return beat.lyrics && verse < beat.lyrics->size() && !(*beat.lyrics)[verse].text.empty()
               ? &(*beat.lyrics)[verse]
               : nullptr;
}

const Syllable* syllableAt(const Staff& staff, const LyricNote& note) {
    return syllableAt(staff, note.place, note.verse);
}

/// Puts `syllable` on its beat, writing the measure only when it changes
/// (measures are shared between copies of the song, ADR-0051).
void setSyllable(Staff& staff, const LyricBeat& place, std::size_t verse, Syllable syllable) {
    const Syllable* now = syllableAt(std::as_const(staff), place, verse);
    if (now == nullptr ? syllable.text.empty() : *now == syllable) {
        return;
    }
    Beat& beat = staff.measure(place.measure).voices[0].beats[place.beat];
    beat.lyrics = withSyllable(beat.lyrics, verse, std::move(syllable));
}

bool anySung(const Staff& staff, std::span<const LyricNote> notes) {
    return std::ranges::any_of(
        notes, [&](const LyricNote& note) { return syllableAt(staff, note) != nullptr; });
}

/// The fewest notes `syllables` can be sung on without crowding any.
std::size_t fewestNotes(std::span<const LineSyllable> syllables) {
    std::size_t count = syllables.size();
    for (std::size_t k = 1; k < syllables.size(); ++k) {
        if (bondOf(syllables[k - 1], syllables[k]) == SyllableBond::Elision) {
            --count;
        }
    }
    return count;
}

/// How many syllables share a note with the one before though their vowels do
/// not meet.
std::size_t crowded(std::span<const LineSyllable> syllables, std::span<const std::size_t> notes) {
    std::size_t count = 0;
    for (std::size_t k = 1; k < syllables.size(); ++k) {
        if (notes[k] == notes[k - 1] &&
            bondOf(syllables[k - 1], syllables[k]) == SyllableBond::None) {
            ++count;
        }
    }
    return count;
}

} // namespace

std::vector<std::size_t> settleSyllables(std::span<const LineSyllable> syllables,
                                         std::span<const LyricNote> notes,
                                         std::span<const std::optional<std::size_t>> fixed) {
    const std::size_t count = syllables.size();
    if (count == 0) {
        return {};
    }
    const std::size_t n = notes.size();
    const std::size_t places = n + count;   // the ones from n on have no note
    std::vector<std::int64_t> held(n + 1);  // what holding the notes before each one costs
    std::vector<std::int64_t> after(n + 1); // and leaving free those from each one on
    for (std::size_t p = 0; p < n; ++p) {
        held[p + 1] = held[p] + (notes[p].slurred ? 0 : kHeldNote);
    }
    for (std::size_t p = n; p-- > 0;) {
        after[p] = after[p + 1] + (notes[p].slurred ? 0 : kNoteAfter);
    }
    const auto here = [&](std::size_t k, std::size_t p) -> std::int64_t {
        if (k < fixed.size() && fixed[k] && *fixed[k] != p) {
            return kNever;
        }
        if (p >= n) {
            return kNoNoteLeft;
        }
        return (notes[p].slurred ? kOnSlurred : 0) +
               (syllables[k].stressed && notes[p].strong ? kStressOnBeat : 0);
    };
    std::vector<std::int64_t> cost(places, kNever);
    std::vector<std::int64_t> next(places, kNever);
    std::vector<std::uint32_t> from(count * places);
    for (std::size_t p = 0; p <= n; ++p) {
        const std::int64_t own = here(0, p);
        cost[p] = own == kNever ? kNever : own + static_cast<std::int64_t>(p) * kNoteBefore;
    }
    for (std::size_t k = 1; k < count; ++k) {
        const std::int64_t share = shareCost(syllables[k - 1], syllables[k]);
        std::int64_t best = kNever; // of cost[q] - held[q + 1] over the q before p
        std::size_t bestAt = 0;
        for (std::size_t p = 0; p < places; ++p) {
            std::int64_t reached = kNever;
            std::size_t back = 0;
            if (p <= n && best < kNever) {
                reached = best + held[p];
                back = bestAt;
            } else if (p > n && cost[p - 1] < kNever) {
                reached = cost[p - 1];
                back = p - 1;
            }
            if (p < n && cost[p] < kNever && cost[p] + share < reached) {
                reached = cost[p] + share;
                back = p;
            }
            const std::int64_t own = here(k, p);
            next[p] = reached == kNever || own == kNever ? kNever : reached + own;
            from[k * places + p] = static_cast<std::uint32_t>(back);
            if (p < n && cost[p] < kNever && cost[p] - held[p + 1] < best) {
                best = cost[p] - held[p + 1];
                bestAt = p;
            }
        }
        std::swap(cost, next);
    }
    std::size_t end = places - 1;
    std::int64_t least = kNever;
    for (std::size_t p = 0; p < places; ++p) {
        if (cost[p] == kNever) {
            continue;
        }
        const std::int64_t whole = cost[p] + (p < n ? after[p + 1] : 0);
        if (whole < least) {
            least = whole;
            end = p;
        }
    }
    std::vector<std::size_t> out(count);
    for (std::size_t k = count; k-- > 0;) {
        out[k] = end;
        end = from[k * places + end];
    }
    return out;
}

std::vector<std::size_t> lyricPhrases(std::span<const LyricNote> notes, const Fraction& measure) {
    std::vector<std::size_t> ends;
    if (notes.empty()) {
        return ends;
    }
    const double whole = measure.toDouble();
    // How far each note is from the next, and how much of that is silent.
    std::vector<double> gap(notes.size());
    std::vector<double> weight(notes.size());
    std::vector<std::pair<std::size_t, std::size_t>> open;
    std::size_t first = 0;
    for (std::size_t i = 0; i + 1 < notes.size(); ++i) {
        gap[i] = (notes[i + 1].at - notes[i].at).toDouble();
        const double rest = gap[i] - notes[i].length.toDouble();
        weight[i] = notes[i + 1].slurred ? 0.0 : gap[i] + rest;
        if (rest >= whole) { // a measure of silence always parts two phrases
            open.emplace_back(first, i + 1);
            first = i + 1;
        }
    }
    open.emplace_back(first, notes.size());
    constexpr std::size_t kLine = 8;      // notes a line has room for
    constexpr std::size_t kLongLine = 12; // and those it takes when nothing parts them
    constexpr std::size_t kLeast = 3;
    std::vector<double> sorted;
    while (!open.empty()) {
        const auto [a, b] = open.back();
        open.pop_back();
        const std::size_t size = b - a;
        std::size_t cut = 0;
        if (size > kLine) {
            double best = 0.0;
            for (std::size_t i = a + kLeast; i + kLeast <= b; ++i) { // a phrase starting at i
                const double balance =
                    static_cast<double>(std::min(i - a, b - i)) / static_cast<double>(size);
                const double value = weight[i - 1] * (0.6 + 0.8 * balance);
                if (value > best) {
                    best = value;
                    cut = i;
                }
            }
            sorted.assign(gap.begin() + static_cast<std::ptrdiff_t>(a),
                          gap.begin() + static_cast<std::ptrdiff_t>(b) - 1);
            const auto middle = sorted.begin() + static_cast<std::ptrdiff_t>(sorted.size() / 2);
            std::ranges::nth_element(sorted, middle);
            const double usual = *middle;
            if (cut != 0 && weight[cut - 1] < 1.8 * usual) {
                // Nothing stands out: a long line is parted at the measure
                // nearest its middle.
                cut = 0;
                std::size_t off = size;
                for (std::size_t i = a + kLeast; size > kLongLine && i + kLeast <= b; ++i) {
                    const std::size_t away = i * 2 > a + b ? i * 2 - a - b : a + b - i * 2;
                    if (notes[i].place.measure != notes[i - 1].place.measure && !notes[i].slurred &&
                        away < off) {
                        off = away;
                        cut = i;
                    }
                }
            }
        }
        if (cut == 0) {
            ends.push_back(b);
        } else {
            open.emplace_back(a, cut);
            open.emplace_back(cut, b);
        }
    }
    std::ranges::sort(ends);
    return ends;
}

std::vector<LyricTextLine> lyricTextLines(std::string_view text) {
    std::vector<LyricTextLine> lines;
    while (true) {
        const std::size_t end = std::min(text.find('\n'), text.size());
        std::string_view line = trimmed(text.substr(0, end));
        LyricTextLine& read = lines.emplace_back();
        // "x2" at the end of a line, and the number a verse starts with.
        for (std::size_t space = line.find_last_of(" \t");
             space != std::string_view::npos && isTimes(line.substr(space + 1));
             space = line.find_last_of(" \t")) {
            line = trimmed(line.substr(0, space));
        }
        const std::size_t digits = line.find_first_not_of("0123456789");
        if (digits != 0 && digits != std::string_view::npos &&
            (line[digits] == '.' || line[digits] == ')')) {
            line = trimmed(line.substr(digits + 1));
        }
        std::string_view name = line.ends_with(':') ? line.substr(0, line.size() - 1) : line;
        const bool bracketed = name.starts_with('[') && name.find(']') + 1 == name.size();
        if (bracketed) {
            name = trimmed(name.substr(1, name.size() - 2));
        }
        const std::vector<std::string_view> words = wordsOf(line);
        if (line.empty()) {
            read.kind = LyricTextKind::Blank;
        } else if (bracketed || !sectionKind(name).empty()) {
            read = {.kind = LyricTextKind::Heading, .text = std::string(name)};
        } else if (std::ranges::all_of(words,
                                       [](std::string_view word) {
                                           return word == "|" || word == "-" || word == "%" ||
                                                  isChordName(word);
                                       }) &&
                   (words.size() > 1 || (line != "A" && line != "E"))) {
            read = {.kind = LyricTextKind::Chords, .text = std::string(line)};
        } else if (!lineSyllables(line, SyllableRule::Hyphens).empty()) {
            read = {.kind = LyricTextKind::Sung, .text = std::string(line)};
        }
        if (end == text.size()) {
            return lines;
        }
        text.remove_prefix(end + 1);
    }
}

SyllableRule syllableRuleOf(const Staff& staff, SyllableRule preferred) {
    if (preferred == SyllableRule::Hyphens) {
        return preferred;
    }
    std::size_t sung = 0;
    std::size_t wrong = 0;
    for (std::size_t m = 0; m < staff.measureCount(); ++m) {
        for (const Beat& beat : staff.measure(m).voices[0].beats) {
            if (!beat.lyrics) {
                continue;
            }
            for (const Syllable& syllable : *beat.lyrics) {
                if (syllable.text.empty()) {
                    continue;
                }
                ++sung;
                const std::vector<LineSyllable> parts =
                    lineSyllables(syllable.text, SyllableRule::Spanish);
                const std::vector<std::size_t> together(parts.size());
                wrong += crowded(parts, together) > 0 ? 1U : 0U;
            }
        }
    }
    return wrong * 8 > sung ? SyllableRule::Hyphens : preferred;
}

SyllableRule syllableRuleOf(std::string_view text, SyllableRule preferred) {
    if (preferred == SyllableRule::Hyphens) {
        return preferred;
    }
    std::size_t words = 0;
    std::size_t foreign = 0;
    for (const LyricTextLine& line : lyricTextLines(text)) {
        if (line.kind != LyricTextKind::Sung) {
            continue;
        }
        for (const auto part : std::views::split(std::string_view(line.text), ' ')) {
            const std::string_view word(part);
            if (!word.empty()) {
                ++words;
                foreign += speltAsSpanish(word) ? 0U : 1U;
            }
        }
    }
    return foreign * 8 > words ? SyllableRule::Hyphens : preferred;
}

// ---- Reading the sheet ------------------------------------------------------------

LyricSheet::LyricSheet(const Song& song, std::size_t track, std::size_t staff, SyllableRule rule,
                       std::span<const LyricNote> cuts)
    : track_(track), staffIndex_(staff), rule_(rule), staff_(song.track(track).staff(staff)) {
    const Staff& music = song.track(track).staff(staff);
    const std::size_t measures = song.measureCount();
    std::vector<std::size_t> played(measures); // times so far
    std::vector<std::string_view> sections(measures);
    std::string_view section;
    for (std::size_t m = 0; m < measures; ++m) {
        if (!song.measureHeader(m).section.empty()) {
            section = song.measureHeader(m).section;
        }
        sections[m] = section;
    }

    // The stanzas in the order they are played.
    const std::vector<std::size_t> order = song.playOrder();
    LyricStanza stanza;
    const Beat* before = nullptr;
    const auto close = [&] {
        if (!stanza.notes.empty()) {
            stanzas_.push_back(std::move(stanza));
        }
        stanza = LyricStanza{};
    };
    for (std::size_t k = 0; k < order.size(); ++k) {
        const std::size_t m = order[k];
        const std::size_t pass = played[m]++;
        const Fraction length = song.measureHeader(m).timeSignature.measureLength();
        const bool returns = k > 0 && m <= order[k - 1];
        const bool named = !song.measureHeader(m).section.empty();
        const bool silent =
            !stanza.notes.empty() &&
            stanza.length - (stanza.notes.back().at + stanza.notes.back().length) >= length * 2;
        if (k == 0 || returns || named || silent) {
            close();
            if (named || returns || k == 0) {
                stanza.section = sections[m];
            }
        }
        if (pass >= kMaxVerses) {
            before = nullptr;
            continue;
        }
        const std::vector<Beat>& beats = music.measure(m).voices[0].beats;
        if (stanza.notes.empty() && std::ranges::none_of(beats, sings)) {
            // A stanza starts at the first measure with a note to sing.
            stanza.measures.clear();
            stanza.length = {};
            before = nullptr;
            continue;
        }
        if (stanza.measures.empty()) {
            stanza.pass = pass;
        }
        stanza.measures.push_back({.measure = m, .occurrence = k, .at = stanza.length});
        Fraction at;
        for (std::size_t b = 0; b < beats.size(); ++b) {
            const Beat& beat = beats[b];
            const Fraction start = stanza.length + at;
            const LyricBeat place{.measure = m, .beat = b};
            if (sings(beat)) {
                stanza.notes.push_back({.place = place,
                                        .verse = pass,
                                        .occurrence = k,
                                        .at = start,
                                        .length = beat.duration.length(),
                                        .slurred = slurredFrom(before, beat),
                                        .strong = at.isZero() || at * 2 == length});
            } else if (!beat.notes.empty() && !stanza.notes.empty()) {
                LyricNote& last = stanza.notes.back();
                if (last.at + last.length == start) {
                    last.length += beat.duration.length();
                    if (!last.tied) {
                        last.tied = place;
                    }
                }
            }
            before = &beat;
            at += beat.duration.length();
        }
        stanza.length += length;
    }
    close();

    // Verses that no repeat sings go after the last pass that does.
    for (std::size_t s = 0; s < stanzas_.size(); ++s) {
        const std::size_t measure = stanzas_[s].notes.front().place.measure;
        if (!stanzas_[s].played || stanzas_[s].pass + 1 != played[measure]) {
            continue;
        }
        std::size_t added = 0;
        for (std::size_t verse = stanzas_[s].pass + 1; verse < kMaxVerses; ++verse) {
            LyricStanza extra;
            for (const LyricNote& note : stanzas_[s].notes) {
                if (played[note.place.measure] <= verse) {
                    LyricNote& copy = extra.notes.emplace_back(note);
                    copy.verse = verse;
                    copy.occurrence = LyricNote::kNotPlayed;
                }
            }
            if (!anySung(music, extra.notes)) {
                continue;
            }
            extra.section = stanzas_[s].section;
            extra.pass = verse;
            extra.played = false;
            extra.measures = stanzas_[s].measures;
            for (LyricMeasure& at : extra.measures) {
                at.occurrence = LyricNote::kNotPlayed;
            }
            extra.length = stanzas_[s].length;
            ++added;
            stanzas_.insert(stanzas_.begin() + static_cast<std::ptrdiff_t>(s + added),
                            std::move(extra));
        }
        s += added;
    }

    // A third pass and those after it wait for the one before them to sing. The
    // music that follows the repeat in the same stanza is always there.
    for (auto each = stanzas_.begin(); each != stanzas_.end();) {
        const auto after = std::ranges::find(each->notes, std::size_t{0}, &LyricNote::verse);
        const std::span<const LyricNote> repeated(each->notes.begin(), after);
        if (!each->played || each->pass < 2 || anySung(music, repeated) ||
            std::ranges::any_of(
                repeated,
                [&](const LyricNote& note) {
                    return syllableAt(music, note.place, note.verse - 1) != nullptr;
                })) {
            ++each;
            continue;
        }
        each->notes.erase(each->notes.begin(), after);
        if (each->notes.empty()) {
            each = stanzas_.erase(each);
            continue;
        }
        const std::size_t first = each->notes.front().occurrence;
        std::erase_if(each->measures,
                      [first](const LyricMeasure& measure) { return measure.occurrence < first; });
        const Fraction start = each->measures.front().at;
        for (LyricMeasure& measure : each->measures) {
            measure.at -= start;
        }
        for (LyricNote& note : each->notes) {
            note.at -= start;
        }
        each->length -= start;
        each->pass = 0;
        each->section = sections[each->measures.front().measure];
        ++each;
    }

    for (std::size_t s = 0; s < stanzas_.size(); ++s) {
        LyricStanza& each = stanzas_[s];
        const std::size_t count = each.notes.size();
        each.phrases = lyricPhrases(
            each.notes,
            song.measureHeader(each.notes.front().place.measure).timeSignature.measureLength());
        // starts[i]: a row starts at note i.
        std::vector<char> starts(count + 1);
        for (const std::size_t end : each.phrases) {
            starts[end] = 1;
        }
        std::optional<std::size_t> lineFrom; // the first syllable of the line being read
        std::optional<std::size_t> lineTo;   // the last one of the line that ended
        const auto part = [&](std::size_t to) {
            // Between two lines: at the end of a phrase, or right at the second.
            if (lineTo && to < count &&
                std::none_of(
                    starts.begin() + static_cast<std::ptrdiff_t>(*lineTo) + 1,
                    starts.begin() + static_cast<std::ptrdiff_t>(to) + 1,
                    [](char start) { return start != 0; })) {
                starts[to] = 1;
            }
            lineTo.reset();
        };
        for (std::size_t i = 0; i < count; ++i) {
            const Syllable* syllable = syllableAt(music, each.notes[i]);
            if (syllable == nullptr) {
                continue;
            }
            if (!lineFrom) {
                part(i);
                lineFrom = i;
            }
            if (syllable->lineEnd) {
                std::fill(starts.begin() + static_cast<std::ptrdiff_t>(*lineFrom) + 1,
                          starts.begin() + static_cast<std::ptrdiff_t>(i) + 1, char{0});
                lineFrom.reset();
                lineTo = i;
            }
        }
        for (const LyricNote& cut : cuts) {
            const auto found = std::ranges::find_if(each.notes, [&](const LyricNote& note) {
                return note.place == cut.place && note.verse == cut.verse;
            });
            if (found != each.notes.end()) {
                starts[static_cast<std::size_t>(found - each.notes.begin())] = 1;
            }
        }
        starts[count] = 1;
        for (std::size_t from = 0, i = 1; i <= count; ++i) {
            if (starts[i] != 0) {
                rows_.push_back({.stanza = s, .from = from, .to = i});
                rows_.back().line =
                    read(std::span<const LyricNote>(each.notes).subspan(from, i - from));
                from = i;
            }
        }
    }
}

std::span<const LyricNote> LyricSheet::notes(std::size_t row) const {
    const LyricRow& at = rows_.at(row);
    return std::span<const LyricNote>(stanzas_[at.stanza].notes).subspan(at.from, at.to - at.from);
}

LyricLine LyricSheet::read(std::span<const LyricNote> notes) const {
    // The text of each note, and whether it goes on with the word before it.
    struct Piece {
        std::size_t at = 0;
        std::size_t note = 0;
        bool joined = false;
    };
    LyricLine line;
    std::vector<Piece> pieces;
    std::vector<std::size_t> ties; // where a space stands for a tie
    const Syllable* last = nullptr;
    for (std::size_t i = 0; i < notes.size(); ++i) {
        const Syllable* syllable = syllableAt(staff_, notes[i]);
        if (syllable == nullptr) {
            continue;
        }
        const bool joined = last != nullptr && last->hyphen;
        if (last != nullptr && !joined) {
            line.text += ' ';
        }
        pieces.push_back({.at = line.text.size(), .note = i, .joined = joined});
        std::string_view text = syllable->text;
        for (std::size_t tie = text.find(kTieSign); tie != std::string_view::npos;
             tie = text.find(kTieSign)) {
            line.text += text.substr(0, tie);
            ties.push_back(line.text.size());
            line.text += ' ';
            text.remove_prefix(tie + kTieSign.size());
        }
        line.text += text;
        last = syllable;
    }
    if (pieces.empty()) {
        return line;
    }
    line.syllables = lineSyllables(line.text, rule_);
    // A word the song parts where the rule would not is written with hyphens.
    const auto starts = [&](std::size_t at) {
        return std::ranges::binary_search(line.syllables, at, {}, &LineSyllable::begin);
    };
    std::size_t added = 0;
    const std::string plain = line.text;
    for (std::size_t p = 0; p < pieces.size();) {
        std::size_t end = p + 1;
        bool known = true;
        while (end < pieces.size() && pieces[end].joined) {
            known = known && starts(pieces[end].at);
            ++end;
        }
        for (std::size_t i = p; i < end; ++i) {
            const std::size_t at = pieces[i].at;
            if (i > p && !known) {
                line.text.insert(at + added, 1, '-');
                for (std::size_t& tie : ties) {
                    tie += tie >= at + added ? 1U : 0U;
                }
                ++added;
            }
            pieces[i].at = at + added;
        }
        p = end;
    }
    if (last->hyphen) {
        line.text += '-';
    }
    if (added > 0 || last->hyphen) {
        line.syllables = lineSyllables(line.text, rule_);
    }
    line.notes.reserve(line.syllables.size());
    bool left = false; // the last note has more than it can take
    for (std::size_t k = 0; k < line.syllables.size(); ++k) {
        const LineSyllable& syllable = line.syllables[k];
        const auto piece = std::ranges::upper_bound(pieces, syllable.begin, {}, &Piece::at);
        const std::size_t note = piece == pieces.begin() ? pieces.front().note : (piece - 1)->note;
        if (!left && note + 1 == notes.size() && k > 0 && line.notes[k - 1] == note) {
            left = syllable.wordStart
                       ? !std::ranges::binary_search(ties, syllable.begin - 1)
                       : bondOf(line.syllables[k - 1], syllable) == SyllableBond::None;
            if (left) {
                line.notes.push_back(notes.size());
                continue;
            }
        }
        line.notes.push_back(left ? line.notes[k - 1] + 1 : note);
    }
    return line;
}

std::size_t LyricSheet::leftover(std::size_t row) const {
    const std::size_t count = notes(row).size();
    return static_cast<std::size_t>(std::ranges::count_if(
        rows_[row].line.notes, [count](std::size_t note) { return note >= count; }));
}

bool LyricSheet::settled(std::size_t row) const {
    return rows_.at(row).line.notes == settleSyllables(rows_[row].line.syllables, notes(row));
}

LyricLine LyricSheet::firstVerse(std::size_t row) const {
    std::vector<LyricNote> first(notes(row).begin(), notes(row).end());
    for (LyricNote& note : first) {
        note.verse = 0;
    }
    return read(first);
}

std::optional<std::size_t> LyricSheet::rowAt(const LyricBeat& place, std::size_t verse) const {
    for (std::size_t row = 0; row < rows_.size(); ++row) {
        if (std::ranges::any_of(notes(row), [&](const LyricNote& note) {
                return note.place == place && note.verse == verse;
            })) {
            return row;
        }
    }
    return std::nullopt;
}

// ---- Edits ------------------------------------------------------------------------

/// Writes `line` as what `notes` sing, one line.
void LyricSheet::write(Staff& staff, std::span<const LyricNote> notes,
                       const LyricLine& line) const {
    std::vector<Syllable> sung(notes.size());
    const std::size_t count = line.syllables.size();
    std::size_t last = 0;
    for (std::size_t k = 0; k < count; ++k) {
        const std::size_t note = std::min(line.notes[k], notes.size() - 1);
        const LineSyllable& syllable = line.syllables[k];
        Syllable& here = sung[note];
        if (!here.text.empty() && syllable.wordStart) {
            // Two words whose vowels meet are tied; others only stand together.
            const bool tied = line.notes[k] < notes.size() &&
                              bondOf(line.syllables[k - 1], syllable) == SyllableBond::Elision;
            here.text += tied ? kTieSign : std::string_view(" ");
        }
        here.text += line.syllable(k);
        here.hyphen = !syllable.wordEnd;
        last = note;
    }
    for (std::size_t note = 0, after = 0; count > 0 && note <= last; ++note) {
        // A word that ends is held over the notes up to the next one, and over
        // the slurred notes after the last.
        while (after < count && line.notes[after] <= note) {
            ++after;
        }
        if (sung[note].text.empty() || sung[note].hyphen) {
            continue;
        }
        sung[note].extend = after < count ? std::min(line.notes[after], notes.size()) > note + 1
                                          : note + 1 < notes.size() && notes[note + 1].slurred;
    }
    if (count > 0) {
        sung[last].lineEnd = true;
    }
    for (std::size_t note = 0; note < notes.size(); ++note) {
        setSyllable(staff, notes[note].place, notes[note].verse, std::move(sung[note]));
    }
}

/// Marks where the rows of a stanza that come before note `note` end. Once a
/// line of a stanza is marked, what is before it and is not would read as one
/// line with it.
void LyricSheet::markLinesBefore(Staff& staff, std::size_t stanza, std::size_t note) const {
    for (std::size_t row = 0; row < rows_.size(); ++row) {
        if (rows_[row].stanza != stanza || rows_[row].to > note) {
            continue;
        }
        const std::span<const LyricNote> here = notes(row);
        for (std::size_t i = here.size(); i-- > 0;) {
            if (const Syllable* syllable = syllableAt(std::as_const(staff), here[i])) {
                Syllable marked = *syllable;
                marked.lineEnd = true;
                setSyllable(staff, here[i].place, here[i].verse, std::move(marked));
                break;
            }
        }
    }
}

void LyricSheet::put(Staff& staff, std::size_t row, const LyricLine& line) const {
    markLinesBefore(staff, rows_[row].stanza, rows_[row].from);
    write(staff, notes(row), line);
}

LyricLine LyricSheet::typed(std::size_t row, std::string_view text) const {
    const LyricLine& old = rows_.at(row).line;
    const std::span<const LyricNote> here = notes(row);
    LyricLine line{.text = std::string(text), .syllables = lineSyllables(text, rule_)};
    const std::size_t count = line.syllables.size();
    if (settled(row)) {
        line.notes = settleSyllables(line.syllables, here);
        return line;
    }
    // Placed by hand: the syllables at the start and at the end that are still
    // there keep their notes.
    std::vector<std::optional<std::size_t>> fixed(count);
    const auto keep = [&](std::size_t k, std::size_t from) {
        if (old.notes[from] < here.size()) {
            fixed[k] = old.notes[from];
        }
    };
    const std::size_t was = old.syllables.size();
    std::size_t head = 0;
    while (head < was && head < count && old.syllable(head) == line.syllable(head)) {
        keep(head, head);
        ++head;
    }
    const std::vector<std::optional<std::size_t>> onlyHead = fixed;
    for (std::size_t tail = 1; tail <= was - head && tail <= count - head &&
                               old.syllable(was - tail) == line.syllable(count - tail);
         ++tail) {
        keep(count - tail, was - tail);
    }
    line.notes = settleSyllables(line.syllables, here, fixed);
    if (crowded(line.syllables, line.notes) > crowded(old.syllables, old.notes)) {
        line.notes = settleSyllables(line.syllables, here, onlyHead); // no room: the end gives way
    }
    return line;
}

Entry LyricSheet::entry(Staff changed, const Caret& caret, std::string_view name) const {
    std::vector<std::unique_ptr<Command>> steps;
    for (std::size_t m = 0; m < staff_.measureCount(); ++m) {
        if (std::as_const(changed).sharedMeasure(m).shares(staff_.sharedMeasure(m))) {
            continue; // most of them: an edit touches a line
        }
        const Measure& now = std::as_const(changed).measure(m);
        if (now != staff_.measure(m)) {
            steps.push_back(std::make_unique<ReplaceMeasure>(
                track_, staffIndex_, m, now, std::string(name),
                name == edit_names::kSplitNote ? ReplaceMeasure::SoundChange::Changed
                                               : ReplaceMeasure::SoundChange::Unchanged));
        }
    }
    if (steps.empty()) {
        return detail::unchanged(caret);
    }
    if (steps.size() == 1) {
        return Entry{.command = std::move(steps.front()), .caret = caret};
    }
    return Entry{.command = std::make_unique<CommandGroup>(std::string(name), std::move(steps)),
                 .caret = caret};
}

Entry LyricSheet::type(std::size_t row, std::string_view text, const Caret& caret) const {
    const LyricLine line = typed(row, text);
    Staff changed = staff_;
    put(changed, row, line);
    const bool sings = !line.syllables.empty() || verseCount(changed) > 0;
    return entry(std::move(changed), caret,
                 sings ? edit_names::kSetLyrics : edit_names::kRemoveLyrics);
}

std::vector<std::size_t> LyricSheet::moved(std::size_t row, std::size_t syllable,
                                           std::size_t note) const {
    const LyricLine& line = rows_.at(row).line;
    const std::span<const LyricNote> here = notes(row);
    const std::size_t last = here.size() - 1;
    const std::size_t least = syllable == 0 ? 0 : std::min(line.notes.at(syllable - 1), last);
    note = std::clamp(note, least, last);
    std::vector<std::optional<std::size_t>> fixed(line.notes.size());
    for (std::size_t k = 0; k <= syllable && k < line.notes.size(); ++k) {
        fixed[k] = std::min(line.notes[k], last);
    }
    // What comes after moves along when it was placed by itself, and otherwise
    // only as far as it must.
    if (line.notes.at(syllable) <= last &&
        settleSyllables(line.syllables, here, fixed) != line.notes) {
        for (std::size_t k = syllable + 1; k < line.notes.size(); ++k) {
            if (line.notes[k] <= last && line.notes[k] >= note + (k - syllable)) {
                fixed[k] = line.notes[k];
            }
        }
    }
    fixed[syllable] = note;
    return settleSyllables(line.syllables, here, fixed);
}

Entry LyricSheet::move(std::size_t row, std::size_t syllable, std::size_t note,
                       const Caret& caret) const {
    LyricLine line = rows_.at(row).line;
    line.notes = moved(row, syllable, note);
    Staff changed = staff_;
    put(changed, row, line);
    return entry(std::move(changed), caret, edit_names::kMoveSyllable);
}

std::vector<std::size_t> LyricSheet::placed(std::size_t row,
                                            std::span<const std::size_t> places) const {
    const std::vector<LineSyllable>& syllables = rows_.at(row).line.syllables;
    std::vector<std::optional<std::size_t>> fixed(syllables.size());
    std::size_t least = 0;
    for (std::size_t k = 0; k < fixed.size() && k < places.size(); ++k) {
        least = std::clamp(places[k], least, notes(row).size() - 1);
        fixed[k] = least;
    }
    return settleSyllables(syllables, notes(row), fixed);
}

Entry LyricSheet::place(std::span<const PlacedRow> marked, const Caret& caret) const {
    Staff changed = staff_;
    for (const PlacedRow& each : marked) {
        LyricLine line = rows_.at(each.row).line;
        line.notes = placed(each.row, each.notes);
        put(changed, each.row, line);
    }
    return entry(std::move(changed), caret, edit_names::kMoveSyllable);
}

Entry LyricSheet::settle(std::size_t row, const Caret& caret) const {
    const PlacedRow all{.row = row};
    return place({&all, 1}, caret);
}

Entry LyricSheet::pushDown(std::size_t row, std::size_t syllable, const Caret& caret) const {
    const LyricLine& line = rows_.at(row).line;
    if (row + 1 >= rows_.size()) {
        return cut(row, syllable, caret);
    }
    if (syllable >= line.syllables.size()) {
        return detail::unchanged(caret);
    }
    const LineSyllable& first = line.syllables[syllable];
    std::string head = line.text.substr(0, first.begin);
    std::string tail = line.text.substr(first.begin);
    if (!first.wordStart && !head.ends_with('-')) {
        head += '-';
    }
    if (const std::string& next = rows_[row + 1].line.text; !next.empty()) {
        tail += tail.ends_with('-') ? next : ' ' + next;
    }
    Staff changed = staff_;
    put(changed, row, typed(row, head));
    put(changed, row + 1, typed(row + 1, tail));
    return entry(std::move(changed), caret, edit_names::kSetLyrics);
}

Entry LyricSheet::cut(std::size_t row, std::size_t syllable, const Caret& caret) const {
    const LyricLine& line = rows_.at(row).line;
    const std::span<const LyricNote> here = notes(row);
    if (syllable == 0 || syllable >= line.syllables.size() || line.notes[syllable] >= here.size() ||
        line.notes[syllable] == line.notes[syllable - 1]) {
        return detail::unchanged(caret);
    }
    Staff changed = staff_;
    // Both lines end where they do now, marked.
    put(changed, row, line);
    const LyricNote& end = here[line.notes[syllable - 1]];
    Syllable last = *syllableAt(std::as_const(changed), end);
    last.lineEnd = true;
    setSyllable(changed, end.place, end.verse, std::move(last));
    return entry(std::move(changed), caret, edit_names::kSetLyrics);
}

Entry LyricSheet::join(std::size_t row, const Caret& caret) const {
    if (row == 0 || rows_.at(row).stanza != rows_[row - 1].stanza ||
        rows_[row].line.syllables.empty() || rows_[row - 1].line.syllables.empty()) {
        return detail::unchanged(caret);
    }
    Staff changed = staff_;
    markLinesBefore(changed, rows_[row].stanza, rows_[row].to);
    const std::span<const LyricNote> before = notes(row - 1);
    const LyricNote& end = before[std::min(rows_[row - 1].line.notes.back(), before.size() - 1)];
    Syllable last = *syllableAt(std::as_const(changed), end);
    last.lineEnd = false;
    setSyllable(changed, end.place, end.verse, std::move(last));
    return entry(std::move(changed), caret, edit_names::kSetLyrics);
}

bool LyricSheet::canRunOn(std::size_t row) const {
    return row + 1 < rows_.size() && rows_[row + 1].stanza == rows_[row].stanza &&
           rows_[row + 1].line.syllables.empty();
}

Entry LyricSheet::runOn(std::size_t row, const Caret& caret) const {
    LyricLine line = rows_.at(row).line;
    if (!canRunOn(row) || line.syllables.empty()) {
        return detail::unchanged(caret);
    }
    const std::span<const LyricNote> both =
        std::span<const LyricNote>(stanzas_[rows_[row].stanza].notes)
            .subspan(rows_[row].from, rows_[row + 1].to - rows_[row].from);
    std::vector<std::optional<std::size_t>> fixed;
    if (!settled(row)) {
        for (const std::size_t note : line.notes) {
            fixed.push_back(note < notes(row).size() ? std::optional(note) : std::nullopt);
        }
    }
    line.notes = settleSyllables(line.syllables, both, fixed);
    Staff changed = staff_;
    markLinesBefore(changed, rows_[row].stanza, rows_[row].from);
    write(changed, both, line);
    return entry(std::move(changed), caret, edit_names::kSetLyrics);
}

Entry LyricSheet::splitLongest(std::size_t row, const Caret& at) const {
    const std::span<const LyricNote> here = notes(row);
    std::vector<std::size_t> longest(here.size());
    for (std::size_t i = 0; i < longest.size(); ++i) {
        longest[i] = i;
    }
    std::ranges::stable_sort(
        longest, [&](std::size_t a, std::size_t b) { return here[a].length > here[b].length; });
    for (const std::size_t i : longest) {
        const LyricNote& note = here[i];
        if (note.length <= Fraction(1, 16)) {
            break;
        }
        Caret caret = at;
        Staff changed = staff_;
        LyricBeat second;
        if (note.tied) {
            second = *note.tied; // it is written as two already
        } else {
            Voice& voice = changed.measure(note.place.measure).voices[0];
            const Fraction start = voice.startOf(note.place.beat);
            // A dotted note parts in two and one, any other in halves.
            std::optional<BeatSplit> split;
            if (note.length.numerator() % 3 == 0) {
                split = splitBeatAt(voice, start + note.length * Fraction(2, 3));
            }
            if (!split) {
                split = splitBeatAt(voice, start + note.length * Fraction(1, 2));
            }
            if (!split) {
                continue;
            }
            second = {.measure = note.place.measure, .beat = split->at};
            if (caret.track == track_ && caret.staff == staffIndex_ && caret.voice == 0 &&
                caret.measure == note.place.measure && caret.beat > note.place.beat) {
                caret.beat += split->added;
            }
        }
        Beat& struck = changed.measure(second.measure).voices[0].beats[second.beat];
        for (Note& each : struck.notes) {
            each.effects.tiedFromPrevious = false;
        }
        // The other verses hold their syllable over the new note.
        if (const auto lyrics = beatAt(std::as_const(changed), note.place).lyrics) {
            for (std::size_t verse = 0; verse < lyrics->size(); ++verse) {
                Syllable sung = (*lyrics)[verse];
                if (verse != note.verse && !sung.text.empty() && !sung.hyphen) {
                    sung.extend = true;
                    setSyllable(changed, note.place, verse, std::move(sung));
                }
            }
        }
        // The line takes the new note in.
        std::vector<LyricNote> wider(here.begin(), here.end());
        for (LyricNote& each : wider) {
            if (!note.tied && each.place.measure == note.place.measure &&
                each.place.beat > note.place.beat) {
                each.place.beat += second.beat - note.place.beat;
            }
        }
        LyricNote added = note;
        added.place = second;
        added.strong = false;
        added.slurred = false;
        wider.insert(wider.begin() + static_cast<std::ptrdiff_t>(i) + 1, added);
        LyricLine line = rows_[row].line;
        std::vector<std::optional<std::size_t>> fixed;
        if (!settled(row)) {
            for (const std::size_t sung : line.notes) {
                fixed.push_back(sung <= i            ? std::optional(sung)
                                : sung < here.size() ? std::optional(sung + 1)
                                                     : std::nullopt);
            }
        }
        line.notes = settleSyllables(line.syllables, wider, fixed);
        markLinesBefore(changed, rows_[row].stanza, rows_[row].from);
        write(changed, wider, line);
        return entry(std::move(changed), caret, edit_names::kSplitNote);
    }
    return detail::unchanged(at);
}

PouredLyrics LyricSheet::pour(std::size_t row, std::string_view text, const Caret& caret) const {
    PouredLyrics out;
    const std::vector<LyricTextLine> lines = lyricTextLines(text);
    Staff changed = staff_;
    std::size_t s = rows_.at(row).stanza;
    std::size_t n = rows_[row].from;
    bool lost = false; // under a heading the song has no section for
    std::vector<char> used(stanzas_.size());
    markLinesBefore(changed, s, n);

    // The sung lines from `i` to the end of their block.
    const auto blockFrom = [&](std::size_t i) {
        std::size_t count = 0;
        for (; i < lines.size() &&
               (lines[i].kind == LyricTextKind::Sung || lines[i].kind == LyricTextKind::Chords);
             ++i) {
            count += lines[i].kind == LyricTextKind::Sung ? 1U : 0U;
        }
        return count;
    };
    // The phrases of the stanza that end after note `from`.
    const auto phrasesFrom = [&](std::size_t from) {
        const std::vector<std::size_t>& ends = stanzas_[s].phrases;
        return static_cast<std::size_t>(ends.end() - std::ranges::upper_bound(ends, from));
    };
    const auto findSection = [&](std::string_view name) -> std::optional<std::size_t> {
        const std::string plain = plainName(name);
        const std::string_view kind = sectionKind(name);
        // The stanza of that very name, then one of its kind; from here on,
        // then from the start.
        for (const bool same : {true, false}) {
            for (std::size_t i = 0; i < stanzas_.size(); ++i) {
                const std::size_t at = (s + i) % stanzas_.size();
                const std::string& section = stanzas_[at].section;
                if (used[at] != 0 || section.empty()) {
                    continue;
                }
                if (same ? plainName(section) == plain
                         : !kind.empty() && sectionKind(section) == kind) {
                    return at;
                }
            }
        }
        return std::nullopt;
    };

    for (std::size_t i = 0; i < lines.size(); ++i) {
        const LyricTextLine& line = lines[i];
        switch (line.kind) {
        case LyricTextKind::Chords:
            continue;
        case LyricTextKind::Heading: {
            const std::optional<std::size_t> found = findSection(line.text);
            lost = !found;
            if (found) {
                s = *found;
                n = 0;
            }
            continue;
        }
        case LyricTextKind::Blank:
            if (n > 0 && s + 1 < stanzas_.size() && blockFrom(i + 1) > phrasesFrom(n)) {
                ++s;
                n = 0;
            }
            continue;
        case LyricTextKind::Sung:
            break;
        }
        while (!lost && s < stanzas_.size() && n >= stanzas_[s].notes.size()) {
            ++s;
            n = 0;
        }
        if (lost || s >= stanzas_.size()) {
            out.left.push_back(line.text);
            continue;
        }
        const std::span<const LyricNote> all = stanzas_[s].notes;
        LyricLine sung{.text = line.text, .syllables = lineSyllables(line.text, rule_)};
        // To the end of the phrase, or of more of them when the line needs
        // them and the lines after it do not.
        const std::vector<std::size_t>& ends = stanzas_[s].phrases;
        auto end = std::ranges::upper_bound(ends, n);
        const std::size_t need = fewestNotes(sung.syllables);
        const std::size_t after = blockFrom(i + 1);
        while (need > *end - n && end + 1 != ends.end() &&
               static_cast<std::size_t>(ends.end() - end) - 1 > after) {
            ++end;
        }
        const std::span<const LyricNote> here = all.subspan(n, *end - n);
        sung.notes = settleSyllables(sung.syllables, here);
        write(changed, here, sung);
        used[s] = 1;
        out.last = here.front();
        // With more lines than phrases, the next one starts in this one when
        // it fits there.
        std::size_t next = *end;
        if (after > static_cast<std::size_t>(ends.end() - end) - 1) {
            std::size_t free = n + sung.notes.back() + 1;
            while (free < *end && all[free].slurred) {
                ++free;
            }
            const auto following = std::find_if(
                lines.begin() + static_cast<std::ptrdiff_t>(i) + 1, lines.end(),
                [](const LyricTextLine& each) { return each.kind == LyricTextKind::Sung; });
            if (free < *end && following != lines.end() &&
                fewestNotes(lineSyllables(following->text, rule_)) <= *end - free) {
                next = free;
            }
        }
        n = next;
    }
    out.entry = entry(std::move(changed), caret, edit_names::kSetLyrics);
    return out;
}

Entry LyricSheet::part(SyllableRule rule, const Caret& caret) const {
    Staff changed = staff_;
    for (std::size_t row = 0; row < rows_.size(); ++row) {
        if (const std::string& text = rows_[row].line.text; !text.empty()) {
            LyricLine line{.text = text, .syllables = lineSyllables(text, rule)};
            line.notes = settleSyllables(line.syllables, notes(row));
            put(changed, row, line);
        }
    }
    return entry(std::move(changed), caret, edit_names::kSetLyrics);
}

Entry LyricSheet::clear(const Caret& caret) const {
    Staff changed = staff_;
    for (std::size_t m = 0; m < staff_.measureCount(); ++m) {
        const auto singing = [](const Voice& voice) {
            return std::ranges::any_of(voice.beats,
                                       [](const Beat& beat) { return beat.lyrics.hasValue(); });
        };
        if (std::ranges::none_of(staff_.measure(m).voices, singing)) {
            continue;
        }
        for (Voice& voice : changed.measure(m).voices) {
            for (Beat& beat : voice.beats) {
                beat.lyrics.reset();
            }
        }
    }
    return entry(std::move(changed), caret, edit_names::kRemoveLyrics);
}

} // namespace ghostnote::core
