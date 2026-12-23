// SPDX-License-Identifier: AGPL-3.0-or-later
// Signs and jumps above the first staff (ADR-0049).
#include <ghostnote/core/song.hpp>
#include <ghostnote/notation/display_list.hpp>
#include <ghostnote/notation/page_layout.hpp>
#include <ghostnote/notation/smufl.hpp>
#include <ghostnote/notation/staff_layout.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <iterator>
#include <span>
#include <string>
#include <utility>
#include <vector>

using ghostnote::core::Beat;
using ghostnote::core::Clef;
using ghostnote::core::Duration;
using ghostnote::core::Instrument;
using ghostnote::core::JumpThen;
using ghostnote::core::JumpTo;
using ghostnote::core::Note;
using ghostnote::core::NoteValue;
using ghostnote::core::Pitch;
using ghostnote::core::Song;
using ghostnote::core::Staff;
using ghostnote::core::Track;
using ghostnote::notation::DisplayList;
using ghostnote::notation::EngravingFont;
using ghostnote::notation::Glyph;
using ghostnote::notation::GlyphItem;
using ghostnote::notation::layoutStaff;
using ghostnote::notation::MeasureBox;
using ghostnote::notation::Role;
using ghostnote::notation::TextAlign;
using ghostnote::notation::TextFace;
using ghostnote::notation::TextItem;
using ghostnote::notation::textWidth;

namespace {

constexpr double kEpsilon = 1e-6;

const EngravingFont& bravura() {
    static const EngravingFont font = [] {
        auto loaded = EngravingFont::fromMetadataFile(std::filesystem::path(GHOSTNOTE_FONT_DIR) /
                                                      "Bravura.json");
        REQUIRE(loaded.has_value());
        return *std::move(loaded);
    }();
    return font;
}

// `count` measures on one treble staff, each with four quarter notes B4.
Song quarters(std::size_t count) {
    Song song;
    song.appendMeasures(count);
    song.addTrack(Track("Part", Instrument{.name = "Part"}, {Staff(Clef::Treble)}));
    const Beat beat{.duration = Duration(NoteValue::Quarter),
                    .notes = {Note{.pitch = *Pitch::parse("B4")}}};
    for (std::size_t m = 0; m < count; ++m) {
        song.track(0).staff(0).measure(m).voices[0].beats = {beat, beat, beat, beat};
    }
    return song;
}

DisplayList layout(const Song& song) {
    return layoutStaff(song, 0, 0, bravura());
}

std::vector<GlyphItem> glyphs(const DisplayList& list, Role role) {
    std::vector<GlyphItem> found;
    std::ranges::copy_if(list.glyphs, std::back_inserter(found),
                         [role](const GlyphItem& item) { return item.role == role; });
    std::ranges::stable_sort(found, {}, [](const GlyphItem& item) { return item.origin.x; });
    return found;
}

std::vector<TextItem> texts(const DisplayList& list, Role role) {
    std::vector<TextItem> found;
    std::ranges::copy_if(list.texts, std::back_inserter(found),
                         [role](const TextItem& item) { return item.role == role; });
    std::ranges::stable_sort(found, {}, [](const TextItem& item) { return item.origin.x; });
    return found;
}

std::vector<std::string> contents(const std::vector<TextItem>& items) {
    std::vector<std::string> out;
    for (const TextItem& item : items) {
        out.push_back(item.text);
    }
    return out;
}

double left(const GlyphItem& item) {
    return item.origin.x + bravura().metrics(item.glyph).box.southWest.x * item.scale;
}

double right(const GlyphItem& item) {
    return item.origin.x + bravura().metrics(item.glyph).box.northEast.x * item.scale;
}

double top(const GlyphItem& item) {
    return item.origin.y - bravura().metrics(item.glyph).box.northEast.y * item.scale;
}

double bottom(const GlyphItem& item) {
    return item.origin.y - bravura().metrics(item.glyph).box.southWest.y * item.scale;
}

const MeasureBox& measureBox(const DisplayList& list, std::size_t m) {
    const auto found = std::ranges::find(list.measures, m, &MeasureBox::index);
    REQUIRE(found != list.measures.end());
    return *found;
}

// The ink of everything but the navigation marks: their highest point.
double inkTop(const DisplayList& list) {
    double highest = 0.0;
    for (const GlyphItem& item : list.glyphs) {
        if (item.role != Role::Navigation && item.role != Role::Tempo) {
            highest = std::min(highest, top(item));
        }
    }
    return highest;
}

} // namespace

TEST_CASE("Navigation marks: signs open their measure above the staff",
          "[notation][layout][navigation]") {
    Song song = quarters(3);
    song.measureHeader(1).segno = true;
    song.measureHeader(2).coda = true;
    const DisplayList list = layout(song);
    const auto signs = glyphs(list, Role::Navigation);
    REQUIRE(signs.size() == 2);
    CHECK(signs[0].glyph == Glyph::Segno);
    CHECK(signs[0].measure == 1);
    CHECK(signs[1].glyph == Glyph::Coda);
    CHECK(signs[1].measure == 2);
    const auto heads = glyphs(list, Role::Notehead);
    REQUIRE(heads.size() == 12);
    for (std::size_t i = 0; i < signs.size(); ++i) {
        const MeasureBox& box = measureBox(list, signs[i].measure);
        // At the start of the measure, before its first note.
        CHECK(left(signs[i]) >= box.x - kEpsilon);
        CHECK(left(signs[i]) < left(heads[4 * (i + 1)]));
        CHECK(signs[i].scale < 1.0);
        // Above the ink, inside the list's extents.
        CHECK(bottom(signs[i]) < inkTop(list));
        CHECK(list.top <= top(signs[i]) + kEpsilon);
    }
    // One line for the system: the signs stand on it.
    CHECK(bottom(signs[0]) == Catch::Approx(bottom(signs[1])));
    CHECK(texts(list, Role::Navigation).empty());
}

TEST_CASE("Navigation marks: the second signs are doubled", "[notation][layout][navigation]") {
    Song song = quarters(2);
    song.measureHeader(0).segnoSegno = true;
    song.measureHeader(1).doubleCoda = true;
    const auto signs = glyphs(layout(song), Role::Navigation);
    REQUIRE(signs.size() == 4);
    CHECK(signs[0].glyph == Glyph::Segno);
    CHECK(signs[1].glyph == Glyph::Segno);
    CHECK(signs[2].glyph == Glyph::Coda);
    CHECK(signs[3].glyph == Glyph::Coda);
    CHECK(left(signs[1]) > right(signs[0]));
    CHECK(left(signs[3]) > right(signs[2]));
}

TEST_CASE("Navigation marks: jump texts end at their measure's barline",
          "[notation][layout][navigation]") {
    Song song = quarters(3);
    song.measureHeader(0).segno = true;
    song.measureHeader(1).toCoda = true;
    song.measureHeader(2).jump = JumpTo::Segno;
    song.measureHeader(2).jumpThen = JumpThen::Coda;
    const DisplayList list = layout(song);
    const auto marks = texts(list, Role::Navigation);
    REQUIRE(contents(marks) == std::vector<std::string>{"To Coda", "D.S. al Coda"});
    const auto signs = glyphs(list, Role::Navigation);
    REQUIRE(signs.size() == 1);
    for (std::size_t i = 0; i < marks.size(); ++i) {
        const TextItem& mark = marks[i];
        CHECK(mark.measure == i + 1);
        CHECK(mark.face == TextFace::Italic);
        CHECK(mark.align == TextAlign::Right);
        const MeasureBox& box = measureBox(list, mark.measure);
        CHECK(mark.origin.x > box.x + box.width - 1.0);
        CHECK(mark.origin.x < box.x + box.width + 1.5); // the final barline is wider
        // On the line the signs stand on.
        CHECK(mark.origin.y == Catch::Approx(bottom(signs[0])));
    }
}

TEST_CASE("Navigation marks: every jump says where it goes and how it ends",
          "[notation][layout][navigation]") {
    const auto textOf = [](JumpTo to, JumpThen then) {
        Song song = quarters(1);
        song.measureHeader(0).jump = to;
        song.measureHeader(0).jumpThen = then;
        const auto marks = texts(layout(song), Role::Navigation);
        REQUIRE(marks.size() == 1);
        return marks[0].text;
    };
    CHECK(textOf(JumpTo::Start, JumpThen::End) == "D.C.");
    CHECK(textOf(JumpTo::Start, JumpThen::Fine) == "D.C. al Fine");
    CHECK(textOf(JumpTo::Segno, JumpThen::End) == "D.S.");
    CHECK(textOf(JumpTo::Segno, JumpThen::DoubleCoda) == "D.S. al Double Coda");
    CHECK(textOf(JumpTo::SegnoSegno, JumpThen::Coda) == "D.S.S. al Coda");
    CHECK(textOf(JumpTo::SegnoSegno, JumpThen::Fine) == "D.S.S. al Fine");
}

TEST_CASE("Navigation marks: the marks closing one measure do not overlap",
          "[notation][layout][navigation]") {
    Song song = quarters(1);
    song.measureHeader(0).fine = true;
    song.measureHeader(0).toCoda = true;
    song.measureHeader(0).toDoubleCoda = true;
    song.measureHeader(0).jump = JumpTo::Start;
    song.measureHeader(0).jumpThen = JumpThen::Fine;
    const auto marks = texts(layout(song), Role::Navigation);
    REQUIRE(contents(marks) ==
            std::vector<std::string>{"Fine", "To Coda", "To Double Coda", "D.C. al Fine"});
    for (std::size_t i = 1; i < marks.size(); ++i) {
        const double leftOfNext = marks[i].origin.x - textWidth(marks[i].text, marks[i].size);
        CHECK(marks[i - 1].origin.x < leftOfNext);
    }
}

TEST_CASE("Navigation marks: texts that would overlap go on another line",
          "[notation][layout][navigation]") {
    // Measures of one whole note are narrower than "D.S.S. al Double Coda".
    Song song;
    song.appendMeasures(5);
    song.addTrack(Track("Part", Instrument{.name = "Part"}, {Staff(Clef::Treble)}));
    for (std::size_t m = 0; m < 5; ++m) {
        song.track(0).staff(0).measure(m).voices[0].beats = {Beat{
            .duration = Duration(NoteValue::Whole), .notes = {Note{.pitch = *Pitch::parse("B4")}}}};
    }
    song.measureHeader(1).segnoSegno = true;
    song.measureHeader(2).toCoda = true;
    song.measureHeader(2).toDoubleCoda = true;
    song.measureHeader(3).jump = JumpTo::SegnoSegno;
    song.measureHeader(3).jumpThen = JumpThen::DoubleCoda;
    song.measureHeader(4).doubleCoda = true;
    const DisplayList list = layout(song);
    struct Box {
        double left, right, top, bottom;
    };
    std::vector<Box> boxes;
    const auto signs = glyphs(list, Role::Navigation);
    REQUIRE(signs.size() == 4);
    for (const GlyphItem& sign : signs) {
        boxes.push_back({left(sign), right(sign), top(sign), bottom(sign)});
        // The signs keep the lowest line: texts move up for them.
        CHECK(bottom(sign) == Catch::Approx(bottom(signs[0])));
    }
    const auto marks = texts(list, Role::Navigation);
    REQUIRE(marks.size() == 3);
    for (const TextItem& mark : marks) {
        constexpr double kAscent = 0.75;
        constexpr double kDescent = 0.21;
        boxes.push_back({mark.origin.x - textWidth(mark.text, mark.size), mark.origin.x,
                         mark.origin.y - kAscent * mark.size,
                         mark.origin.y + kDescent * mark.size});
        CHECK(list.top <= mark.origin.y - kAscent * mark.size + kEpsilon);
        CHECK(mark.origin.y <= bottom(signs[0]) + kEpsilon);
    }
    for (std::size_t i = 0; i < boxes.size(); ++i) {
        for (std::size_t j = i + 1; j < boxes.size(); ++j) {
            const bool apart = boxes[i].right <= boxes[j].left || boxes[j].right <= boxes[i].left ||
                               boxes[i].bottom <= boxes[j].top || boxes[j].bottom <= boxes[i].top;
            INFO("marks " << i << " and " << j);
            CHECK(apart);
        }
    }
    // Still above the ink.
    for (const Box& box : boxes) {
        CHECK(box.bottom < inkTop(list));
    }
}

TEST_CASE("Navigation marks: above alternate endings, under tempo marks",
          "[notation][layout][navigation]") {
    Song song = quarters(2);
    song.measureHeader(0).repeatStart = true;
    song.measureHeader(0).alternateEndings = 0b01;
    song.measureHeader(0).repeatTimes = 2;
    song.measureHeader(1).alternateEndings = 0b10;
    song.measureHeader(0).segno = true;
    const DisplayList list = layout(song);
    const auto signs = glyphs(list, Role::Navigation);
    REQUIRE(signs.size() == 1);
    double bracket = 0.0;
    for (const auto& line : list.lines) {
        if (line.role == Role::Volta) {
            bracket = std::min({bracket, line.from.y, line.to.y});
        }
    }
    CHECK(bracket < 0.0);
    CHECK(bottom(signs[0]) < bracket);
    const auto tempo = glyphs(list, Role::Tempo);
    REQUIRE_FALSE(tempo.empty());
    CHECK(bottom(tempo[0]) < top(signs[0]));
    CHECK(list.top <= top(tempo[0]) + kEpsilon);
}

namespace {

// The box of the section of measure `m`: its left, top, right and bottom.
struct Box {
    double left = 1e9;
    double top = 1e9;
    double right = -1e9;
    double bottom = -1e9;
};

Box sectionBox(const DisplayList& list, std::size_t m) {
    Box box;
    std::size_t sides = 0;
    for (const auto& line : list.lines) {
        if (line.role == Role::Section && line.measure == m) {
            box.left = std::min({box.left, line.from.x, line.to.x});
            box.right = std::max({box.right, line.from.x, line.to.x});
            box.top = std::min({box.top, line.from.y, line.to.y});
            box.bottom = std::max({box.bottom, line.from.y, line.to.y});
            ++sides;
        }
    }
    CHECK(sides == 4);
    return box;
}

} // namespace

TEST_CASE("Section marks: a section's name in a box opens its measure, above everything",
          "[notation][layout][navigation]") {
    Song song = quarters(3);
    song.measureHeader(0).section = "Intro";
    song.measureHeader(2).section = "Chorus";
    song.measureHeader(2).segno = true;
    song.measureHeader(2).toCoda = true;
    const DisplayList list = layout(song);
    const auto names = texts(list, Role::Section);
    REQUIRE(contents(names) == std::vector<std::string>{"Intro", "Chorus"});
    const auto heads = glyphs(list, Role::Notehead);
    REQUIRE(heads.size() == 12);

    // Everything else above the staff: the signs, "To Coda" and the tempo mark.
    double others = 0.0;
    for (const GlyphItem& item : list.glyphs) {
        if (item.role != Role::Section) {
            others = std::min(others, top(item));
        }
    }
    for (const TextItem& item : list.texts) {
        if (item.role != Role::Section) {
            others = std::min(others, item.origin.y - 0.75 * item.size);
        }
    }
    REQUIRE(others < 0.0);
    for (const TextItem& name : names) {
        CHECK(name.align == TextAlign::Left);
        CHECK(name.face == TextFace::Bold);
        const std::size_t first = name.measure == 0 ? 0 : 8; // the measure's first note
        const MeasureBox& measure = measureBox(list, name.measure);
        const Box box = sectionBox(list, name.measure);
        // From the start of the measure, before its first note.
        CHECK(box.left >= measure.x - kEpsilon);
        CHECK(box.left < left(heads[first]));
        // Around the name.
        CHECK(box.left < name.origin.x);
        CHECK(box.right > name.origin.x + textWidth(name));
        CHECK(box.right - (name.origin.x + textWidth(name)) ==
              Catch::Approx(name.origin.x - box.left));
        CHECK(box.top < name.origin.y - 0.75 * name.size);
        CHECK(box.bottom > name.origin.y);
        // Above every other mark, inside the list's extents.
        CHECK(box.bottom < others);
        CHECK(list.top <= box.top + kEpsilon);
    }
    // One line for the system: the boxes stand on it.
    CHECK(sectionBox(list, 0).bottom == Catch::Approx(sectionBox(list, 2).bottom));
}

TEST_CASE("Section marks: names that would overlap go on a line above",
          "[notation][layout][navigation]") {
    Song song = quarters(2);
    song.measureHeader(0).section = "A section with a very long name indeed";
    song.measureHeader(1).section = "Bridge";
    const DisplayList list = layout(song);
    const Box first = sectionBox(list, 0);
    const Box second = sectionBox(list, 1);
    CHECK(second.left < first.right); // they would overlap on one line
    CHECK(second.bottom < first.top);
}

TEST_CASE("Section marks: a song without sections draws none", "[notation][layout][navigation]") {
    const DisplayList list = layout(quarters(2));
    CHECK(texts(list, Role::Section).empty());
    CHECK(std::ranges::none_of(list.lines,
                               [](const auto& line) { return line.role == Role::Section; }));
}

TEST_CASE("Section marks: a name wider than a short system is whole while the page holds it",
          "[notation][layout][navigation]") {
    Song song = quarters(1);
    const std::string name = "Last chorus with the guitar solo and the whole choir";
    song.measureHeader(0).section = name;
    const auto options = ghostnote::notation::pageOptions(ghostnote::notation::kA4, 1.75, 15.0);
    const ghostnote::notation::StaffSelection staff{};
    const auto pages =
        ghostnote::notation::layoutPages(song, std::span(&staff, 1), bravura(), options);
    REQUIRE(pages.size() == 1);
    const DisplayList& page = pages.front();
    REQUIRE(page.systems.size() == 1);
    const auto names = texts(page, Role::Section);
    REQUIRE(names.size() == 1);
    CHECK(names[0].text == name);
    const Box box = sectionBox(page, 0);
    CHECK(box.right > page.systems[0].x + page.systems[0].width);
    CHECK(box.right <= options.width - options.margin + 0.2);
    CHECK(box.left >= options.margin - kEpsilon);
}

TEST_CASE("Section marks: a name that would run past the end of the system ends with it",
          "[notation][layout][navigation]") {
    // In the last measure the name is wider than what is left of the system:
    // its box starts early enough to end at the last barline (ADR-0176).
    Song song = quarters(3);
    song.measureHeader(2).section = "A section with quite a long name";
    const DisplayList list = layout(song);
    const auto names = texts(list, Role::Section);
    REQUIRE(names.size() == 1);
    const Box box = sectionBox(list, 2);
    const MeasureBox& measure = measureBox(list, 2);
    REQUIRE(box.right - box.left > measure.width); // from its measure it would run past the end
    CHECK(box.right <= list.width + 0.2);
    CHECK(box.right > list.width - 0.2);
    CHECK(box.left < measure.x);
    CHECK(box.left >= 0.0);
    // The name moved with its box.
    CHECK(box.left < names[0].origin.x);
    CHECK(box.right > names[0].origin.x + textWidth(names[0]));

    // One wider than the system is cut, between two characters.
    std::string endless;
    for (int i = 0; i < 40; ++i) {
        endless += "canci\xC3\xB3n ";
    }
    song.measureHeader(1).section = endless;
    const DisplayList cut = layout(song);
    const Box whole = sectionBox(cut, 1);
    CHECK(whole.left >= 0.0);
    CHECK(whole.right <= cut.width + 0.2);
    const auto sections = texts(cut, Role::Section);
    const auto named = std::ranges::find(sections, 1U, &TextItem::measure);
    REQUIRE(named != sections.end());
    const std::string shown = named->text;
    CHECK(shown.ends_with("\xE2\x80\xA6"));
    CHECK(endless.starts_with(shown.substr(0, shown.size() - 3)));
    song.measureHeader(1).section.clear();

    // One that fits stays where its measure starts.
    song.measureHeader(2).section = "Coda";
    const DisplayList fitting = layout(song);
    const Box coda = sectionBox(fitting, 2);
    CHECK(coda.left >= measureBox(fitting, 2).x - kEpsilon);
    CHECK(coda.right < fitting.width);
}

TEST_CASE("notation.navigation: the two signs of a double segno are at one height wherever it is",
          "[notation][layout][navigation]") {
    constexpr std::size_t kMeasures = 200;
    Song song = quarters(kMeasures);
    for (std::size_t m = 0; m < kMeasures; ++m) {
        auto& beats = song.track(0).staff(0).measure(m).voices[0].beats;
        const Beat beat = beats.front();
        beats.resize(4 + m % 5, beat); // a different width for each
        song.measureHeader(m).segnoSegno = true;
    }
    const auto signs = glyphs(layout(song), Role::Navigation);
    REQUIRE(signs.size() == 2 * kMeasures);
    for (std::size_t i = 0; i < signs.size(); i += 2) {
        CAPTURE(signs[i].measure);
        CHECK(signs[i].measure == signs[i + 1].measure);
        CHECK(signs[i].origin.y == signs[i + 1].origin.y);
    }
}
