// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/version.hpp>
#include <ghostnote/io/native_format.hpp>
#include <ghostnote/io/open.hpp>

#include "../temporary_path.hpp"
#include <catch2/catch_test_macros.hpp>
#include <miniz.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <format>
#include <fstream>
#include <ios>
#include <string>
#include <string_view>
#include <vector>

namespace {

const std::filesystem::path kCorpus = GHOSTNOTE_CORPUS_DIR;

// `song` in a native file as Ghostnote 99.0.0 would save it.
void saveAsNewer(const ghostnote::core::Song& song, const std::filesystem::path& path) {
    std::string json = ghostnote::io::songToJson(song);
    const std::string mine =
        std::format(R"("generator":"Ghostnote {}")", ghostnote::core::version());
    const std::size_t at = json.find(mine);
    REQUIRE(at != std::string::npos);
    json.replace(at, mine.size(), R"("generator":"Ghostnote 99.0.0")");
    mz_zip_archive zip{};
    REQUIRE(mz_zip_writer_init_heap(&zip, 0, 4096) != 0);
    const std::string_view mime = ghostnote::io::kNativeMimeType;
    REQUIRE(mz_zip_writer_add_mem(&zip, "mimetype", mime.data(), mime.size(), 0) != 0);
    REQUIRE(mz_zip_writer_add_mem(&zip, "song.json", json.data(), json.size(),
                                  static_cast<mz_uint>(MZ_DEFAULT_LEVEL)) != 0);
    void* buffer = nullptr;
    std::size_t size = 0;
    REQUIRE(mz_zip_writer_finalize_heap_archive(&zip, &buffer, &size) != 0);
    std::ofstream(path, std::ios::binary)
        .write(static_cast<const char*>(buffer), static_cast<std::streamsize>(size));
    mz_free(buffer);
    mz_zip_writer_end(&zip);
}

} // namespace

TEST_CASE("Open: every format by its extension", "[io]") {
    for (const char* file :
         {"gp/guitar-techniques.gp", "gp/duet.gpx", "gp/techniques.gp5", "gp/quartet.gp4",
          "gp/melody.gp3", "musicxml/melody.musicxml", "midi/drums.mid", "text/riff.txt"}) {
        INFO(file);
        const auto opened = ghostnote::io::openFile(kCorpus / file);
        REQUIRE(opened.has_value());
        CHECK(opened->song.trackCount() > 0);
        CHECK(opened->song.measureCount() > 0);
    }
}

TEST_CASE("Open: native files, and extensions in any case", "[io]") {
    const auto imported = ghostnote::io::openFile(kCorpus / "gp/band.gp");
    REQUIRE(imported.has_value());
    const auto native = ghostnote::testing::temporaryPath("ghostnote-open-test.GHOST");
    const ghostnote::testing::RemovedAfter removed(native);
    ghostnote::io::saveNative(imported->song, native);
    const auto opened = ghostnote::io::openFile(native);
    REQUIRE(opened.has_value());
    CHECK(opened->song == imported->song);
    CHECK(opened->warnings.empty());
    std::filesystem::remove(native);
}

TEST_CASE("Open: a native file from a newer Ghostnote says what saving here loses", "[io]") {
    const auto imported = ghostnote::io::openFile(kCorpus / "gp/band.gp");
    REQUIRE(imported.has_value());
    const auto newer = ghostnote::testing::temporaryPath("ghostnote-open-test-newer.ghost");
    const ghostnote::testing::RemovedAfter removed(newer);
    saveAsNewer(imported->song, newer);
    const auto opened = ghostnote::io::openFile(newer);
    REQUIRE(opened.has_value());
    CHECK(opened->song == imported->song);
    REQUIRE(opened->warnings.size() == 1);
    CHECK(toString(opened->warnings[0])
              .starts_with("saved by Ghostnote 99.0.0, newer than this one"));
    std::filesystem::remove(newer);
}

TEST_CASE("Open: unsupported and broken files are errors with a reason", "[io]") {
    const auto document = ghostnote::testing::temporaryPath("ghostnote-open-test.doc");
    const ghostnote::testing::RemovedAfter removedDocument(document);
    std::ofstream(document) << "not music";
    const auto unsupported = ghostnote::io::openFile(document);
    REQUIRE_FALSE(unsupported.has_value());
    CHECK(unsupported.error().message.find("unsupported") != std::string::npos);
    std::filesystem::remove(document);

    // Text is read as tablature (ADR-0209): without a staff, it says so.
    const auto text = ghostnote::testing::temporaryPath("ghostnote-open-test.txt");
    const ghostnote::testing::RemovedAfter removedText(text);
    std::ofstream(text) << "not music";
    const auto prose = ghostnote::io::openFile(text);
    REQUIRE_FALSE(prose.has_value());
    CHECK(prose.error().message.starts_with("no tablature found"));
    std::filesystem::remove(text);

    const auto broken = ghostnote::testing::temporaryPath("ghostnote-open-test.gp5");
    const ghostnote::testing::RemovedAfter removedBroken(broken);
    std::ofstream(broken) << "not a guitar pro file";
    CHECK_FALSE(ghostnote::io::openFile(broken).has_value());
    std::filesystem::remove(broken);

    CHECK_FALSE(ghostnote::io::openFile(kCorpus / "gp/missing.gp").has_value());
}

TEST_CASE("Open: the extensions it reads", "[io]") {
    const auto formats = ghostnote::io::songFormats();
    REQUIRE(formats.size() == 5);
    std::vector<std::string_view> flattened;
    for (const auto& info : formats) {
        CHECK_FALSE(info.id.empty());
        CHECK_FALSE(info.name.empty());
        CHECK_FALSE(info.extensions.empty());
        flattened.insert(flattened.end(), info.extensions.begin(), info.extensions.end());
    }
    const auto extensions = ghostnote::io::openExtensions();
    CHECK(std::ranges::equal(extensions, flattened));
    for (const std::string_view extension :
         {".ghost", ".gp", ".gpx", ".gp5", ".gp4", ".gp3", ".musicxml", ".xml", ".mxl", ".mid",
          ".midi", ".smf", ".kar", ".txt"}) {
        INFO(extension);
        CHECK(std::ranges::find(extensions, extension) != extensions.end());
        CHECK(ghostnote::io::songFormatFor(std::filesystem::path("song") /
                                           std::format("piece{}", extension))
                  .has_value());
    }

    const auto gp = ghostnote::io::songFormatFor("DIR/SONG.GP5");
    REQUIRE(gp.has_value());
    CHECK(gp->format == ghostnote::io::SongFormat::GuitarPro);
    CHECK(gp->id == "guitarpro");
    CHECK(ghostnote::io::songFormatFor("notes.MusicXML")->format ==
          ghostnote::io::SongFormat::MusicXml);
    CHECK(ghostnote::io::songFormatFor("track.MiD")->format == ghostnote::io::SongFormat::Midi);
    CHECK(ghostnote::io::songFormatFor("tab.TXT")->format == ghostnote::io::SongFormat::TextTab);
    CHECK_FALSE(ghostnote::io::songFormatFor("README.md").has_value());
    CHECK_FALSE(ghostnote::io::songFormatFor("noext").has_value());
}

TEST_CASE("Open: openFile forwards text-tab options", "[io]") {
    const auto tab = ghostnote::testing::temporaryPath("ghostnote-open-options-test.txt");
    const ghostnote::testing::RemovedAfter removed(tab);
    std::ofstream(tab) << "e|---0---1---|\n"
                          "B|-----------|\n"
                          "G|-----------|\n"
                          "D|-----------|\n"
                          "A|-----------|\n"
                          "E|-----------|\n";
    ghostnote::io::OpenOptions options{};
    options.textTab.time = ghostnote::core::TimeSignature(3, 4);
    const auto opened = ghostnote::io::openFile(tab, options);
    REQUIRE(opened.has_value());
    REQUIRE(opened->song.measureCount() == 1);
    CHECK(opened->song.measureHeader(0).timeSignature == *options.textTab.time);
    std::filesystem::remove(tab);
}

TEST_CASE("Open: no importer gives a beat room", "[io][room]") {
    // Room is the writer's adjustment (ADR-0152): imported music has none.
    const auto extensions = ghostnote::io::openExtensions();
    std::size_t files = 0;
    std::size_t beats = 0;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(kCorpus)) {
        const std::string extension = entry.path().extension().string();
        if (!entry.is_regular_file() ||
            std::ranges::find(extensions, extension) == extensions.end()) {
            continue;
        }
        INFO(entry.path().filename().string());
        const auto opened = ghostnote::io::openFile(entry.path());
        REQUIRE(opened.has_value());
        ++files;
        std::size_t roomy = 0;
        const ghostnote::core::Song& song = opened->song;
        for (std::size_t t = 0; t < song.trackCount(); ++t) {
            for (std::size_t s = 0; s < song.track(t).staffCount(); ++s) {
                for (std::size_t m = 0; m < song.measureCount(); ++m) {
                    for (const ghostnote::core::Voice& voice :
                         song.track(t).staff(s).measure(m).voices) {
                        beats += voice.beats.size();
                        roomy += static_cast<std::size_t>(std::ranges::count_if(
                            voice.beats,
                            [](const ghostnote::core::Beat& beat) { return beat.room != 0; }));
                    }
                }
            }
        }
        CHECK(roomy == 0);
    }
    CHECK(files >= 20); // every format of the corpus
    CHECK(beats > 0);
}

TEST_CASE("Open: removes a stale .saving sidecar older than the file, keeps a newer one", "[io]") {
    using namespace std::chrono_literals;

    const auto folder = ghostnote::testing::temporaryPath("ghostnote-open-stale-saving");
    const ghostnote::testing::RemovedAfter removed(folder);
    std::filesystem::remove_all(folder);
    std::filesystem::create_directories(folder);

    const auto imported = ghostnote::io::openFile(kCorpus / "gp/band.gp");
    REQUIRE(imported.has_value());

    const auto native = folder / "piece.ghost";
    ghostnote::io::saveNative(imported->song, native);
    const auto fileTime = std::filesystem::last_write_time(native);

    auto sidecarOf = [](const std::filesystem::path& path) {
        auto sidecar = path;
        sidecar += ".saving";
        return sidecar;
    };

    const auto nativeSaving = sidecarOf(native);
    {
        std::ofstream out(nativeSaving, std::ios::binary);
        out << "interrupted save";
    }
    std::filesystem::last_write_time(nativeSaving, fileTime - 10s);

    const auto opened = ghostnote::io::openFile(native);
    REQUIRE(opened.has_value());
    CHECK(opened->song == imported->song);
    CHECK_FALSE(std::filesystem::exists(nativeSaving));

    // A newer .saving sidecar (or one with the same timestamp) is kept.
    {
        std::ofstream out(nativeSaving, std::ios::binary);
        out << "newer sidecar";
    }
    std::filesystem::last_write_time(nativeSaving, fileTime + 10s);
    REQUIRE(ghostnote::io::openFile(native).has_value());
    CHECK(std::filesystem::exists(nativeSaving));

    std::filesystem::last_write_time(nativeSaving, fileTime);
    REQUIRE(ghostnote::io::openFile(native).has_value());
    CHECK(std::filesystem::exists(nativeSaving));
    std::filesystem::remove(nativeSaving);

    // An imported file cleans up an older .saving sidecar too, never a directory.
    const auto tab = folder / "riff.txt";
    std::filesystem::copy_file(kCorpus / "text/riff.txt", tab);
    const auto tabTime = std::filesystem::last_write_time(tab);
    const auto tabSaving = sidecarOf(tab);
    {
        std::ofstream out(tabSaving, std::ios::binary);
        out << "old export";
    }
    std::filesystem::last_write_time(tabSaving, tabTime - 10s);

    REQUIRE(ghostnote::io::openFile(tab).has_value());
    CHECK_FALSE(std::filesystem::exists(tabSaving));

    std::filesystem::create_directory(tabSaving);
    std::filesystem::last_write_time(tabSaving, tabTime - 10s);
    REQUIRE(ghostnote::io::openFile(tab).has_value());
    CHECK(std::filesystem::is_directory(tabSaving));
}
