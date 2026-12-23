// SPDX-License-Identifier: AGPL-3.0-or-later
// Trills, mordents and turns over their notes, and in a lane over tablature
// (ADR-0090, ADR-0091).
#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tuning.hpp>
#include <ghostnote/notation/display_geometry.hpp>
#include <ghostnote/notation/display_list.hpp>
#include <ghostnote/notation/smufl.hpp>
#include <ghostnote/notation/staff_layout.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <iterator>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

using Catch::Matchers::WithinAbs;
using ghostnote::core::Beat;
using ghostnote::core::Clef;
using ghostnote::core::Duration;
using ghostnote::core::FretPosition;
using ghostnote::core::Instrument;
using ghostnote::core::Note;
using ghostnote::core::NoteValue;
using ghostnote::core::Ornament;
using ghostnote::core::Pitch;
using ghostnote::core::Song;
using ghostnote::core::Staff;
using ghostnote::core::Track;
using ghostnote::core::Trill;
using ghostnote::core::Tuning;
using ghostnote::notation::DisplayList;
using ghostnote::notation::EngravingFont;
using ghostnote::notation::Glyph;
using ghostnote::notation::GlyphItem;
using ghostnote::notation::layoutStaff;
using ghostnote::notation::layoutSystem;
using ghostnote::notation::Role;
using ghostnote::notation::StaffSelection;
using ghostnote::notation::StaffView;
using ghostnote::notation::TextItem;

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

Note trilled(std::string_view text, int semitones = 2) {
    Note note{.pitch = *Pitch::parse(text)};
    note.effects.trill = Trill{.semitones = static_cast<std::int8_t>(semitones)};
    return note;
}

Beat beatOf(NoteValue value, std::vector<Note> notes) {
    return Beat{.duration = Duration(value), .notes = std::move(notes)};
}

// One treble staff; voices[v] holds the beats of voice v of the only measure.
Song songOf(const std::vector<std::vector<Beat>>& voices) {
    Song song;
    song.appendMeasures(1);
    song.addTrack(Track("Part", Instrument{.name = "Part"}, {Staff(Clef::Treble)}));
    for (std::size_t v = 0; v < voices.size(); ++v) {
        song.track(0).staff(0).measure(0).voices[v].beats = voices[v];
    }
    return song;
}

std::vector<GlyphItem> glyphs(const DisplayList& list, Role role, Glyph which) {
    std::vector<GlyphItem> found;
    std::ranges::copy_if(list.glyphs, std::back_inserter(found), [&](const GlyphItem& item) {
        return item.role == role && item.glyph == which;
    });
    std::ranges::stable_sort(found, {}, [](const GlyphItem& item) { return item.origin.x; });
    return found;
}

std::vector<GlyphItem> heads(const DisplayList& list) {
    std::vector<GlyphItem> found;
    std::ranges::copy_if(list.glyphs, std::back_inserter(found),
                         [](const GlyphItem& item) { return item.role == Role::Notehead; });
    std::ranges::stable_sort(found, {}, [](const GlyphItem& item) { return item.origin.x; });
    return found;
}

double left(const GlyphItem& item) {
    return item.origin.x + bravura().metrics(item.glyph).box.southWest.x;
}

double right(const GlyphItem& item) {
    return item.origin.x + bravura().metrics(item.glyph).box.northEast.x;
}

double top(const GlyphItem& item) {
    return item.origin.y - bravura().metrics(item.glyph).box.northEast.y;
}

double bottom(const GlyphItem& item) {
    return item.origin.y - bravura().metrics(item.glyph).box.southWest.y;
}

} // namespace

TEST_CASE("Trills: tr over the note, a wavy line on to the next note when there is room",
          "[notation][layout][trill]") {
    // A trilled whole-measure-long half note, then a trilled quarter, then B4.
    const DisplayList list =
        layoutStaff(songOf({{beatOf(NoteValue::Half, {trilled("G5")}),
                             beatOf(NoteValue::Quarter, {trilled("B4")}),
                             beatOf(NoteValue::Quarter, {Note{.pitch = *Pitch::parse("B4")}})}}),
                    0, 0, bravura());
    const auto notes = heads(list);
    REQUIRE(notes.size() == 3);
    const auto marks = glyphs(list, Role::Ornament, Glyph::OrnamentTrill);
    REQUIRE(marks.size() == 2);
    const double headCentre = bravura().metrics(Glyph::NoteheadBlack).box.northEast.x / 2;
    for (std::size_t i = 0; i < 2; ++i) {
        CAPTURE(i);
        CHECK_THAT((left(marks[i]) + right(marks[i])) / 2,
                   WithinAbs(notes[i].origin.x + headCentre, kEpsilon));
        CHECK(bottom(marks[i]) < 0.0);                     // over the staff
        CHECK(bottom(marks[i]) < notes[i].origin.y - 0.5); // and its note
    }
    // The half note's wavy line runs from the mark to before the next note.
    const auto waves = glyphs(list, Role::Ornament, Glyph::WiggleTrill);
    REQUIRE(!waves.empty());
    CHECK(left(waves.front()) >= right(marks[0]));
    CHECK(right(waves.back()) < left(marks[1]));
    CHECK(top(marks[1]) > top(marks[0]) - 0.5); // so the next mark need not climb over it
    for (const GlyphItem& wave : waves) {
        CHECK(top(wave) > top(marks[0]));
        CHECK(bottom(wave) < bottom(marks[0]));
    }
}

TEST_CASE("Trills: under the staff for the lower voice of two", "[notation][layout][trill]") {
    const DisplayList list =
        layoutStaff(songOf({{beatOf(NoteValue::Whole, {Note{.pitch = *Pitch::parse("C5")}})},
                            {beatOf(NoteValue::Whole, {trilled("E4")})}}),
                    0, 0, bravura());
    const auto marks = glyphs(list, Role::Ornament, Glyph::OrnamentTrill);
    REQUIRE(marks.size() == 1);
    CHECK(top(marks[0]) > 4.0);
    // None without trills.
    CHECK(glyphs(layoutStaff(
                     songOf({{beatOf(NoteValue::Whole, {Note{.pitch = *Pitch::parse("C5")}})}}), 0,
                     0, bravura()),
                 Role::Ornament, Glyph::OrnamentTrill)
              .empty());
}

TEST_CASE("Trills: tablature shows tr and the other note's fret in a lane",
          "[notation][layout][trill]") {
    Song song;
    song.appendMeasures(1);
    song.addTrack(Track("Guitar",
                        Instrument{.name = "Guitar", .midiProgram = 25, .writtenOffset = 12},
                        {Staff(Clef::Treble8vb, Tuning::standardGuitar())}));
    Note note{.pitch = Pitch::fromMidi(Tuning::standardGuitar().midiAt(1, 5)),
              .position = FretPosition{.string = 1, .fret = 5}};
    note.effects.trill = Trill{.semitones = 2};
    song.track(0).staff(0).measure(0).voices[0].beats = {beatOf(NoteValue::Whole, {note})};

    const auto laneOf = [](const DisplayList& list) {
        std::vector<std::string_view> texts;
        for (const TextItem& text : list.texts) {
            if (text.role == Role::Ornament) {
                texts.push_back(text.text);
            }
        }
        return texts;
    };
    const StaffSelection tablature{.view = StaffView::Tablature};
    const DisplayList alone = layoutSystem(song, std::span(&tablature, 1), bravura());
    REQUIRE(glyphs(alone, Role::Ornament, Glyph::OrnamentTrill).size() == 1);
    CHECK(laneOf(alone) == std::vector<std::string_view>{"7"});                   // over the sign
    CHECK(glyphs(alone, Role::Ornament, Glyph::OrnamentTrill)[0].origin.y < 0.0); // above it

    // Under standard notation the staff above has the trill: the tablature
    // adds only the fret (ADR-0476).
    const std::array<StaffSelection, 2> both{StaffSelection{.view = StaffView::Standard},
                                             StaffSelection{.view = StaffView::Tablature}};
    const DisplayList system = layoutSystem(song, both, bravura());
    CHECK(glyphs(system, Role::Ornament, Glyph::OrnamentTrill).size() == 1);
    CHECK(laneOf(system) == std::vector<std::string_view>{"(7)"});
}

TEST_CASE("Ornaments: mordents and turns over their notes, without a wavy line",
          "[notation][layout][ornament]") {
    // ADR-0091: one of each, on the four quarters of a measure.
    const auto ornamented = [](std::string_view text, Ornament ornament) {
        Note note{.pitch = *Pitch::parse(text)};
        note.effects.ornament = ornament;
        return note;
    };
    const DisplayList list = layoutStaff(
        songOf({{beatOf(NoteValue::Quarter, {ornamented("G4", Ornament::Mordent)}),
                 beatOf(NoteValue::Quarter, {ornamented("A4", Ornament::UpperMordent)}),
                 beatOf(NoteValue::Quarter, {ornamented("B4", Ornament::Turn)}),
                 beatOf(NoteValue::Quarter, {ornamented("C5", Ornament::InvertedTurn)})}}),
        0, 0, bravura());
    const auto notes = heads(list);
    REQUIRE(notes.size() == 4);
    const double headCentre = bravura().metrics(Glyph::NoteheadBlack).box.northEast.x / 2;
    constexpr std::array kMarks{Glyph::OrnamentMordent, Glyph::OrnamentShortTrill,
                                Glyph::OrnamentTurn, Glyph::OrnamentTurnInverted};
    for (std::size_t i = 0; i < kMarks.size(); ++i) {
        CAPTURE(i);
        const auto marks = glyphs(list, Role::Ornament, kMarks[i]);
        REQUIRE(marks.size() == 1);
        CHECK_THAT((left(marks[0]) + right(marks[0])) / 2,
                   WithinAbs(notes[i].origin.x + headCentre, kEpsilon));
        CHECK(bottom(marks[0]) < notes[i].origin.y - 0.5); // over its note
    }
    CHECK(glyphs(list, Role::Ornament, Glyph::WiggleTrill).empty());
    CHECK(glyphs(list, Role::Ornament, Glyph::OrnamentTrill).empty());
}

TEST_CASE("Ornaments: tablature shows a mordent or a turn in the trill's lane",
          "[notation][layout][ornament]") {
    Song song;
    song.appendMeasures(1);
    song.addTrack(Track("Guitar",
                        Instrument{.name = "Guitar", .midiProgram = 25, .writtenOffset = 12},
                        {Staff(Clef::Treble8vb, Tuning::standardGuitar())}));
    Note note{.pitch = Pitch::fromMidi(Tuning::standardGuitar().midiAt(1, 5)),
              .position = FretPosition{.string = 1, .fret = 5}};
    note.effects.ornament = Ornament::Turn;
    song.track(0).staff(0).measure(0).voices[0].beats = {beatOf(NoteValue::Whole, {note})};
    const StaffSelection tablature{.view = StaffView::Tablature};
    const DisplayList alone = layoutSystem(song, std::span(&tablature, 1), bravura());
    const auto marks = glyphs(alone, Role::Ornament, Glyph::OrnamentTurn);
    REQUIRE(marks.size() == 1);
    CHECK(marks[0].origin.y < 0.0); // above the staff
}

TEST_CASE("notation.ornaments: the fret of a trill keeps clear of the next note's sign",
          "[notation][layout][ornament]") {
    Song song;
    song.appendMeasures(1);
    song.addTrack(Track("Guitar",
                        Instrument{.name = "Guitar", .midiProgram = 25, .writtenOffset = 12},
                        {Staff(Clef::Treble8vb, Tuning::standardGuitar())}));
    const auto at = [](int fret) {
        return Note{.pitch = Pitch::fromMidi(Tuning::standardGuitar().midiAt(1, fret)),
                    .position = FretPosition{.string = 1, .fret = static_cast<std::int8_t>(fret)}};
    };
    Note trill = at(12);
    trill.effects.trill = Trill{.semitones = 2};
    Note mordent = at(14);
    mordent.effects.ornament = Ornament::Mordent;
    const std::array<StaffSelection, 2> both{StaffSelection{.view = StaffView::Standard},
                                             StaffSelection{.view = StaffView::Tablature}};
    for (const NoteValue value : {NoteValue::Quarter, NoteValue::Eighth}) {
        song.track(0).staff(0).measure(0).voices[0].beats = {
            beatOf(value, {trill}), beatOf(value, {mordent}), beatOf(value, {trill}),
            beatOf(value, {mordent})};
        for (const std::size_t first : {std::size_t{0}, std::size_t{1}}) { // with the staff, alone
            CAPTURE(static_cast<int>(value), first);
            const DisplayList list = layoutSystem(song, std::span(both).subspan(first), bravura());
            std::size_t frets = 0;
            for (const TextItem& text : list.texts) {
                if (text.role != Role::Ornament) {
                    continue;
                }
                ++frets;
                const double from = ghostnote::notation::textLeft(text);
                const double to = from + ghostnote::notation::textWidth(text);
                const double above = text.origin.y - 0.7 * text.size;
                for (const GlyphItem& sign : list.glyphs) {
                    if (sign.role != Role::Ornament) {
                        continue;
                    }
                    const auto& box = bravura().metrics(sign.glyph).box;
                    const bool clear =
                        sign.origin.x + box.southWest.x * sign.scale >= to - kEpsilon ||
                        sign.origin.x + box.northEast.x * sign.scale <= from + kEpsilon ||
                        sign.origin.y - box.northEast.y * sign.scale >= text.origin.y - kEpsilon ||
                        sign.origin.y - box.southWest.y * sign.scale <= above + kEpsilon;
                    CHECK(clear);
                }
            }
            CHECK(frets > 0);
        }
    }
}
