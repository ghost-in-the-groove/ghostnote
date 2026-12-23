// SPDX-License-Identifier: AGPL-3.0-or-later
// Where the symbols of a note are taken hold of (ADR-0476).
#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/entry.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/notation/caret.hpp>
#include <ghostnote/notation/display_list.hpp>
#include <ghostnote/notation/smufl.hpp>
#include <ghostnote/notation/staff_layout.hpp>
#include <ghostnote/notation/symbol_handles.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <array>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <utility>
#include <vector>

using namespace ghostnote::core;
using ghostnote::notation::caretBox;
using ghostnote::notation::DisplayList;
using ghostnote::notation::EngravingFont;
using ghostnote::notation::layoutSystem;
using ghostnote::notation::Role;
using ghostnote::notation::StaffSelection;
using ghostnote::notation::StaffView;
using ghostnote::notation::SymbolHandle;
using ghostnote::notation::symbolHandles;
using ghostnote::notation::SymbolKind;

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

// Two measures of quarters on string 3; `change` is given each note, counted
// from 0.
Song quarters(const std::function<void(std::size_t, NoteEffects&)>& change) {
    Song song;
    song.appendMeasures(2);
    song.addTrack(Track::fromPreset(*findInstrumentPreset("electric-guitar")));
    Staff& staff = song.track(0).staff(0);
    for (std::size_t n = 0; n < 8; ++n) {
        Note note = staff.frettedNote(3, 7);
        change(n, note.effects);
        staff.measure(n / 4).voices[0].beats.push_back(
            Beat{.duration = Duration(NoteValue::Quarter), .notes = {note}});
    }
    return song;
}

DisplayList laidOut(const Song& song, StaffView view) {
    const std::array staves{StaffSelection{.track = 0, .staff = 0, .view = view}};
    return layoutSystem(song, staves, bravura());
}

double columnOf(const DisplayList& list, const Song& song, const Caret& caret) {
    const auto box = caretBox(list, song, caret, bravura());
    REQUIRE(box.has_value());
    return box->x + (box->width / 2.0);
}

} // namespace

TEST_CASE("notation.symbol_handles.a_bend_is_held_by_its_top", "[notation][symbols]") {
    const StaffView view = GENERATE(StaffView::Tablature, StaffView::Standard);
    CAPTURE(view);
    double before = 100.0;
    for (const int cents : {100, 200, 300}) {
        CAPTURE(cents);
        const Song song = quarters([cents](std::size_t n, NoteEffects& note) {
            if (n == 1 || n == 2) {
                note.bend = bendCurve(BendForm::Bend, n == 1 ? cents : 50);
            }
        });
        const DisplayList list = laidOut(song, view);
        const Caret caret{.beat = 1, .string = 3};
        const auto handles = symbolHandles(list, song, caret, bravura());
        REQUIRE(handles.size() == 1);
        CHECK(handles.front().kind == SymbolKind::Bend);
        // Beside its own note, not the next one's.
        CHECK(handles.front().at.x > columnOf(list, song, caret) - 1.0);
        CHECK(handles.front().at.x < columnOf(list, song, {.beat = 2, .string = 3}));
        // The arrow of a bend that goes further is higher.
        if (view == StaffView::Tablature) {
            CHECK(handles.front().at.y < before);
            // On its head, clear of the amount written beside it.
            for (const auto& text : list.texts) {
                if (text.role == Role::Bend) {
                    CHECK(std::abs(handles.front().at.x - text.origin.x) > 0.3);
                }
            }
        }
        before = handles.front().at.y;
        CHECK(symbolHandles(list, song, {.beat = 0, .string = 3}, bravura()).empty());
    }
}

TEST_CASE("notation.symbol_handles.a_vibrato_and_a_palm_mute_are_held_by_their_end",
          "[notation][symbols]") {
    const StaffView view = GENERATE(StaffView::Tablature, StaffView::Standard);
    CAPTURE(view);
    // . P P P | P . v .
    const Song song = quarters([](std::size_t n, NoteEffects& note) {
        note.palmMute = n >= 1 && n <= 4;
        note.vibrato = n == 6 ? Vibrato::Slight : Vibrato::None;
    });
    const DisplayList list = laidOut(song, view);
    const Caret waved{.measure = 1, .beat = 2, .string = 3};
    const auto wave = symbolHandles(list, song, waved, bravura());
    REQUIRE(wave.size() == 1);
    CHECK(wave.front().kind == SymbolKind::Vibrato);
    CHECK(wave.front().at.x > columnOf(list, song, waved));

    // The same end from every note of the passage, over the barline.
    std::vector<SymbolHandle> ends;
    for (const Caret& caret : {Caret{.beat = 1, .string = 3}, Caret{.beat = 3, .string = 3},
                               Caret{.measure = 1, .beat = 0, .string = 3}}) {
        const auto held = symbolHandles(list, song, caret, bravura());
        REQUIRE(held.size() == 1);
        CHECK(held.front().kind == SymbolKind::PalmMute);
        ends.push_back(held.front());
    }
    CHECK(ends[0] == ends[1]);
    CHECK(ends[1] == ends[2]);
    CHECK(ends[2].at.x > columnOf(list, song, {.measure = 1, .beat = 0, .string = 3}) - 1.5);
    CHECK(ends[2].at.x < columnOf(list, song, {.measure = 1, .beat = 1, .string = 3}) + 0.5);
}

TEST_CASE("notation.symbol_handles.a_curve_drawn_by_hand_has_none", "[notation][symbols]") {
    const Song song = quarters([](std::size_t n, NoteEffects& note) {
        if (n == 1) {
            note.bend = BendCurve({{0, 0}, {20, 200}, {40, 0}, {60, 200}});
        }
    });
    REQUIRE(bendForm(noteEffectsAt(song, {.beat = 1, .string = 3}).bend) == BendForm::Custom);
    const DisplayList list = laidOut(song, StaffView::Tablature);
    CHECK(symbolHandles(list, song, {.beat = 1, .string = 3}, bravura()).empty());
}
