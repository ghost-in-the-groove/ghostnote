// SPDX-License-Identifier: AGPL-3.0-or-later
// What a symbol would draw, told apart from what the score has (ADR-0477).
#include <ghostnote/core/song.hpp>
#include <ghostnote/notation/display_list.hpp>
#include <ghostnote/notation/page_layout.hpp>
#include <ghostnote/notation/smufl.hpp>
#include <ghostnote/notation/staff_layout.hpp>
#include <ghostnote/notation/tried_marks.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <set>
#include <span>
#include <utility>
#include <vector>

using namespace ghostnote::core;
using ghostnote::notation::DisplayList;
using ghostnote::notation::EngravingFont;
using ghostnote::notation::kTriedVoice;
using ghostnote::notation::layoutPages;
using ghostnote::notation::markTried;
using ghostnote::notation::Role;
using ghostnote::notation::SharedPages;
using ghostnote::notation::StaffSelection;
using ghostnote::notation::StaffView;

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

Note onString(int string, int fret) {
    return Note{.pitch = Pitch::fromMidi(Tuning::standardGuitar().midiAt(string, fret)),
                .position = FretPosition{.string = static_cast<std::int8_t>(string),
                                         .fret = static_cast<std::int8_t>(fret)}};
}

// `measures` measures of four quarter notes on a guitar.
Song guitar(std::size_t measures) {
    Song song;
    song.appendMeasures(measures);
    song.addTrack(Track(
        "Guitar",
        {.name = "Guitar", .kind = InstrumentKind::Fretted, .midiProgram = 25, .writtenOffset = 12},
        {Staff(Clef::Treble8vb, Tuning::standardGuitar())}));
    for (std::size_t m = 0; m < measures; ++m) {
        for (int i = 0; i < 4; ++i) {
            song.track(0).staff(0).measure(m).voices[0].beats.push_back(
                Beat{.duration = Duration(NoteValue::Quarter), .notes = {onString(2, 5 + i)}});
        }
    }
    return song;
}

Beat& beatOf(Song& song, std::size_t measure, std::size_t beat) {
    return song.track(0).staff(0).measure(measure).voices[0].beats[beat];
}

SharedPages pagesOf(const Song& song) {
    const std::vector views{StaffSelection{.view = StaffView::Standard},
                            StaffSelection{.view = StaffView::Tablature}};
    SharedPages pages;
    for (DisplayList& page : layoutPages(song, views, bravura())) {
        pages.push_back(std::make_shared<const DisplayList>(std::move(page)));
    }
    return pages;
}

struct Tried {
    std::multiset<Role> roles;
    std::set<std::size_t> pages;
    std::vector<double> x;
};

Tried triedIn(const SharedPages& pages) {
    Tried tried;
    const auto look = [&](const auto& items, std::size_t page, auto at) {
        for (const auto& item : items) {
            if (item.voice == kTriedVoice) {
                tried.roles.insert(item.role);
                tried.pages.insert(page);
                tried.x.push_back(at(item));
            }
        }
    };
    for (std::size_t p = 0; p < pages.size(); ++p) {
        look(pages[p]->glyphs, p, [](const auto& item) { return item.origin.x; });
        look(pages[p]->texts, p, [](const auto& item) { return item.origin.x; });
        look(pages[p]->lines, p, [](const auto& item) { return item.from.x; });
        look(pages[p]->curves, p, [](const auto& item) { return item.from.x; });
        look(pages[p]->polygons, p, [](const auto& item) { return item.points.front().x; });
    }
    return tried;
}

} // namespace

TEST_CASE("tried marks: only what the edit draws, on every view of the staff") {
    Song song = guitar(8);
    // The same mark on its neighbours is no part of it.
    beatOf(song, 1, 0).notes.front().effects.staccato = true;
    beatOf(song, 1, 2).notes.front().effects.staccato = true;
    const SharedPages before = pagesOf(song);
    beatOf(song, 1, 1).notes.front().effects.staccato = true;
    const SharedPages after = pagesOf(song);
    const Tried tried = triedIn(markTried(before, after, 0, 2));
    REQUIRE_FALSE(tried.roles.empty());
    CHECK(tried.roles.count(Role::Articulation) == tried.roles.size());
    CHECK(tried.roles.size() <= 2);
    // Over its own note.
    const auto& columns = after.back()->columns;
    const auto at = std::ranges::find_if(columns, [](const auto& column) {
        return column.measure == 1 && column.start == Fraction(1, 4);
    });
    REQUIRE(at != columns.end());
    for (const double x : tried.x) {
        CHECK(x > at->x - 0.7);
        CHECK(x < at->x + 2.0);
    }
}

TEST_CASE("tried marks: a mark that moves the notes leaves them as they are") {
    Song song = guitar(4);
    beatOf(song, 1, 1).notes = {onString(2, 5), onString(3, 5), onString(4, 7)};
    const SharedPages before = pagesOf(song);
    beatOf(song, 1, 1).effects.strum = Strum::Down;
    beatOf(song, 1, 1).effects.strumStyle = StrumStyle::Arpeggio;
    const Tried tried = triedIn(markTried(before, pagesOf(song), 0, 2));
    REQUIRE_FALSE(tried.roles.empty());
    CHECK(tried.roles.count(Role::Arpeggio) == tried.roles.size());
}

TEST_CASE("tried marks: one note of a chord is told from the others written alike") {
    Song song = guitar(4);
    beatOf(song, 1, 1).notes = {onString(2, 5), onString(3, 5), onString(4, 7)};
    beatOf(song, 1, 1).notes[0].effects.deadNote = true;
    const SharedPages before = pagesOf(song);
    beatOf(song, 1, 1).notes[2].effects.deadNote = true;
    const SharedPages after = markTried(before, pagesOf(song), 0, 2);
    std::vector<double> frets;
    for (const auto& text : after.back()->texts) {
        if (text.voice == kTriedVoice) {
            CHECK(text.role == Role::FretNumber);
            frets.push_back(text.origin.y);
        }
    }
    REQUIRE(frets.size() == 1);
    for (const auto& text : after.back()->texts) {
        if (text.role == Role::FretNumber && text.measure == 1 && text.text == "X") {
            CHECK(text.origin.y <= frets.front());
        }
    }
}

TEST_CASE("tried marks: nothing without a change, and the other pages stay shared") {
    Song song = guitar(120);
    const SharedPages before = pagesOf(song);
    REQUIRE(before.size() > 1);
    const SharedPages same = markTried(before, before, 0, 2);
    CHECK(same == before);
    beatOf(song, 1, 1).notes.front().effects.vibrato = Vibrato::Wide;
    const SharedPages after = pagesOf(song);
    const SharedPages marked = markTried(before, after, 0, 2);
    REQUIRE(marked.size() == after.size());
    CHECK(marked.back() == after.back());
    CHECK(triedIn(marked).pages.size() == 1);
    // Outside the measures looked at nothing is told.
    CHECK(markTried(before, after, 4, 6) == after);
}
