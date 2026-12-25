// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/validation.hpp>
#include <ghostnote/io/native_format.hpp>
#include <ghostnote/io/text_tab.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace core = ghostnote::core;
using ghostnote::io::ImportResult;
using ghostnote::io::importTextTab;
using ghostnote::io::importTextTabFile;
using ghostnote::io::TextTabOptions;

namespace {

std::filesystem::path corpusDir() {
    return std::filesystem::path(GHOSTNOTE_CORPUS_DIR) / "text";
}

ImportResult parse(std::string_view text) {
    auto result = importTextTab(text);
    if (!result) {
        FAIL(result.error().message);
    }
    return std::move(*result);
}

// "4=6/3+5/5 8=r": each beat's duration, then string/fret of its notes.
std::string summary(const core::Voice& voice) {
    std::string text;
    for (const core::Beat& beat : voice.beats) {
        if (!text.empty()) {
            text += ' ';
        }
        text += beat.duration.toString() + '=';
        if (beat.notes.empty()) {
            text += 'r';
        }
        for (std::size_t i = 0; i < beat.notes.size(); ++i) {
            const auto& position = beat.notes[i].position;
            text += (i > 0 ? "+" : "") + std::to_string(position ? position->string : 0) + '/' +
                    std::to_string(position ? position->fret : -1);
        }
    }
    return text;
}

std::string measureOf(const ImportResult& result, std::size_t measure, std::size_t track = 0) {
    return summary(result.song.track(track).staff(0).measure(measure).voices.front());
}

const core::Note& noteAt(const ImportResult& result, std::size_t measure, std::size_t beat,
                         std::size_t note = 0) {
    return result.song.track(0).staff(0).measure(measure).voices.front().beats.at(beat).notes.at(
        note);
}

bool warned(const ImportResult& result, std::string_view text) {
    return std::ranges::any_of(
        ghostnote::core::toStrings(result.warnings),
        [text](const std::string& warning) { return warning.find(text) != std::string::npos; });
}

std::string readText(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

} // namespace

TEST_CASE("Text tab: a staff among prose, its tuning, frets and spacing", "[io][texttab]") {
    const ImportResult result = parse("Title: Corpus Riff\n"
                                      "Artist: Ghost in the Groove\n"
                                      "\n"
                                      "Play it slowly.\n"
                                      "\n"
                                      "e|-----------------|-----------------|\n"
                                      "B|-----------------|-----------------|\n"
                                      "G|-----------------|-----------------|\n"
                                      "D|--5---7---5---7--|-5-5-5-5-5-5-5-5-|\n"
                                      "A|--3---5---3---5--|-----------------|\n"
                                      "E|-----------------|-----------------|\n"
                                      "\n"
                                      "Then again.\n");
    const core::Song& song = result.song;
    CHECK(song.info().title == "Corpus Riff");
    CHECK(song.info().artist == "Ghost in the Groove");
    REQUIRE(song.trackCount() == 1);
    REQUIRE(song.measureCount() == 2);
    CHECK(song.track(0).staff(0).tuning() == core::Tuning::standardGuitar());
    CHECK(measureOf(result, 0) == "4=4/5+5/3 4=4/7+5/5 4=4/5+5/3 4=4/7+5/5");
    CHECK(measureOf(result, 1) == "8=4/5 8=4/5 8=4/5 8=4/5 8=4/5 8=4/5 8=4/5 8=4/5");
    CHECK(noteAt(result, 0, 0).pitch == core::Pitch(core::Step::G, 0, 3));
    CHECK(core::validate(song).empty());
    // The rhythm and the meter are guesses, and say so; the tuning is written.
    CHECK(warned(result, "no time signature written: 4/4 assumed"));
    CHECK(warned(result, "Electric Guitar: rhythm guessed from the spacing (2 times, first in "
                         "measure 1)"));
    CHECK_FALSE(warned(result, "tuning"));
}

TEST_CASE("Text tab: rests, short measures and the last note's length", "[io][texttab]") {
    const ImportResult result = parse("3/4\n"
                                      "|-----------|---------5---|--5---7-8---|\n"
                                      "|-----------|-------------|------------|\n"
                                      "|-----------|-------------|------------|\n"
                                      "|-----------|-------------|------------|\n");
    CHECK(result.song.measureHeader(0).timeSignature == core::TimeSignature(3, 4));
    CHECK(measureOf(result, 0).empty()); // a measure rest
    CHECK(measureOf(result, 1) == "2=r 4=1/5");
    CHECK(measureOf(result, 2) == "4=1/5 8=1/7 4.=1/8");
    CHECK_FALSE(warned(result, "time signature"));
    // Four lines without letters are a bass in standard tuning, said.
    CHECK(result.song.track(0).staff(0).tuning() == core::Tuning::standardBass());
    CHECK(warned(result, "Electric Bass: no tuning written: standard tuning assumed"));
}

TEST_CASE("Text tab: tunings from the letters, a tuning line and a capo", "[io][texttab]") {
    SECTION("the letters at the start of the lines, with flats") {
        const ImportResult result = parse("Eb|--0--|\nBb|--0--|\nGb|--0--|\n"
                                          "Db|--0--|\nAb|--0--|\nEb|--0--|\n");
        CHECK(result.song.track(0).staff(0).tuning() ==
              core::Tuning::preset("guitar-half-step-down"));
        CHECK(noteAt(result, 0, 0).pitch.alter() == -1);
    }
    SECTION("drop D from the letters") {
        const ImportResult result = parse("E|--0--|\nB|--0--|\nG|--0--|\n"
                                          "D|--0--|\nA|--0--|\nD|--0--|\n");
        CHECK(result.song.track(0).staff(0).tuning() == core::Tuning::preset("guitar-drop-d"));
    }
    SECTION("a tuning and a capo written above") {
        const ImportResult result = parse("Tuning: D A D G A D\nCapo: 2nd fret\n\n"
                                          "|--2--|\n|--3--|\n|--2--|\n|--0--|\n|--0--|\n|--0--|\n");
        const core::Staff& staff = result.song.track(0).staff(0);
        CHECK(staff.tuning() == core::Tuning::preset("guitar-dadgad"));
        CHECK(staff.capo() == 2);
        CHECK(noteAt(result, 0, 0).pitch.midiNumber() == 62 + 2 + 2); // D4, fret 2 over a capo
        CHECK_FALSE(warned(result, "tuning"));
    }
    SECTION("several facts on one line") {
        const ImportResult result = parse("Standard tuning, capo III, 96 bpm\n"
                                          "|--2--|\n|--3--|\n|--2--|\n|--0--|\n|--0--|\n|--0--|\n");
        CHECK(result.song.track(0).staff(0).capo() == 3);
        CHECK(result.song.startTempo().bpm() == 96.0);
        CHECK_FALSE(warned(result, "tuning"));
    }
}

TEST_CASE("Text tab: a tuning written in words is read as what it means, or not at all",
          "[io][texttab]") {
    constexpr std::string_view kSix = "|--0--|\n|--0--|\n|--0--|\n|--0--|\n|--0--|\n|--0--|\n";
    constexpr std::string_view kStandard = "E2 A2 D3 G3 B3 E4";
    constexpr std::string_view kDropD = "D2 A2 D3 G3 B3 E4";
    constexpr std::string_view kHalfDown = "Eb2 Ab2 Db3 Gb3 Bb3 Eb4";
    constexpr std::string_view kWholeDown = "D2 G2 C3 F3 A3 D4";
    constexpr std::string_view kNotRead; // standard tuning, with a warning
    const auto phrases = std::to_array<std::pair<std::string_view, std::string_view>>({
        {"E Standard tuning", kStandard},
        {"Standard tuning, capo 2, 96 bpm", kStandard},
        {"Tuning: Standard", kStandard},
        {"Played in a standard tuning", kStandard},
        {"A guitar in a standard tuning", kStandard},
        {"Tuning: standard (A = 440)", kStandard},
        {"Tuning: Standard - A 440", kStandard},
        {"Standard tuning, step-by-step lesson", kStandard},
        {"Tuning: E A D G B E, step by step", kStandard},
        {"Standard tuning, down a whole step by ear", kNotRead},
        {"Standard tuning, tune down a step by the 5th fret method", kNotRead},
        // Standard named for a note.
        {"Tuning: Eb Standard", kHalfDown},
        {"Tuning: Eb, standard", kHalfDown},
        {"Eb Standard (Eb Ab Db Gb Bb Eb) tuning", kHalfDown},
        {"Tuning: Standard D (D G C F A D)", kWholeDown},
        {"Tuning: D Standard", kNotRead},
        {"Tuning: A Standard", kNotRead},
        // The note of a key is not the tuning's.
        {"Key: Eb Standard tuning", kStandard},
        {"Key: Eb, Standard tuning", kStandard},
        {"Tuning/Key: Eb standard", kHalfDown},
        {"Key: D, Standard tuning", kStandard},
        {"Key: G Standard tuning", kStandard},
        {"Key: Bb, Standard tuning", kStandard},
        {"Key: Am, Standard tuning", kStandard},
        {"Key of D standard tuning", kStandard},
        {"Standard tuning, key: Eb", kStandard},
        {"Key: G, Tuning: Eb Standard", kHalfDown},
        {"Key: D standard tuning (half step down)", kHalfDown},
        // Drop D, however its one string is told.
        {"Tuning: Drop D", kDropD},
        {"Tuning: Drop D (low E down one whole step)", kDropD},
        {"Drop D tuning (low E down a whole step)", kDropD},
        {"Drop D tuning: lower the low E a whole step", kDropD},
        {"Drop D tuning: low E a whole step down, all others standard", kDropD},
        {"Drop D tuning - tune the 6th string down a whole step", kDropD},
        {"Drop D tuning, sixth string down a whole step", kDropD},
        {"Tune the low E down a whole step for Drop D tuning", kDropD},
        {"Tuning: drop D, low E down one step", kDropD},
        {"Drop D tuning, step-by-step lesson", kDropD},
        {"Tuning: Drop D (step by step)", kDropD},
        // Drop D and then the whole guitar down is another tuning.
        {"Tuning: Drop D, whole step down", kNotRead},
        {"Tuning: Drop D, half step down", kNotRead},
        {"Tuning: Drop D, 1/2 step down", kNotRead},
        {"Drop D tuning, tune down a whole step", kNotRead},
        {"Drop D tuning, then everything down a step", kNotRead},
        {"Tuning: Drop D. All strings down a whole step", kNotRead},
        {"Drop D tuning, tune every string down a step", kNotRead},
        {"Drop D tuning, tune the low E string and all others down a step", kNotRead},
        {"Drop D tuning: low E to D, then tune down a whole step", kNotRead},
        {"Drop D tuning, 6th string to D, then the whole guitar down one step", kNotRead},
        {"Drop D tuning, low E to D. Whole step down", kNotRead},
        {"Drop D tuning, low E down a step, then down another step", kNotRead},
        {"Tuning: Drop D, strings 6th to 1st down a step", kNotRead},
        {"Drop D tuning, high and low E down a whole step", kNotRead},
        {"Tuning: Drop Db", kNotRead},
        {"Tuning: Drop C", kNotRead},
        // Other steps.
        {"Tuning: Standard, whole step down", kNotRead},
        {"Tuning: half step up", kNotRead},
        // Strings spelled out are read, whatever the words beside them say.
        {"Tuning: D G C F A D (whole step down)", kWholeDown},
        {"Tuning: DGCFAD, one step down", kWholeDown},
        {"Tuning: C G C F A D (Drop C)", "C2 G2 C3 F3 A3 D4"},
        {"Tuning: E A D G B E, half step down", kHalfDown},
    });
    for (const auto& [line, strings] : phrases) {
        CAPTURE(line);
        const ImportResult result = parse(std::string(line) + "\n\n" + std::string(kSix));
        const bool read = strings != kNotRead;
        CHECK(result.song.track(0).staff(0).tuning() ==
              core::Tuning::parse(read ? strings : kStandard));
        CHECK(warned(result, "tuning not understood") != read);
    }
    const ImportResult seven = parse("Tuning: B Standard\n\n" + std::string(kSix) + "|--0--|\n");
    CHECK(seven.song.track(0).staff(0).tuning() == core::Tuning::preset("guitar-7"));
    CHECK_FALSE(warned(seven, "tuning not understood"));
}

TEST_CASE("Text tab: techniques as text tabs write them", "[io][texttab]") {
    const ImportResult result =
        parse("e|--5h7p5--7b9--7b9r7--|--5/7--7\\5--3s5--5~~--|----------------------|"
              "----------------------|\n"
              "B|---------------------|----------------------|----------------------|"
              "----------------------|\n"
              "G|---------------------|----------------------|----------------------|"
              "----------------------|\n"
              "D|---------------------|----------------------|--x---<12>--[7]--(5)--|"
              "----------------------|\n"
              "A|---------------------|----------------------|----------------------|"
              "----------------------|\n"
              "E|---------------------|----------------------|----------------------|"
              "--t12p5---/7---7\\-----|\n");
    REQUIRE(result.song.measureCount() == 4);
    // The beats of a measure that hold notes, and their first notes.
    const auto notes = [&result](std::size_t measure) {
        std::vector<std::pair<const core::Beat*, const core::Note*>> found;
        for (const core::Beat& beat :
             result.song.track(0).staff(0).measure(measure).voices.front().beats) {
            if (!beat.notes.empty()) {
                found.emplace_back(&beat, &beat.notes.front());
            }
        }
        return found;
    };
    const auto first = notes(0);
    REQUIRE(first.size() == 5);
    CHECK_FALSE(first[0].second->effects.legatoFromPrevious);
    CHECK(first[1].second->effects.legatoFromPrevious); // h
    CHECK(first[2].second->effects.legatoFromPrevious); // p
    CHECK(core::bendForm(first[3].second->effects.bend) == core::BendForm::Bend);
    CHECK(first[3].second->effects.bend.maxCents() == 200);
    CHECK(core::bendForm(first[4].second->effects.bend) == core::BendForm::BendRelease);
    CHECK(first[4].second->position->fret == 7);

    const auto slides = notes(1);
    REQUIRE(slides.size() == 7);
    CHECK(slides[0].second->effects.slideOut == core::SlideOut::Legato); // 5/7
    CHECK(slides[2].second->effects.slideOut == core::SlideOut::Legato); // 7\5
    CHECK(slides[4].second->effects.slideOut == core::SlideOut::Legato); // 3s5
    CHECK(slides[6].second->effects.vibrato == core::Vibrato::Slight);   // 5~~

    const auto marks = notes(2);
    REQUIRE(marks.size() == 4);
    CHECK(marks[0].second->effects.deadNote); // x
    CHECK(marks[1].second->effects.harmonic ==
          core::Harmonic{.kind = core::HarmonicKind::Natural, .fretTenths = 120});
    CHECK(marks[2].second->effects.harmonic.kind == core::HarmonicKind::Artificial);
    CHECK(marks[3].second->effects.ghost); // (5)

    const auto low = notes(3);
    REQUIRE(low.size() == 4);
    CHECK(low[0].first->effects.bassTechnique == core::BassTechnique::Tap); // t12
    CHECK(low[1].second->effects.legatoFromPrevious);                       // p5
    CHECK(low[2].second->effects.slideIn == core::SlideIn::FromBelow);      // /7
    CHECK(low[3].second->effects.slideOut == core::SlideOut::Downwards);    // 7\ .
    CHECK(core::validate(result.song).empty());
}

TEST_CASE("Text tab: palm mutes and let ring written above the staff", "[io][texttab]") {
    const ImportResult result = parse("  PM-------      let ring\n"
                                      "e|---------------------|\n"
                                      "B|---------------------|\n"
                                      "G|---------------------|\n"
                                      "D|---------------------|\n"
                                      "A|--3---3---3---3---3--|\n"
                                      "E|---------------------|\n");
    CHECK(noteAt(result, 0, 0).effects.palmMute);
    CHECK(noteAt(result, 0, 1).effects.palmMute);
    CHECK_FALSE(noteAt(result, 0, 2).effects.palmMute);
    CHECK(noteAt(result, 0, 4).effects.letRing);
}

TEST_CASE("Text tab: repeats from |* and *| and from x2 after a bar", "[io][texttab]") {
    const ImportResult result = parse("e||*-----|-----*||------|------|  x4\n"
                                      "B||------|------||------|------|\n"
                                      "G||*-----|-----*||------|------|\n"
                                      "D||------|------||------|------|\n"
                                      "A||------|------||------|------|\n"
                                      "E||--0---|--3---||--5---|--7---|\n");
    const core::Song& song = result.song;
    REQUIRE(song.measureCount() == 4);
    CHECK(song.measureHeader(0).repeatStart);
    CHECK(song.measureHeader(1).repeatTimes == 2);
    CHECK(song.measureHeader(3).repeatTimes == 4);
    // The x4 has no start of its own: it repeats from after the repeat before.
    CHECK(song.measureHeader(2).repeatStart);
    CHECK(warned(result, "repeat with no start written"));
    CHECK(song.playOrder() == std::vector<std::size_t>{0, 1, 0, 1, 2, 3, 2, 3, 2, 3, 2, 3});
}

TEST_CASE("Text tab: a repeat count one space or none after the last bar line is read",
          "[io][texttab]") {
    for (const char* mark : {" x4", "x4", " (x4)", " 4x", " x4 softly", " x 4", "x 4", " (x 4)",
                             " 4 times", " x 4 softly"}) {
        const ImportResult result = parse(std::string("e|*-0-0-0-0-*|") + mark +
                                          "\n"
                                          "B|*-0-0-0-0-*|\n"
                                          "G|*-0-0-0-0-*|\n"
                                          "D|*-0-0-0-0-*|\n"
                                          "A|*-0-0-0-0-*|\n"
                                          "E|*-0-0-0-0-*|\n");
        INFO("mark: " << mark);
        REQUIRE(result.song.measureCount() == 1);
        CHECK(result.song.measureHeader(0).repeatTimes == 4);
    }
}

TEST_CASE("Text tab: a rhythm line gives the rhythm", "[io][texttab]") {
    const ImportResult result = parse("Tuning: Drop D\n"
                                      "   Q   E E S S S S Q\n"
                                      "|--0---2-3-5-3-2-0-0---|\n"
                                      "|----------------------|\n"
                                      "|----------------------|\n"
                                      "|----------------------|\n"
                                      "|----------------------|\n"
                                      "|----------------------|\n");
    CHECK(measureOf(result, 0) == "4=1/0 8=1/2 8=1/3 16=1/5 16=1/3 16=1/2 16=1/0 4=1/0");
    CHECK(result.song.track(0).staff(0).tuning() == core::Tuning::preset("guitar-drop-d"));
    CHECK_FALSE(warned(result, "rhythm guessed"));
}

TEST_CASE("Text tab: chord names over the staff become chord symbols", "[io][texttab]") {
    const ImportResult result = parse("   Am      C/G\n"
                                      "e|--0-------0-----|--------|\n"
                                      "B|--1-------1-----|--------|\n"
                                      "G|--2-------0-----|--------|\n"
                                      "D|--2-------2-----|--------|\n"
                                      "A|--0-------3-----|--------|\n"
                                      "E|----------------|--------|\n");
    const auto& beats = result.song.track(0).staff(0).measure(0).voices.front().beats;
    REQUIRE(beats.size() == 2);
    REQUIRE(beats[0].chord);
    CHECK((*beats[0].chord).name == "Am");
    REQUIRE(beats[1].chord);
    CHECK((*beats[1].chord).name == "C/G");
}

TEST_CASE("Text tab: a name with a sharp and a flat is no chord", "[io][texttab]") {
    // "C#b7" is refused as a chord name everywhere (ADR-0080), so the line
    // over the staff is not a line of chord symbols; "C#m7" is one.
    const auto chordOver = [](std::string_view name) {
        const ImportResult result = parse(std::string("   ") + std::string(name) + "\n" +
                                          "e|--0-------0-----|--------|\n"
                                          "B|--1-------1-----|--------|\n"
                                          "G|--2-------0-----|--------|\n"
                                          "D|--2-------2-----|--------|\n"
                                          "A|--0-------3-----|--------|\n"
                                          "E|----------------|--------|\n");
        const auto& beats = result.song.track(0).staff(0).measure(0).voices.front().beats;
        return beats.empty() || !beats[0].chord ? std::string() : (*beats[0].chord).name;
    };
    CHECK(chordOver("C#m7") == "C#m7");
    CHECK(chordOver("C#b7").empty());
}

TEST_CASE("Text tab: another tuning is another track", "[io][texttab]") {
    const ImportResult result = parse("Guitar:\n"
                                      "e|--0--|--0--|\nB|--0--|--0--|\nG|--0--|--0--|\n"
                                      "D|--0--|--0--|\nA|--0--|--0--|\nE|--0--|--0--|\n"
                                      "\nBass:\n"
                                      "G|--5--|\nD|--5--|\nA|--5--|\nE|--5--|\n");
    REQUIRE(result.song.trackCount() == 2);
    CHECK(result.song.track(1).name() == "Electric Bass");
    CHECK(result.song.track(1).staff(0).tuning() == core::Tuning::standardBass());
    CHECK(measureOf(result, 0, 1) == "1=1/5+2/5+3/5+4/5");
    CHECK(measureOf(result, 1, 1).empty());
    CHECK(warned(result, "Electric Bass: staves with another tuning read as another track"));
}

namespace {

// The syllables verse `verse` sings in a measure, on its beats with notes:
// "-" after one joined to the next, "_" after a held one, "." for none.
std::string sung(const ImportResult& result, std::size_t measure, std::size_t verse = 0) {
    std::string text;
    for (const core::Beat& beat :
         result.song.track(0).staff(0).measure(measure).voices.front().beats) {
        if (beat.notes.empty()) {
            continue;
        }
        if (!text.empty()) {
            text += ' ';
        }
        if (!beat.lyrics || (*beat.lyrics).size() <= verse || (*beat.lyrics)[verse].text.empty()) {
            text += '.';
            continue;
        }
        const core::Syllable& syllable = (*beat.lyrics)[verse];
        text += syllable.text + (syllable.hyphen ? "-" : "") + (syllable.extend ? "_" : "");
    }
    return text;
}

const core::Note& firstNote(const ImportResult& result, std::size_t measure) {
    const core::Note* found = nullptr;
    for (const core::Beat& beat :
         result.song.track(0).staff(0).measure(measure).voices.front().beats) {
        if (!beat.notes.empty() && found == nullptr) {
            found = &beat.notes.front();
        }
    }
    REQUIRE(found != nullptr);
    return *found;
}

const core::Note& lastNote(const ImportResult& result, std::size_t measure) {
    const core::Note* found = nullptr;
    for (const core::Beat& beat :
         result.song.track(0).staff(0).measure(measure).voices.front().beats) {
        if (!beat.notes.empty()) {
            found = &beat.notes.front();
        }
    }
    REQUIRE(found != nullptr);
    return *found;
}

ImportResult corpusFile(std::string_view name) {
    auto result = importTextTabFile(corpusDir() / name);
    if (!result) {
        FAIL(result.error().message);
    }
    CHECK(core::validate(result->song).empty());
    return std::move(*result);
}

} // namespace

TEST_CASE("Text tab: words under a staff are lyrics on the notes above them", "[io][texttab]") {
    const ImportResult result = corpusFile("lyrics.txt");
    REQUIRE(result.song.measureCount() == 4);
    // "lit-tle" written as one word: the second syllable takes the next note.
    CHECK(sung(result, 0) == "Hush, lit- tle");
    CHECK(sung(result, 1) == "ghost, sleep_");
    CHECK(sung(result, 2) == "dream of the");
    CHECK(sung(result, 3) == "dark");
    // A second line under the staff is the second verse; "[Again]" is a comment.
    CHECK(sung(result, 2, 1) == ". far a-");
    CHECK(sung(result, 3, 1) == "way");
    CHECK(warned(result, "Electric Guitar: words under the staff read as lyrics (2 times, first in "
                         "measure 1)"));
    // The prose after a blank line is not sung.
    CHECK_FALSE(warned(result, "syllables"));

    SECTION("words that start left of the music are prose") {
        const ImportResult prose = parse("e|--0---2---|\nB|-----------|\nG|-----------|\n"
                                         "D|-----------|\nA|-----------|\nE|-----------|\n"
                                         "Play it slowly\n");
        CHECK(sung(prose, 0) == ". .");
        CHECK_FALSE(warned(prose, "lyrics"));
    }
    SECTION("more syllables than notes: the rest dropped, said") {
        const ImportResult crowded = parse("e|--0---2---|\nB|-----------|\nG|-----------|\n"
                                           "D|-----------|\nA|-----------|\nE|-----------|\n"
                                           "    one two three four\n");
        CHECK(sung(crowded, 0) == "one two");
        CHECK(warned(crowded, "syllables with no note above them dropped"));
    }
}

TEST_CASE("Text tab: notes spaced in threes are triplets", "[io][texttab]") {
    const ImportResult result = corpusFile("triplets.txt");
    REQUIRE(result.song.measureCount() == 3);
    CHECK(measureOf(result, 0) == "8*3:2=3/5 8*3:2=3/7 8*3:2=3/9 8*3:2=3/5 8*3:2=3/7 8*3:2=3/9 "
                                  "8*3:2=3/5 8*3:2=3/7 8*3:2=3/9 8*3:2=3/5 8*3:2=3/7 8*3:2=3/9");
    CHECK(measureOf(result, 1) == "4=3/7 4=3/5 8*3:2=3/3 8*3:2=3/5 8*3:2=3/7 4=3/9");
    // Spacing that fits a plain grid stays plain.
    CHECK(measureOf(result, 2) == "4=3/5 4=3/7 4=3/5 4=3/7");

    SECTION("a quarter and a triplet eighth in one group of three") {
        const ImportResult mixed = parse("Time: 2/4\n"
                                         "|--0---2-3-----|\n|-------------|\n|-------------|\n"
                                         "|-------------|\n");
        CHECK(measureOf(mixed, 0) == "4*3:2=1/0 8*3:2=1/2 4=1/3");
        CHECK(core::validate(mixed.song).empty());
    }
}

TEST_CASE("Text tab: a rhythm line gives the time signature when none is written",
          "[io][texttab]") {
    const ImportResult result = corpusFile("rhythm-meter.txt");
    REQUIRE(result.song.measureCount() == 3);
    for (std::size_t m = 0; m < 3; ++m) {
        CHECK(result.song.measureHeader(m).timeSignature == core::TimeSignature(3, 4));
    }
    CHECK(measureOf(result, 0) == "4=4/0 4=4/2 4=4/3");
    CHECK(measureOf(result, 1) == "4=4/5 4.=4/3 8=4/2");
    // The staff without letters keeps the meter, its rhythm from the spacing.
    CHECK(measureOf(result, 2) == "4=4/0 4=4/2 4=4/3");
    CHECK(warned(result, "no time signature written: taken from the rhythm line (measure 1)"));
    CHECK_FALSE(warned(result, "4/4 assumed"));

    SECTION("six eighths make 3/4, a change of letters a change of meter") {
        const ImportResult changes = parse("   E E E E E E    Q Q\n"
                                           "|--0-0-0-0-0-0--|-0-0-|\n|---------------|-----|\n"
                                           "|---------------|-----|\n|---------------|-----|\n");
        CHECK(changes.song.measureHeader(0).timeSignature == core::TimeSignature(3, 4));
        CHECK(changes.song.measureHeader(1).timeSignature == core::TimeSignature(2, 4));
        CHECK(core::validate(changes.song).empty());
    }
    SECTION("a written time signature wins over the letters") {
        const ImportResult written = parse("Time: 4/4\n"
                                           "   Q   Q\n"
                                           "|--0---2---|\n|-----------|\n|-----------|\n"
                                           "|-----------|\n");
        CHECK(written.song.measureHeader(0).timeSignature == core::TimeSignature(4, 4));
        CHECK(warned(written, "rhythm line does not fill the measure"));
    }
}

TEST_CASE("Text tab: a fret in brackets bent to another is a pre-bend", "[io][texttab]") {
    const ImportResult result = corpusFile("pre-bends.txt");
    const core::Note& preBend = noteAt(result, 0, 0);
    CHECK(preBend.position->fret == 7);
    CHECK_FALSE(preBend.effects.ghost);
    CHECK(core::bendForm(preBend.effects.bend) == core::BendForm::PreBend);
    CHECK(preBend.effects.bend.maxCents() == 200);
    CHECK(core::bendForm(noteAt(result, 0, 1).effects.bend) == core::BendForm::PreBendRelease);
    // A bend, a ghost note and a pre-bend released beside them.
    CHECK(core::bendForm(noteAt(result, 1, 0).effects.bend) == core::BendForm::Bend);
    CHECK(noteAt(result, 1, 1).effects.ghost);
    CHECK(noteAt(result, 1, 1).effects.bend.isEmpty());
    const core::Note& released = noteAt(result, 1, 2);
    CHECK(core::bendForm(released.effects.bend) == core::BendForm::PreBendRelease);
    CHECK_FALSE(released.effects.ghost);
    CHECK_FALSE(warned(result, "bend without"));
}

TEST_CASE("Text tab: techniques across a bar line", "[io][texttab]") {
    const ImportResult result = corpusFile("across-bars.txt");
    REQUIRE(result.song.measureCount() == 6);
    CHECK(firstNote(result, 1).effects.legatoFromPrevious);                // 5h|7
    CHECK(firstNote(result, 2).effects.legatoFromPrevious);                // 7p|5
    CHECK(lastNote(result, 2).effects.slideOut == core::SlideOut::Legato); // 7/|9
    CHECK_FALSE(firstNote(result, 3).effects.legatoFromPrevious);
    const core::Note& bent = lastNote(result, 3); // 7b|9
    CHECK(core::bendForm(bent.effects.bend) == core::BendForm::Bend);
    CHECK(bent.effects.bend.maxCents() == 200);
    // The bend's target after the bar line is the bent note held into the measure.
    const core::Note& held = firstNote(result, 4);
    CHECK(held.position->fret == 7);
    CHECK(held.effects.tiedFromPrevious);
    CHECK(core::bendForm(held.effects.bend) == core::BendForm::PreBend);
    CHECK(measureOf(result, 4) == "4=1/7 4=1/7 4=1/5 4=1/5");
    CHECK(firstNote(result, 5).effects.legatoFromPrevious); // 5|h7
    CHECK_FALSE(warned(result, "marks not understood"));
    CHECK_FALSE(warned(result, "bend without"));
}

TEST_CASE("Text tab: a guitar and a bass written as one run of ten lines", "[io][texttab]") {
    const ImportResult result = corpusFile("guitar-and-bass.txt");
    REQUIRE(result.song.trackCount() == 2);
    REQUIRE(result.song.measureCount() == 2);
    CHECK(result.song.track(0).staff(0).tuning() == core::Tuning::standardGuitar());
    CHECK(result.song.track(1).staff(0).tuning() == core::Tuning::standardBass());
    CHECK(measureOf(result, 0) == "4=6/0 4=6/0 4=6/0 4=6/0");
    CHECK(measureOf(result, 1, 1) == "2=4/3 2=4/3");
    const auto& beats = result.song.track(0).staff(0).measure(0).voices.front().beats;
    REQUIRE(beats.front().chord);
    CHECK((*beats.front().chord).name == "Em");
    CHECK(warned(result, "10 lines with no blank line between read as staves of 6 and 4 lines "
                         "(measure 1)"));
    // The bass sounds with the guitar, not after it.
    CHECK_FALSE(warned(result, "read as another track"));

    SECTION("twelve lines without letters: two guitars side by side, also later on") {
        std::string text;
        for (int system = 0; system < 2; ++system) {
            for (int line = 0; line < 12; ++line) {
                text += line == 5 || line == 11 ? "|--3---|\n" : "|-------|\n";
            }
            text += '\n';
        }
        const ImportResult two = parse(text);
        REQUIRE(two.song.trackCount() == 2);
        CHECK(two.song.track(1).name() == "Electric Guitar 2");
        CHECK(two.song.measureCount() == 2);
        CHECK(measureOf(two, 1, 1) == "1=6/3");
        CHECK(warned(two, "12 lines with no blank line between read as staves of 6 and 6 lines "
                          "(2 times, first in measure 1)"));
    }
}

TEST_CASE("Text tab: reading options fix the tuning, the meter and a beat's columns",
          "[io][texttab]") {
    const auto read = [](std::string_view text, const TextTabOptions& options) {
        auto result = importTextTab(text, options);
        if (!result) {
            FAIL(result.error().message);
        }
        return std::move(*result);
    };

    SECTION("a tuning for the staves with as many strings") {
        const std::string_view text = "e|-----|\nB|-----|\nG|-----|\nD|-----|\nA|-----|\nE|--0--|\n"
                                      "\n"
                                      "|--3--|\n|-----|\n|-----|\n|-----|\n";
        const TextTabOptions options{.tunings = {*core::Tuning::preset("guitar-drop-d")}};
        const ImportResult result = read(text, options);
        REQUIRE(result.song.trackCount() == 2);
        CHECK(result.song.track(0).staff(0).tuning() == *core::Tuning::preset("guitar-drop-d"));
        CHECK(noteAt(result, 0, 0).pitch.midiNumber() == 38); // D2, not the E the letters say
        // The bass is read as before: no tuning for four strings was given.
        CHECK(result.song.track(1).staff(0).tuning() == *core::Tuning::preset("bass"));
        CHECK(warned(result, "Electric Bass: no tuning written: standard tuning assumed"));
        CHECK_FALSE(warned(result, "Electric Guitar: no tuning written"));
    }
    SECTION("a time signature for every measure") {
        const std::string_view text = "Time: 4/4\n"
                                      "|--0--2--3--|\n|-----------|\n|-----------|\n"
                                      "|-----------|\n"
                                      "\n"
                                      "   E E E E E E\n"
                                      "|--0-0-0-0-0-0--|\n|---------------|\n|---------------|\n"
                                      "|---------------|\n";
        const ImportResult result = read(text, TextTabOptions{.time = core::TimeSignature(3, 4)});
        REQUIRE(result.song.measureCount() == 2);
        CHECK(result.song.measureHeader(0).timeSignature == core::TimeSignature(3, 4));
        CHECK(result.song.measureHeader(1).timeSignature == core::TimeSignature(3, 4));
        CHECK(measureOf(result, 0) == "4=1/0 4=1/2 4=1/3");
        CHECK(measureOf(result, 1) == "8=1/0 8=1/0 8=1/0 8=1/0 8=1/0 8=1/0");
        CHECK_FALSE(warned(result, "no time signature written"));
        CHECK(core::validate(result.song).empty());
    }
    SECTION("the columns of a beat place the notes instead of the spacing guess") {
        const std::string_view text = "|-0-2-3-5-|\n|---------|\n|---------|\n|---------|\n";
        CHECK(measureOf(parse(text), 0) == "4=1/0 4=1/2 4=1/3 4=1/5");
        const ImportResult result = read(text, TextTabOptions{.beatColumns = 4});
        CHECK(measureOf(result, 0) == "8=1/0 8=1/2 8=1/3 2=1/5 8=r");
        CHECK_FALSE(warned(result, "rhythm guessed from the spacing"));
        CHECK(core::validate(result.song).empty());
    }
    SECTION("the dashes after a bar line are padding as far as they put notes on the beats") {
        const std::string_view text = "|--0---3---5---3--|----0---2---3---|\n"
                                      "|-----------------|----------------|\n"
                                      "|-----------------|----------------|\n"
                                      "|-----------------|----------------|\n";
        const ImportResult result = read(text, TextTabOptions{.beatColumns = 4});
        CHECK(measureOf(result, 0) == "4=1/0 4=1/3 4=1/5 4=1/3");
        // Four dashes are a beat's rest when the beats then end at the bar line.
        CHECK(measureOf(result, 1) == "4=r 4=1/0 4=1/2 4=1/3");
    }
    SECTION("three columns a beat make triplets of what lies inside a beat") {
        const std::string_view text = "|0--2-3---7--|\n|------5-----|\n|------------|\n"
                                      "|------------|\n";
        const ImportResult result = read(text, TextTabOptions{.beatColumns = 3});
        CHECK(measureOf(result, 0) == "4=1/0 4*3:2=1/2 8*3:2=1/3 4=2/5 4=1/7");
        CHECK_FALSE(warned(result, "rhythm guessed from the spacing"));
        CHECK(core::validate(result.song).empty());
    }
    SECTION("a measure wider than its beats is guessed, said") {
        const std::string_view text = "|-0-2-3-5-|\n|---------|\n|---------|\n|---------|\n";
        const ImportResult result = read(text, TextTabOptions{.beatColumns = 1});
        CHECK(measureOf(result, 0) == "4=1/0 4=1/2 4=1/3 4=1/5");
        CHECK(warned(result, "rhythm guessed from the spacing (measure 1)"));
    }
    SECTION("no options read as before") {
        const std::string text = readText(corpusDir() / "riff.txt");
        const auto plain = importTextTab(text);
        const auto chosen = importTextTab(text, TextTabOptions{});
        REQUIRE(plain.has_value());
        REQUIRE(chosen.has_value());
        CHECK(plain->warnings == chosen->warnings);
        CHECK(measureOf(*plain, 1) == measureOf(*chosen, 1));
    }
}

TEST_CASE("Text tab: text without a staff is an error with a reason", "[io][texttab]") {
    const auto result = importTextTab("Just words.\n--------------\nAnd a line.\n");
    REQUIRE_FALSE(result.has_value());
    CHECK(result.error().message.starts_with("no tablature found"));
    CHECK_FALSE(importTextTabFile(corpusDir() / "no-such-file.txt").has_value());
}

TEST_CASE("Text tab: the corpus files import to valid songs", "[io][texttab]") {
    std::size_t files = 0;
    for (const auto& entry : std::filesystem::directory_iterator(corpusDir())) {
        CAPTURE(entry.path().filename().string());
        const auto result = importTextTabFile(entry.path());
        REQUIRE(result.has_value());
        CHECK(core::validate(result->song).empty());
        ++files;
    }
    CHECK(files >= 9);
}

TEST_CASE("Text tab: damaged text never crashes and imports to loadable songs", "[io][texttab]") {
    std::mt19937 random(20261201);
    constexpr std::string_view kNoise = "-|0123456789hpbrst/\\~xX<>[]()*: \nPMeBGDAE";
    std::uniform_int_distribution<std::size_t> pickNoise(0, kNoise.size() - 1);
    const auto check = [](std::string_view text) {
        const auto result = importTextTab(text);
        if (result) {
            // Whatever was read must be a model the native format accepts.
            REQUIRE(
                ghostnote::io::songFromJson(ghostnote::io::songToJson(result->song)).has_value());
        }
    };
    for (const auto& entry : std::filesystem::directory_iterator(corpusDir())) {
        const std::string text = readText(entry.path());
        CAPTURE(entry.path().filename().string());
        for (std::size_t cut = 0; cut < text.size(); cut += 37) {
            check(std::string_view(text).substr(0, cut));
        }
        std::uniform_int_distribution<std::size_t> where(0, text.size() - 1);
        for (int round = 0; round < 400; ++round) {
            std::string damaged = text;
            for (int n = 0; n < 8; ++n) {
                damaged[where(random)] = kNoise[pickNoise(random)];
            }
            CAPTURE(round);
            check(damaged);
        }
    }
}

TEST_CASE("Text tab: the fret a bend reaches may be written in brackets", "[io][texttab]") {
    const std::string rest = "B|--------------|\nG|--------------|\nD|--------------|\n"
                             "A|--------------|\nE|--------------|\n";
    const auto onlyNote = [](const ImportResult& result) {
        std::vector<core::Note> notes;
        for (const core::Beat& beat :
             result.song.track(0).staff(0).measure(0).voices.front().beats) {
            notes.insert(notes.end(), beat.notes.begin(), beat.notes.end());
        }
        REQUIRE(notes.size() == 1);
        return notes.front();
    };
    const ImportResult half = parse("e|--3b(4)-------|\n" + rest);
    CHECK(core::bendForm(onlyNote(half).effects.bend) == core::BendForm::Bend);
    CHECK(onlyNote(half).effects.bend.maxCents() == 100);
    const ImportResult released = parse("e|--7b(9)r(7)---|\n" + rest);
    CHECK(core::bendForm(onlyNote(released).effects.bend) == core::BendForm::BendRelease);
    CHECK(onlyNote(released).effects.bend.maxCents() == 200);
    CHECK_FALSE(warned(released, "marks not understood"));
    CHECK_FALSE(warned(released, "bend without"));
}

TEST_CASE("Text tab: capital marks and words after the last bar keep a string", "[io][texttab]") {
    const std::string top = "e|--0---0---0---0--|\nB|--1---1---1---1--|\n"
                            "G|--0---0---0---0--|\nD|--2---2---2---2--|\n";
    const std::string low = "E|-----------------|\n";
    for (const char* fifth : {"A|--3H5P3------3---|\n", "A|--3---3---3---3--| <- let it ring\n",
                              "A|--3---3---3---3--| Play 3 times\n"}) {
        CAPTURE(fifth);
        const ImportResult result = parse(top + fifth + low);
        REQUIRE(result.song.trackCount() == 1);
        CHECK(result.song.track(0).staff(0).tuning() == core::Tuning::standardGuitar());
        CHECK_FALSE(warned(result, "read as text"));
    }
    const ImportResult capitals = parse(top + "A|--3H5P3------3---|\n" + low);
    CHECK_FALSE(warned(capitals, "marks not understood"));
    // A string left out for what else it holds is said.
    const ImportResult lost = parse(top + "A|--3--tremolo-picked-very-fast--|\n" + low + "\n" +
                                    top + "A|-----------------|\n" + low);
    CHECK(warned(lost, "like a string of a staff"));
}

TEST_CASE("Text tab: tabs and no-break spaces read as spaces", "[io][texttab]") {
    const std::array<std::string, 6> lines{"e|--5---7---|", "B|----------|", "G|----------|",
                                           "D|----------|", "A|----------|", "E|--0-------|"};
    std::string plain;
    std::string indented;
    std::string copied;
    for (const std::string& line : lines) {
        plain += line + "\n";
        indented += "\t" + line + "\n";
        copied += line + "\xC2\xA0\n";
    }
    const std::string expected = ghostnote::io::songToJson(parse(plain).song);
    CHECK(ghostnote::io::songToJson(parse(indented).song) == expected);
    CHECK(ghostnote::io::songToJson(parse(copied).song) == expected);
}
