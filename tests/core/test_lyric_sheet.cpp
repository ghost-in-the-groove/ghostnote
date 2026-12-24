// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/lyric_sheet.hpp>
#include <ghostnote/core/lyrics.hpp>
#include <ghostnote/core/song.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <format>
#include <initializer_list>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace ghostnote::core; // NOLINT(google-build-using-namespace)

namespace {

/// A voice of one staff, a string a measure: a note value (w h q e s, with "."
/// for a dot) for each beat, "r" before a rest, "~" before a tied note and "("
/// before one a hammer-on reaches.
Song melody(std::initializer_list<std::string_view> measures) {
    Song song;
    song.addTrack(
        Track("Voice", Instrument{.name = "Voice", .kind = InstrumentKind::Pitched}, {Staff{}}));
    song.appendMeasures(measures.size());
    std::size_t m = 0;
    for (const std::string_view text : measures) {
        std::vector<Beat>& beats = song.track(0).staff(0).measure(m++).voices[0].beats;
        bool rest = false;
        bool tied = false;
        bool slurred = false;
        for (std::size_t i = 0; i < text.size(); ++i) {
            const char c = text[i];
            if (c == ' ') {
                continue;
            }
            if (c == 'r' || c == '~' || c == '(') {
                rest = rest || c == 'r';
                tied = tied || c == '~';
                slurred = slurred || c == '(';
                continue;
            }
            const NoteValue value = c == 'w'   ? NoteValue::Whole
                                    : c == 'h' ? NoteValue::Half
                                    : c == 'q' ? NoteValue::Quarter
                                    : c == 'e' ? NoteValue::Eighth
                                               : NoteValue::Sixteenth;
            const bool dotted = i + 1 < text.size() && text[i + 1] == '.';
            Beat beat{.duration = Duration(value, dotted ? 1 : 0)};
            i += dotted ? 1U : 0U;
            if (!rest) {
                Note note{.pitch = Pitch::fromMidi(60)};
                note.effects.tiedFromPrevious = tied;
                note.effects.legatoFromPrevious = slurred;
                beat.notes = {note};
            }
            beats.push_back(std::move(beat));
            rest = tied = slurred = false;
        }
    }
    return song;
}

LyricSheet sheetOf(const Song& song, SyllableRule rule = SyllableRule::Spanish) {
    return {song, 0, 0, rule};
}

/// The syllables of a line and the note each is on: "Ba0 ja1".
std::string placed(const LyricLine& line) {
    std::string out;
    for (std::size_t k = 0; k < line.syllables.size(); ++k) {
        out += std::format("{}{}{}", k > 0 ? " " : "", line.syllable(k), line.notes[k]);
    }
    return out;
}

/// What each row sings, its verse and its notes: "1:0-4 Ba0 ja1".
std::vector<std::string> rowsOf(const Song& song) {
    const LyricSheet sheet = sheetOf(song);
    std::vector<std::string> out;
    for (std::size_t r = 0; r < sheet.rows().size(); ++r) {
        const LyricRow& row = sheet.rows()[r];
        const std::string line = placed(row.line);
        out.push_back(std::format("{}v{}:{}-{}{}{}", row.stanza, sheet.notes(r).front().verse,
                                  row.from, row.to, line.empty() ? "" : " ", line));
    }
    return out;
}

void run(Song& song, Entry entry) {
    REQUIRE(entry.command != nullptr);
    entry.command->apply(song);
}

/// What the first verse puts on each note, "-" and "_" after it, "/" at the
/// end of a line.
std::string sung(const Song& song, std::size_t verse = 0) {
    std::string out;
    const Staff& staff = song.track(0).staff(0);
    for (std::size_t m = 0; m < staff.measureCount(); ++m) {
        for (const Beat& beat : staff.measure(m).voices[0].beats) {
            if (!sings(beat)) {
                continue;
            }
            out += out.empty() ? "" : " ";
            if (!beat.lyrics || verse >= beat.lyrics->size() ||
                (*beat.lyrics)[verse].text.empty()) {
                out += '.';
                continue;
            }
            const Syllable& syllable = (*beat.lyrics)[verse];
            out += syllable.text;
            out += syllable.hyphen ? "-" : "";
            out += syllable.extend ? "_" : "";
            out += syllable.lineEnd ? "/" : "";
        }
    }
    return out;
}

using Rows = std::vector<std::string>;

} // namespace

TEST_CASE("A line of lyrics settles on its notes", "[core][lyric-sheet]") {
    Song song = melody({"q q (q q", "q q h"});
    const auto settled = [&](std::string_view text) {
        const LyricSheet sheet = sheetOf(song);
        const std::vector<LineSyllable> syllables = lineSyllables(text, SyllableRule::Spanish);
        LyricLine line{.text = std::string(text),
                       .syllables = syllables,
                       .notes = settleSyllables(syllables, sheet.stanzas()[0].notes)};
        return placed(line);
    };
    // One a note, and the free ones at the end.
    CHECK(settled("ven") == "ven0");
    // The slurred note goes on with the syllable before it...
    CHECK(settled("ven a ver el mar") == "ven0 a1 ver3 el4 mar5");
    CHECK(settled("baja la luz ya") == "ba0 ja1 la3 luz4 ya5");
    // ...unless every note is needed.
    CHECK(settled("baja la luz del sol ya") == "ba0 ja1 la2 luz3 del4 sol5 ya6");
    // Vowels that meet share a note rather than take the slurred one.
    CHECK(settled("baja la hora y ven") == "ba0 ja1 la3 ho4 ra5 y5 ven6");
    // Nothing meets: what is left over has no note.
    CHECK(settled("tan solo son las tres y diez") == "tan0 so1 lo2 son3 las4 tres5 y6 diez7");
    CHECK(settleSyllables({}, sheetOf(song).stanzas()[0].notes).empty());
}

TEST_CASE("The rows of a sheet are the phrases of its music", "[core][lyric-sheet]") {
    // A long note ends the first phrase, a rest the second.
    CHECK(rowsOf(melody({"q q q q", "q q h", "q q q q", "q q q rq"})) ==
          Rows{"0v0:0-7", "0v0:7-14"});
    // Few notes are one line, however they are parted.
    CHECK(rowsOf(melody({"q q h", "q q h"})) == Rows{"0v0:0-6"});
    // Nothing parts them: at a measure near the middle.
    CHECK(rowsOf(melody({"q q q q", "q q q q", "q q q q", "q q q q"})) ==
          Rows{"0v0:0-8", "0v0:8-16"});
    // A tied note is no note of its own, and lengthens the one it is tied to.
    const Song tied = melody({"q q q q", "~h q q"});
    CHECK(rowsOf(tied) == Rows{"0v0:0-6"});
    const LyricNote held = sheetOf(tied).stanzas()[0].notes[3];
    CHECK(held.length == Fraction(3, 4));
    CHECK(held.tied == LyricBeat{.measure = 1, .beat = 0});
    // Two measures of silence start another stanza, without a name.
    const Song silent = melody({"q q h", "rw", "rw", "q q h"});
    CHECK(rowsOf(silent) == Rows{"0v0:0-3", "1v0:0-3"});
    // Nothing to sing on, nothing to show.
    CHECK(rowsOf(melody({"rw", ""})).empty());
}

TEST_CASE("Each pass of a repeat sings its own verse", "[core][lyric-sheet]") {
    Song song = melody({"q q h", "q q h", "w"});
    song.measureHeader(0).section = "Verse";
    song.measureHeader(2).section = "Chorus";
    song.measureHeader(1).repeatTimes = 3;
    // The third pass waits for the second to sing.
    CHECK(rowsOf(song) == Rows{"0v0:0-6", "1v1:0-6", "2v0:0-1"});
    CHECK(sheetOf(song).stanzas()[1].section == "Verse");
    CHECK(sheetOf(song).stanzas()[2].section == "Chorus");
    run(song, sheetOf(song).type(0, "Baja la luz", {}));
    run(song, sheetOf(song).type(1, "Pasa el tren", {}));
    CHECK(rowsOf(song) ==
          Rows{"0v0:0-6 Ba0 ja1 la2 luz3", "1v1:0-6 Pa0 sa1 el2 tren3", "2v2:0-6", "3v0:0-1"});
    // What is heard where the third pass sings nothing.
    CHECK(sheetOf(song).firstVerse(2).text == "Baja la luz");

    // A verse no repeat sings comes after the last that one does.
    placeVerse(song.track(0).staff(0), 4, 0, "que na-die");
    const LyricSheet sheet = sheetOf(song);
    REQUIRE(sheet.stanzas().size() == 5);
    CHECK_FALSE(sheet.stanzas()[3].played);
    CHECK(sheet.stanzas()[3].notes.front().occurrence == LyricNote::kNotPlayed);
    CHECK(sheet.rows()[3].line.text == "que nadie");
    CHECK(sheet.rowAt({.measure = 1, .beat = 0}, 4) == 3);
    CHECK_FALSE(sheet.rowAt({.measure = 1, .beat = 0}, 7));
}

TEST_CASE("What follows a repeat is there while its last pass waits", "[core][lyric-sheet]") {
    Song song = melody({"q q h", "q q h", "w"});
    song.measureHeader(0).section = "Verse";
    song.measureHeader(1).repeatTimes = 3;
    CHECK(rowsOf(song) == Rows{"0v0:0-6", "1v1:0-6", "2v0:0-1"});
    const LyricSheet waiting = sheetOf(song);
    const LyricStanza& after = waiting.stanzas()[2];
    CHECK(after.section == "Verse");
    CHECK(after.measures.size() == 1);
    CHECK(after.measures.front().measure == 2);
    CHECK(after.notes.front().at.isZero());
    CHECK(after.length == Fraction(1));
    // Its own words do not bring the pass that waits.
    run(song, sheetOf(song).type(2, "sol", {}));
    CHECK(rowsOf(song) == Rows{"0v0:0-6", "1v1:0-6", "2v0:0-1 sol0"});
    run(song, sheetOf(song).type(1, "Pasa el tren", {}));
    // It comes back in front of what follows it, as the second pass of two does.
    CHECK(rowsOf(song) == Rows{"0v0:0-6", "1v1:0-6 Pa0 sa1 el2 tren3", "2v2:0-7 sol6"});
}

TEST_CASE("A line typed goes on its notes and reads back as typed", "[core][lyric-sheet]") {
    Song song = melody({"q q (q q", "q q h", "q q q q", "h rh"});
    REQUIRE(rowsOf(song) == Rows{"0v0:0-7", "0v0:7-12"});
    run(song, sheetOf(song).type(0, "Baja la luz, amor", {}));
    CHECK(sung(song) == "Ba- ja_ . la luz, a- mor/ . . . . .");
    CHECK(sheetOf(song).rows()[0].line.text == "Baja la luz, amor");
    CHECK(sheetOf(song).settled(0));
    CHECK(sheetOf(song).leftover(0) == 0);

    // Two words on a note are tied, and read as two words.
    run(song, sheetOf(song).type(1, "que me espera ahora", {}));
    CHECK(sung(song) == "Ba- ja_ . la luz, a- mor/ que me‿es- pe- ra‿a- hora/");
    CHECK(sheetOf(song).rows()[1].line.text == "que me espera ahora");
    CHECK(rowsOf(song)[1] == "0v0:7-12 que0 me1 es1 pe2 ra3 a3 ho4 ra5");
    CHECK(sheetOf(song).leftover(1) == 1);

    // The same text again changes nothing, and none takes it away.
    CHECK(sheetOf(song).type(0, "Baja la luz, amor", {}).command == nullptr);
    Entry none = sheetOf(song).type(1, "  ", {});
    CHECK(none.command->name() == "Set lyrics");
    run(song, std::move(none));
    none = sheetOf(song).type(0, "", {});
    CHECK(none.command->name() == "Remove lyrics");
    run(song, std::move(none));
    CHECK(verseCount(song.track(0).staff(0)) == 0);
    CHECK_THROWS_AS(sheetOf(song).type(2, "x", {}), std::out_of_range);
}

TEST_CASE("A word parted by hand keeps its hyphens in the line", "[core][lyric-sheet]") {
    Song song = melody({"q q q q"});
    run(song, sheetOf(song).type(0, "sub-rayar", {}));
    CHECK(sung(song) == "sub- rayar/ . .");
    CHECK(sheetOf(song).rows()[0].line.text == "sub-rayar");
    // Parted where Spanish parts it too, only its notes tell.
    run(song, sheetOf(song).type(0, "entrea-bierta", {}));
    CHECK(sung(song) == "entrea- bierta/ . .");
    CHECK(rowsOf(song) == Rows{"0v0:0-4 en0 tre0 a0 bier1 ta1"});
    CHECK(sheetOf(song).rows()[0].line.text == "entreabierta");
    // By hyphens alone, every part shows one.
    placeVerse(song.track(0).staff(0), 0, 0, "Hel-lo dark-ness");
    CHECK(sheetOf(song, SyllableRule::Hyphens).rows()[0].line.text == "Hel-lo dark-ness");
    // A word that goes on past its row keeps the hyphen at the end.
    placeVerse(song.track(0).staff(0), 0, 0, "ca-");
    CHECK(sheetOf(song).rows()[0].line.text == "ca-");
}

TEST_CASE("A syllable moves to a note and the rest make room", "[core][lyric-sheet]") {
    Song song = melody({"q q q q", "q q h"});
    run(song, sheetOf(song).type(0, "Baja la luz", {}));
    // On: those after it follow.
    Entry moved = sheetOf(song).move(0, 2, 4, {});
    CHECK(moved.command->name() == "Move syllable");
    run(song, std::move(moved));
    CHECK(rowsOf(song) == Rows{"0v0:0-7 Ba0 ja1 la4 luz5"});
    CHECK(sung(song) == "Ba- ja_ . . la luz/ .");
    CHECK_FALSE(sheetOf(song).settled(0));
    // Back onto the one before: they share it, and no further back. What was
    // placed by itself follows; what was put somewhere stays there.
    CHECK(sheetOf(song).moved(0, 2, 0) == std::vector<std::size_t>{0, 1, 1, 2});
    run(song, sheetOf(song).move(0, 2, 3, {}));
    run(song, sheetOf(song).move(0, 3, 5, {}));
    run(song, sheetOf(song).move(0, 2, 0, {}));
    CHECK(rowsOf(song) == Rows{"0v0:0-7 Ba0 ja1 la1 luz5"});
    CHECK(sung(song) == "Ba- ja la_ . . . luz/ .");
    // What was placed by hand stays while the end of the line is typed.
    run(song, sheetOf(song).type(0, "Baja la luz ya", {}));
    CHECK(rowsOf(song) == Rows{"0v0:0-7 Ba0 ja1 la1 luz5 ya6"});
    run(song, sheetOf(song).type(0, "Caja la luz ya", {}));
    CHECK(rowsOf(song) == Rows{"0v0:0-7 Ca0 ja1 la1 luz5 ya6"});
    // By itself again.
    run(song, sheetOf(song).settle(0, {}));
    CHECK(rowsOf(song) == Rows{"0v0:0-7 Ca0 ja1 la2 luz3 ya4"});
    // Placed by ear: a note for each of the first ones.
    const std::vector<PlacedRow> heard{{.row = 0, .notes = {1, 2, 2}}};
    run(song, sheetOf(song).place(heard, {}));
    CHECK(rowsOf(song) == Rows{"0v0:0-7 Ca1 ja2 la2 luz3 ya4"});
}

TEST_CASE("Lines are cut, joined and pushed down", "[core][lyric-sheet]") {
    Song song = melody({"q q q q", "q q h", "q q q q", "q q h"});
    REQUIRE(rowsOf(song) == Rows{"0v0:0-7", "0v0:7-14"});
    run(song, sheetOf(song).type(0, "Baja la luz no digas", {}));
    run(song, sheetOf(song).cut(0, 4, {}));
    CHECK(sung(song) == "Ba- ja la luz/ no di- gas/ . . . . . . .");
    CHECK(rowsOf(song) == Rows{"0v0:0-4 Ba0 ja1 la2 luz3", "0v0:4-7 no0 di1 gas2", "0v0:7-14"});
    run(song, sheetOf(song).join(1, {}));
    CHECK(rowsOf(song) == Rows{"0v0:0-7 Ba0 ja1 la2 luz3 no4 di5 gas6", "0v0:7-14"});
    CHECK(sheetOf(song).join(1, {}).command == nullptr); // nothing sung to join

    run(song, sheetOf(song).pushDown(0, 4, {}));
    CHECK(rowsOf(song) == Rows{"0v0:0-7 Ba0 ja1 la2 luz3", "0v0:7-14 no0 di1 gas2"});
    // In the middle of a word, which goes on in the next line.
    run(song, sheetOf(song).pushDown(0, 1, {}));
    CHECK(sheetOf(song).rows()[0].line.text == "Ba-");
    CHECK(sheetOf(song).rows()[1].line.text == "ja la luz no digas");
    // With no row below, the line ends there and nothing moves.
    CHECK(sheetOf(song).pushDown(1, 0, {}).command == nullptr);
    run(song, sheetOf(song).pushDown(1, 3, {}));
    REQUIRE(sheetOf(song).rows().size() == 3);
    CHECK(sheetOf(song).rows()[1].line.text == "ja la luz");
    CHECK(sheetOf(song).rows()[2].line.text == "no digas");
}

TEST_CASE("A line with more syllables than notes is mended", "[core][lyric-sheet]") {
    Song song = melody({"q q h", "rw", "q q h", "q q h"});
    REQUIRE(rowsOf(song) == Rows{"0v0:0-3", "0v0:3-9"});
    run(song, sheetOf(song).type(0, "baja la luz", {}));
    CHECK(rowsOf(song)[0] == "0v0:0-3 ba0 ja1 la2 luz3");
    CHECK(sheetOf(song).leftover(0) == 1);
    CHECK(sung(song) == "ba- ja la luz/ . . . . . .");

    SECTION("its longest note parts in two") {
        const Caret caret{.beat = 2};
        const LyricSheet sheet = sheetOf(song);
        Entry split = sheet.splitLongest(0, caret);
        CHECK(split.command->name() == "Split note");
        CHECK(split.command->changes().sound);
        CHECK(split.caret == caret);
        run(song, std::move(split));
        CHECK(song.track(0).staff(0).measure(0).voices[0].beats.size() == 4);
        CHECK(rowsOf(song)[0] == "0v0:0-4 ba0 ja1 la2 luz3");
        CHECK(sheetOf(song).leftover(0) == 0);
        CHECK(sung(song) == "ba- ja la luz/ . . . . . .");
    }
    SECTION("it goes on over the next phrase") {
        CHECK(sheetOf(song).canRunOn(0));
        run(song, sheetOf(song).runOn(0, {}));
        CHECK(sung(song) == "ba- ja la luz/ . . . . .");
        CHECK(sheetOf(song).leftover(0) == 0);
        CHECK_FALSE(sheetOf(song).canRunOn(0));
    }
    SECTION("two of its syllables share a note") {
        run(song, sheetOf(song).move(0, 2, 1, {}));
        CHECK(rowsOf(song)[0] == "0v0:0-3 ba0 ja1 la1 luz2");
    }
}

TEST_CASE("A split note leaves the other verses and the caret where they were",
          "[core][lyric-sheet]") {
    Song song = melody({"h. q"});
    song.measureHeader(0).repeatTimes = 2;
    run(song, sheetOf(song).type(0, "sol y", {}));
    run(song, sheetOf(song).type(1, "ma-ña-na", {}));
    CHECK(sheetOf(song).leftover(1) == 1);
    const LyricSheet sheet = sheetOf(song);
    Entry split = sheet.splitLongest(1, {.beat = 1});
    CHECK(split.caret.beat == 2);
    run(song, std::move(split));
    // A dotted half parts in a half and a quarter.
    CHECK(song.track(0).staff(0).measure(0).voices[0].beats[0].duration ==
          Duration(NoteValue::Half));
    CHECK(sung(song, 0) == "sol_ . y/");
    CHECK(sung(song, 1) == "ma- ña- na/");
    // Too short to part.
    const Song fast = melody({"s s rq rh"});
    CHECK(sheetOf(fast).splitLongest(0, {}).command == nullptr);
}

TEST_CASE("Pasted lyrics are read line by line", "[core][lyric-sheet]") {
    const std::vector<LyricTextLine> lines =
        lyricTextLines("[Estrofa 1]\r\nAm  G/B  Cmaj7\n1. Baja la luz x2\n\nEstribillo:\nLa la "
                       "la\nA\n(bis)\nN.C. | Dm7\nDo it bis");
    const auto is = [](LyricTextKind kind, std::string text) {
        return LyricTextLine{.kind = kind, .text = std::move(text)};
    };
    CHECK(lines ==
          std::vector<LyricTextLine>{
              is(LyricTextKind::Heading, "Estrofa 1"), is(LyricTextKind::Chords, "Am  G/B  Cmaj7"),
              is(LyricTextKind::Sung, "Baja la luz"), is(LyricTextKind::Blank, ""),
              is(LyricTextKind::Heading, "Estribillo"), is(LyricTextKind::Sung, "La la la"),
              is(LyricTextKind::Sung, "A"), is(LyricTextKind::Sung, "(bis)"),
              is(LyricTextKind::Sung, "N.C. | Dm7"), is(LyricTextKind::Sung, "Do it")});
}

TEST_CASE("Pasted lyrics go to the phrases, a line each", "[core][lyric-sheet]") {
    Song song = melody({"q q h", "rh q q", "h rh", "q q h", "rh q q", "h rh"});
    song.measureHeader(0).section = "Verse";
    song.measureHeader(2).repeatTimes = 2;
    song.measureHeader(3).section = "Chorus";
    REQUIRE(rowsOf(song) == Rows{"0v0:0-6", "1v1:0-6", "2v0:0-6"});
    PouredLyrics poured = sheetOf(song).pour(0,
                                             "[Estrofa]\nBaja la luz\n\n[Estribillo]\nVen a mí\n\n"
                                             "[Verse 2]\nPasa el tren\n\n[Puente]\nNadie\nmás",
                                             {});
    CHECK(poured.left == std::vector<std::string>{"Nadie", "más"});
    REQUIRE(poured.last);
    CHECK(poured.last->verse == 1);
    run(song, std::move(poured.entry));
    const LyricSheet sheet = sheetOf(song);
    CHECK(sheet.rows()[0].line.text == "Baja la luz");
    CHECK(sheet.rows()[1].line.text == "Pasa el tren");
    CHECK(sheet.stanzas().back().section == "Chorus");
    CHECK(sheet.rows().back().line.text == "Ven a mí");
}

TEST_CASE("More pasted lines than phrases share them", "[core][lyric-sheet]") {
    // One phrase of eight notes, two short lines.
    Song song = melody({"q q q q", "q q q q"});
    REQUIRE(rowsOf(song) == Rows{"0v0:0-8"});
    PouredLyrics poured = sheetOf(song).pour(0, "Baja la luz\nno digas", {});
    CHECK(poured.left.empty());
    run(song, std::move(poured.entry));
    CHECK(rowsOf(song) == Rows{"0v0:0-4 Ba0 ja1 la2 luz3", "0v0:4-8 no0 di1 gas2"});
    // And a line longer than its phrase takes the next one when it is free.
    Song two = melody({"q q h", "rw", "q q h"});
    REQUIRE(rowsOf(two).size() == 2);
    run(two, std::move(sheetOf(two).pour(0, "Baja la luz del sol", {}).entry));
    CHECK(rowsOf(two) == Rows{"0v0:0-6 Ba0 ja1 la2 luz3 del4 sol5"});
}

TEST_CASE("A blank line in pasted lyrics leaves the last section only for another",
          "[core][lyric-sheet]") {
    Song song = melody({"q q h", "rw", "q q h"});
    REQUIRE(rowsOf(song).size() == 2);
    PouredLyrics poured = sheetOf(song).pour(0, "uno\n\ndos\ntres", {});
    CHECK(poured.left.empty());
    run(song, std::move(poured.entry));
    CHECK(sheetOf(song).rows()[0].line.text == "uno");
    CHECK(sheetOf(song).rows()[1].line.text == "dos");
    CHECK(sheetOf(song).rows()[2].line.text == "tres");
}

TEST_CASE("The sheet clears every verse at once", "[core][lyric-sheet]") {
    Song song = melody({"q q h", "q q h"});
    placeVerse(song.track(0).staff(0), 0, 0, "u-no dos");
    placeVerse(song.track(0).staff(0), 2, 0, "tres");
    Entry clear = sheetOf(song).clear({});
    CHECK(clear.command->name() == "Remove lyrics");
    CHECK_FALSE(clear.command->changes().sound);
    run(song, std::move(clear));
    CHECK(verseCount(song.track(0).staff(0)) == 0);
    CHECK(sheetOf(song).clear({}).command == nullptr);
}

TEST_CASE("The words tell how their syllables were parted", "[core][lyric-sheet]") {
    Song song = melody({"q q q q", "q q q q"});
    Staff& staff = song.track(0).staff(0);
    CHECK(syllableRuleOf(staff, SyllableRule::Spanish) == SyllableRule::Spanish);
    placeVerse(staff, 0, 0, "Ba-ja la luz, no di-gas na-");
    CHECK(syllableRuleOf(staff, SyllableRule::Spanish) == SyllableRule::Spanish);
    CHECK(syllableRuleOf(staff, SyllableRule::Hyphens) == SyllableRule::Hyphens);
    placeVerse(staff, 0, 0, "When you were here be-fore could-n't look");
    CHECK(syllableRuleOf(staff, SyllableRule::Spanish) == SyllableRule::Hyphens);
}

TEST_CASE("Lyrics are parted again by another rule", "[core][lyric-sheet]") {
    CHECK(syllableRuleOf("Baja la luz\n[Chorus]\nno digas nada", SyllableRule::Spanish) ==
          SyllableRule::Spanish);
    CHECK(syllableRuleOf("Turn the light down\ndon't say a word", SyllableRule::Spanish) ==
          SyllableRule::Hyphens);
    Song song = melody({"q q q q", "q q q q"});
    run(song, sheetOf(song).type(0, "over my window", {}));
    CHECK(rowsOf(song) == Rows{"0v0:0-8 o0 ver1 my2 win3 dow4"});
    run(song, sheetOf(song).part(SyllableRule::Hyphens, {}));
    const LyricSheet hyphens = sheetOf(song, SyllableRule::Hyphens);
    CHECK(hyphens.rows()[0].line.text == "over my window");
    CHECK(hyphens.rows()[0].line.notes == std::vector<std::size_t>{0, 1, 2});
}
