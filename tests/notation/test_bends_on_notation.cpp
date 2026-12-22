// SPDX-License-Identifier: AGPL-3.0-or-later
// Bends on standard notation: the note each one goes to, small, and the marks of
// a guitar's techniques over a staff no tablature is under (ADR-0476).
#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/signature.hpp>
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
#include <string>
#include <utility>
#include <vector>

using Catch::Matchers::WithinAbs;
using ghostnote::core::Beat;
using ghostnote::core::BendCurve;
using ghostnote::core::Clef;
using ghostnote::core::Duration;
using ghostnote::core::FretPosition;
using ghostnote::core::HarmonicKind;
using ghostnote::core::Instrument;
using ghostnote::core::KeySignature;
using ghostnote::core::Note;
using ghostnote::core::NoteValue;
using ghostnote::core::Pitch;
using ghostnote::core::Song;
using ghostnote::core::Staff;
using ghostnote::core::Track;
using ghostnote::core::Tuning;
using ghostnote::core::Vibrato;
using ghostnote::notation::CurveItem;
using ghostnote::notation::DisplayList;
using ghostnote::notation::EngravingFont;
using ghostnote::notation::Glyph;
using ghostnote::notation::GlyphItem;
using ghostnote::notation::layoutSystem;
using ghostnote::notation::LetRingDrawing;
using ghostnote::notation::PalmMuteDrawing;
using ghostnote::notation::Role;
using ghostnote::notation::StaffSelection;
using ghostnote::notation::StaffView;
using ghostnote::notation::SymbolDrawings;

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

Note fretted(int string, int fret, BendCurve bend = {}) {
    Note note{.pitch = Pitch::fromMidi(Tuning::standardGuitar().midiAt(string, fret)),
              .position = FretPosition{.string = static_cast<std::int8_t>(string),
                                       .fret = static_cast<std::int8_t>(fret)}};
    note.effects.bend = std::move(bend);
    return note;
}

Beat beatOf(std::vector<Note> notes, NoteValue value = NoteValue::Quarter) {
    return Beat{.duration = Duration(value), .notes = std::move(notes)};
}

Song guitar(std::vector<Beat> beats, KeySignature key = {}) {
    Song song;
    song.appendMeasures(1);
    song.addTrack(Track("Guitar",
                        Instrument{.name = "Guitar", .midiProgram = 25, .writtenOffset = 12},
                        {Staff(Clef::Treble8vb, Tuning::standardGuitar())}));
    song.measureHeader(0).keySignature = key;
    song.track(0).staff(0).measure(0).voices[0].beats = std::move(beats);
    return song;
}

DisplayList notation(const Song& song, const SymbolDrawings& drawings = {}) {
    const StaffSelection staff{.view = StaffView::Standard, .drawings = drawings};
    return layoutSystem(song, {&staff, 1}, bravura());
}

DisplayList bothViews(const Song& song) {
    const std::vector<StaffSelection> staves{{.view = StaffView::Standard},
                                             {.view = StaffView::Tablature}};
    return layoutSystem(song, staves, bravura());
}

template <typename Item>
std::vector<Item> byRole(const std::vector<Item>& items, Role role) {
    std::vector<Item> found;
    std::ranges::copy_if(items, std::back_inserter(found),
                         [role](const Item& item) { return item.role == role; });
    return found;
}

// The small notes of the bends, from left to right, without their accidentals.
std::vector<GlyphItem> reached(const DisplayList& list) {
    std::vector<GlyphItem> notes = byRole(list.glyphs, Role::Bend);
    std::erase_if(notes, [](const GlyphItem& item) { return item.glyph != Glyph::NoteheadBlack; });
    std::ranges::sort(notes, {}, [](const GlyphItem& item) { return item.origin.x; });
    return notes;
}

std::vector<Glyph> accidentals(const DisplayList& list) {
    std::vector<Glyph> found;
    for (const GlyphItem& item : byRole(list.glyphs, Role::Bend)) {
        if (item.glyph != Glyph::NoteheadBlack) {
            found.push_back(item.glyph);
        }
    }
    return found;
}

} // namespace

TEST_CASE("Bends on notation: a small note says where the string goes", "[notation][bends]") {
    // G up a tone: an A, a step higher, with the arc of the bend to it.
    const Song song =
        guitar({beatOf({fretted(2, 8, BendCurve::bend(200))}), beatOf({fretted(2, 8)})});
    const DisplayList list = notation(song);
    const auto struck = byRole(list.glyphs, Role::Notehead);
    REQUIRE(struck.size() == 2);
    const auto notes = reached(list);
    REQUIRE(notes.size() == 1);
    CHECK(notes[0].scale < 1.0);
    CHECK_THAT(notes[0].origin.y, WithinAbs(struck[0].origin.y - 0.5, 1e-9));
    CHECK(notes[0].origin.x > struck[0].origin.x + 1.2);
    CHECK(notes[0].origin.x + 0.9 < struck[1].origin.x); // the next note makes room
    CHECK(accidentals(list).empty());
    const auto arcs = byRole(list.curves, Role::Bend);
    REQUIRE(arcs.size() == 1);
    CHECK(arcs[0].from.x > struck[0].origin.x);
    CHECK(arcs[0].to.x > notes[0].origin.x);

    // A bend is written on the notation and on the tablature, each its way.
    CHECK(reached(bothViews(song)).size() == 1);
    // Without bends, nothing of the kind.
    CHECK(byRole(notation(guitar({beatOf({fretted(2, 8)})})).glyphs, Role::Bend).empty());
}

TEST_CASE("Bends on notation: a release comes back and a prebend is struck there",
          "[notation][bends]") {
    const auto of = [](BendCurve bend) {
        return notation(guitar({beatOf({fretted(2, 8, std::move(bend))})}));
    };
    const DisplayList release = of(BendCurve::bendRelease(200));
    const double written = byRole(release.glyphs, Role::Notehead)[0].origin.y;
    const auto notes = reached(release);
    REQUIRE(notes.size() == 2);
    CHECK_THAT(notes[0].origin.y, WithinAbs(written - 0.5, 1e-9));
    CHECK_THAT(notes[1].origin.y, WithinAbs(written, 1e-9));
    CHECK(byRole(release.curves, Role::Bend).size() == 2);

    // The string is bent before it is struck: no arc leads to its note.
    CHECK(reached(of(BendCurve::preBend(200))).size() == 1);
    CHECK(byRole(of(BendCurve::preBend(200)).curves, Role::Bend).empty());
    CHECK(reached(of(BendCurve::preBendRelease(200))).size() == 2);
    CHECK(byRole(of(BendCurve::preBendRelease(200)).curves, Role::Bend).size() == 1);
}

TEST_CASE("Bends on notation: the note is spelled in the key", "[notation][bends]") {
    const auto of = [](int fret, int cents, int fifths) {
        return notation(guitar({beatOf({fretted(2, fret, BendCurve::bend(cents))})},
                               KeySignature(fifths, KeySignature{}.mode())));
    };
    const auto steps = [](const DisplayList& list) {
        return (byRole(list.glyphs, Role::Notehead)[0].origin.y - reached(list)[0].origin.y) / 0.5;
    };
    // E up a tone is F sharp, and in G major needs no sign.
    CHECK_THAT(steps(of(5, 200, 0)), WithinAbs(1.0, 1e-9));
    CHECK(accidentals(of(5, 200, 0)) == std::vector{Glyph::AccidentalSharp});
    CHECK(accidentals(of(5, 200, 1)).empty());
    // E up a half step is F.
    CHECK_THAT(steps(of(5, 100, 0)), WithinAbs(1.0, 1e-9));
    CHECK(accidentals(of(5, 100, 0)).empty());
    // C up a half step is C sharp, or D flat in a key of flats.
    CHECK_THAT(steps(of(13, 100, 0)), WithinAbs(0.0, 1e-9));
    CHECK(accidentals(of(13, 100, 0)) == std::vector{Glyph::AccidentalSharp});
    CHECK_THAT(steps(of(13, 100, -4)), WithinAbs(1.0, 1e-9));
    CHECK(accidentals(of(13, 100, -4)).empty());
    // Back from C sharp to C, the natural is written.
    const DisplayList back =
        notation(guitar({beatOf({fretted(2, 13, BendCurve::bendRelease(100))})}));
    CHECK(accidentals(back) == std::vector{Glyph::AccidentalSharp, Glyph::AccidentalNatural});
}

TEST_CASE("Bends on notation: a quarter tone is a figure", "[notation][bends]") {
    const Song song = guitar({beatOf({fretted(2, 8, BendCurve::bend(50))})});
    const DisplayList alone = notation(song);
    CHECK(reached(alone).empty());
    const auto figures = byRole(alone.texts, Role::Bend);
    REQUIRE(figures.size() == 1);
    CHECK(figures[0].text == "\u00bc");
    CHECK(figures[0].origin.y < 0.0);
    // The tablature under it says so already.
    CHECK(byRole(bothViews(song).texts, Role::Bend).size() == 1);
}

TEST_CASE("Bends on notation: two bent notes, a tie after them", "[notation][bends]") {
    Note held = fretted(2, 8);
    held.effects.tiedFromPrevious = true;
    const DisplayList list = notation(guitar(
        {beatOf({fretted(2, 8, BendCurve::bend(200)), fretted(3, 7)}), beatOf({held}),
         beatOf({fretted(1, 5, BendCurve::bend(100)), fretted(3, 7, BendCurve::bend(200))})}));
    CHECK(reached(list).size() == 3);
    const auto ties = byRole(list.curves, Role::Tie);
    REQUIRE(ties.size() == 1);
    CHECK(ties[0].from.x > reached(list)[0].origin.x + 0.7); // after the small note
}

TEST_CASE("Technique marks on notation alone share the heights of a tablature's",
          "[notation][bends]") {
    Note muted = fretted(6, 0);
    muted.effects.palmMute = true;
    Note waving = fretted(3, 7);
    waving.effects.vibrato = Vibrato::Slight;
    Note pinched = fretted(4, 5);
    pinched.effects.harmonic.kind = HarmonicKind::Pinch;
    const Song song =
        guitar({beatOf({muted}), beatOf({fretted(5, 2)}), beatOf({pinched}), beatOf({waving})});
    const DisplayList list = notation(song);
    const auto mute = byRole(list.texts, Role::PalmMute);
    const auto pinch = byRole(list.texts, Role::Harmonic);
    REQUIRE((mute.size() == 1 && pinch.size() == 1));
    CHECK(mute[0].text == "P.M.");
    CHECK(pinch[0].text == "P.H.");
    // They do not meet, so they are on the lowest height, each on its baseline.
    CHECK(std::abs(mute[0].origin.y - pinch[0].origin.y) < 0.3);
    // The wave has no string here: it is over the staff.
    const auto waves = byRole(list.curves, Role::Vibrato);
    REQUIRE_FALSE(waves.empty());
    CHECK(std::ranges::all_of(waves, [](const CurveItem& wave) { return wave.from.y < 0.0; }));
    // A sleeve goes round numbers and an open arc under them: a bar and a line.
    const auto lines = [&](const SymbolDrawings& drawings) {
        return byRole(notation(song, drawings).lines, Role::PalmMute).size();
    };
    CHECK(lines({.palmMute = PalmMuteDrawing::Sleeve}) == lines({}));
    Note ringing = fretted(3, 0);
    ringing.effects.letRing = true;
    const DisplayList open = notation(guitar({beatOf({ringing}), beatOf({fretted(2, 1)})}),
                                      {.letRing = LetRingDrawing::Arcs});
    CHECK(byRole(open.texts, Role::LetRing).size() == 1);
    // Nothing of it with a tablature under the staff, which has them.
    CHECK(byRole(bothViews(song).texts, Role::PalmMute).front().origin.y > 4.0);
}
