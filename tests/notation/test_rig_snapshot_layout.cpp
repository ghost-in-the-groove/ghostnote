// SPDX-License-Identifier: AGPL-3.0-or-later
// A change of snapshot drawn above a track's first staff (ADR-0410, section
// 5; ADR-0434): a rig change names the rig and the snapshot it plays; a change
// of snapshot within the rig in force names only the snapshot, in a lighter
// role. Renaming a snapshot changes the pages.
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/measure.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tuning.hpp>
#include <ghostnote/notation/display_list.hpp>
#include <ghostnote/notation/smufl.hpp>
#include <ghostnote/notation/staff_layout.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using ghostnote::core::Beat;
using ghostnote::core::Clef;
using ghostnote::core::Duration;
using ghostnote::core::Fraction;
using ghostnote::core::Instrument;
using ghostnote::core::Note;
using ghostnote::core::NoteValue;
using ghostnote::core::Pitch;
using ghostnote::core::Rig;
using ghostnote::core::RigChange;
using ghostnote::core::Song;
using ghostnote::core::Staff;
using ghostnote::core::Track;
using ghostnote::core::Tuning;
using ghostnote::notation::DisplayList;
using ghostnote::notation::EngravingFont;
using ghostnote::notation::layoutSystem;
using ghostnote::notation::Role;
using ghostnote::notation::roleName;
using ghostnote::notation::StaffSelection;
using ghostnote::notation::StaffView;
using ghostnote::notation::TextItem;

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

Beat note(std::string_view pitch, NoteValue value) {
    return Beat{.duration = Duration(value), .notes = {Note{.pitch = *Pitch::parse(pitch)}}};
}

// A guitar of 6 measures with rigs Clean (1, snapshots Edge and Solo) and
// Lead (2), changing at `changes`.
Song guitar(std::vector<RigChange> changes) {
    Song song;
    song.appendMeasures(6);
    song.addTrack(Track("Guitar", Instrument{.name = "Guitar", .midiProgram = 27},
                        {Staff(Clef::Treble8vb, Tuning::standardGuitar())}));
    for (std::size_t m = 0; m < 6; ++m) {
        song.track(0).staff(0).measure(m).voices[0].beats = {note("E3", NoteValue::Half),
                                                             note("G3", NoteValue::Half)};
    }
    Rig clean{.id = 1, .name = "Clean"};
    clean.snapshots = {{.slot = 0, .name = "Edge"}, {.slot = 2, .name = "Solo"}};
    song.setRigs(0, {std::move(clean), Rig{.id = 2, .name = "Lead"}});
    song.setRigChanges(0, std::move(changes));
    return song;
}

DisplayList layout(const Song& song) {
    const std::vector<StaffSelection> staves{StaffSelection{.view = StaffView::Standard}};
    return layoutSystem(song, staves, bravura());
}

std::vector<TextItem> texts(const DisplayList& list, Role role) {
    std::vector<TextItem> found;
    for (const TextItem& item : list.texts) {
        if (item.role == role) {
            found.push_back(item);
        }
    }
    std::ranges::stable_sort(found, {}, [](const TextItem& item) { return item.origin.x; });
    return found;
}

} // namespace

TEST_CASE("Snapshot change: a rig change names its snapshot, a light one only the snapshot",
          "[notation][layout][rig]") {
    // Rig 2 in measure 1 (no snapshot), rig 1 with Edge in measure 2, Solo in
    // measure 3 (the rig in force: a light change), rig 1 with none in
    // measure 4 (the same rig, reset to as it stands).
    const DisplayList list = layout(guitar(
        {RigChange{.measure = 1, .rig = 2}, RigChange{.measure = 2, .rig = 1, .snapshot = 0},
         RigChange{.measure = 3, .rig = 1, .snapshot = 2}, RigChange{.measure = 4, .rig = 1}}));
    const auto rigs = texts(list, Role::Rig);
    REQUIRE(rigs.size() == 3);
    CHECK(rigs[0].text == "Lead");
    CHECK(rigs[1].text == "Clean: Edge");
    CHECK(rigs[2].text == "Clean");
    const auto light = texts(list, Role::Snapshot);
    REQUIRE(light.size() == 1);
    CHECK(light[0].text == "Solo");
    CHECK(light[0].measure == 3);
    CHECK(roleName(Role::Snapshot) == "snapshot");
}

TEST_CASE("Snapshot change: the first rig's change to itself is a light change when it names one",
          "[notation][layout][rig]") {
    const DisplayList list = layout(guitar({RigChange{.measure = 1, .rig = 1, .snapshot = 2}}));
    CHECK(texts(list, Role::Rig).empty());
    const auto light = texts(list, Role::Snapshot);
    REQUIRE(light.size() == 1);
    CHECK(light[0].text == "Solo");
}

TEST_CASE("Snapshot change: renaming a snapshot a change shows changes the pages",
          "[notation][layout][rig][commands]") {
    Song song = guitar({RigChange{.measure = 1, .rig = 1, .snapshot = 2}});
    std::unique_ptr<ghostnote::core::Command> rename =
        ghostnote::core::storeRigSnapshot(song, 0, 1, 2, "Lead break");
    REQUIRE(rename);
    // What an edit changes is known once it has run (ADR-0003).
    rename->apply(song);
    CHECK(rename->changes().notation);
    CHECK(rename->changes().sound);
    const auto light = texts(layout(song), Role::Snapshot);
    REQUIRE(light.size() == 1);
    CHECK(light[0].text == "Lead break");
    // A snapshot no change names is not drawn: its edit leaves the pages be.
    std::unique_ptr<ghostnote::core::Command> quiet =
        ghostnote::core::storeRigSnapshot(song, 0, 1, 0, "Quiet");
    REQUIRE(quiet);
    quiet->apply(song);
    CHECK_FALSE(quiet->changes().notation);
}
