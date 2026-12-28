// SPDX-License-Identifier: AGPL-3.0-or-later
// Room before a beat (ADR-0152): a fixed length added to the space before its
// column, or taken from it down to the ink.
#include <ghostnote/core/measure.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tuning.hpp>
#include <ghostnote/notation/display_list.hpp>
#include <ghostnote/notation/layout_issues.hpp>
#include <ghostnote/notation/page_layout.hpp>
#include <ghostnote/notation/smufl.hpp>
#include <ghostnote/notation/staff_layout.hpp>

#include "../common/bravura.hpp"
#include "shared_pages.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <utility>
#include <vector>

using Catch::Matchers::WithinAbs;
using ghostnote::core::Beat;
using ghostnote::core::Clef;
using ghostnote::core::Duration;
using ghostnote::core::Fraction;
using ghostnote::core::FretPosition;
using ghostnote::core::Instrument;
using ghostnote::core::Note;
using ghostnote::core::NoteValue;
using ghostnote::core::Pitch;
using ghostnote::core::Song;
using ghostnote::core::Staff;
using ghostnote::core::Track;
using ghostnote::core::Tuning;
using ghostnote::notation::DisplayList;
using ghostnote::notation::GlyphItem;
using ghostnote::notation::layoutPages;
using ghostnote::notation::layoutSystem;
using ghostnote::notation::PageLayoutCache;
using ghostnote::notation::PageLayoutOptions;
using ghostnote::notation::Role;
using ghostnote::notation::StaffSelection;
using ghostnote::notation::StaffView;
using ghostnote::notation::TextItem;
using ghostnote::notation::test::values;
using ghostnote::test::bravura;

namespace {

constexpr double kEpsilon = 1e-9;

Beat play(int string, int fret, NoteValue value = NoteValue::Quarter) {
    return Beat{
        .duration = Duration(value),
        .notes = {Note{.pitch = Pitch::fromMidi(Tuning::standardGuitar().midiAt(string, fret)),
                       .position = FretPosition{.string = static_cast<std::int8_t>(string),
                                                .fret = static_cast<std::int8_t>(fret)}}}};
}

Beat sing(const char* pitch, NoteValue value = NoteValue::Quarter) {
    return Beat{.duration = Duration(value), .notes = {Note{.pitch = *Pitch::parse(pitch)}}};
}

// `count` measures of a guitar (four quarter notes each) over a voice (four
// quarter notes each).
Song guitarAndVoice(std::size_t count = 1) {
    Song song;
    song.appendMeasures(count);
    song.addTrack(Track("Guitar", Instrument{.name = "Guitar", .midiProgram = 25},
                        {Staff(Clef::Treble8vb, Tuning::standardGuitar())}));
    song.addTrack(Track("Voice", Instrument{.name = "Voice"}, {Staff(Clef::Treble)}));
    for (std::size_t m = 0; m < count; ++m) {
        song.track(0).staff(0).measure(m).voices[0].beats = {play(2, 1), play(2, 3), play(1, 0),
                                                             play(1, 1)};
        song.track(1).staff(0).measure(m).voices[0].beats = {sing("B4"), sing("C5"), sing("D5"),
                                                             sing("B4")};
    }
    return song;
}

// The guitar as notation and tablature, and the voice.
const std::array<StaffSelection, 3> kStaves{
    StaffSelection{.track = 0, .view = StaffView::Standard},
    StaffSelection{.track = 0, .view = StaffView::Tablature},
    StaffSelection{.track = 1, .view = StaffView::Standard}};

DisplayList layout(const Song& song) {
    return layoutSystem(song, kStaves, bravura());
}

double columnX(const DisplayList& list, std::size_t measure, Fraction start) {
    const auto found = std::ranges::find_if(list.columns, [&](const auto& column) {
        return column.measure == measure && column.start == start;
    });
    REQUIRE(found != list.columns.end());
    return found->x;
}

std::vector<GlyphItem> noteheads(const DisplayList& list) {
    std::vector<GlyphItem> found;
    for (const GlyphItem& item : list.glyphs) {
        if (item.role == Role::Notehead) {
            found.push_back(item);
        }
    }
    std::ranges::sort(
        found, {}, [](const GlyphItem& item) { return std::pair(item.origin.x, item.origin.y); });
    return found;
}

std::vector<TextItem> frets(const DisplayList& list) {
    std::vector<TextItem> found;
    for (const TextItem& item : list.texts) {
        if (item.role == Role::FretNumber) {
            found.push_back(item);
        }
    }
    std::ranges::sort(found, {},
                      [](const TextItem& item) { return std::pair(item.origin.x, item.origin.y); });
    return found;
}

void setRoomOf(Song& song, std::size_t track, std::size_t measure, std::size_t beat, int room) {
    song.track(track).staff(0).measure(measure).voices[0].beats[beat].room =
        static_cast<std::int8_t>(room);
}

} // namespace

TEST_CASE("Room moves its column on every staff of the system", "[notation][room]") {
    // A5: room on the guitar's third beat moves that column and those after
    // it on the notation, the tablature and the voice; nothing before it.
    const Song plain = guitarAndVoice();
    Song roomy = plain;
    setRoomOf(roomy, 0, 0, 2, 6); // 1.5 staff spaces
    const DisplayList before = layout(plain);
    const DisplayList after = layout(roomy);

    const Fraction half(1, 2);
    const Fraction quarter(1, 4);
    CHECK_THAT(columnX(after, 0, Fraction(0)),
               WithinAbs(columnX(before, 0, Fraction(0)), kEpsilon));
    CHECK_THAT(columnX(after, 0, quarter), WithinAbs(columnX(before, 0, quarter), kEpsilon));
    CHECK_THAT(columnX(after, 0, half), WithinAbs(columnX(before, 0, half) + 1.5, kEpsilon));
    CHECK_THAT(columnX(after, 0, Fraction(3, 4)),
               WithinAbs(columnX(before, 0, Fraction(3, 4)) + 1.5, kEpsilon));
    CHECK_THAT(after.width, WithinAbs(before.width + 1.5, kEpsilon));

    // Every notehead and fret number of those columns moves by the room, so
    // notation and tablature stay in one column.
    const double middle = (columnX(before, 0, quarter) + columnX(before, 0, half)) / 2;
    const auto heads = std::pair(noteheads(before), noteheads(after));
    REQUIRE(heads.first.size() == 8);
    REQUIRE(heads.second.size() == 8);
    std::size_t moved = 0;
    for (std::size_t i = 0; i < heads.first.size(); ++i) {
        const double by = heads.first[i].origin.x > middle ? 1.5 : 0.0;
        CHECK_THAT(heads.second[i].origin.x - heads.first[i].origin.x, WithinAbs(by, kEpsilon));
        CHECK_THAT(heads.second[i].origin.y, WithinAbs(heads.first[i].origin.y, kEpsilon));
        moved += by > 0.0 ? 1 : 0;
    }
    CHECK(moved == 4); // two columns on the guitar's notation and the voice
    const auto numbers = std::pair(frets(before), frets(after));
    REQUIRE(numbers.first.size() == 4);
    REQUIRE(numbers.second.size() == 4);
    for (std::size_t i = 0; i < numbers.first.size(); ++i) {
        const double by = numbers.first[i].origin.x > middle ? 1.5 : 0.0;
        CHECK_THAT(numbers.second[i].origin.x - numbers.first[i].origin.x, WithinAbs(by, kEpsilon));
    }
}

TEST_CASE("Room of a column is the largest positive room of its beats", "[notation][room]") {
    // Or, when none is positive, the most negative.
    const Song plain = guitarAndVoice();
    const double before = columnX(layout(plain), 0, Fraction(1, 2));
    Song both = plain;
    setRoomOf(both, 0, 0, 2, 4);
    setRoomOf(both, 1, 0, 2, 8);
    CHECK_THAT(columnX(layout(both), 0, Fraction(1, 2)), WithinAbs(before + 2.0, kEpsilon));
    setRoomOf(both, 1, 0, 2, -4);
    CHECK_THAT(columnX(layout(both), 0, Fraction(1, 2)), WithinAbs(before + 1.0, kEpsilon));
    setRoomOf(both, 0, 0, 2, -2);
    CHECK_THAT(columnX(layout(both), 0, Fraction(1, 2)), WithinAbs(before - 1.0, kEpsilon));
}

TEST_CASE("Room before the first column of a measure widens its start", "[notation][room]") {
    const Song plain = guitarAndVoice();
    Song roomy = plain;
    setRoomOf(roomy, 0, 0, 0, 8);
    CHECK_THAT(columnX(layout(roomy), 0, Fraction(0)),
               WithinAbs(columnX(layout(plain), 0, Fraction(0)) + 2.0, kEpsilon));
    // The lead is all ink: taking room from it changes nothing.
    setRoomOf(roomy, 0, 0, 0, -8);
    CHECK(layout(roomy) == layout(plain));
}

TEST_CASE("Room never puts ink of two columns into each other", "[notation][room]") {
    // A5: dense music (sixteenths with accidentals, as chords of two) with
    // every room from -2 to 10 staff spaces on every beat: no overlaps, and
    // the column moves with the room until taking more stops at the ink.
    Song song;
    song.appendMeasures(1);
    song.addTrack(Track("Part", Instrument{.name = "Part"}, {Staff(Clef::Treble)}));
    auto& beats = song.track(0).staff(0).measure(0).voices[0].beats;
    for (int i = 0; i < 16; ++i) {
        beats.push_back(Beat{.duration = Duration(NoteValue::Sixteenth),
                             .notes = {Note{.pitch = Pitch::fromMidi(61 + (i % 4) * 2)},
                                       Note{.pitch = Pitch::fromMidi(63 + (i % 4) * 2)}}});
    }
    const StaffSelection staff{};
    const Fraction second(1, 16);
    double last = 0.0;
    double tightest = 0.0;
    for (int room = Beat::kMinRoom; room <= Beat::kMaxRoom; ++room) {
        CAPTURE(room);
        for (Beat& beat : beats) {
            beat.room = static_cast<std::int8_t>(room);
        }
        const DisplayList list = layoutSystem(song, std::span(&staff, 1), bravura());
        CHECK(ghostnote::notation::overlaps(std::span(&list, 1), bravura()).empty());
        const double x = columnX(list, 0, second) - columnX(list, 0, Fraction(0));
        if (room == Beat::kMinRoom) {
            tightest = x;
        } else {
            CHECK(x >= last - kEpsilon);
        }
        if (room > 0) {
            CHECK(x > last);
        }
        last = x;
    }
    // Negative room stops at the ink: at -2 the columns are still more than a
    // notehead apart (about 1.2 spaces).
    CHECK(tightest > 1.2);
}

TEST_CASE("Justification stretches the ideal spaces, not the room", "[notation][room]") {
    // In a system stretched to the page, two springs with the same ideal space
    // differ by exactly the room the second column has.
    Song song = guitarAndVoice(2);
    setRoomOf(song, 1, 0, 2, 6);
    PageLayoutOptions options;
    options.credits = false;
    options.lastSystemFill = 0.0; // the only system fills the page
    const StaffSelection voice{.track = 1};
    const auto pages = layoutPages(song, std::span(&voice, 1), bravura(), options);
    REQUIRE(pages.size() == 1);
    REQUIRE(pages.front().systems.size() == 1);
    const DisplayList& page = pages.front();
    const double toHalf = columnX(page, 0, Fraction(1, 2)) - columnX(page, 0, Fraction(1, 4));
    const double toLast = columnX(page, 0, Fraction(3, 4)) - columnX(page, 0, Fraction(1, 2));
    CHECK(toLast > 3.0); // stretched
    CHECK_THAT(toHalf - toLast, WithinAbs(1.5, 1e-6));
}

TEST_CASE("Laying out again after a room change measures one measure again",
          "[notation][room][incremental]") {
    // Room is inside the measure: a changed room is a changed measure, as a
    // changed note is.
    Song song = guitarAndVoice(48);
    const std::vector<StaffSelection> staves(kStaves.begin(), kStaves.end());
    const PageLayoutOptions options;
    PageLayoutCache cache;
    auto first = std::make_shared<const Song>(song);
    const auto pages = cache.layout(first, staves, bravura(), options);
    const std::size_t systems = cache.lastReuse().systems;
    REQUIRE(systems > 4);

    setRoomOf(song, 0, 20, 1, 1);
    auto roomy = std::make_shared<const Song>(song);
    CHECK(values(cache.layout(roomy, staves, bravura(), options)) ==
          layoutPages(*roomy, staves, bravura(), options));
    const PageLayoutCache::Reuse reuse = cache.lastReuse();
    CHECK(reuse.measured >= 1);
    CHECK(reuse.measured <= 2); // the measure, and the one after it as for a note
    CHECK(reuse.laidOut >= 1);
    CHECK(reuse.laidOut <= 3);
    CHECK(reuse.systems == systems);
}
