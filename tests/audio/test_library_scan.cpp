// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/audio/library_scan.hpp>

#include "../temporary_path.hpp"
#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <filesystem>
#include <fstream>
#include <system_error>
#include <vector>

namespace {
namespace fs = std::filesystem;
using ghostnote::audio::scanLibraries;

TEST_CASE("A library scan lists candidates without decoding and forgets moved files") {
    const auto root = ghostnote::testing::temporaryPath("library-scan");
    const ghostnote::testing::RemovedAfter cleanup(root);
    fs::create_directories(root / "sub");
    std::ofstream(root / "a.SF3") << "not decoded";
    std::ofstream(root / "sub/b.sfz");
    std::ofstream(root / "sub/c.sf2");
    std::ofstream(root / "sub/d.gp7bank");
    std::ofstream(root / "sub/e.wav");
    std::vector<fs::path> roots{root, root / "sub", root, root / "gone"};
    const std::atomic<bool> cancelled{true};
    const auto stopped = scanLibraries(roots, &cancelled);
    CHECK(stopped.entries.empty());
    CHECK(stopped.unavailable == 0);

    const auto first = scanLibraries(roots);
    REQUIRE(first.entries.size() == 4);
    CHECK(first.unavailable == 1);
    CHECK_FALSE(first.truncated);
    CHECK(first.entries.front().format == "sf3");
    CHECK(first.entries.back().format == "gp7bank");
    fs::rename(root / "sub/b.sfz", root / "old.txt");
    CHECK(scanLibraries(roots).entries.size() == 3);
}

TEST_CASE("Library scans bound deep trees and skip directory links") {
    const auto root = ghostnote::testing::temporaryPath("deep-library");
    const ghostnote::testing::RemovedAfter cleanup(root);
    auto path = root;
    for (int i = 0; i < 16; ++i) {
        path /= "s";
    }
    fs::create_directories(path);
    std::ofstream(path / "deep.sfz");
    std::error_code ec;
    fs::create_directory_symlink(path, root / "shortcut", ec);
    const auto result = scanLibraries(std::vector<fs::path>{root});
    CHECK(result.entries.empty());
    CHECK(result.truncated);
}

#ifndef _WIN32
TEST_CASE("A library scan goes on past a folder it cannot read") {
    const auto root = ghostnote::testing::temporaryPath("locked-library");
    const ghostnote::testing::RemovedAfter cleanup(root);
    for (const char* name : {"a", "b", "c", "d"}) {
        fs::create_directories(root / name);
        std::ofstream(root / name / "bank.sf2");
    }
    // Two, so that whatever the order one comes after the other.
    fs::permissions(root / "b", fs::perms::none);
    fs::permissions(root / "c", fs::perms::none);
    std::error_code ec;
    const fs::directory_iterator locked(root / "b", ec);
    const auto result = scanLibraries(std::vector<fs::path>{root});
    fs::permissions(root / "b", fs::perms::owner_all);
    fs::permissions(root / "c", fs::perms::owner_all);
    if (!ec) {
        SKIP("this user reads any folder");
    }
    CHECK(result.entries.size() == 2);
    CHECK(result.unavailable == 2);
    CHECK_FALSE(result.truncated);
}
#endif

TEST_CASE("A moved standard library lists set names without reading JSON or guessing its version") {
    const auto root = ghostnote::testing::temporaryPath("standard-library");
    const ghostnote::testing::RemovedAfter cleanup(root);
    const auto base = root / "com.arobas-music.soundbank.standard";
    fs::create_directories(base / "sets");
    fs::create_directories(base / "banks");
    std::ofstream(base / "sets/test.json") << "not a sound map";
    std::ofstream(root / "random.json");
    std::ofstream(base / "banks/test.gp7bank");
    std::ofstream(root / "test.gp7bank");
    const auto result = scanLibraries(std::vector<fs::path>{root});
    REQUIRE(result.sets.size() == 1);
    CHECK(result.sets.front() == base / "sets/test.json");
    REQUIRE(result.entries.size() == 2);
    CHECK(result.entries[0].sameName);
    CHECK(result.entries[1].sameName);
    CHECK(result.entries[0].version.empty());
    CHECK(result.entries[1].version.empty());
}
} // namespace
