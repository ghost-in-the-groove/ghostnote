// SPDX-License-Identifier: AGPL-3.0-or-later
// Clef changes from a measure on (ADR-0087).
#include <ghostnote/core/song.hpp>
#include <ghostnote/notation/display_list.hpp>
#include <ghostnote/notation/smufl.hpp>
#include <ghostnote/notation/staff_layout.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <iterator>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

using ghostnote::core::Beat;
using ghostnote::core::Clef;
using ghostnote::core::Duration;
using ghostnote::core::Instrument;
using ghostnote::core::KeyMode;
using ghostnote::core::KeySignature;
using ghostnote::core::Note;
using ghostnote::core::NoteValue;
using ghostnote::core::Ottava;
using ghostnote::core::Pitch;
using ghostnote::core::Song;
using ghostnote::core::Staff;
using ghostnote::core::Track;
using ghostnote::notation::CurveItem;
using ghostnote::notation::DisplayList;
using ghostnote::notation::EngravingFont;
using ghostnote::notation::Glyph;
using ghostnote::notation::GlyphItem;
using ghostnote::notation::layoutStaff;
using ghostnote::notation::LineItem;
using ghostnote::notation::Role;
using ghostnote::notation::StaffLayoutOptions;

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

// A treble staff of `measures` measures, each a whole note A3, the clef
// changing at the given measures.
Song staffOf(std::size_t measures, const std::vector<std::pair<std::size_t, Clef>>& changes) {
    Song song;
    song.appendMeasures(measures);
    song.addTrack(Track("Part", Instrument{.name = "Part"}, {Staff(Clef::Treble)}));
    for (std::size_t m = 0; m < measures; ++m) {
        song.track(0).staff(0).measure(m).voices[0].beats = {Beat{
            .duration = Duration(NoteValue::Whole), .notes = {Note{.pitch = *Pitch::parse("A3")}}}};
    }
    for (const auto& [m, clef] : changes) {
        song.track(0).staff(0).measure(m).clef = clef;
    }
    return song;
}

DisplayList layout(const Song& song, const StaffLayoutOptions& options = {}) {
    return layoutStaff(song, 0, 0, bravura(), options);
}

std::vector<GlyphItem> glyphs(const DisplayList& list, Role role) {
    std::vector<GlyphItem> found;
    std::ranges::copy_if(list.glyphs, std::back_inserter(found),
                         [role](const GlyphItem& item) { return item.role == role; });
    std::ranges::stable_sort(found, {}, [](const GlyphItem& item) { return item.origin.x; });
    return found;
}

std::vector<double> barlines(const DisplayList& list) {
    std::vector<double> xs;
    for (const LineItem& line : list.lines) {
        if (line.role == Role::Barline) {
            xs.push_back(line.from.x);
        }
    }
    std::ranges::sort(xs);
    return xs;
}

double right(const GlyphItem& item) {
    return item.origin.x + bravura().metrics(item.glyph).box.northEast.x * item.scale;
}

} // namespace

TEST_CASE("Clef changes: notes from the change on sit by the new clef",
          "[notation][layout][clef]") {
    // A3: two ledger lines under the treble staff, the top line of the bass staff.
    const DisplayList list = layout(staffOf(4, {{1, Clef::Bass}, {3, Clef::Treble}}));
    std::vector<double> ys;
    for (const GlyphItem& head : glyphs(list, Role::Notehead)) {
        ys.push_back(head.origin.y);
    }
    CHECK(ys == std::vector<double>{6.0, 0.0, 0.0, 6.0});
}

TEST_CASE("Clef changes: the new clef comes smaller before the barline of the measure before",
          "[notation][layout][clef]") {
    const DisplayList list = layout(staffOf(3, {{1, Clef::Bass}}));
    const std::vector<GlyphItem> clefs = glyphs(list, Role::Clef);
    REQUIRE(clefs.size() == 2);
    CHECK(clefs[0].glyph == Glyph::GClef);
    CHECK(clefs[0].scale == 1.0);
    CHECK(clefs[1].glyph == Glyph::FClef);
    CHECK(clefs[1].origin.y == 1.0);
    CHECK(clefs[1].scale < 1.0);
    CHECK(clefs[1].measure == 0);
    // After the first measure's note, clear of the barline closing it.
    const std::vector<GlyphItem> heads = glyphs(list, Role::Notehead);
    const std::vector<double> bars = barlines(list);
    REQUIRE(heads.size() == 3);
    REQUIRE_FALSE(bars.empty());
    CHECK(clefs[1].origin.x > heads[0].origin.x);
    CHECK(right(clefs[1]) < bars[0]);
    CHECK(bars[0] < heads[1].origin.x);

    // The measure makes room for it.
    const DisplayList plain = layout(staffOf(3, {}));
    CHECK(barlines(plain)[0] < bars[0]);
}

TEST_CASE("Clef changes: a line starts with the clef in force and the line before warns of it",
          "[notation][layout][clef]") {
    const Song song = staffOf(4, {{2, Clef::Bass}});
    // The line ending before the change shows it at its end.
    const DisplayList before = layout(song, {.firstMeasure = 0, .measureCount = 2});
    const std::vector<GlyphItem> ending = glyphs(before, Role::Clef);
    REQUIRE(ending.size() == 2);
    CHECK(ending[1].glyph == Glyph::FClef);
    CHECK(ending[1].measure == 1);

    // The next line starts in the bass clef, full size, its key signature on
    // the bass staff's lines (F3 on the second line from the top).
    Song keyed = song;
    for (std::size_t m = 0; m < keyed.measureCount(); ++m) {
        keyed.measureHeader(m).keySignature = KeySignature(1, KeyMode::Major);
    }
    const DisplayList after = layout(keyed, {.firstMeasure = 2, .measureCount = 2});
    const std::vector<GlyphItem> header = glyphs(after, Role::Clef);
    REQUIRE(header.size() == 1);
    CHECK(header[0].glyph == Glyph::FClef);
    CHECK(header[0].scale == 1.0);
    const std::vector<GlyphItem> sharps = glyphs(after, Role::KeySignature);
    REQUIRE(sharps.size() == 1);
    CHECK(sharps[0].origin.y == 1.0);
}

TEST_CASE("Clef changes: a change to the clef in force, or on a drum staff, draws nothing",
          "[notation][layout][clef]") {
    CHECK(glyphs(layout(staffOf(3, {{1, Clef::Treble}})), Role::Clef).size() == 1);

    Song drums = staffOf(3, {{1, Clef::Bass}});
    drums.track(0).staff(0).setClef(Clef::Percussion);
    CHECK(glyphs(layout(drums), Role::Clef).size() == 1);
}

TEST_CASE("Clef changes: a tie is kept across a change of clef or of octave line",
          "[notation][layout][clef]") {
    const auto ties = [](const Song& song) {
        std::vector<CurveItem> found;
        std::ranges::copy_if(layout(song).curves, std::back_inserter(found),
                             [](const CurveItem& curve) { return curve.role == Role::Tie; });
        return found;
    };
    const auto tied = [](Song song) {
        song.track(0).staff(0).measure(1).voices[0].beats[0].notes[0].effects.tiedFromPrevious =
            true;
        return song;
    };
    Song octave = tied(staffOf(2, {}));
    octave.track(0).staff(0).measure(1).voices[0].beats[0].effects.ottava = Ottava::Alta;
    for (const Song& song : {tied(staffOf(2, {})), tied(staffOf(2, {{1, Clef::Bass}})), octave}) {
        const std::vector<CurveItem> arcs = ties(song);
        const std::vector<GlyphItem> heads = glyphs(layout(song), Role::Notehead);
        REQUIRE(arcs.size() == 1);
        REQUIRE(heads.size() == 2);
        // From the one notehead to the other, however far apart they are written.
        CHECK(std::abs(arcs[0].from.y - heads[0].origin.y) < 1.0);
        CHECK(std::abs(arcs[0].to.y - heads[1].origin.y) < 1.0);
    }
    // A tie to another key on the same line continues nothing: no arc, and the
    // note shows its sharp.
    Song sharp = tied(staffOf(2, {}));
    sharp.track(0).staff(0).measure(1).voices[0].beats[0].notes[0].pitch = *Pitch::parse("A#3");
    CHECK(ties(sharp).empty());
    CHECK(glyphs(layout(sharp), Role::Accidental).size() == 1);
}
