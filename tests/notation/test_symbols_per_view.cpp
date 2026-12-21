// SPDX-License-Identifier: AGPL-3.0-or-later
// What a guitar's symbols show in each view: tablature alone, or under its
// standard notation (ADR-0476).
#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tuning.hpp>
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
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using Catch::Matchers::WithinAbs;
using ghostnote::core::Accent;
using ghostnote::core::Beat;
using ghostnote::core::BendCurve;
using ghostnote::core::Breath;
using ghostnote::core::Clef;
using ghostnote::core::Duration;
using ghostnote::core::Fermata;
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
using ghostnote::notation::capHeight;
using ghostnote::notation::CurveItem;
using ghostnote::notation::DisplayList;
using ghostnote::notation::EngravingFont;
using ghostnote::notation::Glyph;
using ghostnote::notation::GlyphItem;
using ghostnote::notation::layoutSystem;
using ghostnote::notation::Role;
using ghostnote::notation::StaffSelection;
using ghostnote::notation::StaffView;
using ghostnote::notation::TextItem;

namespace {

const EngravingFont& bravura() {
    static const EngravingFont font = [] {
        auto loaded = EngravingFont::fromMetadataFile(std::filesystem::path(GHOSTNOTE_FONT_DIR) /
                                                      "Bravura.json");
        REQUIRE(loaded.has_value());
        return *std::move(loaded);
    }();
    return font;
}

Note fretted(int string, int fret) {
    return Note{.pitch = Pitch::fromMidi(Tuning::standardGuitar().midiAt(string, fret)),
                .position = FretPosition{.string = static_cast<std::int8_t>(string),
                                         .fret = static_cast<std::int8_t>(fret)}};
}

Beat beatOf(std::vector<Note> notes, NoteValue value = NoteValue::Quarter) {
    return Beat{.duration = Duration(value), .notes = std::move(notes)};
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

DisplayList tabAlone(const Song& song) {
    const StaffSelection selection{.view = StaffView::Tablature};
    return layoutSystem(song, std::span(&selection, 1), bravura());
}

DisplayList bothViews(const Song& song) {
    const std::array<StaffSelection, 2> staves{StaffSelection{.view = StaffView::Standard},
                                               StaffSelection{.view = StaffView::Tablature}};
    return layoutSystem(song, staves, bravura());
}

std::vector<GlyphItem> glyphs(const DisplayList& list, Role role) {
    std::vector<GlyphItem> found;
    for (const GlyphItem& item : list.glyphs) {
        if (item.role == role) {
            found.push_back(item);
        }
    }
    std::ranges::stable_sort(found, {}, [](const GlyphItem& item) { return item.origin.x; });
    return found;
}

std::vector<TextItem> texts(const DisplayList& list, Role role) {
    std::vector<TextItem> found;
    for (const TextItem& item : list.texts) {
        if (item.role == role) {
            found.push_back(item);
        }
    }
    std::ranges::stable_sort(found, {}, [](const TextItem& item) { return item.origin.x; });
    return found;
}

std::vector<std::string> contents(const std::vector<TextItem>& items) {
    std::vector<std::string> found;
    for (const TextItem& item : items) {
        found.push_back(item.text);
    }
    return found;
}

std::vector<CurveItem> ties(const DisplayList& list) {
    std::vector<CurveItem> found;
    std::ranges::copy_if(list.curves, std::back_inserter(found),
                         [](const CurveItem& item) { return item.role == Role::Tie; });
    return found;
}

double top(const GlyphItem& item) {
    return item.origin.y - bravura().metrics(item.glyph).box.northEast.y * item.scale;
}

double bottom(const GlyphItem& item) {
    return item.origin.y - bravura().metrics(item.glyph).box.southWest.y * item.scale;
}

double centre(const GlyphItem& item) {
    const auto& box = bravura().metrics(item.glyph).box;
    return item.origin.x + (box.southWest.x + box.northEast.x) * item.scale / 2;
}

double right(const GlyphItem& item) {
    return item.origin.x + bravura().metrics(item.glyph).box.northEast.x * item.scale;
}

double left(const GlyphItem& item) {
    return item.origin.x + bravura().metrics(item.glyph).box.southWest.x * item.scale;
}

} // namespace

TEST_CASE("Symbols per view: a tied note on tablature has its tie, a ghost note its parentheses",
          "[notation][tab][symbols]") {
    Note tied = fretted(2, 7);
    tied.effects.tiedFromPrevious = true;
    Note ghost = fretted(2, 7);
    ghost.effects.ghost = true;
    const Song song =
        guitar({{beatOf({fretted(2, 7)}), beatOf({tied}), beatOf({ghost}), beatOf({ghost})}});
    const DisplayList list = tabAlone(song);
    const auto frets = texts(list, Role::FretNumber);
    CHECK(contents(frets) == std::vector<std::string>{"7", "7", "(7)", "(7)"});
    const auto arcs = ties(list);
    REQUIRE(arcs.size() == 1);
    // Under the two numbers it joins, clear of the string's other arcs.
    CHECK(arcs[0].from.x >= frets[0].origin.x);
    CHECK(arcs[0].to.x <= frets[1].origin.x);
    CHECK(arcs[0].from.x < arcs[0].to.x);
    CHECK(arcs[0].from.y > frets[1].origin.y);
    CHECK(arcs[0].control1.y > arcs[0].from.y);
}

TEST_CASE("Symbols per view: a tie over the end of a line shows on both", "[notation][tab]") {
    Note tied = fretted(3, 5);
    tied.effects.tiedFromPrevious = true;
    const Song song =
        guitar({{beatOf({fretted(3, 5)}, NoteValue::Whole)}, {beatOf({tied}, NoteValue::Whole)}});
    const StaffSelection tablature{.view = StaffView::Tablature};
    const DisplayList first =
        layoutSystem(song, std::span(&tablature, 1), bravura(), {.measureCount = 1});
    const DisplayList second =
        layoutSystem(song, std::span(&tablature, 1), bravura(), {.firstMeasure = 1});
    const auto out = ties(first);
    REQUIRE(out.size() == 1);
    CHECK(out[0].to.x > texts(first, Role::FretNumber).at(0).origin.x);
    CHECK(out[0].to.x <= first.width);
    const auto in = ties(second);
    REQUIRE(in.size() == 1);
    CHECK(in[0].to.x <= texts(second, Role::FretNumber).at(0).origin.x);
    CHECK(in[0].from.x > 0.0);
}

TEST_CASE("Symbols per view: articulations over the tablature only when it stands alone",
          "[notation][tab][symbols]") {
    Note low = fretted(6, 3);
    low.effects.staccato = true;
    low.effects.accent = Accent::Accent;
    Note high = fretted(1, 5);
    high.effects.tenuto = true;
    Note loud = fretted(3, 5);
    loud.effects.accent = Accent::Marcato;
    Note short_ = fretted(4, 5);
    short_.effects.staccatissimo = true;
    const Song song = guitar({{beatOf({low}), beatOf({high}), beatOf({loud}), beatOf({short_})}});
    const DisplayList alone = tabAlone(song);
    const auto marks = glyphs(alone, Role::Articulation);
    REQUIRE(marks.size() == 5);
    const auto frets = texts(alone, Role::FretNumber);
    REQUIRE(frets.size() == 4);
    const auto of = [&](Glyph which) {
        return *std::ranges::find(marks, which, &GlyphItem::glyph);
    };
    const GlyphItem dot = of(Glyph::ArticStaccatoAbove);
    const GlyphItem accent = of(Glyph::ArticAccentAbove);
    const GlyphItem line = of(Glyph::ArticTenutoAbove);
    const GlyphItem marcato = of(Glyph::ArticMarcatoAbove);
    const GlyphItem wedge = of(Glyph::ArticStaccatissimoAbove);
    // Over the staff and centred on their numbers, the dot nearest.
    CHECK_THAT(centre(dot), WithinAbs(frets[0].origin.x, 1e-6));
    CHECK_THAT(centre(accent), WithinAbs(frets[0].origin.x, 1e-6));
    CHECK_THAT(centre(line), WithinAbs(frets[1].origin.x, 1e-6));
    CHECK_THAT(centre(marcato), WithinAbs(frets[2].origin.x, 1e-6));
    CHECK_THAT(centre(wedge), WithinAbs(frets[3].origin.x, 1e-6));
    CHECK(bottom(dot) < 0.0);
    CHECK(bottom(accent) < top(dot));
    // All on one baseline, clear of a number on the top string, whose digits
    // reach over the staff.
    CHECK_THAT(bottom(line), WithinAbs(bottom(dot), 1e-6));
    CHECK(bottom(line) < frets[1].origin.y - capHeight(frets[1].size));

    // With the standard notation over it, that staff has them.
    const DisplayList both = bothViews(song);
    REQUIRE(both.staves.size() == 2);
    const auto written = glyphs(both, Role::Articulation);
    CHECK(written.size() == 5);
    CHECK(std::ranges::all_of(
        written, [&](const GlyphItem& item) { return item.origin.y < both.staves[1].y - 1.0; }));
}

TEST_CASE("Symbols per view: articulations keep clear of arcs, prebends and fermatas",
          "[notation][tab][symbols]") {
    Note struck = fretted(1, 5);
    struck.effects.accent = Accent::Accent;
    Note hammered = fretted(1, 7);
    hammered.effects.legatoFromPrevious = true;
    hammered.effects.accent = Accent::Accent;
    Note bent = fretted(2, 7);
    bent.effects.accent = Accent::Accent;
    bent.effects.bend = BendCurve({{0, 200}, {60, 200}});
    Beat held = beatOf({struck});
    held.effects.fermata = Fermata::Normal;
    const Song song = guitar({{beatOf({struck}), beatOf({hammered}), beatOf({bent}), held}});
    const DisplayList list = tabAlone(song);
    const auto marks = glyphs(list, Role::Articulation);
    REQUIRE(marks.size() == 4);
    const auto letters = texts(list, Role::Technique);
    REQUIRE(contents(letters) == std::vector<std::string>{"h"});
    // The hammer-on's arc rises from the top string: the marks clear it.
    std::vector<CurveItem> arcs;
    std::ranges::copy_if(list.curves, std::back_inserter(arcs),
                         [](const CurveItem& item) { return item.role == Role::Slur; });
    REQUIRE(arcs.size() == 1);
    const double crest = arcs[0].from.y + (arcs[0].control1.y - arcs[0].from.y) * 0.75;
    for (const std::size_t i : {std::size_t{0}, std::size_t{1}}) {
        CHECK(bottom(marks[i]) < crest);
    }
    const auto frets = texts(list, Role::FretNumber);
    REQUIRE(frets.size() == 4);
    CHECK(right(marks[2]) < frets[2].origin.x); // the prebend's line rises from the number
    const auto fermatas = glyphs(list, Role::Fermata);
    REQUIRE(fermatas.size() == 1);
    CHECK(bottom(fermatas[0]) < top(marks[3]));
}

TEST_CASE("Symbols per view: breath marks and caesuras on tablature that stands alone",
          "[notation][tab][symbols]") {
    Beat comma = beatOf({fretted(3, 5)});
    comma.effects.breath = Breath::Comma;
    Beat caesura = beatOf({fretted(3, 7)});
    caesura.effects.breath = Breath::Caesura;
    const Beat plain = beatOf({fretted(3, 5)});
    const Song song = guitar({{comma, caesura, plain, plain}});
    const DisplayList list = tabAlone(song);
    const auto marks = glyphs(list, Role::Articulation);
    REQUIRE(marks.size() == 2);
    const auto frets = texts(list, Role::FretNumber);
    REQUIRE(frets.size() == 4);
    CHECK(marks[0].glyph == Glyph::BreathMarkComma);
    CHECK(marks[1].glyph == Glyph::Caesura);
    // After their note and before the next, the comma over the staff.
    CHECK(left(marks[0]) > frets[0].origin.x + 0.5);
    CHECK(right(marks[0]) < frets[1].origin.x - 0.5);
    CHECK(left(marks[1]) > frets[1].origin.x + 0.5);
    CHECK(right(marks[1]) < frets[2].origin.x - 0.5);
    CHECK(bottom(marks[0]) < 0.0);
    CHECK(glyphs(bothViews(song), Role::Articulation).size() == 2);
}

TEST_CASE("Symbols per view: an ornament is written once, the tablature adding its fret",
          "[notation][tab][symbols]") {
    const auto ornamented = [](Ornament ornament) {
        Note note = fretted(1, 5); // A4 in C major: B is two frets up, G two down
        note.effects.ornament = ornament;
        return beatOf({note});
    };
    const Song song = guitar({{ornamented(Ornament::Mordent)},
                              {ornamented(Ornament::UpperMordent)},
                              {ornamented(Ornament::Turn)},
                              {ornamented(Ornament::InvertedTurn)}});

    const DisplayList alone = tabAlone(song);
    CHECK(glyphs(alone, Role::Technique).size() == 4);
    // Over the sign, which says what they are.
    CHECK(contents(texts(alone, Role::Technique)) ==
          std::vector<std::string>{"3", "7", "7 3", "3 7"});

    const DisplayList both = bothViews(song);
    CHECK(glyphs(both, Role::Ornament).size() == 4);
    CHECK(glyphs(both, Role::Technique).empty());
    const auto labels = texts(both, Role::Technique);
    CHECK(contents(labels) == std::vector<std::string>{"(3)", "(7)", "(7 3)", "(3 7)"});
    for (const TextItem& label : labels) {
        CHECK(label.origin.y < both.staves[1].y);
    }

    // Under the open string there is no fret to write.
    Note open = fretted(1, 0);
    open.effects.ornament = Ornament::Mordent;
    const Song low = guitar({{beatOf({open})}});
    CHECK(texts(bothViews(low), Role::Technique).empty());
    CHECK(glyphs(tabAlone(low), Role::Technique).size() == 1);
}

TEST_CASE("Symbols per view: the frets of close ornaments do not run into each other",
          "[notation][tab][symbols]") {
    std::vector<Beat> beats;
    for (int i = 0; i < 16; ++i) {
        Note note = fretted(1, 12);
        note.effects.ornament = Ornament::Turn;
        beats.push_back(beatOf({note}, NoteValue::Sixteenth));
    }
    const Song song = guitar({beats});
    for (const DisplayList& list : {tabAlone(song), bothViews(song)}) {
        const auto labels = texts(list, Role::Technique);
        for (std::size_t i = 1; i < labels.size(); ++i) {
            // "14 10" is over five digits wide.
            CHECK(labels[i].origin.x - labels[i - 1].origin.x > 2.5 * labels[i].size);
        }
    }
    CHECK_FALSE(texts(bothViews(song), Role::Technique).empty());
}
