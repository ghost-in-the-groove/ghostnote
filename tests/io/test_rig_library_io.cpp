// SPDX-License-Identifier: AGPL-3.0-or-later
// The player's rigs on disk (ADR-0441, section 4): rig files in a folder
// beside an index, so that listing opens only what changed.
#include <ghostnote/core/asset.hpp>
#include <ghostnote/core/builtin_rigs.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/rig_library.hpp>
#include <ghostnote/io/native_format.hpp>
#include <ghostnote/io/rig_library_io.hpp>

#include "../temporary_path.hpp"
#include "archive.hpp"
#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace core = ghostnote::core;
namespace io = ghostnote::io;
namespace fs = std::filesystem;
using core::RigGain;
using core::RigStyle;
using core::RigTags;
using ghostnote::testing::RemovedAfter;
using ghostnote::testing::temporaryPath;

namespace {

core::Rig rigNamed(const std::string& name) {
    core::Rig rig = core::builtinRigs()[1].rig;
    rig.id = 1;
    rig.name = name;
    return rig;
}

// A rig that carries a file of its own.
core::Rig rigWithResponse(const std::string& name) {
    core::Rig rig{.id = 1, .name = name};
    rig.blocks.push_back(
        core::RigBlock{.id = 1, .effect = core::Effect::of(core::EffectKind::Cabinet)});
    rig.blocks[0].files = {
        core::Asset::make({'R', 'I', 'F', 'F', 'x'}, {.kind = core::AssetKind::ImpulseResponse,
                                                      .extension = "wav",
                                                      .name = "Close",
                                                      .author = "",
                                                      .licence = ""})};
    rig.nextBlock = 2;
    return rig;
}

struct Counting {
    int calls = 0;
    io::RigSummaryReader reader() {
        return [this](const fs::path& path) {
            ++calls;
            return io::fileSummaryReader()(path);
        };
    }
};

void writeText(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << text;
}

std::vector<std::string> names(const core::RigLibraryIndex& index) {
    std::vector<std::string> out;
    for (const auto& entry : index.entries) {
        out.push_back(entry.name);
    }
    return out;
}

} // namespace

TEST_CASE("rig file: the tags travel in the file", "[io][rig][library]") {
    const core::Rig rig = rigNamed("Tagged");
    SECTION("written and read back") {
        const RigTags tags{.style = RigStyle::Metal, .gain = RigGain::High};
        const auto bytes = io::encodeRigFile(rig, tags);
        const auto read = io::readRigFile(bytes);
        REQUIRE(read.has_value());
        CHECK(read->tags == tags);
        CHECK(read->rig == rig);
        const auto summary = io::readRigFileSummary(bytes);
        REQUIRE(summary.has_value());
        CHECK(summary->name == "Tagged");
        CHECK(summary->tags == tags);
    }
    SECTION("one tag alone, and none") {
        const RigTags style{.style = RigStyle::Bass};
        CHECK(io::readRigFile(io::encodeRigFile(rig, style))->tags == style);
        const auto plain = io::encodeRigFile(rig);
        CHECK(io::readRigFile(plain)->tags == RigTags{});
        CHECK(plain == io::encodeRigFile(rig, RigTags{}));
    }
    SECTION("a tag that names nothing is an error") {
        const std::string json =
            R"({"format":"ghostnote-rig","formatVersion":1,"tags":{"style":"loud"},"rig":{"name":"X"}})";
        const std::vector<io::detail::ZipEntry> entries{
            {.name = "mimetype", .content = io::kRigMimeType, .pieces = {}, .level = 0},
            {.name = "rig.json", .content = json, .pieces = {}, .level = 6}};
        const auto bytes = io::detail::writeZip(entries);
        const auto summary = io::readRigFileSummary(bytes);
        REQUIRE_FALSE(summary.has_value());
        CHECK(summary.error().message.find("tags.style") == 0);
    }
    SECTION("not a rig file") {
        CHECK_FALSE(io::readRigFileSummary(io::encodeNative(core::Song{})).has_value());
        CHECK_FALSE(io::readRigFileSummary(std::span<const std::uint8_t>{}).has_value());
    }
}

TEST_CASE("rig library: the index there and back", "[io][rig][library]") {
    core::RigLibraryIndex index;
    index.lastRecent = 9;
    core::RigLibraryEntry good;
    good.file = "Crunch \xC3\xA9.ghostrig";
    good.name = "Crunch \xC3\xA9 \"live\"";
    good.tags = {.style = RigStyle::Crunch, .gain = RigGain::Medium};
    good.size = 1234;
    good.modified = -5;
    good.favourite = true;
    good.recent = 9;
    core::RigLibraryEntry bad;
    bad.file = "bad.ghostrig";
    bad.size = 3;
    bad.modified = 4;
    bad.error = "not a Ghostnote rig file (not a zip archive)";
    index.entries = {bad, good};
    const std::string text = io::serializeRigLibraryIndex(index);
    CHECK_FALSE(text.empty());
    CHECK(text.back() != '\n');
    CHECK(text.find(R"("format":"ghostnote-rig-library")") != std::string::npos);
    const auto parsed = io::parseRigLibraryIndex(text);
    REQUIRE(parsed.has_value());
    CHECK(*parsed == index);

    CHECK_FALSE(io::parseRigLibraryIndex("").has_value());
    CHECK_FALSE(io::parseRigLibraryIndex("[1,2]").has_value());
    CHECK_FALSE(io::parseRigLibraryIndex(R"({"format":"other"})").has_value());
    CHECK_FALSE(
        io::parseRigLibraryIndex(R"({"format":"ghostnote-rig-library","rigs":[]})").has_value());
    CHECK_FALSE(io::parseRigLibraryIndex(
                    R"({"format":"ghostnote-rig-library","formatVersion":99,"rigs":[]})")
                    .has_value());
    CHECK_FALSE(io::parseRigLibraryIndex(R"({"format":"ghostnote-rig-library","formatVersion":1})")
                    .has_value());
    CHECK_FALSE(io::parseRigLibraryIndex(
                    R"({"format":"ghostnote-rig-library","formatVersion":1,"rigs":{}})")
                    .has_value());
    CHECK_FALSE(io::parseRigLibraryIndex(
                    R"({"format":"ghostnote-rig-library","formatVersion":1,"rigs":[42]})")
                    .has_value());
    for (const std::string_view badFile : {"", ".", "..", "../x.ghostrig", R"(sub\x.ghostrig)"}) {
        CHECK_FALSE(
            io::parseRigLibraryIndex(
                std::string(
                    R"({"format":"ghostnote-rig-library","formatVersion":1,"rigs":[{"file":")") +
                std::string(badFile) + R"(","size":1,"modified":1}]})")
                .has_value());
    }
    CHECK_FALSE(
        io::parseRigLibraryIndex(
            R"({"format":"ghostnote-rig-library","formatVersion":1,"rigs":[{"file":"a.ghostrig","size":1,"modified":1},{"file":"a.ghostrig","size":1,"modified":1}]})")
            .has_value());
    CHECK_FALSE(
        io::parseRigLibraryIndex(
            R"({"format":"ghostnote-rig-library","formatVersion":1,"rigs":[{"file":"a.ghostrig"}]})")
            .has_value());
    CHECK_FALSE(
        io::parseRigLibraryIndex(
            R"({"format":"ghostnote-rig-library","formatVersion":1,"rigs":[{"file":"a.ghostrig","size":1,"modified":1,"style":"loud"}]})")
            .has_value());
    CHECK_FALSE(
        io::parseRigLibraryIndex(
            R"({"format":"ghostnote-rig-library","formatVersion":1,"rigs":[{"file":"a.ghostrig","size":1,"modified":1,"gain":"extreme"}]})")
            .has_value());
}

TEST_CASE("rig library: listing opens only what changed", "[io][rig][library]") {
    const fs::path folder = temporaryPath("ghostnote-rig-library-list");
    const RemovedAfter removed(folder);
    Counting counting;

    SECTION("a folder that is not there is an empty library and is not made") {
        const auto listing = io::listRigLibrary(folder, counting.reader());
        REQUIRE(listing.has_value());
        CHECK(listing->index.entries.empty());
        CHECK_FALSE(fs::exists(folder));
    }

    core::RigLibraryIndex index;
    REQUIRE(io::saveRigInLibrary(folder, index, rigNamed("Alpha"), {.style = RigStyle::Clean}));
    REQUIRE(io::saveRigInLibrary(folder, index, rigNamed("Beta"), {.gain = RigGain::High}));
    REQUIRE(io::saveRigInLibrary(folder, index, rigNamed("Gamma"), {}));

    SECTION("a warm index opens no file") {
        const auto listing = io::listRigLibrary(folder, counting.reader());
        REQUIRE(listing.has_value());
        CHECK(counting.calls == 0);
        CHECK(listing->opened == 0);
        CHECK_FALSE(listing->rebuilt);
        CHECK(listing->indexProblem.empty());
        CHECK(listing->index == index);
        CHECK(names(listing->index) == std::vector<std::string>{"Alpha", "Beta", "Gamma"});
        // And again with the index kept in memory.
        const auto again = io::listRigLibrary(folder, counting.reader(), &listing->index);
        REQUIRE(again.has_value());
        CHECK(counting.calls == 0);
        CHECK(again->index == listing->index);
    }
    SECTION("a missing index is built again, every file opened once") {
        fs::remove(folder / std::string(io::kRigIndexFile));
        const auto listing = io::listRigLibrary(folder, counting.reader());
        REQUIRE(listing.has_value());
        CHECK(listing->rebuilt);
        CHECK(counting.calls == 3);
        CHECK(names(listing->index) == std::vector<std::string>{"Alpha", "Beta", "Gamma"});
        CHECK(listing->index.entries[0].tags.style == RigStyle::Clean);
        CHECK(listing->index.entries[1].tags.gain == RigGain::High);
        // Written: the next listing opens none.
        counting.calls = 0;
        const auto next = io::listRigLibrary(folder, counting.reader());
        REQUIRE(next.has_value());
        CHECK(counting.calls == 0);
        CHECK_FALSE(next->rebuilt);
    }
    SECTION("a damaged index is built again and says so") {
        writeText(folder / std::string(io::kRigIndexFile), "{ not json");
        const auto listing = io::listRigLibrary(folder, counting.reader());
        REQUIRE(listing.has_value());
        CHECK(listing->rebuilt);
        CHECK_FALSE(listing->indexProblem.empty());
        CHECK(listing->index.entries.size() == 3);
        CHECK(counting.calls == 3);
        // The marks it may have held are kept aside, not written over.
        const fs::path aside = folder / (std::string(io::kRigIndexFile) + ".unreadable");
        CHECK(fs::exists(aside));
        CHECK(listing->indexProblem.find(".unreadable") != std::string::npos);
        const auto next = io::listRigLibrary(folder, counting.reader());
        CHECK(next->indexProblem.empty());
    }
    SECTION("a changed file, a new file and a file that went away") {
        REQUIRE(io::setRigLibraryFavourite(folder, index, "Beta.ghostrig", true));
        // Another program rewrites one, adds one and deletes one.
        io::saveRigFile(rigNamed("Alpha renamed"), folder / "Alpha.ghostrig", {});
        io::saveRigFile(rigNamed("Delta"), folder / "Delta.ghostrig", {});
        fs::remove(folder / "Gamma.ghostrig");
        // Something that is not a rig file is left alone.
        writeText(folder / "notes.txt", "hello");
        const auto listing = io::listRigLibrary(folder, counting.reader());
        REQUIRE(listing.has_value());
        CHECK(counting.calls == 2);
        CHECK(listing->opened == 2);
        CHECK(names(listing->index) == std::vector<std::string>{"Alpha renamed", "Beta", "Delta"});
        CHECK(listing->index.entries[1].favourite); // kept: that file did not change
    }
    SECTION("a file that cannot be read is listed with its reason and stops no other") {
        writeText(folder / "Broken.ghostrig", "this is not a zip");
        const auto listing = io::listRigLibrary(folder, counting.reader());
        REQUIRE(listing.has_value());
        REQUIRE(listing->index.entries.size() == 4);
        CHECK(counting.calls == 1);
        const auto& broken = listing->index.entries[2];
        CHECK(broken.file == "Broken.ghostrig");
        CHECK(broken.name.empty());
        CHECK_FALSE(broken.error.empty());
        CHECK(listing->index.entries[0].error.empty());
        // The reason is kept: it is not opened again while it is as it was.
        counting.calls = 0;
        const auto again = io::listRigLibrary(folder, counting.reader());
        CHECK(counting.calls == 0);
        CHECK(again->index.entries[2].error == broken.error);
        // An injected reader that fails with no reason still gives one.
        writeText(folder / "Other.ghostrig", "x");
        const auto failing = io::listRigLibrary(
            folder, [](const fs::path&) -> std::expected<io::RigFileSummary, std::string> {
                return std::unexpected(std::string());
            });
        REQUIRE(failing.has_value());
        const auto& other = failing->index.entries.back();
        CHECK(other.file == "Other.ghostrig");
        CHECK_FALSE(other.error.empty());
    }
}

TEST_CASE("rig library: saving, naming and the marks", "[io][rig][library]") {
    const fs::path folder = temporaryPath("ghostnote-rig-library-edit");
    const RemovedAfter removed(folder);
    core::RigLibraryIndex index;

    SECTION("two rigs of one name are both kept, in files of their own") {
        const auto first = io::saveRigInLibrary(folder, index, rigNamed("Crunch"), {});
        const auto second = io::saveRigInLibrary(folder, index, rigNamed("Crunch"), {});
        const auto third = io::saveRigInLibrary(folder, index, rigNamed("CRUNCH"), {});
        REQUIRE(first.has_value());
        REQUIRE(second.has_value());
        REQUIRE(third.has_value());
        CHECK(*first == "Crunch.ghostrig");
        CHECK(*second == "Crunch 2.ghostrig");
        CHECK(*third == "CRUNCH 3.ghostrig");
        const auto listing = io::listRigLibrary(folder);
        REQUIRE(listing.has_value());
        CHECK(listing->index.entries.size() == 3);
        const auto labels = core::rigLibraryLabels(listing->index);
        CHECK(labels[0] != labels[1]);
        CHECK(labels[1] != labels[2]);
    }
    SECTION("a name no file may have, and Windows' reserved ones") {
        const auto odd = io::saveRigInLibrary(folder, index, rigNamed("AC/DC: Live?"), {});
        const auto con = io::saveRigInLibrary(folder, index, rigNamed("CON"), {});
        REQUIRE(odd.has_value());
        REQUIRE(con.has_value());
        CHECK(*odd == "AC_DC_ Live_.ghostrig");
        CHECK(*con == "CON_.ghostrig");
        const auto opened = io::openRigFromLibrary(folder, index, *odd);
        REQUIRE(opened.has_value());
        CHECK(opened->rig.name == "AC/DC: Live?"); // the rig keeps the name it was given
    }
    SECTION("the rig is saved with the files it carries, and nothing partial is left") {
        const core::Rig rig = rigWithResponse("With a response");
        const auto file = io::saveRigInLibrary(folder, index, rig, {});
        REQUIRE(file.has_value());
        const auto opened = io::openRigFromLibrary(folder, index, *file);
        REQUIRE(opened.has_value());
        CHECK(opened->warnings.empty());
        CHECK(opened->rig.blocks[0].files == rig.blocks[0].files);
        for (const auto& each : fs::directory_iterator(folder)) {
            const std::string name = each.path().filename().string();
            CHECK((name == "index.json" || name == "With a response.ghostrig"));
        }
    }
    SECTION("a built-in rig is saved as a copy, with its tags, and again as another") {
        const core::BuiltinRig& metal = core::builtinRigs()[*core::findBuiltinRig("metal")];
        core::Rig copy = metal.rig;
        copy.id = 1;
        const auto one = io::saveRigInLibrary(folder, index, copy, core::tagsOf(metal));
        const auto two = io::saveRigInLibrary(folder, index, copy, core::tagsOf(metal));
        REQUIRE(one.has_value());
        REQUIRE(two.has_value());
        CHECK(*one != *two);
        const auto listing = io::listRigLibrary(folder);
        CHECK(listing->index.entries[0].tags == core::tagsOf(metal));
    }
    SECTION("saving over a file keeps the player's marks") {
        const auto file = io::saveRigInLibrary(folder, index, rigNamed("Mine"), {});
        REQUIRE(file.has_value());
        REQUIRE(io::setRigLibraryFavourite(folder, index, *file, true));
        REQUIRE(io::noteRigLibraryRecent(folder, index, *file));
        const std::string again = *file;
        REQUIRE(io::saveRigInLibrary(folder, index, rigNamed("Mine, changed"),
                                     {.style = RigStyle::Lead}, &again));
        REQUIRE(index.entries.size() == 1);
        CHECK(index.entries[0].name == "Mine, changed");
        CHECK(index.entries[0].favourite);
        CHECK(index.entries[0].recent == 1);
        const std::string missing = "nothing.ghostrig";
        CHECK_FALSE(io::saveRigInLibrary(folder, index, rigNamed("x"), {}, &missing).has_value());
    }
    SECTION("rename and tags rewrite the file, carrying its files, and the list follows") {
        const auto file = io::saveRigInLibrary(folder, index, rigWithResponse("Old"), {});
        REQUIRE(file.has_value());
        REQUIRE(io::renameRigInLibrary(folder, index, *file, "New name"));
        REQUIRE(io::setRigLibraryTags(folder, index, *file,
                                      {.style = RigStyle::Acoustic, .gain = RigGain::Low}));
        CHECK(index.entries[0].name == "New name");
        CHECK(index.entries[0].file == *file); // the file keeps its name
        // Nothing to open when listed afterwards.
        Counting counting;
        const auto listing = io::listRigLibrary(folder, counting.reader());
        CHECK(counting.calls == 0);
        CHECK(listing->index == index);
        // The tags are in the file, so they travel with it.
        const auto read = io::openRigFile(folder / *file);
        REQUIRE(read.has_value());
        CHECK(read->tags == RigTags{.style = RigStyle::Acoustic, .gain = RigGain::Low});
        CHECK(read->rig.name == "New name");
        CHECK(read->rig.blocks[0].files.size() == 1);
        CHECK_FALSE(io::renameRigInLibrary(folder, index, *file, "  ").has_value());
        CHECK_FALSE(io::renameRigInLibrary(folder, index, "nothing.ghostrig", "x").has_value());
    }
    SECTION("rename refuses a file that cannot be read") {
        const auto file = io::saveRigInLibrary(folder, index, rigNamed("Fine"), {});
        REQUIRE(file.has_value());
        writeText(folder / *file, "damaged");
        const auto renamed = io::renameRigInLibrary(folder, index, *file, "Other");
        REQUIRE_FALSE(renamed.has_value());
        CHECK(renamed.error().message.find("cannot open") == 0);
        CHECK(index.entries[0].name == "Fine");
    }
    SECTION("favourites and recents are kept beside the files, newest recent highest") {
        const auto a = io::saveRigInLibrary(folder, index, rigNamed("A"), {});
        const auto b = io::saveRigInLibrary(folder, index, rigNamed("B"), {});
        REQUIRE(io::noteRigLibraryRecent(folder, index, *a));
        REQUIRE(io::noteRigLibraryRecent(folder, index, *b));
        REQUIRE(io::noteRigLibraryRecent(folder, index, *a));
        REQUIRE(io::setRigLibraryFavourite(folder, index, *b, true));
        const auto listing = io::listRigLibrary(folder);
        REQUIRE(listing.has_value());
        CHECK(listing->index.entries[0].recent == 3);
        CHECK(listing->index.entries[1].recent == 2);
        CHECK(listing->index.entries[1].favourite);
        CHECK(listing->index.lastRecent == 3);
        CHECK_FALSE(io::noteRigLibraryRecent(folder, index, "x.ghostrig").has_value());
        CHECK_FALSE(io::setRigLibraryFavourite(folder, index, "x.ghostrig", true).has_value());
    }
    SECTION("removing deletes the file and leaves the list") {
        const auto a = io::saveRigInLibrary(folder, index, rigNamed("A"), {});
        const auto b = io::saveRigInLibrary(folder, index, rigNamed("B"), {});
        REQUIRE(io::removeRigFromLibrary(folder, index, *a));
        CHECK_FALSE(fs::exists(folder / *a));
        REQUIRE(index.entries.size() == 1);
        CHECK(index.entries[0].file == *b);
        CHECK(io::listRigLibrary(folder)->index == index);
        CHECK_FALSE(io::removeRigFromLibrary(folder, index, *a).has_value());
        // A file removed behind the index's back is not an error.
        fs::remove(folder / *b);
        CHECK(io::removeRigFromLibrary(folder, index, *b).has_value());
        CHECK(index.entries.empty());
    }
    SECTION("a file name that leaves the folder is not a rig of the library") {
        const auto opened = io::openRigFromLibrary(folder, index, "../outside.ghostrig");
        CHECK_FALSE(opened.has_value());
    }
}

TEST_CASE("rig library: 200 rigs listed cold and warm", "[io][rig][library]") {
    const fs::path folder = temporaryPath("ghostnote-rig-library-many");
    const RemovedAfter removed(folder);
    fs::create_directories(folder);
    for (int i = 0; i < 200; ++i) {
        io::saveRigFile(rigNamed("Rig " + std::to_string(i)),
                        folder / ("rig-" + std::to_string(i) + ".ghostrig"),
                        {.style = RigStyle::Crunch});
    }
    Counting counting;
    const auto t0 = std::chrono::steady_clock::now();
    const auto cold = io::listRigLibrary(folder, counting.reader());
    const auto t1 = std::chrono::steady_clock::now();
    const auto warm = io::listRigLibrary(folder, counting.reader());
    const auto t2 = std::chrono::steady_clock::now();
    REQUIRE(cold.has_value());
    REQUIRE(warm.has_value());
    CHECK(counting.calls == 200);
    const auto ms = [](auto a, auto b) {
        return std::chrono::duration<double, std::milli>(b - a).count();
    };
    WARN("cold " << ms(t0, t1) << " ms, warm " << ms(t1, t2) << " ms");
}

TEST_CASE("rig library: a rig that misses a file is edited, one that lost something is not",
          "[io][rig][library][asset]") {
    const fs::path folder = temporaryPath("ghostnote-rig-library-missing");
    const RemovedAfter removed(folder);
    core::RigLibraryIndex index;
    core::Rig rig = rigWithResponse("Lost");
    rig.blocks[0].files = {
        core::Asset::withoutBytes(rig.blocks[0].files[0]->hash(), rig.blocks[0].files[0]->about())};
    const auto file = io::saveRigInLibrary(folder, index, rig, {});
    REQUIRE(file.has_value());

    SECTION("its file stays named through a new name and new tags") {
        REQUIRE(io::renameRigInLibrary(folder, index, *file, "Renamed").has_value());
        REQUIRE(io::setRigLibraryTags(folder, index, *file, {.style = RigStyle::Lead}).has_value());
        const auto opened = io::openRigFromLibrary(folder, index, *file);
        REQUIRE(opened.has_value());
        rig.name = "Renamed";
        CHECK(opened->rig == rig);
        CHECK(opened->tags.style == RigStyle::Lead);
        CHECK(opened->warnings.size() == 1);
    }
    SECTION("a block of a kind not known would be lost") {
        const fs::path path = folder / *file;
        std::vector<std::uint8_t> bytes = io::encodeRigFile(rig);
        io::detail::ZipReader zip(bytes);
        std::string json = zip.entry("rig.json", std::size_t{1} << 20U).value();
        const std::string kind = R"("kind":"cabinet")";
        json.replace(json.find(kind), kind.size(), R"("kind":"hologram")");
        const std::string type = zip.entry("mimetype", 1024).value();
        const std::vector<io::detail::ZipEntry> entries{{.name = "mimetype", .content = type},
                                                        {.name = "rig.json", .content = json}};
        bytes = io::detail::writeZip(entries);
        writeText(path, std::string(bytes.begin(), bytes.end()));
        const auto refused = io::renameRigInLibrary(folder, index, *file, "Renamed");
        REQUIRE_FALSE(refused.has_value());
        CHECK(refused.error().message.find("would lose") != std::string::npos);
    }
}
