// SPDX-License-Identifier: AGPL-3.0-or-later
// The drawings a reader chooses for a guitar's symbols, and the heights their
// marks share over a tablature (ADR-0476).
#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tuning.hpp>
#include <ghostnote/notation/display_list.hpp>
#include <ghostnote/notation/smufl.hpp>
#include <ghostnote/notation/staff_layout.hpp>
#include <ghostnote/notation/symbol_drawings.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using Catch::Matchers::WithinAbs;
using ghostnote::core::Beat;
using ghostnote::core::BendCurve;
using ghostnote::core::Clef;
using ghostnote::core::Duration;
using ghostnote::core::FretPosition;
using ghostnote::core::Instrument;
using ghostnote::core::Note;
using ghostnote::core::NoteValue;
using ghostnote::core::Ornament;
using ghostnote::core::PickStroke;
using ghostnote::core::Pitch;
using ghostnote::core::SlideOut;
using ghostnote::core::Song;
using ghostnote::core::Staff;
using ghostnote::core::Track;
using ghostnote::core::Tuning;
using ghostnote::core::Vibrato;
using ghostnote::notation::BendDrawing;
using ghostnote::notation::CurveItem;
using ghostnote::notation::DisplayList;
using ghostnote::notation::EngravingFont;
using ghostnote::notation::Glyph;
using ghostnote::notation::GlyphItem;
using ghostnote::notation::kSymbolChoices;
using ghostnote::notation::layoutSystem;
using ghostnote::notation::LegatoDrawing;
using ghostnote::notation::LetRingDrawing;
using ghostnote::notation::LineItem;
using ghostnote::notation::OrnamentDrawing;
using ghostnote::notation::PalmMuteDrawing;
using ghostnote::notation::PolygonItem;
using ghostnote::notation::Role;
using ghostnote::notation::SlideDrawing;
using ghostnote::notation::StaffSelection;
using ghostnote::notation::StaffView;
using ghostnote::notation::StrokeDrawing;
using ghostnote::notation::SymbolChoice;
using ghostnote::notation::SymbolDrawings;
using ghostnote::notation::TextItem;
using ghostnote::notation::textWidth;
using ghostnote::notation::TieDrawing;
using ghostnote::notation::VibratoDrawing;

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

Song guitar(std::vector<Beat> beats) {
    Song song;
    song.appendMeasures(1);
    song.addTrack(Track("Guitar",
                        Instrument{.name = "Guitar",
                                   .kind = ghostnote::core::InstrumentKind::Fretted,
                                   .midiProgram = 25,
                                   .writtenOffset = 12},
                        {Staff(Clef::Treble8vb, Tuning::standardGuitar())}));
    song.track(0).staff(0).measure(0).voices[0].beats = std::move(beats);
    return song;
}

DisplayList tab(const Song& song, const SymbolDrawings& drawings = {}) {
    const StaffSelection selection{.view = StaffView::Tablature, .drawings = drawings};
    return layoutSystem(song, std::span(&selection, 1), bravura());
}

template <class Item>
std::vector<Item> byRole(const std::vector<Item>& items, Role role) {
    std::vector<Item> found;
    std::ranges::copy_if(items, std::back_inserter(found),
                         [role](const Item& item) { return item.role == role; });
    return found;
}

std::vector<std::string> contents(const std::vector<TextItem>& items) {
    std::vector<std::string> found;
    std::ranges::transform(items, std::back_inserter(found), &TextItem::text);
    return found;
}

// The tips of the arrows that point up, from left to right.
std::vector<double> tips(const DisplayList& list) {
    auto arrows = byRole(list.polygons, Role::Bend);
    std::ranges::stable_sort(arrows, {}, [](const PolygonItem& item) { return item.points[0].x; });
    std::vector<double> found;
    for (const PolygonItem& arrow : arrows) {
        if (arrow.points[0].y < arrow.points[1].y) {
            found.push_back(arrow.points[0].y);
        }
    }
    return found;
}

constexpr double kStringSpace = 1.5;

} // namespace

TEST_CASE("Symbol drawings: every choice reads back from its text", "[notation][symbols]") {
    CHECK(SymbolDrawings{}.toString().empty());
    CHECK(SymbolDrawings::parse("") == SymbolDrawings{});
    for (const SymbolChoice& choice : kSymbolChoices) {
        REQUIRE(choice.drawings().size() >= 2); // a symbol with one drawing is no choice
        CHECK(SymbolDrawings{}.chosen(choice.symbol) == choice.drawings().front());
        for (const std::string_view name : choice.drawings()) {
            SymbolDrawings drawings;
            REQUIRE(drawings.choose(choice.symbol, name));
            CHECK(drawings.chosen(choice.symbol) == name);
            CHECK(SymbolDrawings::parse(drawings.toString()) == drawings);
            CHECK((drawings == SymbolDrawings{}) == (name == choice.drawings().front()));
        }
    }
    const SymbolDrawings several{.vibrato = VibratoDrawing::Above,
                                 .palmMute = PalmMuteDrawing::Sleeve};
    CHECK(several.toString() == "vibrato=above,palm-mute=sleeve");
    CHECK(SymbolDrawings::parse("palm-mute=sleeve,vibrato=above") == several);

    for (const std::string_view wrong :
         {"vibrato", "vibrato=", "vibrato=loud", "loud=string", "vibrato=above;bend=level", ","}) {
        CHECK_FALSE(SymbolDrawings::parse(wrong).has_value());
    }
    SymbolDrawings unchanged = several;
    CHECK_FALSE(unchanged.choose("vibrato", "sleeve"));
    CHECK_FALSE(unchanged.choose("whammy", "bar"));
    CHECK(unchanged == several);
    CHECK(several.chosen("whammy").empty());
}

TEST_CASE("Symbol drawings: a vibrato waves its string, or goes over the staff",
          "[notation][tab][symbols]") {
    Note shaken = fretted(3, 7);
    shaken.effects.vibrato = Vibrato::Slight;
    const auto waveY = [](const DisplayList& list) {
        const auto waves = byRole(list.curves, Role::Vibrato);
        REQUIRE_FALSE(waves.empty());
        CHECK(std::ranges::all_of(
            waves, [&](const CurveItem& wave) { return wave.from.y == waves.front().from.y; }));
        return waves.front().from.y;
    };
    const double onString = 2 * kStringSpace;
    CHECK_THAT(waveY(tab(guitar({beatOf({shaken}, NoteValue::Half), beatOf({fretted(3, 5)})}))),
               WithinAbs(onString, 1e-9));
    CHECK(waveY(tab(guitar({beatOf({shaken}, NoteValue::Half)}),
                    {.vibrato = VibratoDrawing::Above})) < 0.0);

    // No room beside a short note, or something else leaves from it: over the
    // staff too.
    CHECK(waveY(tab(guitar({beatOf({shaken}, NoteValue::ThirtySecond),
                            beatOf({fretted(3, 5)}, NoteValue::ThirtySecond)}))) < 0.0);
    Note bent = shaken;
    bent.effects.bend = BendCurve::bend(200);
    CHECK(waveY(tab(guitar({beatOf({bent}, NoteValue::Half)}))) < 0.0);
    Note slid = shaken;
    slid.effects.slideOut = SlideOut::Shift;
    CHECK(waveY(tab(guitar({beatOf({slid}, NoteValue::Half), beatOf({fretted(3, 9)})}))) < 0.0);
    Note pulled = fretted(3, 5);
    pulled.effects.legatoFromPrevious = true;
    CHECK(waveY(tab(guitar({beatOf({shaken}, NoteValue::Half), beatOf({pulled})}))) < 0.0);

    // Each note of a chord that has it waves.
    Note other = fretted(2, 8);
    other.effects.vibrato = Vibrato::Slight;
    const DisplayList chord = tab(guitar({beatOf({shaken, other}, NoteValue::Half)}));
    std::vector<double> heights;
    for (const CurveItem& wave : byRole(chord.curves, Role::Vibrato)) {
        if (std::ranges::find(heights, wave.from.y) == heights.end()) {
            heights.push_back(wave.from.y);
        }
    }
    CHECK(heights.size() == 2);
}

TEST_CASE("Symbol drawings: bends by height or level", "[notation][tab][symbols]") {
    Note half = fretted(3, 7);
    half.effects.bend = BendCurve::bend(100);
    Note full = fretted(3, 7);
    full.effects.bend = BendCurve::bend(200);
    const Song song = guitar({beatOf({half}), beatOf({full})});
    const auto byHeight = tips(tab(song));
    REQUIRE(byHeight.size() == 2);
    CHECK(byHeight[1] < byHeight[0] - 0.5);
    const auto level = tips(tab(song, {.bend = BendDrawing::Level}));
    REQUIRE(level.size() == 2);
    CHECK_THAT(level[1], WithinAbs(level[0], 1e-9));
}

TEST_CASE("Symbol drawings: hammer-ons, ties, ornaments and strokes", "[notation][tab][symbols]") {
    Note hammered = fretted(3, 7);
    hammered.effects.legatoFromPrevious = true;
    const Song legato = guitar({beatOf({fretted(3, 5)}), beatOf({hammered})});
    CHECK(contents(byRole(tab(legato).texts, Role::Slur)) == std::vector<std::string>{"h"});
    const DisplayList arcAlone = tab(legato, {.legato = LegatoDrawing::Arc});
    CHECK(byRole(arcAlone.texts, Role::Slur).empty());
    CHECK(byRole(arcAlone.curves, Role::Slur).size() == 1);

    Note tied = fretted(3, 5);
    tied.effects.tiedFromPrevious = true;
    const Song held = guitar({beatOf({fretted(3, 5)}), beatOf({tied})});
    CHECK(byRole(tab(held).texts, Role::FretNumber).size() == 2);
    const DisplayList tieAlone = tab(held, {.tie = TieDrawing::Arc});
    CHECK(byRole(tieAlone.texts, Role::FretNumber).size() == 1);
    CHECK(byRole(tieAlone.curves, Role::Tie).size() == 1);

    Note ornamented = fretted(1, 5);
    ornamented.effects.ornament = Ornament::Turn;
    const Song turned = guitar({beatOf({ornamented})});
    CHECK(contents(byRole(tab(turned).texts, Role::Ornament)) == std::vector<std::string>{"7 3"});
    const DisplayList sign = tab(turned, {.ornament = OrnamentDrawing::Sign});
    CHECK(byRole(sign.texts, Role::Ornament).empty());
    CHECK(byRole(sign.glyphs, Role::Ornament).size() == 1);

    Beat picked = beatOf({fretted(3, 5)});
    picked.effects.pickStroke = PickStroke::Down;
    const auto stroke = [&](StrokeDrawing drawing) {
        return byRole(tab(guitar({picked}), {.stroke = drawing}).glyphs, Role::Stroke).at(0).glyph;
    };
    CHECK(stroke(StrokeDrawing::Signs) == Glyph::StringsDownBow);
    CHECK(stroke(StrokeDrawing::Arrows) == Glyph::ArrowBlackDown);
}

TEST_CASE("A tie that continues nothing is written as the note struck, on both staves",
          "[notation][tab][symbols]") {
    // ADR-0394: after a measure left short, the next note starts anew.
    const auto tiedAfter = [](std::size_t quarters) {
        Song song = guitar(std::vector<Beat>(quarters, beatOf({fretted(3, 5)})));
        song.appendMeasures(1);
        Note tied = fretted(3, 5);
        tied.effects.tiedFromPrevious = true;
        song.track(0).staff(0).measure(1).voices[0].beats = {beatOf({tied}, NoteValue::Whole)};
        return song;
    };
    const StaffSelection standard{.view = StaffView::Standard};
    for (const std::size_t quarters : {std::size_t{4}, std::size_t{3}}) {
        CAPTURE(quarters);
        const Song song = tiedAfter(quarters);
        const std::size_t ties = quarters == 4 ? 1 : 0;
        const DisplayList arcs = tab(song, {.tie = TieDrawing::Arc});
        CHECK(byRole(arcs.curves, Role::Tie).size() == ties);
        CHECK(byRole(arcs.texts, Role::FretNumber).size() == quarters + 1 - ties);
        const DisplayList staff = layoutSystem(song, std::span(&standard, 1), bravura());
        CHECK(byRole(staff.curves, Role::Tie).size() == ties);
    }
}

TEST_CASE("Symbol drawings: letters and slides over the end of a measure keep its barline clear",
          "[notation][tab][symbols]") {
    const auto across = [](const Note& from, const Note& to) {
        Song song = guitar({beatOf({fretted(1, 3)}), beatOf({fretted(1, 3)}),
                            beatOf({fretted(1, 3)}), beatOf({from})});
        song.appendMeasures(1);
        song.track(0).staff(0).measure(1).voices[0].beats = {beatOf({to}, NoteValue::Whole)};
        return tab(song);
    };
    // The barline between the measures: the first after the last number of the first.
    const auto barlineOf = [](const DisplayList& list) {
        const double after = byRole(list.texts, Role::FretNumber).at(3).origin.x;
        double x = list.width;
        for (const LineItem& line : byRole(list.lines, Role::Barline)) {
            if (line.from.x > after) {
                x = std::min(x, line.from.x);
            }
        }
        return x;
    };
    const auto keepsClear = [&](const DisplayList& list, Role role) {
        const double barline = barlineOf(list);
        const auto texts = byRole(list.texts, role);
        REQUIRE_FALSE(texts.empty());
        for (const TextItem& text : texts) {
            CAPTURE(text.text, text.origin.x, barline);
            const double half = textWidth(text) / 2;
            CHECK((text.origin.x + half < barline - 0.08 || text.origin.x - half > barline + 0.08));
        }
    };

    Note hammered = fretted(3, 7);
    hammered.effects.legatoFromPrevious = true;
    const DisplayList legato = across(fretted(3, 5), hammered);
    CHECK(contents(byRole(legato.texts, Role::Slur)) == std::vector<std::string>{"h"});
    keepsClear(legato, Role::Slur);

    Note sliding = fretted(1, 5);
    sliding.effects.slideOut = SlideOut::Shift;
    const DisplayList slide = across(sliding, fretted(1, 9));
    CHECK(byRole(slide.curves, Role::Slide).size() + byRole(slide.lines, Role::Slide).size() == 1);
    keepsClear(slide, Role::Slide);
}

TEST_CASE("Symbol drawings: slides into and out of a note, straight or curved",
          "[notation][tab][symbols]") {
    Note off = fretted(3, 7);
    off.effects.slideOut = SlideOut::Downwards;
    const Song song = guitar({beatOf({off})});
    const auto slide = [&](SlideDrawing drawing) {
        const auto curves = byRole(tab(song, {.slide = drawing}).curves, Role::Slide);
        REQUIRE(curves.size() == 1);
        return curves[0];
    };
    const CurveItem straight = slide(SlideDrawing::Straight);
    CHECK(straight.from.y < 2 * kStringSpace); // across the string
    CHECK(straight.to.y > 2 * kStringSpace);
    const CurveItem curved = slide(SlideDrawing::Curved);
    CHECK_THAT(curved.from.y, WithinAbs(2 * kStringSpace, 1e-9)); // leaving it
    CHECK(curved.to.y > 2 * kStringSpace);
}

TEST_CASE("Symbol drawings: palm mutes and notes that ring", "[notation][tab][symbols]") {
    Note muted = fretted(6, 0);
    muted.effects.palmMute = true;
    const Song chug = guitar({beatOf({muted}), beatOf({muted}), beatOf({fretted(6, 3)})});
    const auto lines = [&](PalmMuteDrawing drawing) {
        return byRole(tab(chug, {.palmMute = drawing}).lines, Role::PalmMute);
    };
    const auto bar = lines(PalmMuteDrawing::Bar);
    REQUIRE(bar.size() == 1);
    CHECK(bar[0].dash == 0.0);
    CHECK(bar[0].to.y < 0.0);
    const auto dashes = lines(PalmMuteDrawing::Dashes); // and the hook that ends them
    CHECK(std::ranges::count_if(dashes, [](const LineItem& line) { return line.dash > 0.0; }) == 1);
    CHECK(dashes.size() == 2);
    // The sleeve goes round the numbers, either side of their string.
    const auto sleeve = lines(PalmMuteDrawing::Sleeve);
    REQUIRE(sleeve.size() == 2);
    const double string = 5 * kStringSpace;
    CHECK(sleeve[0].from.y < string);
    CHECK(sleeve[1].from.y > string);
    for (const PalmMuteDrawing drawing :
         {PalmMuteDrawing::Bar, PalmMuteDrawing::Dashes, PalmMuteDrawing::Sleeve}) {
        const DisplayList list = tab(chug, {.palmMute = drawing});
        const auto labels = byRole(list.texts, Role::PalmMute);
        REQUIRE(contents(labels) == std::vector<std::string>{"P.M."});
        // Before its bar, and over the first note when a sleeve goes round it.
        const double start = sleeve[0].from.x;
        if (drawing == PalmMuteDrawing::Sleeve) {
            CHECK(labels[0].origin.x > start - 1.0);
            CHECK(labels[0].origin.x < start + 1.0);
        } else {
            CHECK(labels[0].origin.x < start);
        }
    }

    Note ringing = fretted(3, 0);
    ringing.effects.letRing = true;
    const Song arpeggio = guitar({beatOf({ringing}), beatOf({fretted(2, 1)})});
    const DisplayList line = tab(arpeggio);
    CHECK(contents(byRole(line.texts, Role::LetRing)) == std::vector<std::string>{"let ring"});
    const DisplayList arcs = tab(arpeggio, {.letRing = LetRingDrawing::Arcs});
    CHECK(byRole(arcs.texts, Role::LetRing).empty());
    const auto open = byRole(arcs.curves, Role::LetRing);
    REQUIRE(open.size() == 1);
    CHECK(open[0].from.y > 2 * kStringSpace); // under its own string
}

TEST_CASE("Technique rows: marks that do not meet share a height", "[notation][tab][symbols]") {
    Note muted = fretted(6, 0);
    muted.effects.palmMute = true;
    Note ringing = fretted(3, 0);
    ringing.effects.letRing = true;
    const auto rows = [](const Song& song) {
        const DisplayList list = tab(song);
        const auto mute = byRole(list.texts, Role::PalmMute);
        const auto ring = byRole(list.texts, Role::LetRing);
        REQUIRE((mute.size() == 1 && ring.size() == 1));
        return std::pair(mute[0].origin.y, ring[0].origin.y);
    };
    // One after the other, with a beat between them: one height.
    const auto apart = rows(guitar(
        {beatOf({muted}), beatOf({fretted(6, 3)}), beatOf({fretted(6, 3)}), beatOf({ringing})}));
    CHECK(std::abs(apart.first - apart.second) < 0.3);
    // Together: one over the other.
    Note both = muted;
    both.effects.letRing = true;
    const auto together = rows(guitar({beatOf({both}), beatOf({both}), beatOf({both})}));
    CHECK(together.second < together.first - 1.4);
}

TEST_CASE("Symbol drawings: the strokes a playing style decides show when asked for",
          "[notation][tab][symbols]") {
    using ghostnote::core::Finger;
    using ghostnote::core::PlayingStyle;
    const SymbolDrawings shown{.playedStrokes = true};
    const auto glyphs = [](const DisplayList& list) {
        std::vector<Glyph> found;
        for (const GlyphItem& item : byRole(list.glyphs, Role::PlayedStroke)) {
            found.push_back(item.glyph);
        }
        return found;
    };
    const auto eighths = [] {
        return std::vector<Beat>(4, beatOf({fretted(5, 2)}, NoteValue::Eighth));
    };

    // Down on the beat and up in between: the usual way of a guitar.
    Song song = guitar(eighths());
    CHECK(glyphs(tab(song)).empty());
    CHECK(glyphs(tab(song, shown)) == std::vector{Glyph::StringsDownBow, Glyph::StringsUpBow,
                                                  Glyph::StringsDownBow, Glyph::StringsUpBow});
    song.track(0).setPlayingStyle(PlayingStyle::PickDown);
    CHECK(glyphs(tab(song, shown)) == std::vector(4, Glyph::StringsDownBow));

    // One written stands in its own ink, and a joined note has none.
    auto& beats = song.track(0).staff(0).measure(0).voices[0].beats;
    beats[1].effects.pickStroke = PickStroke::Up;
    beats[3].notes[0].effects.legatoFromPrevious = true;
    const DisplayList written = tab(song, shown);
    CHECK(glyphs(written) == std::vector(2, Glyph::StringsDownBow));
    CHECK(byRole(written.glyphs, Role::Stroke).size() == 1);

    // Fingers go by their letters, the lowest string's first, but for the one written.
    song = guitar({beatOf({fretted(1, 0), fretted(2, 1), fretted(5, 3)})});
    song.track(0).setPlayingStyle(PlayingStyle::Fingers);
    CHECK(contents(byRole(tab(song, shown).texts, Role::PlayedStroke)) ==
          std::vector<std::string>{"pma"});
    song.track(0).staff(0).measure(0).voices[0].beats[0].notes[1].effects.pluck = Finger::Index;
    CHECK(contents(byRole(tab(song, shown).texts, Role::PlayedStroke)) ==
          std::vector<std::string>{"pa"});
}
