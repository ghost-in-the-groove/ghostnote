// SPDX-License-Identifier: AGPL-3.0-or-later
// The list of the player's own rigs (ADR-0441, section 4): keeping the index
// up to date with the files, naming a file after a rig, telling rigs of one
// name apart, searching and filtering.
#include <ghostnote/core/rig_library.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace core = ghostnote::core;
using core::RigGain;
using core::RigLibraryEntry;
using core::RigLibraryIndex;
using core::RigStyle;

namespace {

RigLibraryEntry entry(std::string file, std::string name, std::uint64_t size = 10,
                      std::int64_t modified = 100) {
    RigLibraryEntry out;
    out.file = std::move(file);
    out.name = std::move(name);
    out.size = size;
    out.modified = modified;
    return out;
}

std::vector<std::string> filesOf(const RigLibraryIndex& index,
                                 const std::vector<std::size_t>& places) {
    std::vector<std::string> out;
    for (const std::size_t place : places) {
        out.push_back(index.entries[place].file);
    }
    return out;
}

} // namespace

TEST_CASE("rig library: reconciling opens only what the index lacks or has wrong",
          "[core][rig][library]") {
    RigLibraryIndex previous;
    previous.lastRecent = 7;
    previous.entries = {entry("a.ghostrig", "A"), entry("b.ghostrig", "B"),
                        entry("gone.ghostrig", "Gone")};
    previous.entries[1].favourite = true;
    previous.entries[1].recent = 7;

    SECTION("nothing changed: every entry is kept as it was, none is read") {
        const auto plan = core::reconcileRigLibrary(
            previous,
            {{"b.ghostrig", 10, 100}, {"a.ghostrig", 10, 100}, {"gone.ghostrig", 10, 100}});
        CHECK(plan.toRead.empty());
        CHECK(plan.index == previous);
    }
    SECTION("a new file, a changed size, a changed date and a file that went away") {
        const auto plan = core::reconcileRigLibrary(
            previous, {{"new.ghostrig", 5, 1}, {"a.ghostrig", 11, 100}, {"b.ghostrig", 10, 101}});
        REQUIRE(plan.index.entries.size() == 3);
        CHECK(plan.index.lastRecent == 7);
        CHECK(plan.index.entries[0].file == "a.ghostrig");
        CHECK(plan.index.entries[1].file == "b.ghostrig");
        CHECK(plan.index.entries[2].file == "new.ghostrig");
        CHECK(plan.toRead == std::vector<std::size_t>{0, 1, 2});
        // The player's marks stay with the changed file; the file is read for the rest.
        CHECK(plan.index.entries[1].favourite);
        CHECK(plan.index.entries[1].recent == 7);
        CHECK(plan.index.entries[1].name.empty());
        CHECK(plan.index.entries[0].size == 11);
        CHECK(plan.index.entries[1].modified == 101);
        CHECK_FALSE(plan.index.entries[2].favourite);
    }
    SECTION("an empty folder empties the list") {
        const auto plan = core::reconcileRigLibrary(previous, {});
        CHECK(plan.index.entries.empty());
        CHECK(plan.toRead.empty());
    }
    SECTION("the order is by file name, case ignored") {
        const auto plan = core::reconcileRigLibrary(
            {}, {{"b.ghostrig", 1, 1}, {"B.ghostrig", 1, 1}, {"A.ghostrig", 1, 1}});
        CHECK(filesOf(plan.index, {0, 1, 2}) ==
              std::vector<std::string>{"A.ghostrig", "B.ghostrig", "b.ghostrig"});
        CHECK(core::rigFileBefore("Crunch.ghostrig", "Crunch 2.ghostrig"));
        CHECK_FALSE(core::rigFileBefore("Crunch 2.ghostrig", "Crunch.ghostrig"));
    }
}

TEST_CASE("rig library: a rig's name made a file's name", "[core][rig][library]") {
    const auto free = [](std::string_view) {
        return false;
    };
    CHECK(core::rigFileNameFor("Crunch", free) == "Crunch.ghostrig");
    CHECK(core::rigFileNameFor("Lead / rhythm: \"live\"?", free) ==
          "Lead _ rhythm_ _live__.ghostrig");
    CHECK(core::rigFileNameFor("a<b>c|d*e\\f", free) == "a_b_c_d_e_f.ghostrig");
    CHECK(core::rigFileNameFor("  dots and spaces. . ", free) == "dots and spaces.ghostrig");
    CHECK(core::rigFileNameFor("", free) == "rig.ghostrig");
    CHECK(core::rigFileNameFor("...", free) == "rig.ghostrig");
    CHECK(core::rigFileNameFor(std::string("tab\there"), free) == "tab_here.ghostrig");
    // Names Windows keeps for its devices, in any case and with a dot after.
    CHECK(core::rigFileNameFor("CON", free) == "CON_.ghostrig");
    CHECK(core::rigFileNameFor("nul", free) == "nul_.ghostrig");
    CHECK(core::rigFileNameFor("Com1", free) == "Com1_.ghostrig");
    CHECK(core::rigFileNameFor("LPT9", free) == "LPT9_.ghostrig");
    CHECK(core::rigFileNameFor("aux.old", free) == "aux_.old.ghostrig");
    CHECK(core::rigFileNameFor("COM10", free) == "COM10.ghostrig");
    CHECK(core::rigFileNameFor("Console", free) == "Console.ghostrig");
    // Letters beyond ASCII stay, and a long name is cut at a letter.
    CHECK(core::rigFileNameFor("Distorsi\xC3\xB3n", free) == "Distorsi\xC3\xB3n.ghostrig");
    std::string twoByte;
    for (int i = 0; i < 100; ++i) {
        twoByte += "\xC3\xA9";
    }
    const std::string cut = core::rigFileNameFor(twoByte, free);
    CHECK(cut.size() <= core::kMaxRigFileName);
    CHECK(cut.ends_with(".ghostrig"));
    CHECK(((static_cast<unsigned char>(cut[cut.size() - 10]) & 0xC0U) == 0x80U));
}

TEST_CASE("rig library: a name already taken gets a number, case ignored", "[core][rig][library]") {
    std::vector<std::string> taken{"crunch.ghostrig"};
    const auto isTaken = [&](std::string_view file) {
        return std::ranges::any_of(taken, [&](const std::string& other) {
            return std::ranges::equal(other, file, [](char a, char b) {
                return std::tolower(static_cast<unsigned char>(a)) ==
                       std::tolower(static_cast<unsigned char>(b));
            });
        });
    };
    CHECK(core::rigFileNameFor("Crunch", isTaken) == "Crunch 2.ghostrig");
    taken.emplace_back("crunch 2.ghostrig");
    CHECK(core::rigFileNameFor("Crunch", isTaken) == "Crunch 3.ghostrig");
}

TEST_CASE("rig library: rigs of one name are told apart", "[core][rig][library]") {
    RigLibraryIndex index;
    index.entries = {entry("a.ghostrig", "Crunch"), entry("b.ghostrig", "Crunch"),
                     entry("c.ghostrig", "Crunch"), entry("d.ghostrig", "Crunch (2)"),
                     entry("broken.ghostrig", ""),  entry("e.ghostrig", "Lead")};
    index.entries[4].error = "not a zip archive";
    const std::vector<std::string> labels = core::rigLibraryLabels(index);
    REQUIRE(labels.size() == 6);
    CHECK(labels[0] == "Crunch");
    CHECK(labels[1] == "Crunch (3)"); // "Crunch (2)" is a rig's own name
    CHECK(labels[2] == "Crunch (4)");
    CHECK(labels[3] == "Crunch (2)");
    CHECK(labels[4] == "broken");
    CHECK(labels[5] == "Lead");
    std::vector<std::string> sorted = labels;
    std::ranges::sort(sorted);
    CHECK(std::ranges::adjacent_find(sorted) == sorted.end());
}

TEST_CASE("rig library: searching and filtering", "[core][rig][library]") {
    RigLibraryIndex index;
    index.entries = {entry("a.ghostrig", "Warm clean"), entry("b.ghostrig", "Brown sound"),
                     entry("c.ghostrig", "Chug"), entry("d.ghostrig", "Broken")};
    index.entries[0].tags = {.style = RigStyle::Clean, .gain = RigGain::Low};
    index.entries[1].tags = {.style = RigStyle::Crunch, .gain = RigGain::High};
    index.entries[1].favourite = true;
    index.entries[1].recent = 2;
    index.entries[2].tags = {.style = RigStyle::Metal, .gain = RigGain::High};
    index.entries[2].recent = 5;
    index.entries[3].error = "no rig.json";
    const auto labels = core::rigLibraryLabels(index);
    const auto find = [&](core::RigLibraryFilter filter) {
        return filesOf(index, core::filterRigLibrary(index, labels, filter));
    };
    using Files = std::vector<std::string>;
    CHECK(find({}) == Files{"d.ghostrig", "b.ghostrig", "c.ghostrig", "a.ghostrig"});
    CHECK(find({.text = "BROWN"}) == Files{"b.ghostrig"});
    CHECK(find({.text = "sound brown"}) == Files{"b.ghostrig"});
    CHECK(find({.text = "c.ghost"}) == Files{"c.ghostrig"});
    CHECK(find({.text = "   "}).size() == 4);
    CHECK(find({.text = "nothing"}).empty());
    CHECK(find({.style = RigStyle::Metal}) == Files{"c.ghostrig"});
    CHECK(find({.gain = RigGain::High}) == Files{"b.ghostrig", "c.ghostrig"});
    CHECK(find({.style = RigStyle::Crunch, .gain = RigGain::Low}).empty());
    CHECK(find({.favouritesOnly = true}) == Files{"b.ghostrig"});
    CHECK(find({.recentOnly = true}) == Files{"c.ghostrig", "b.ghostrig"});
    CHECK(find({.gain = RigGain::High, .recentOnly = true}) == Files{"c.ghostrig", "b.ghostrig"});
}

TEST_CASE("rig library: a rig of Ghostnote's saved as a copy keeps its tags",
          "[core][rig][library]") {
    for (const core::BuiltinRig& each : core::builtinRigs()) {
        const core::RigTags tags = core::tagsOf(each);
        CHECK(tags.style == each.style);
        CHECK(tags.gain == each.gain);
    }
}
