// SPDX-License-Identifier: AGPL-3.0-or-later
// The syllables of a line of lyrics written as plain text (ADR-0480).
#pragma once

#include <ghostnote/core/names.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

namespace ghostnote::core {

/// The tie under two words sung on one note, "me‿en": what MusicXML calls an
/// elision.
inline constexpr std::string_view kTieSign = "\u203F";

/// How a line of lyrics is parted into syllables.
enum class SyllableRule : std::uint8_t {
    Spanish, ///< by the rules of Spanish; a word written with hyphens, at them
    Hyphens, ///< only where a hyphen is written
};
template <>
struct EnumNames<SyllableRule> {
    static constexpr auto kNames = std::to_array<std::string_view>({"spanish", "hyphens"});
};
static_assert(namesEnd(SyllableRule::Hyphens));

/// Where the syllables of the Spanish word `word` start: byte offsets, the
/// first one 0. "entreabierta" is en-tre-a-bier-ta.
[[nodiscard]] std::vector<std::size_t> spanishSyllables(std::string_view word);
/// Whether `word` is spelt as Spanish words are: "love" is, "night" is not.
[[nodiscard]] bool speltAsSpanish(std::string_view word);

/// One syllable of a line: the bytes [begin, end) of its text, the punctuation
/// next to it included, and what decides whether it can share a note.
struct LineSyllable {
    std::size_t begin = 0;
    std::size_t end = 0;
    bool wordStart = true;
    bool wordEnd = true; ///< false too when a hyphen leaves the word unfinished
    bool opens = false;  ///< starts with a vowel sound ("hora", not "hierba")
    bool closes = false; ///< ends with one
    bool pause = false;  ///< a comma, a full stop... follows
    bool stressed = false;

    friend bool operator==(const LineSyllable&, const LineSyllable&) = default;
};

/// The syllables of `line`. Words are parted by spaces (and by "‿", the tie
/// that joins two of them on a note); a hyphen inside a word parts it there
/// and nowhere else, and one after it says that the word goes on. Words in
/// [brackets] are not sung (ADR-0084), and a sign standing alone belongs to
/// the syllable before it.
[[nodiscard]] std::vector<LineSyllable> lineSyllables(std::string_view line, SyllableRule rule);

/// Whether two syllables in a row can be sung as one.
enum class SyllableBond : std::uint8_t {
    None,
    Elision, ///< a word that ends in a vowel and one that starts with one: "me en"
    Hiatus,  ///< two vowels in a row inside a word: "tre-a"
};
[[nodiscard]] SyllableBond bondOf(const LineSyllable& first, const LineSyllable& second) noexcept;

} // namespace ghostnote::core
