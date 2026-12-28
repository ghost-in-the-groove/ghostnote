// SPDX-License-Identifier: AGPL-3.0-or-later
// A tuning change drawn above the staff where it starts (ADR-0201).
#include <ghostnote/core/measure.hpp>
#include <ghostnote/core/shared_value.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tuning.hpp>
#include <ghostnote/notation/display_list.hpp>
#include <ghostnote/notation/smufl.hpp>
#include <ghostnote/notation/staff_layout.hpp>

#include "../common/bravura.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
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
using ghostnote::core::Pitch;
using ghostnote::core::SharedOptional;
using ghostnote::core::Song;
using ghostnote::core::Staff;
using ghostnote::core::Track;
using ghostnote::core::Tuning;
using ghostnote::notation::CurveItem;
using ghostnote::notation::DisplayList;
using ghostnote::notation::GlyphItem;
using ghostnote::notation::layoutSystem;
using ghostnote::notation::Role;
using ghostnote::notation::roleName;
using ghostnote::notation::StaffSelection;
using ghostnote::notation::StaffView;
using ghostnote::notation::TextAlign;
using ghostnote::notation::TextItem;
using ghostnote::test::bravura;

namespace {

constexpr double kEpsilon = 1e-9;

Tuning tuning(std::string_view text) {
    return Tuning::parse(text).value();
}

// A whole note of `pitch`, at the fret of `string` that plays it under
// `strings` when given.
Beat whole(std::string_view pitch, std::optional<int> string = std::nullopt,
           const Tuning& strings = Tuning::standardGuitar()) {
    Note note{.pitch = *Pitch::parse(pitch)};
    if (string) {
        note.position =
            FretPosition{.string = static_cast<std::int8_t>(*string),
                         .fret = static_cast<std::int8_t>(
                             note.pitch.midiNumber() - strings.openString(*string).midiNumber())};
    }
    return Beat{.duration = Duration(NoteValue::Whole), .notes = {note}};
}

// A guitar staff in standard tuning, a measure of each beat, retuned to
// `changes[m]` where one is given.
Song guitar(const std::vector<Beat>& measures,
            const std::vector<std::optional<Tuning>>& changes = {}) {
    Song song;
    song.appendMeasures(measures.size());
    song.addTrack(Track("Guitar", Instrument{.name = "Guitar", .midiProgram = 25},
                        {Staff(Clef::Treble8vb, Tuning::standardGuitar())}));
    for (std::size_t m = 0; m < measures.size(); ++m) {
        song.track(0).staff(0).measure(m).voices[0].beats = {measures[m]};
        if (m < changes.size() && changes[m]) {
            song.track(0).staff(0).measure(m).tuning = SharedOptional<Tuning>(*changes[m]);
        }
    }
    return song;
}

DisplayList layout(const Song& song, std::vector<StaffView> views = {StaffView::Standard}) {
    std::vector<StaffSelection> selection;
    for (const StaffView view : views) {
        selection.push_back(StaffSelection{.view = view});
    }
    return layoutSystem(song, selection, bravura());
}

std::vector<TextItem> texts(const DisplayList& list, Role role = Role::Tuning) {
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
    std::vector<std::string> out;
    for (const TextItem& item : items) {
        out.push_back(item.text);
    }
    return out;
}

std::vector<CurveItem> circles(const DisplayList& list) {
    std::vector<CurveItem> found;
    for (const CurveItem& item : list.curves) {
        if (item.role == Role::Tuning) {
            found.push_back(item);
        }
    }
    return found;
}

std::vector<GlyphItem> noteheads(const DisplayList& list) {
    std::vector<GlyphItem> found;
    for (const GlyphItem& item : list.glyphs) {
        if (item.role == Role::Notehead) {
            found.push_back(item);
        }
    }
    std::ranges::stable_sort(found, {}, [](const GlyphItem& item) { return item.origin.x; });
    return found;
}

double glyphTop(const GlyphItem& item) {
    return item.origin.y - bravura().metrics(item.glyph).box.northEast.y * item.scale;
}

struct Box {
    double left = 0.0;
    double top = 0.0;
    double right = 0.0;
    double bottom = 0.0;
};

// Round the control points: a Bézier curve stays inside their hull.
Box around(const std::vector<CurveItem>& curves) {
    Box box{.left = 1e9, .top = 1e9, .right = -1e9, .bottom = -1e9};
    for (const CurveItem& curve : curves) {
        for (const auto& point : {curve.from, curve.control1, curve.control2, curve.to}) {
            box.left = std::min(box.left, point.x);
            box.right = std::max(box.right, point.x);
            box.top = std::min(box.top, point.y);
            box.bottom = std::max(box.bottom, point.y);
        }
    }
    return box;
}

} // namespace

TEST_CASE("Tuning change: the retuned string's number in a circle and its new note",
          "[notation][layout][tuning]") {
    const Tuning dropD = tuning("D2 A2 D3 G3 B3 E4");
    const DisplayList list =
        layout(guitar({whole("A2", 6), whole("A2", 6, dropD)}, {std::nullopt, dropD}));
    const auto found = texts(list);
    REQUIRE(contents(found) == std::vector<std::string>{"6", "= D"});
    const auto ring = circles(list);
    REQUIRE(ring.size() == 4);
    for (const TextItem& item : found) {
        CHECK(item.measure == 1);
    }
    for (const CurveItem& curve : ring) {
        CHECK(curve.measure == 1);
        CHECK_THAT(curve.thickness, WithinAbs(curve.endThickness, kEpsilon));
    }
    // The circle closes, round the number, from the measure's first note on.
    CHECK(ring.front().from == ring.back().to);
    const Box box = around(ring);
    CHECK_THAT((box.left + box.right) / 2, WithinAbs(found[0].origin.x, kEpsilon));
    CHECK_THAT(box.right - box.left, WithinAbs(box.bottom - box.top, kEpsilon));
    CHECK(found[0].align == TextAlign::Centre);
    CHECK(found[1].align == TextAlign::Left);
    CHECK(found[1].origin.x > box.right);
    const auto heads = noteheads(list);
    REQUIRE(heads.size() == 2);
    CHECK_THAT(box.left, WithinAbs(heads[1].origin.x, kEpsilon));
    // Above the staff and the notes, inside the system.
    CHECK(box.bottom < 0.0);
    CHECK(box.bottom < glyphTop(heads[1]));
    CHECK(box.top >= list.top - kEpsilon);
    CHECK(roleName(Role::Tuning) == "tuning");

    // Without the change, nothing of the kind.
    const DisplayList plain = layout(guitar({whole("A2", 6), whole("A2", 6)}));
    CHECK(texts(plain).empty());
    CHECK(circles(plain).empty());
    CHECK(plain.top > list.top);
}

TEST_CASE("Tuning change: only the strings tuned to other notes, from the measure before",
          "[notation][layout][tuning]") {
    const Tuning openG = tuning("D2 G2 D3 G3 B3 D4");
    const Tuning standard = Tuning::standardGuitar();
    const DisplayList list =
        layout(guitar({whole("E4", 1), whole("D4", 1, openG), whole("E4", 1), whole("E4", 1)},
                      {std::nullopt, openG, standard, standard}));
    std::vector<std::string> second;
    std::vector<std::string> third;
    for (const TextItem& item : texts(list)) {
        CHECK(item.measure != 0);
        CHECK(item.measure != 3); // the same tuning again changes nothing
        (item.measure == 1 ? second : third).push_back(item.text);
    }
    CHECK(second == std::vector<std::string>{"6", "= D", "5", "= G", "1", "= D"});
    CHECK(third == std::vector<std::string>{"6", "= E", "5", "= A", "1", "= E"});
    CHECK(circles(list).size() == 4 * 6);
}

TEST_CASE("Tuning change: lower than a text on the same beat", "[notation][layout][tuning]") {
    const Tuning dropD = tuning("D2 A2 D3 G3 B3 E4");
    Beat texted = whole("A2", 6, dropD);
    texted.text = SharedOptional<std::string>(std::string("let ring"));
    const DisplayList list = layout(guitar({whole("A2", 6), texted}, {std::nullopt, dropD}));
    const auto text = texts(list, Role::BeatText);
    REQUIRE(text.size() == 1);
    const Box box = around(circles(list));
    CHECK(text[0].origin.y + 0.21 * text[0].size <= box.top);
    CHECK(text[0].origin.y - 0.75 * text[0].size >= list.top - kEpsilon);
}

TEST_CASE("Tuning change: drawn once over standard notation and tablature, on tablature alone",
          "[notation][layout][tuning]") {
    const Tuning dropD = tuning("D2 A2 D3 G3 B3 E4");
    const Song song = guitar({whole("A2", 6), whole("A2", 6, dropD)}, {std::nullopt, dropD});
    const DisplayList both = layout(song, {StaffView::Standard, StaffView::Tablature});
    CHECK(contents(texts(both)) == std::vector<std::string>{"6", "= D"});
    CHECK(circles(both).size() == 4);
    const DisplayList tab = layout(song, {StaffView::Tablature});
    CHECK(contents(texts(tab)) == std::vector<std::string>{"6", "= D"});
    CHECK(circles(tab).size() == 4);
    CHECK(around(circles(tab)).bottom < 0.0);
}

TEST_CASE("Tuning change: tablature finds a fret for a note without one under the measure's "
          "tuning",
          "[notation][layout][tuning][tab]") {
    // D2 is below the strings of standard tuning; drop D plays it open.
    const Tuning dropD = tuning("D2 A2 D3 G3 B3 E4");
    const DisplayList list =
        layout(guitar({whole("E2"), whole("D2")}, {std::nullopt, dropD}), {StaffView::Tablature});
    std::vector<std::pair<std::size_t, std::string>> frets;
    for (const TextItem& item : texts(list, Role::FretNumber)) {
        frets.emplace_back(item.measure, item.text);
    }
    CHECK(frets == std::vector<std::pair<std::size_t, std::string>>{{0, "0"}, {1, "0"}});
}
