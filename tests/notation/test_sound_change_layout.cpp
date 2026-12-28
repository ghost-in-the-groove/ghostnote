// SPDX-License-Identifier: AGPL-3.0-or-later
// A track's sound change drawn above its first staff where it starts (ADR-0208).
#include <ghostnote/core/fraction.hpp>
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
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using Catch::Matchers::WithinAbs;
using ghostnote::core::Beat;
using ghostnote::core::Clef;
using ghostnote::core::Duration;
using ghostnote::core::Fraction;
using ghostnote::core::Instrument;
using ghostnote::core::MixChange;
using ghostnote::core::MixParameter;
using ghostnote::core::Note;
using ghostnote::core::NoteValue;
using ghostnote::core::Pitch;
using ghostnote::core::SharedOptional;
using ghostnote::core::Song;
using ghostnote::core::Staff;
using ghostnote::core::Track;
using ghostnote::core::Tuning;
using ghostnote::notation::DisplayList;
using ghostnote::notation::GlyphItem;
using ghostnote::notation::layoutSystem;
using ghostnote::notation::Role;
using ghostnote::notation::roleName;
using ghostnote::notation::StaffSelection;
using ghostnote::notation::StaffView;
using ghostnote::notation::TextAlign;
using ghostnote::notation::TextFace;
using ghostnote::notation::TextItem;
using ghostnote::test::bravura;

namespace {

constexpr double kEpsilon = 1e-9;

Beat note(std::string_view pitch, NoteValue value) {
    return Beat{.duration = Duration(value), .notes = {Note{.pitch = *Pitch::parse(pitch)}}};
}

// A guitar track of `measures` measures, two half notes in each, playing
// `changes`. Enough measures leave a name room to end before the line does,
// which would pull it back (ADR-0176).
Song guitar(std::size_t measures, std::vector<MixChange> changes) {
    Song song;
    song.appendMeasures(measures);
    song.addTrack(Track("Guitar", Instrument{.name = "Guitar", .midiProgram = 27},
                        {Staff(Clef::Treble8vb, Tuning::standardGuitar())}));
    for (std::size_t m = 0; m < measures; ++m) {
        song.track(0).staff(0).measure(m).voices[0].beats = {note("E3", NoteValue::Half),
                                                             note("G3", NoteValue::Half)};
    }
    song.setMixChanges(0, std::move(changes));
    return song;
}

MixChange sound(std::size_t measure, int program, Fraction offset = Fraction()) {
    return MixChange{.measure = measure,
                     .offset = offset,
                     .parameter = MixParameter::Program,
                     .value = static_cast<double>(program)};
}

DisplayList layout(const Song& song, const std::vector<StaffSelection>& staves) {
    return layoutSystem(song, staves, bravura());
}

DisplayList layout(const Song& song, StaffView view = StaffView::Standard) {
    return layout(song, {StaffSelection{.view = view}});
}

std::vector<TextItem> texts(const DisplayList& list, Role role = Role::Sound) {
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

} // namespace

TEST_CASE("Sound change: the program's name above the staff, from its note",
          "[notation][layout][sound]") {
    const DisplayList list = layout(guitar(6, {sound(1, 29, Fraction(1, 2))}));
    const auto found = texts(list);
    REQUIRE(contents(found) == std::vector<std::string>{"Overdriven Guitar"});
    CHECK(found[0].measure == 1);
    CHECK(found[0].symbol == 1);
    CHECK(found[0].align == TextAlign::Left);
    CHECK(found[0].face == TextFace::Regular); // upright, unlike a beat's italic text
    const auto heads = noteheads(list);
    REQUIRE(heads.size() == 12);
    CHECK_THAT(found[0].origin.x, WithinAbs(heads[3].origin.x, kEpsilon));
    // Above the staff and its notes, inside the system.
    CHECK(found[0].origin.y < 0.0);
    CHECK(found[0].origin.y - 0.75 * found[0].size >= list.top - kEpsilon);
    CHECK(roleName(Role::Sound) == "sound");

    // Volume and pan changes are not drawn; without a sound change, nothing.
    const DisplayList mixed = layout(
        guitar(6, {MixChange{.measure = 1, .parameter = MixParameter::Volume, .value = 0.5}}));
    CHECK(texts(mixed).empty());
    CHECK(mixed == layout(guitar(6, {})));
}

TEST_CASE("Sound change: between notes, a column of its own", "[notation][layout][sound]") {
    // At a quarter, under the first half note: a column where no note starts.
    const DisplayList list = layout(guitar(6, {sound(0, 0, Fraction(1, 4))}));
    const auto found = texts(list);
    REQUIRE(contents(found) == std::vector<std::string>{"Acoustic Grand Piano"});
    const auto heads = noteheads(list);
    REQUIRE(heads.size() == 12);
    CHECK(found[0].origin.x > heads[0].origin.x);
    CHECK(found[0].origin.x < heads[1].origin.x);
}

TEST_CASE("Sound change: each of a line in order, lower than a text on the same beat",
          "[notation][layout][sound]") {
    Song song = guitar(6, {sound(0, 30, Fraction(1, 2)), sound(1, 25)});
    song.track(0).staff(0).measure(1).voices[0].beats[0].text =
        SharedOptional<std::string>(std::string("clean"));
    const DisplayList list = layout(song);
    const auto found = texts(list);
    REQUIRE(contents(found) ==
            std::vector<std::string>{"Distortion Guitar", "Acoustic Guitar (steel)"});
    CHECK(found[0].measure == 0);
    CHECK(found[1].measure == 1);
    const auto text = texts(list, Role::BeatText);
    REQUIRE(text.size() == 1);
    CHECK(text[0].origin.y < found[1].origin.y); // a row above
}

TEST_CASE("Sound change: drawn once over standard notation and tablature, above the "
          "track's first staff",
          "[notation][layout][sound]") {
    const Song song = guitar(2, {sound(1, 29)});
    const std::vector<std::string> expected{"Overdriven Guitar"};
    const DisplayList both = layout(song, {StaffSelection{.view = StaffView::Standard},
                                           StaffSelection{.view = StaffView::Tablature}});
    CHECK(contents(texts(both)) == expected);
    CHECK(contents(texts(layout(song, StaffView::Tablature))) == expected);

    Song piano;
    piano.appendMeasures(2);
    piano.addTrack(
        Track("Piano", Instrument{.name = "Piano"}, {Staff(Clef::Treble), Staff(Clef::Bass)}));
    for (std::size_t m = 0; m < 2; ++m) {
        piano.track(0).staff(0).measure(m).voices[0].beats = {note("C5", NoteValue::Whole)};
        piano.track(0).staff(1).measure(m).voices[0].beats = {note("C3", NoteValue::Whole)};
    }
    piano.setMixChanges(0, {sound(1, 4)});
    const DisplayList grand =
        layout(piano, {StaffSelection{.staff = 0}, StaffSelection{.staff = 1}});
    const auto found = texts(grand);
    REQUIRE(contents(found) == std::vector<std::string>{"Electric Piano 1"});
    CHECK(found[0].origin.y < 0.0); // over the upper staff
    CHECK(texts(layout(piano, {StaffSelection{.staff = 1}})).empty());
}
