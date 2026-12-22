// SPDX-License-Identifier: AGPL-3.0-or-later
// The note a guitar's symbol is written for (ADR-0476): what the menu opened
// on a mark changes.
#include <ghostnote/core/document.hpp>
#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/entry.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/notation/caret.hpp>
#include <ghostnote/notation/display_list.hpp>
#include <ghostnote/notation/smufl.hpp>
#include <ghostnote/notation/staff_layout.hpp>
#include <ghostnote/notation/symbol.hpp>
#include <ghostnote/notation/symbol_note.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <array>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <utility>
#include <vector>

using namespace ghostnote::core;
using ghostnote::notation::caretAt;
using ghostnote::notation::DisplayList;
using ghostnote::notation::EngravingFont;
using ghostnote::notation::kGuitarRoles;
using ghostnote::notation::layoutSystem;
using ghostnote::notation::Point;
using ghostnote::notation::removeSymbol;
using ghostnote::notation::StaffSelection;
using ghostnote::notation::StaffView;
using ghostnote::notation::symbolAt;
using ghostnote::notation::SymbolKind;
using ghostnote::notation::symbolKind;
using ghostnote::notation::symbolName;
using ghostnote::notation::symbolNote;
using ghostnote::notation::symbolsAt;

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

using Change = std::function<void(NoteEffects&, BeatEffects&)>;

// Two measures of quarters on string 3 of a guitar, frets 5 7 5 7; `change`
// gives the third note of the first measure its symbol.
Song withSymbol(const Change& change) {
    Song song;
    song.appendMeasures(2);
    song.addTrack(Track::fromPreset(*findInstrumentPreset("electric-guitar")));
    Staff& staff = song.track(0).staff(0);
    for (std::size_t measure = 0; measure < 2; ++measure) {
        for (const int fret : {5, 7, 5, 7}) {
            staff.measure(measure).voices[0].beats.push_back(
                Beat{.duration = Duration(NoteValue::Quarter),
                     .notes = {staff.frettedNote(3, fret)}});
        }
    }
    Beat& beat = staff.measure(0).voices[0].beats[2];
    change(beat.notes.front().effects, beat.effects);
    return song;
}

struct OfKind {
    SymbolKind kind;
    Change change;
};

// One way of writing each symbol.
const std::vector<OfKind>& eachSymbol() {
    static const std::vector<OfKind> all{
        {SymbolKind::Vibrato,
         [](NoteEffects& note, BeatEffects&) { note.vibrato = Vibrato::Wide; }},
        {SymbolKind::Bend,
         [](NoteEffects& note, BeatEffects&) { note.bend = bendCurve(BendForm::Bend, 200); }},
        {SymbolKind::Whammy,
         [](NoteEffects&, BeatEffects& beat) {
             beat.whammyBar = whammyCurve(BendForm::BendRelease, -200);
         }},
        {SymbolKind::Legato,
         [](NoteEffects& note, BeatEffects&) { note.legatoFromPrevious = true; }},
        {SymbolKind::Slide,
         [](NoteEffects& note, BeatEffects&) { note.slideOut = SlideOut::Shift; }},
        {SymbolKind::Ornament,
         [](NoteEffects& note, BeatEffects&) { note.ornament = Ornament::Mordent; }},
        {SymbolKind::PalmMute, [](NoteEffects& note, BeatEffects&) { note.palmMute = true; }},
        {SymbolKind::LetRing, [](NoteEffects& note, BeatEffects&) { note.letRing = true; }},
        {SymbolKind::Harmonic,
         [](NoteEffects& note, BeatEffects&) { note.harmonic.kind = HarmonicKind::Pinch; }},
        {SymbolKind::Articulation,
         [](NoteEffects& note, BeatEffects&) { note.accent = Accent::Accent; }},
        {SymbolKind::Stroke,
         [](NoteEffects&, BeatEffects& beat) { beat.pickStroke = PickStroke::Down; }}};
    return all;
}

// The points a pointer may be at, half a staff space apart, over the ink the
// list draws.
template <typename Visit>
void sweep(const DisplayList& list, Visit visit) {
    for (double y = list.top; y <= list.bottom; y += 0.5) {
        for (double x = 0.0; x <= list.width; x += 0.5) {
            visit(Point{x, y});
        }
    }
}

} // namespace

TEST_CASE("notation.symbol_note.a_symbol_under_the_pointer_leads_to_its_note",
          "[notation][symbols]") {
    const StaffView view = GENERATE(StaffView::Tablature, StaffView::Standard);
    const Caret note{.beat = 2, .string = 3};
    for (const auto& [kind, change] : eachSymbol()) {
        CAPTURE(symbolName(kind), view);
        const Song song = withSymbol(change);
        CHECK(symbolsAt(song, note) == std::vector{kind});
        const std::array staves{StaffSelection{.track = 0, .staff = 0, .view = view}};
        const DisplayList list = layoutSystem(song, staves, bravura());
        std::size_t hits = 0;
        sweep(list, [&](Point point) {
            const auto symbol = symbolAt(list, point, kGuitarRoles, bravura());
            if (!symbol) {
                return;
            }
            REQUIRE(symbolKind(symbol->role) == kind);
            const auto near = caretAt(list, song, point, Caret{.string = 3}, bravura());
            REQUIRE(near);
            CHECK(symbolNote(song, *near, kind) == note);
            ++hits;
        });
        CHECK(hits > 0);
    }
}

TEST_CASE("notation.symbol_note.finds_the_string_and_the_voice_that_carry_it",
          "[notation][symbols]") {
    Song song = withSymbol([](NoteEffects&, BeatEffects&) {});
    Staff& staff = song.track(0).staff(0);
    Beat& chord = staff.measure(0).voices[0].beats[1];
    chord.notes = {staff.frettedNote(1, 3), staff.frettedNote(2, 3), staff.frettedNote(4, 5)};
    chord.notes[0].effects.vibrato = Vibrato::Slight;
    chord.notes[2].effects.vibrato = Vibrato::Slight;
    // The nearest string of the two that carry it.
    CHECK(symbolNote(song, {.beat = 1, .string = 5}, SymbolKind::Vibrato) ==
          Caret{.beat = 1, .string = 4});
    CHECK(symbolNote(song, {.beat = 1, .string = 2}, SymbolKind::Vibrato) ==
          Caret{.beat = 1, .string = 1});
    // A line that runs on after its note, over the barline too.
    CHECK(symbolNote(song, {.measure = 1, .beat = 0, .string = 4}, SymbolKind::Vibrato) ==
          Caret{.beat = 1, .string = 4});
    CHECK_FALSE(symbolNote(song, {.beat = 1, .string = 1}, SymbolKind::Bend));

    // A half note of the second voice, under the first voice's third beat.
    Note low = staff.frettedNote(6, 3);
    low.effects.letRing = true;
    staff.measure(1).voices[1].beats = {
        Beat{.duration = Duration(NoteValue::Half)},
        Beat{.duration = Duration(NoteValue::Half), .notes = {low}}};
    CHECK(symbolNote(song, {.measure = 1, .beat = 3, .string = 1}, SymbolKind::LetRing) ==
          Caret{.measure = 1, .voice = 1, .beat = 1, .string = 6});

    // The arc of a tie starts on the note before the tied one.
    staff.measure(1).voices[0].beats[1].notes.front().effects.tiedFromPrevious = true;
    CHECK(symbolNote(song, {.measure = 1, .beat = 0, .string = 3}, SymbolKind::Tie) ==
          Caret{.measure = 1, .beat = 1, .string = 3});
}

TEST_CASE("notation.symbol_note.takes_a_symbol_off_in_one_step", "[notation][symbols]") {
    const Caret note{.beat = 2, .string = 3};
    for (const auto& [kind, change] : eachSymbol()) {
        CAPTURE(symbolName(kind));
        Document doc(withSymbol([&change](NoteEffects& effects, BeatEffects& beat) {
            effects.ghost = true; // no symbol of these: it stays
            change(effects, beat);
        }));
        Entry entry = removeSymbol(doc.song(), note, kind);
        REQUIRE(entry.command != nullptr);
        doc.execute(std::move(entry.command));
        CHECK(symbolsAt(doc.song(), note).empty());
        CHECK(noteEffectsAt(doc.song(), note).ghost);
        CHECK(removeSymbol(doc.song(), note, kind).command == nullptr);
        doc.undo();
        CHECK(symbolsAt(doc.song(), note) == std::vector{kind});
    }
    // A hammer-on goes before the slur over it.
    Document doc(withSymbol([](NoteEffects& effects, BeatEffects& beat) {
        effects.legatoFromPrevious = true;
        beat.slur = true;
    }));
    doc.execute(removeSymbol(doc.song(), note, SymbolKind::Legato).command);
    CHECK_FALSE(noteEffectsAt(doc.song(), note).legatoFromPrevious);
    CHECK(beatEffectsAt(doc.song(), note).slur);
    doc.execute(removeSymbol(doc.song(), note, SymbolKind::Legato).command);
    CHECK_FALSE(beatEffectsAt(doc.song(), note).slur);
}
