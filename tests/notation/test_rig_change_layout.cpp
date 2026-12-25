// SPDX-License-Identifier: AGPL-3.0-or-later
// A track's rig change drawn above its first staff where a sound change is
// named, by the rig's name (ADR-0410, section 5; ADR-0432).
#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/measure.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tuning.hpp>
#include <ghostnote/notation/display_list.hpp>
#include <ghostnote/notation/page_layout.hpp>
#include <ghostnote/notation/smufl.hpp>
#include <ghostnote/notation/staff_layout.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <memory>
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
using ghostnote::core::Rig;
using ghostnote::core::RigChange;
using ghostnote::core::RigSnapshot;
using ghostnote::core::Song;
using ghostnote::core::Staff;
using ghostnote::core::Track;
using ghostnote::core::Tuning;
using ghostnote::notation::DisplayList;
using ghostnote::notation::EngravingFont;
using ghostnote::notation::GlyphItem;
using ghostnote::notation::layoutPages;
using ghostnote::notation::layoutSystem;
using ghostnote::notation::PageLayoutCache;
using ghostnote::notation::PageLayoutOptions;
using ghostnote::notation::Role;
using ghostnote::notation::roleName;
using ghostnote::notation::StaffSelection;
using ghostnote::notation::StaffView;
using ghostnote::notation::TextAlign;
using ghostnote::notation::TextItem;

namespace {

constexpr double kEpsilon = 1e-9;

const EngravingFont& bravura() {
    static const EngravingFont font = [] {
        auto loaded = EngravingFont::fromMetadataFile(std::filesystem::path(GHOSTNOTE_FONT_DIR) /
                                                      "Bravura.json");
        REQUIRE(loaded.has_value());
        return *std::move(loaded);
    }();
    return font;
}

Beat note(std::string_view pitch, NoteValue value) {
    return Beat{.duration = Duration(value), .notes = {Note{.pitch = *Pitch::parse(pitch)}}};
}

// A guitar of `measures` measures, two half notes in each, with rigs Clean
// (1) and Lead (2), changing rig at `changes`.
Song guitar(std::size_t measures, std::vector<RigChange> changes) {
    Song song;
    song.appendMeasures(measures);
    song.addTrack(Track("Guitar", Instrument{.name = "Guitar", .midiProgram = 27},
                        {Staff(Clef::Treble8vb, Tuning::standardGuitar())}));
    for (std::size_t m = 0; m < measures; ++m) {
        song.track(0).staff(0).measure(m).voices[0].beats = {note("E3", NoteValue::Half),
                                                             note("G3", NoteValue::Half)};
    }
    song.setRigs(0, {Rig{.id = 1, .name = "Clean"}, Rig{.id = 2, .name = "Lead"}});
    song.setRigChanges(0, std::move(changes));
    return song;
}

DisplayList layout(const Song& song, StaffView view = StaffView::Standard) {
    const std::vector<StaffSelection> staves{StaffSelection{.view = view}};
    return layoutSystem(song, staves, bravura());
}

std::vector<TextItem> texts(const DisplayList& list, Role role = Role::Rig) {
    std::vector<TextItem> found;
    for (const TextItem& item : list.texts) {
        if (item.role == role) {
            found.push_back(item);
        }
    }
    std::ranges::stable_sort(found, {}, [](const TextItem& item) { return item.origin.x; });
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

} // namespace

TEST_CASE("Rig change: the rig's name above the staff, from its note", "[notation][layout][rig]") {
    const DisplayList list =
        layout(guitar(6, {RigChange{.measure = 1, .offset = Fraction(1, 2), .rig = 2}}));
    const auto found = texts(list);
    REQUIRE(found.size() == 1);
    CHECK(found[0].text == "Lead");
    CHECK(found[0].measure == 1);
    CHECK(found[0].symbol == 1);
    CHECK(found[0].align == TextAlign::Left);
    const auto heads = noteheads(list);
    REQUIRE(heads.size() == 12);
    CHECK_THAT(found[0].origin.x, WithinAbs(heads[3].origin.x, kEpsilon));
    CHECK(found[0].origin.y < 0.0);
    CHECK(roleName(Role::Rig) == "rig");

    // Without a change, nothing; its rigs alone draw nothing.
    CHECK(texts(layout(guitar(6, {}))).empty());
}

TEST_CASE("Rig change: beside a sound change on the same beat, on a row of its own",
          "[notation][layout][rig]") {
    Song song = guitar(6, {RigChange{.measure = 1, .rig = 2}});
    song.setMixChanges(
        0, {MixChange{.measure = 1, .parameter = MixParameter::Program, .value = 29.0}});
    const DisplayList list = layout(song);
    const auto rigs = texts(list);
    const auto sounds = texts(list, Role::Sound);
    REQUIRE(rigs.size() == 1);
    REQUIRE(sounds.size() == 1);
    CHECK_THAT(rigs[0].origin.x, WithinAbs(sounds[0].origin.x, kEpsilon));
    CHECK(rigs[0].origin.y != sounds[0].origin.y);
}

TEST_CASE("Rig change: drawn in tablature too, and renamed with its rig",
          "[notation][layout][rig]") {
    Song song = guitar(2, {RigChange{.measure = 1, .rig = 1}});
    const auto tab = texts(layout(song, StaffView::Tablature));
    REQUIRE(tab.size() == 1);
    CHECK(tab[0].text == "Clean");

    std::vector<Rig> renamed = song.track(0).rigs();
    renamed[0].name = "Glass";
    song.setRigs(0, std::move(renamed));
    const auto now = texts(layout(song));
    REQUIRE(now.size() == 1);
    CHECK(now[0].text == "Glass");
}

TEST_CASE("Rig change: a cached layout names a later snapshot as a fresh one does",
          "[notation][layout][rig]") {
    const std::vector<StaffSelection> staves{StaffSelection{}};
    const PageLayoutOptions options{.width = 100.0, .threads = 1};
    // The snapshot of Lead at measure 12 stands alone while Lead is in force.
    const RigChange solo{.measure = 12, .rig = 2, .snapshot = 0};
    Song song = guitar(14, {});
    std::vector<Rig> rigs = song.track(0).rigs();
    rigs[1].snapshots = {RigSnapshot{.slot = 0, .name = "Solo"}};
    song.setRigs(0, rigs);
    song.setRigChanges(0, {RigChange{.measure = 2, .rig = 2}, solo});
    // What names it, in the song as it is now: laid out from the last version and afresh.
    PageLayoutCache cache;
    const auto expect = [&](std::string_view name) {
        std::vector<std::string> kept;
        std::vector<std::string> fresh;
        const auto read = [](const DisplayList& page, std::vector<std::string>& into) {
            for (const TextItem& item : page.texts) {
                if (item.measure == 12 && (item.role == Role::Rig || item.role == Role::Snapshot)) {
                    into.push_back(item.text);
                }
            }
        };
        for (const auto& page :
             cache.layout(std::make_shared<const Song>(song), staves, bravura(), options)) {
            read(*page, kept);
        }
        for (const DisplayList& page : layoutPages(song, staves, bravura(), options)) {
            read(page, fresh);
        }
        CHECK(fresh == std::vector<std::string>{std::string(name)});
        CHECK(kept == fresh);
    };
    expect("Solo");
    song.setRigChanges(0, {RigChange{.measure = 2, .rig = 1}, solo});
    expect("Lead: Solo");
    song.setRigChanges(0, {solo});
    expect("Lead: Solo");
    // Lead becomes the rig the track starts with.
    std::ranges::reverse(rigs);
    song.setRigs(0, rigs);
    expect("Solo");
}
