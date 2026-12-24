// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/syllables.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

using ghostnote::core::bondOf;
using ghostnote::core::LineSyllable;
using ghostnote::core::lineSyllables;
using ghostnote::core::spanishSyllables;
using ghostnote::core::speltAsSpanish;
using ghostnote::core::SyllableBond;
using ghostnote::core::SyllableRule;

namespace {

// "en-tre-a-bier-ta": a word with its syllables parted.
std::string parted(std::string_view word) {
    std::string out(word);
    const std::vector<std::size_t> starts = spanishSyllables(word);
    for (std::size_t k = starts.size(); k-- > 1;) {
        out.insert(starts[k], 1, '-');
    }
    return out;
}

// The syllables of a line, parted by bars.
std::string line(std::string_view text, SyllableRule rule = SyllableRule::Spanish) {
    std::string out;
    for (const LineSyllable& syllable : lineSyllables(text, rule)) {
        out += out.empty() ? "" : "|";
        out += text.substr(syllable.begin, syllable.end - syllable.begin);
    }
    return out;
}

// What joins each syllable to the next: "e" two words, "h" two vowels of one,
// "." nothing.
std::string bonds(std::string_view text) {
    const std::vector<LineSyllable> syllables = lineSyllables(text, SyllableRule::Spanish);
    std::string out;
    for (std::size_t k = 1; k < syllables.size(); ++k) {
        const SyllableBond bond = bondOf(syllables[k - 1], syllables[k]);
        out += bond == SyllableBond::Elision ? 'e' : bond == SyllableBond::Hiatus ? 'h' : '.';
    }
    return out;
}

// The stressed syllable of each word of a line, one a word that has any.
std::string stressed(std::string_view text) {
    std::string out;
    for (const LineSyllable& syllable : lineSyllables(text, SyllableRule::Spanish)) {
        if (syllable.stressed) {
            out += out.empty() ? "" : " ";
            out += text.substr(syllable.begin, syllable.end - syllable.begin);
        }
    }
    return out;
}

} // namespace

TEST_CASE("Spanish words part into syllables", "[core][syllables]") {
    for (const std::string_view word :
         {// A consonant between vowels, two, three and four of them.
          "ca-sa", "can-tar", "cons-truir", "ins-tru-men-to", "abs-trac-to", "trans-por-te",
          // Pairs that start a syllable together, and pairs that do not.
          "pa-dre", "ha-blar", "ca-lle", "ca-rro", "no-che", "at-las", "is-la", "al-re-de-dor",
          // Diphthongs, triphthongs and vowels that part.
          "cie-lo", "ciu-dad", "a-ve-ri-guáis", "en-tre-a-bier-ta", "po-e-ta", "le-er",
          // An accent on the weak vowel parts them; on the strong one it does not.
          "pa-ís", "dí-a", "gui-ta-rra", "can-ción", "tam-bién", "bi-lin-güe",
          // "qu", and "y" at the end of a word and inside one.
          "que-rer", "rey", "muy", "a-yer", "yo", "y",
          // Upper case, a tilde, and a single syllable.
          "Á-RBOL", "ma-ña-na", "sol", "SE-ÑOR"}) {
        std::string plain;
        for (const char c : word) {
            if (c != '-') {
                plain += c;
            }
        }
        if (word == "Á-RBOL") { // "rb" starts nothing
            CHECK(parted("ÁRBOL") == "ÁR-BOL");
            continue;
        }
        CHECK(parted(plain) == word);
    }
    CHECK(spanishSyllables("") == std::vector<std::size_t>{0});
    CHECK(parted("grr") == "grr");
    // An accent written apart from its letter counts as the letter's.
    CHECK(parted("pai\xCC\x81s") == "pa-i\xCC\x81s");
}

TEST_CASE("A line parts into syllables with its signs", "[core][syllables]") {
    CHECK(line("Baja la luz, no digas nada") == "Ba|ja|la|luz,|no|di|gas|na|da");
    CHECK(line("¿Quién eres?") == "¿Quién|e|res?");
    CHECK(line("«Ven — dijo — ya»") == "«Ven —|di|jo —|ya»");
    CHECK(line("- Hola -") == "Ho|la");
    CHECK(line("¡ Hola !") == "¡ Ho|la !");
    CHECK(line("[Estribillo] Ay [x2] amor") == "Ay|a|mor");
    CHECK(line("me‿en") == "me|en");
    CHECK(line("d'amore 1999") == "d'a|mo|re|1999");
    CHECK(line("   ").empty());

    // A hyphen written in a word parts it there and nowhere else.
    CHECK(line("entrea-bierta") == "entrea|bierta");
    const std::vector<LineSyllable> open = lineSyllables("can-", SyllableRule::Spanish);
    REQUIRE(open.size() == 1);
    CHECK_FALSE(open[0].wordEnd);
    CHECK(open[0].end == 3);
    CHECK(line("a--mor") == "a|mor");

    // Without rules, only the hyphens part.
    CHECK(line("Hello dark-ness my old friend", SyllableRule::Hyphens) ==
          "Hello|dark|ness|my|old|friend");
}

TEST_CASE("Vowels that meet can share a note", "[core][syllables]") {
    CHECK(bonds("me en") == "e");
    CHECK(bonds("la hora") == "e.");
    CHECK(bonds("la hierba") == "..");
    CHECK(bonds("la hueca") == "..");
    CHECK(bonds("los ojos") == "..");
    CHECK(bonds("tarde y") == ".e");
    CHECK(bonds("poeta") == "h.");
    CHECK(bonds("casa azul") == ".e.");
    CHECK(bonds("rey alto") == "..");
}

TEST_CASE("The stress of a Spanish word is known", "[core][syllables]") {
    CHECK(stressed("la guitarra de mi hermano") == "ta ma");
    CHECK(stressed("cantar canción cantan reloj") == "tar ción can loj");
    CHECK(stressed("sol y música") == "sol mú");
    CHECK(stressed("que me lo den") == "den");
}

TEST_CASE("Text that is not well formed is read without harm", "[core][syllables]") {
    for (const std::string_view text :
         {"\xFF\xFE", "a\xC3", "\xE2\x80", "\x80 b", "\xF0\x9F\x8E"}) {
        for (const LineSyllable& syllable : lineSyllables(text, SyllableRule::Spanish)) {
            CHECK(syllable.begin < syllable.end);
            CHECK(syllable.end <= text.size());
        }
    }
    CHECK(line("🎸 rock") == "🎸|rock");
}

TEST_CASE("Spanish spelling tells its words from others", "[core][lyrics]") {
    for (const char* word : {"canción", "¡Corazón,", "leer", "y", "también", "reloj", "innovar",
                             "llover", "perro", "pingüino", "love"}) {
        CAPTURE(word);
        CHECK(speltAsSpanish(word));
    }
    for (const char* word :
         {"night", "don't", "the", "with", "and", "still", "heart", "l'amour", "it", "good"}) {
        CAPTURE(word);
        CHECK_FALSE(speltAsSpanish(word));
    }
}
