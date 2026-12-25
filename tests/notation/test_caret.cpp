// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/entry.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/validation.hpp>
#include <ghostnote/notation/caret.hpp>
#include <ghostnote/notation/display_geometry.hpp>
#include <ghostnote/notation/display_list.hpp>
#include <ghostnote/notation/page_layout.hpp>
#include <ghostnote/notation/smufl.hpp>
#include <ghostnote/notation/staff_layout.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <initializer_list>
#include <optional>
#include <span>
#include <utility>
#include <vector>

using Catch::Matchers::WithinAbs;
using ghostnote::core::Beat;
using ghostnote::core::Caret;
using ghostnote::core::Clef;
using ghostnote::core::DrumPiece;
using ghostnote::core::drumPieces;
using ghostnote::core::Duration;
using ghostnote::core::findInstrumentPreset;
using ghostnote::core::Fraction;
using ghostnote::core::FretPosition;
using ghostnote::core::Instrument;
using ghostnote::core::Issue;
using ghostnote::core::Note;
using ghostnote::core::NoteValue;
using ghostnote::core::Pitch;
using ghostnote::core::Song;
using ghostnote::core::Staff;
using ghostnote::core::Track;
using ghostnote::core::Tuning;
using ghostnote::core::voiceLengthIssues;
using ghostnote::notation::caretAt;
using ghostnote::notation::caretBox;
using ghostnote::notation::caretColumn;
using ghostnote::notation::ColumnBox;
using ghostnote::notation::DisplayList;
using ghostnote::notation::EngravingFont;
using ghostnote::notation::GapMark;
using ghostnote::notation::gapMarks;
using ghostnote::notation::layoutPages;
using ghostnote::notation::layoutSystem;
using ghostnote::notation::notePlaceAt;
using ghostnote::notation::PageLayoutOptions;
using ghostnote::notation::Point;
using ghostnote::notation::Rect;
using ghostnote::notation::Role;
using ghostnote::notation::StaffSelection;
using ghostnote::notation::StaffView;
using ghostnote::notation::TextItem;
using ghostnote::notation::writtenPlace;

namespace {

constexpr double kEpsilon = 1e-9;
constexpr double kLineSpace = 1.5;

const EngravingFont& bravura() {
    static const EngravingFont font = [] {
        auto loaded = EngravingFont::fromMetadataFile(std::filesystem::path(GHOSTNOTE_FONT_DIR) /
                                                      "Bravura.json");
        REQUIRE(loaded.has_value());
        return *std::move(loaded);
    }();
    return font;
}

Beat play(int string, int fret, NoteValue value = NoteValue::Quarter) {
    const Note note{.pitch = Pitch::fromMidi(Tuning::standardGuitar().midiAt(string, fret)),
                    .position = FretPosition{.string = static_cast<std::int8_t>(string),
                                             .fret = static_cast<std::int8_t>(fret)}};
    return Beat{.duration = Duration(value), .notes = {note}};
}

Beat rest(NoteValue value = NoteValue::Quarter) {
    return Beat{.duration = Duration(value)};
}

Song guitar(const std::vector<std::vector<Beat>>& measures) {
    Song song;
    song.appendMeasures(measures.size());
    song.addTrack(Track("Guitar",
                        Instrument{.name = "Guitar", .midiProgram = 25, .writtenOffset = 12},
                        {Staff(Clef::Treble8vb, Tuning::standardGuitar())}));
    for (std::size_t m = 0; m < measures.size(); ++m) {
        song.track(0).staff(0).measure(m).voices[0].beats = measures[m];
    }
    return song;
}

/// A drum kit (a percussion staff) over `measures`.
Song drumKit(const std::vector<std::vector<Beat>>& measures) {
    Song song;
    song.appendMeasures(measures.size());
    song.addTrack(Track::fromPreset(*findInstrumentPreset("drum-kit")));
    for (std::size_t m = 0; m < measures.size(); ++m) {
        song.track(0).staff(0).measure(m).voices[0].beats = measures[m];
    }
    return song;
}

Beat hits(std::initializer_list<int> keys, NoteValue value = NoteValue::Quarter) {
    Beat beat{.duration = Duration(value)};
    for (const int key : keys) {
        beat.notes.push_back(Note{.pitch = Pitch::fromMidi(key)});
    }
    return beat;
}

/// The drum lane (1 from the top) of the kit piece with General MIDI `key`.
int lane(int key) {
    const auto pieces = drumPieces();
    const auto found = std::ranges::find(pieces, key, &DrumPiece::key);
    REQUIRE(found != pieces.end());
    return static_cast<int>(found - pieces.begin()) + 1;
}

DisplayList tab(const Song& song) {
    const StaffSelection selection{.view = StaffView::Tablature};
    return layoutSystem(song, std::span(&selection, 1), bravura());
}

DisplayList notationAndTab(const Song& song) {
    const std::array<StaffSelection, 2> staves{StaffSelection{.view = StaffView::Standard},
                                               StaffSelection{.view = StaffView::Tablature}};
    return layoutSystem(song, staves, bravura());
}

std::vector<ColumnBox> columnsOf(const DisplayList& list, std::size_t measure) {
    std::vector<ColumnBox> found;
    for (const ColumnBox& column : list.columns) {
        if (column.measure == measure) {
            found.push_back(column);
        }
    }
    return found;
}

std::vector<TextItem> fretNumbers(const DisplayList& list) {
    std::vector<TextItem> found;
    for (const TextItem& item : list.texts) {
        if (item.role == Role::FretNumber) {
            found.push_back(item);
        }
    }
    std::ranges::stable_sort(found, {}, [](const TextItem& item) { return item.origin.x; });
    return found;
}

Point centreOf(const Rect& box) {
    return {box.x + box.width / 2, box.y + box.height / 2};
}

// Every caret the song has on its first staff: each beat and free slot of
// voice 0, on each string.
std::vector<Caret> everyCaret(const Song& song) {
    std::vector<Caret> carets;
    for (std::size_t m = 0; m < song.measureCount(); ++m) {
        const auto& voice = song.track(0).staff(0).measure(m).voices[0];
        const bool free = voice.length() < song.measureHeader(m).timeSignature.measureLength();
        const std::size_t slots = voice.beats.size() + (free ? 1 : 0);
        for (std::size_t beat = 0; beat < slots; ++beat) {
            for (int string = 1; string <= 6; ++string) {
                carets.push_back(Caret{.measure = m, .beat = beat, .string = string});
            }
        }
    }
    return carets;
}

} // namespace

TEST_CASE("Layout records where each column of a measure starts", "[notation][caret]") {
    const Song song = guitar({{play(1, 0), play(2, 1, NoteValue::Eighth),
                               play(3, 2, NoteValue::Eighth), rest(NoteValue::Half)},
                              {play(4, 3, NoteValue::Whole)}});
    const DisplayList list = tab(song);
    const auto first = columnsOf(list, 0);
    REQUIRE(first.size() == 4);
    CHECK(first[0].start == Fraction(0, 1));
    CHECK(first[1].start == Fraction(1, 4));
    CHECK(first[2].start == Fraction(3, 8));
    CHECK(first[3].start == Fraction(1, 2));
    CHECK(first[0].x < first[1].x);
    CHECK(first[1].x < first[2].x);
    CHECK(first[2].x < first[3].x);
    REQUIRE(columnsOf(list, 1).size() == 1);
    // Columns lie inside their measure.
    for (const ColumnBox& column : list.columns) {
        const auto& box = list.measures[column.measure];
        CHECK(column.x >= box.x);
        CHECK(column.x < box.x + box.width);
    }
}

TEST_CASE("Columns move with their system onto a page", "[notation][caret]") {
    std::vector<std::vector<Beat>> measures(
        24, {play(1, 0, NoteValue::Half), play(2, 1, NoteValue::Half)});
    const Song song = guitar(measures);
    const StaffSelection selection{.view = StaffView::Tablature};
    PageLayoutOptions options;
    options.measuresPerSystem = 4;
    const auto pages = layoutPages(song, std::span(&selection, 1), bravura(), options);
    REQUIRE_FALSE(pages.empty());
    const DisplayList& page = pages.front();
    REQUIRE(page.systems.size() > 1);
    for (const ColumnBox& column : page.columns) {
        const auto box = std::ranges::find(page.measures, column.measure,
                                           &ghostnote::notation::MeasureBox::index);
        REQUIRE(box != page.measures.end());
        CHECK(column.x >= box->x);
        CHECK(column.x < box->x + box->width);
    }
    CHECK(page.columns.size() == 2 * page.measures.size());
}

TEST_CASE("The caret sits on its string over the fret number", "[notation][caret]") {
    const Song song = guitar({{play(1, 0), play(2, 10, NoteValue::Eighth),
                               play(3, 2, NoteValue::Eighth), rest(NoteValue::Half)}});
    const DisplayList list = tab(song);
    const auto frets = fretNumbers(list);
    REQUIRE(frets.size() == 3);
    for (std::size_t beat = 0; beat < 3; ++beat) {
        const int string = static_cast<int>(beat) + 1;
        const auto box = caretBox(list, song, Caret{.beat = beat, .string = string}, bravura());
        REQUIRE(box.has_value());
        const Point centre = centreOf(*box);
        CHECK_THAT(centre.x, WithinAbs(frets[beat].origin.x, kEpsilon));
        CHECK_THAT(centre.y, WithinAbs(kLineSpace * (string - 1), kEpsilon));
        CHECK(box->height <= kLineSpace);
        CHECK(box->width >= 1.0); // room for a two-digit fret
    }
    // Another string of the same beat: same x, that string's line.
    const auto low = caretBox(list, song, Caret{.beat = 0, .string = 6}, bravura());
    REQUIRE(low.has_value());
    CHECK_THAT(centreOf(*low).x, WithinAbs(frets[0].origin.x, kEpsilon));
    CHECK_THAT(centreOf(*low).y, WithinAbs(kLineSpace * 5, kEpsilon));
}

TEST_CASE("The free slot sits after the last beat, inside the measure", "[notation][caret]") {
    const Song song = guitar({{play(1, 0, NoteValue::Half)}, {}});
    const DisplayList list = tab(song);
    const auto& first = list.measures[0];
    const auto beat = caretBox(list, song, Caret{.beat = 0}, bravura());
    const auto slot = caretBox(list, song, Caret{.beat = 1}, bravura());
    REQUIRE(beat.has_value());
    REQUIRE(slot.has_value());
    CHECK(slot->x > beat->x + beat->width);
    CHECK(slot->x + slot->width < first.x + first.width);

    // An empty measure: the slot is near its start.
    const auto& second = list.measures[1];
    const auto empty = caretBox(list, song, Caret{.measure = 1, .beat = 0}, bravura());
    REQUIRE(empty.has_value());
    CHECK(empty->x >= second.x);
    CHECK(empty->x + empty->width < second.x + second.width / 2 + 1.0);
}

TEST_CASE("The free slot keeps a note's room after the last beat", "[notation][caret]") {
    // Three eighths of a 4/4 measure: spaced for themselves, not for the
    // missing time, so the slot is not where its time would fall.
    const Song song = guitar({{play(1, 0, NoteValue::Eighth), play(2, 1, NoteValue::Eighth),
                               play(3, 2, NoteValue::Eighth)}});
    const DisplayList list = tab(song);
    const auto last = caretBox(list, song, Caret{.beat = 2}, bravura());
    const auto slot = caretBox(list, song, Caret{.beat = 3}, bravura());
    REQUIRE(last.has_value());
    REQUIRE(slot.has_value());
    CHECK(centreOf(*slot).x - centreOf(*last).x >= 2.5 - kEpsilon);
    CHECK(slot->x + slot->width <= list.measures[0].x + list.measures[0].width + kEpsilon);
}

TEST_CASE("On standard notation the caret spans the staff", "[notation][caret]") {
    const Song song = guitar({{play(1, 0), play(2, 1)}});
    const DisplayList list = ghostnote::notation::layoutStaff(song, 0, 0, bravura());
    const auto box = caretBox(list, song, Caret{.beat = 1, .string = 3}, bravura());
    REQUIRE(box.has_value());
    CHECK(box->y < 0.0);
    CHECK(box->y + box->height > 4.0);

    // With both, the caret goes on the tablature.
    const DisplayList both = notationAndTab(song);
    REQUIRE(both.staves.size() == 2);
    const auto onTab = caretBox(both, song, Caret{.beat = 1, .string = 3}, bravura());
    REQUIRE(onTab.has_value());
    const auto& tabStaff = both.staves[1];
    CHECK_THAT(centreOf(*onTab).y, WithinAbs(tabStaff.y + kLineSpace * 2, kEpsilon));
}

TEST_CASE("On standard notation the caret reaches the notes off the staff", "[notation][caret]") {
    // A5 and C6 as written, over the treble clef's top line, and C3 under it.
    const auto written = [](int midi) {
        return Beat{.duration = Duration(NoteValue::Quarter),
                    .notes = {Note{.pitch = Pitch::fromMidi(midi)}}};
    };
    const Song song = guitar({{written(69), written(72), written(36), written(59)}});
    const DisplayList list = ghostnote::notation::layoutStaff(song, 0, 0, bravura());
    std::vector<Rect> heads;
    for (const auto& glyph : list.glyphs) {
        if (glyph.role == Role::Notehead) {
            heads.push_back(ghostnote::notation::itemInk(glyph, bravura()));
        }
    }
    std::ranges::sort(heads, {}, &Rect::x);
    REQUIRE(heads.size() == 4);
    CHECK(heads[0].y < -1.0);
    CHECK(heads[2].y > 5.0);
    for (std::size_t beat = 0; beat < heads.size(); ++beat) {
        INFO("beat " << beat);
        const auto box = caretBox(list, song, Caret{.beat = beat}, bravura());
        REQUIRE(box.has_value());
        CHECK(box->y < heads[beat].y);
        CHECK(box->y + box->height > heads[beat].y + heads[beat].height);
        CHECK(box->y < 0.0);
        CHECK(box->y + box->height > 4.0);
    }
}

TEST_CASE("The caret's band says its beat across every view of its staff", "[notation][caret]") {
    const Song song = guitar({{play(1, 0), play(2, 1)}});
    const Caret caret{.beat = 1, .string = 3};

    // On a tablature the band runs over all its strings, the box on one.
    const DisplayList onTab = tab(song);
    const auto cell = caretBox(onTab, song, caret, bravura());
    const auto band = caretColumn(onTab, song, caret, bravura());
    REQUIRE(cell.has_value());
    REQUIRE(band.has_value());
    CHECK_THAT(band->x, WithinAbs(cell->x, kEpsilon));
    CHECK_THAT(band->width, WithinAbs(cell->width, kEpsilon));
    CHECK(band->y < onTab.staves[0].y);
    CHECK(band->y + band->height > onTab.staves[0].y + onTab.staves[0].height);
    CHECK(band->y <= cell->y);
    CHECK(band->y + band->height >= cell->y + cell->height);
    // Another string of the beat moves the box and leaves the band.
    CHECK(caretColumn(onTab, song, Caret{.beat = 1, .string = 6}, bravura()) == band);

    // With both views it runs from over the notation to under the tablature.
    const DisplayList both = notationAndTab(song);
    REQUIRE(both.staves.size() == 2);
    const auto over = caretColumn(both, song, caret, bravura());
    REQUIRE(over.has_value());
    CHECK(over->y < both.staves[0].y);
    CHECK(over->y + over->height > both.staves[1].y + both.staves[1].height);

    // On notation alone the box already spans the staff: the band is the box.
    const DisplayList standard = ghostnote::notation::layoutStaff(song, 0, 0, bravura());
    CHECK(caretColumn(standard, song, caret, bravura()) ==
          caretBox(standard, song, caret, bravura()));

    // None where there is no box.
    CHECK_FALSE(caretColumn(onTab, song, Caret{.track = 1}, bravura()).has_value());
    CHECK_FALSE(caretColumn(onTab, song, Caret{.measure = 4}, bravura()).has_value());
}

TEST_CASE("No caret box for a measure or staff the list does not show", "[notation][caret]") {
    const Song song = guitar({{play(1, 0)}, {play(1, 0)}});
    const StaffSelection selection{.view = StaffView::Tablature};
    const DisplayList first = layoutSystem(song, std::span(&selection, 1), bravura(),
                                           {.firstMeasure = 0, .measureCount = 1});
    CHECK_FALSE(caretBox(first, song, Caret{.measure = 1}, bravura()).has_value());
    CHECK(caretBox(first, song, Caret{.measure = 0}, bravura()).has_value());
    CHECK_FALSE(caretBox(first, song, Caret{.track = 1}, bravura()).has_value());
}

TEST_CASE("A click at a caret box gives that caret back", "[notation][caret]") {
    const Song song = guitar({{play(1, 0), play(2, 1, NoteValue::Eighth),
                               play(3, 2, NoteValue::Eighth), rest(NoteValue::Quarter)},
                              {play(4, 3, NoteValue::Half)},
                              {}});
    for (const DisplayList& list : {tab(song), notationAndTab(song)}) {
        for (const Caret& caret : everyCaret(song)) {
            const auto box = caretBox(list, song, caret, bravura());
            REQUIRE(box.has_value());
            const auto clicked = caretAt(list, song, centreOf(*box), Caret{}, bravura());
            REQUIRE(clicked.has_value());
            CHECK(*clicked == caret);
        }
    }
}

TEST_CASE("A click picks the staff, string and beat nearest to it", "[notation][caret]") {
    const Song song = guitar({{play(1, 0), play(2, 1), play(3, 2), play(4, 3)}});
    const DisplayList both = notationAndTab(song);
    const auto& notation = both.staves[0];
    const auto& tablature = both.staves[1];
    const auto beat2 = caretBox(both, song, Caret{.beat = 2, .string = 1}, bravura());
    REQUIRE(beat2.has_value());
    const double x = centreOf(*beat2).x + 0.3;

    // Between two strings, nearer the lower one.
    auto clicked = caretAt(both, song, {x, tablature.y + kLineSpace * 3.7}, Caret{}, bravura());
    REQUIRE(clicked.has_value());
    CHECK(clicked->beat == 2);
    CHECK(clicked->string == 5);

    // Below the last string: the last string.
    clicked = caretAt(both, song, {x, tablature.y + tablature.height + 0.6}, Caret{}, bravura());
    REQUIRE(clicked.has_value());
    CHECK(clicked->string == 6);

    // On the standard staff: the beat, keeping the string.
    clicked = caretAt(both, song, {x, notation.y + 2.0}, Caret{.string = 4}, bravura());
    REQUIRE(clicked.has_value());
    CHECK(clicked->beat == 2);
    CHECK(clicked->string == 4);

    // Far from any measure: nothing.
    CHECK_FALSE(caretAt(both, song, {x, tablature.y + 40.0}, Caret{}, bravura()).has_value());
    CHECK_FALSE(caretAt(both, song, {both.width + 5.0, 0.0}, Caret{}, bravura()).has_value());
}

TEST_CASE("A click on a standard staff picks the note written there", "[notation][caret]") {
    const Song song = guitar({{play(1, 0), play(2, 1), play(3, 2), play(4, 3)}});
    const DisplayList both = notationAndTab(song);
    const auto& notation = both.staves[0];
    const auto& tablature = both.staves[1];
    const double half = notation.height / 8; // half a staff space
    const auto beat2 = caretBox(both, song, Caret{.beat = 2, .string = 1}, bravura());
    REQUIRE(beat2.has_value());
    const double x = centreOf(*beat2).x + 0.3;
    const double centre = centreOf(*beat2).x;

    // The top line of the guitar's treble staff is F5 (5 * 7 + 3), as written.
    auto place =
        notePlaceAt(both, song, {x, notation.y + 0.2 * half}, Caret{.string = 4}, bravura());
    REQUIRE(place.has_value());
    CHECK(place->written == 38);
    CHECK(place->caret == *caretAt(both, song, {x, notation.y}, Caret{.string = 4}, bravura()));
    CHECK(place->caret.beat == 2);
    CHECK(place->caret.string == 4);
    CHECK_THAT(place->head.x, WithinAbs(centre, kEpsilon));
    CHECK_THAT(place->head.y, WithinAbs(notation.y, kEpsilon));
    CHECK_THAT(place->top, WithinAbs(notation.y, kEpsilon));
    CHECK_THAT(place->bottom, WithinAbs(notation.y + notation.height, kEpsilon));
    CHECK_THAT(place->space, WithinAbs(2 * half, kEpsilon));

    // The bottom line is E4; two ledger steps above the staff, A5.
    place =
        notePlaceAt(both, song, {x, notation.y + notation.height - 0.4 * half}, Caret{}, bravura());
    REQUIRE(place.has_value());
    CHECK(place->written == 30);
    CHECK_THAT(place->head.y, WithinAbs(notation.y + notation.height, kEpsilon));
    place = notePlaceAt(both, song, {x, notation.y - 2 * half}, Caret{}, bravura());
    REQUIRE(place.has_value());
    CHECK(place->written == 40);

    // The place of a note by its step is that of a click on it.
    const auto same = writtenPlace(both, song, place->caret, 40, bravura());
    REQUIRE(same.has_value());
    CHECK(same->written == 40);
    CHECK_THAT(same->head.x, WithinAbs(place->head.x, kEpsilon));
    CHECK_THAT(same->head.y, WithinAbs(place->head.y, kEpsilon));
    CHECK_THAT(same->space, WithinAbs(place->space, kEpsilon));

    // Nothing on the tablature, nor away from the measures.
    CHECK_FALSE(notePlaceAt(both, song, {x, tablature.y + 1.0}, Caret{}, bravura()).has_value());
    CHECK_FALSE(notePlaceAt(both, song, {both.width + 5.0, 0.0}, Caret{}, bravura()).has_value());
}

TEST_CASE("A click reads the staff in the clef in force", "[notation][caret]") {
    Song song;
    song.appendMeasures(2);
    song.addTrack(Track::fromPreset(*findInstrumentPreset("flute")));
    song.track(0).staff(0).measure(1).clef = Clef::Bass;
    const DisplayList list = ghostnote::notation::layoutStaff(song, 0, 0, bravura());
    REQUIRE(list.staves.size() == 1);
    const auto& staff = list.staves[0];
    const auto first = caretBox(list, song, Caret{.measure = 0}, bravura());
    const auto second = caretBox(list, song, Caret{.measure = 1}, bravura());
    REQUIRE(first.has_value());
    REQUIRE(second.has_value());
    // The middle line: B4 in the treble clef, D3 in the bass clef.
    const double middle = staff.y + staff.height / 2;
    auto place = notePlaceAt(list, song, {centreOf(*first).x, middle}, Caret{}, bravura());
    REQUIRE(place.has_value());
    CHECK(place->written == 34);
    place = notePlaceAt(list, song, {centreOf(*second).x, middle}, Caret{}, bravura());
    REQUIRE(place.has_value());
    CHECK(place->caret.measure == 1);
    CHECK(place->written == 22);

    // A drum staff has lanes, not notes.
    const Song drums = drumKit({{hits({36}), rest()}});
    const DisplayList kit = ghostnote::notation::layoutStaff(drums, 0, 0, bravura());
    REQUIRE(kit.staves.size() == 1);
    const auto hit = caretBox(kit, drums, Caret{.string = lane(36)}, bravura());
    REQUIRE(hit.has_value());
    CHECK_FALSE(notePlaceAt(kit, drums, centreOf(*hit), Caret{}, bravura()).has_value());
}

TEST_CASE("A click reaches the open sixth string and drop D under the staff", "[notation][caret]") {
    const Song song = guitar({{play(1, 0, NoteValue::Whole)}});
    const DisplayList list = ghostnote::notation::layoutStaff(song, 0, 0, bravura());
    REQUIRE(list.staves.size() == 1);
    const auto& staff = list.staves[0];
    const auto box = caretBox(list, song, Caret{}, bravura());
    REQUIRE(box.has_value());
    const auto under = [&](double spaces) {
        const double y = staff.y + staff.height * (1 + spaces / 4);
        return notePlaceAt(list, song, {centreOf(*box).x, y}, Caret{}, bravura());
    };
    // Written E3 and D3.
    const auto openString = under(3.5);
    REQUIRE(openString.has_value());
    CHECK(openString->written == 23);
    const auto dropD = under(4.0);
    REQUIRE(dropD.has_value());
    CHECK(dropD->written == 22);
    CHECK_FALSE(under(4.75).has_value());
}

TEST_CASE("A click between two systems picks the nearer one", "[notation][caret]") {
    std::vector<std::vector<Beat>> measures(8, {play(1, 0, NoteValue::Whole)});
    const Song song = guitar(measures);
    const StaffSelection selection{.view = StaffView::Standard};
    PageLayoutOptions options;
    options.measuresPerSystem = 4;
    const auto pages = layoutPages(song, std::span(&selection, 1), bravura(), options);
    REQUIRE(pages.size() == 1);
    REQUIRE(pages[0].measures.size() == 8);
    const auto& upper = pages[0].measures[0];
    const auto& lower = pages[0].measures[4];
    const double x =
        (std::max(upper.x, lower.x) + std::min(upper.x + upper.width, lower.x + lower.width)) / 2;
    const double top = upper.y + upper.height;
    const double gap = lower.y - top;
    const auto measureAt = [&](double y) {
        const auto clicked = caretAt(pages[0], song, {x, y}, Caret{}, bravura());
        REQUIRE(clicked.has_value());
        return clicked->measure;
    };
    CHECK(measureAt(top + 0.45 * gap) == 0);
    CHECK(measureAt(top + 0.55 * gap) == 4);
}

TEST_CASE("A click on a page finds the system under it", "[notation][caret]") {
    std::vector<std::vector<Beat>> measures(12, {play(1, 0, NoteValue::Whole)});
    const Song song = guitar(measures);
    const StaffSelection selection{.view = StaffView::Tablature};
    PageLayoutOptions options;
    options.measuresPerSystem = 4;
    const auto pages = layoutPages(song, std::span(&selection, 1), bravura(), options);
    REQUIRE(pages.size() == 1);
    for (std::size_t m = 0; m < 12; ++m) {
        const Caret caret{.measure = m, .beat = 0, .string = 2};
        const auto box = caretBox(pages[0], song, caret, bravura());
        REQUIRE(box.has_value());
        const auto clicked = caretAt(pages[0], song, centreOf(*box), Caret{}, bravura());
        REQUIRE(clicked.has_value());
        CHECK(*clicked == caret);
    }
}

TEST_CASE("On a drum staff the caret sits on its lane", "[notation][caret]") {
    const Song song = drumKit({{hits({36, 42}), rest()}});
    const DisplayList list = ghostnote::notation::layoutStaff(song, 0, 0, bravura());
    REQUIRE(list.staves.size() == 1);
    const double top = list.staves[0].y;
    // The default drum map (docs/instruments.md), in staff spaces below the top
    // line: crash on the ledger line above, snare in the third space from the
    // bottom, bass drum in the bottom space, hi-hat pedal below the staff.
    const std::vector<std::pair<int, double>> places{{49, -1.0}, {42, -0.5}, {46, -0.5}, {51, 0.0},
                                                     {50, 0.5},  {47, 1.0},  {38, 1.5},  {43, 2.5},
                                                     {36, 3.5},  {44, 4.5}};
    for (const auto& [key, below] : places) {
        for (std::size_t beat = 0; beat < 2; ++beat) {
            const auto box =
                caretBox(list, song, Caret{.beat = beat, .string = lane(key)}, bravura());
            REQUIRE(box.has_value());
            CHECK_THAT(centreOf(*box).y, WithinAbs(top + below, kEpsilon));
            CHECK_THAT(box->height, WithinAbs(1.0, kEpsilon));
        }
    }
    const auto first = caretBox(list, song, Caret{.beat = 0, .string = lane(38)}, bravura());
    const auto second = caretBox(list, song, Caret{.beat = 1, .string = lane(38)}, bravura());
    REQUIRE(first.has_value());
    REQUIRE(second.has_value());
    CHECK(first->x < second->x);
}

TEST_CASE("A click on a drum staff picks the nearest lane", "[notation][caret]") {
    const Song song = drumKit({{hits({36}), hits({38}), rest(NoteValue::Half)}});
    const DisplayList list = ghostnote::notation::layoutStaff(song, 0, 0, bravura());
    REQUIRE(list.staves.size() == 1);
    const double top = list.staves[0].y;

    // Each lane's caret box gives that lane back from wherever the caret was on
    // the same lane.
    for (int string = 1; string <= static_cast<int>(drumPieces().size()); ++string) {
        for (std::size_t beat = 0; beat < 3; ++beat) {
            const Caret caret{.beat = beat, .string = string};
            const auto box = caretBox(list, song, caret, bravura());
            REQUIRE(box.has_value());
            const auto clicked =
                caretAt(list, song, centreOf(*box), Caret{.string = string}, bravura());
            REQUIRE(clicked.has_value());
            CHECK(*clicked == caret);
        }
    }

    const auto snare = caretBox(list, song, Caret{.beat = 1, .string = lane(38)}, bravura());
    REQUIRE(snare.has_value());
    const double x = centreOf(*snare).x;

    // Lanes that share a place: the first of them, unless the caret is on one.
    auto clicked = caretAt(list, song, {x, top - 0.5}, Caret{}, bravura());
    REQUIRE(clicked.has_value());
    CHECK(clicked->string == lane(42));
    clicked = caretAt(list, song, {x, top - 0.5}, Caret{.string = lane(46)}, bravura());
    REQUIRE(clicked.has_value());
    CHECK(clicked->string == lane(46));

    // Between the snare and the floor tom, nearer the floor tom.
    clicked = caretAt(list, song, {x, top + 2.2}, Caret{}, bravura());
    REQUIRE(clicked.has_value());
    CHECK(clicked->beat == 1);
    CHECK(clicked->string == lane(43));

    // Below the staff: the hi-hat pedal; above it: the crash.
    clicked = caretAt(list, song, {x, top + 6.0}, Caret{}, bravura());
    REQUIRE(clicked.has_value());
    CHECK(clicked->string == lane(44));
    clicked = caretAt(list, song, {x, top - 2.5}, Caret{.string = lane(36)}, bravura());
    REQUIRE(clicked.has_value());
    CHECK(clicked->string == lane(49));
}

TEST_CASE("A short voice's gap shows from its free slot to the end of its measure",
          "[notation][caret]") {
    // Measure 1 short by a half, measure 2 full, measure 3 long, measure 4
    // empty (a measure rest).
    const Song song = guitar({{play(1, 0, NoteValue::Half)},
                              {play(1, 0, NoteValue::Whole)},
                              {play(1, 0, NoteValue::Whole), play(2, 0)},
                              {}});
    const std::array<std::size_t, 1> shown{0};
    const std::vector<Issue> issues = voiceLengthIssues(song, shown);
    REQUIRE(issues.size() == 2);

    const DisplayList both = notationAndTab(song);
    const std::vector<GapMark> marks = gapMarks(both, song, issues, bravura());
    REQUIRE(marks.size() == 1); // a long voice has no gap
    const GapMark& gap = marks.front();
    CHECK((gap.track == 0 && gap.staff == 0 && gap.measure == 0 && gap.voice == 0));
    // From the free slot's band, over both views, to the measure's barline.
    const auto slot = caretColumn(both, song, Caret{.beat = 1}, bravura());
    REQUIRE(slot.has_value());
    CHECK_THAT(gap.box.x, WithinAbs(slot->x, kEpsilon));
    CHECK_THAT(gap.box.y, WithinAbs(slot->y, kEpsilon));
    CHECK_THAT(gap.box.height, WithinAbs(slot->height, kEpsilon));
    const auto& first = both.measures[0];
    CHECK_THAT(gap.box.x + gap.box.width, WithinAbs(first.x + first.width, kEpsilon));

    // Nothing for a list that does not show the measure, or for issues of a
    // track it does not show.
    const Song longer = guitar({{play(1, 0, NoteValue::Whole)}, {play(1, 0, NoteValue::Half)}});
    const std::vector<Issue> second = voiceLengthIssues(longer, shown);
    REQUIRE(second.size() == 1);
    const DisplayList one = tab(guitar({{play(1, 0, NoteValue::Whole)}}));
    CHECK(gapMarks(one, longer, second, bravura()).empty());
    CHECK(gapMarks(both, song, {}, bravura()).empty());
    Issue elsewhere = issues.front();
    elsewhere.track = 1;
    CHECK(gapMarks(both, song, std::span(&elsewhere, 1), bravura()).empty());
}

TEST_CASE("Gap bars share the space between staves and yield to the music", "[notation][caret]") {
    Song song = guitar({{play(1, 0)}});
    song.addTrack(song.track(0));
    for (std::size_t track : {0U, 1U}) {
        auto& voices = song.track(track).staff(0).measure(0).voices;
        voices[1].beats = {play(2, 0)};
        voices[2].beats = {play(3, 0)};
        voices[3].beats = {play(4, 0)};
    }
    const std::array<std::size_t, 2> tracks{0, 1};
    const auto issues = voiceLengthIssues(song, tracks);
    // Two four-line-space staves with four spaces between them.
    DisplayList page;
    page.bottom = 36;
    page.measures.push_back({.width = 20, .y = 12, .height = 12});
    page.staves.push_back({.y = 12, .width = 20});
    page.staves.push_back({.track = 1, .y = 20, .width = 20});
    const auto marks = gapMarks(page, song, issues, bravura());
    REQUIRE(marks.size() == 8);
    const auto top = [](const GapMark& gap) {
        return gap.barY - gap.barHeight / 2;
    };
    const auto bottom = [](const GapMark& gap) {
        return gap.barY + gap.barHeight / 2;
    };
    for (const auto& gap : marks) {
        CHECK(gap.barHeight > 0);
    }
    CHECK(top(marks[1]) > 16);
    CHECK(bottom(marks[1]) < top(marks[3]));
    CHECK(bottom(marks[3]) < top(marks[6]));
    CHECK(bottom(marks[6]) < top(marks[4]));
    CHECK(bottom(marks[4]) < 20);

    // A crescendo occupies all the space under the upper staff. The
    // original gap still exists for the caret wash and the tooltip.
    page.lines.push_back(
        {.from = {8, 16}, .to = {18, 19}, .thickness = 0.1, .role = Role::Hairpin});
    const auto crowded = gapMarks(page, song, issues, bravura());
    REQUIRE(crowded.size() == marks.size());
    CHECK(crowded[1].box == marks[1].box);
    CHECK(crowded[1].barHeight == 0);
    CHECK(crowded[3].barHeight == 0);
    CHECK(crowded[0].barY == marks[0].barY);
}
