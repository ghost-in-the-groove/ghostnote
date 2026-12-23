// SPDX-License-Identifier: AGPL-3.0-or-later
// Opening sampled instruments: read once however many ask for one, stopped when
// no one wants it, within one budget of memory (ADR-0481).
#include <ghostnote/audio/bank_loader.hpp>
#include <ghostnote/audio/wav_writer.hpp>

#include "../temporary_path.hpp"
#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

namespace {

using ghostnote::audio::BankLoader;
using ghostnote::audio::fileKey;
using ghostnote::audio::LoadLimits;
using ghostnote::audio::OpenedBank;
using ghostnote::audio::SfzBank;

constexpr std::size_t kSampleBytes = std::size_t{4800} * sizeof(float);

struct Folder {
    std::filesystem::path path;

    explicit Folder(const char* name) : path(ghostnote::testing::temporaryPath(name)) {
        std::filesystem::remove_all(path);
        std::filesystem::create_directories(path);
    }
    ~Folder() {
        std::error_code ignored;
        std::filesystem::remove_all(path, ignored);
    }
    Folder(const Folder&) = delete;
    Folder& operator=(const Folder&) = delete;

    void sample(const std::string& name) const {
        const std::vector<float> frames(4800, 0.25f);
        REQUIRE(ghostnote::audio::writeWavPcm16(path / name, frames, {.sampleRate = 48000})
                    .has_value());
    }
    // An instrument of `name` that plays the samples of `files`.
    [[nodiscard]] std::filesystem::path instrument(const std::string& name,
                                                   const std::vector<std::string>& files) const {
        const auto file = path / (name + ".sfz");
        std::ofstream out(file, std::ios::binary);
        for (const std::string& played : files) {
            out << "<region> sample=" << played << "\n";
        }
        return file;
    }
};

std::shared_ptr<std::atomic<bool>> flag() {
    return std::make_shared<std::atomic<bool>>(false);
}

// Waits a while for `done`, set by another thread.
bool waitFor(const std::atomic<bool>& done) {
    for (int i = 0; i < 5000 && !done.load(); ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return done.load();
}

} // namespace

TEST_CASE("Bank loader: an instrument two parts play is read once", "[audio][sfz]") {
    const Folder folder("ghostnote-loader-shared");
    folder.sample("a.wav");
    const auto file = folder.instrument("one", {"a.wav"});
    BankLoader loader;
    auto guitars = loader.openSfz(file);
    REQUIRE(guitars.has_value());
    auto basses = loader.openSfz(folder.path / "." / "one.sfz");
    REQUIRE(basses.has_value());
    CHECK(*guitars == *basses);
    CHECK(loader.memory().used() == kSampleBytes);

    SECTION("let go, it gives its memory back and is read again") {
        const std::weak_ptr<const SfzBank> before = *guitars;
        guitars = std::unexpected(std::string());
        CHECK(loader.memory().used() == kSampleBytes);
        basses = std::unexpected(std::string());
        CHECK(before.expired());
        CHECK(loader.memory().used() == 0);
        CHECK(loader.openSfz(file).has_value());
    }
    SECTION("asked to forget it, it is read again and what plays stays") {
        loader.forget(*guitars);
        const auto again = loader.openSfz(file);
        REQUIRE(again.has_value());
        CHECK(*again != *guitars);
        CHECK(loader.memory().used() == 2 * kSampleBytes);

        // The other part that plays the one before asks anew too: it shares
        // what was read since, and no more is read.
        loader.forget(*basses);
        const auto shared = loader.openSfz(file);
        REQUIRE(shared.has_value());
        CHECK(*shared == *again);
        CHECK(loader.memory().used() == 2 * kSampleBytes);
        guitars = std::unexpected(std::string());
        basses = std::unexpected(std::string());
        CHECK(loader.memory().used() == kSampleBytes);

        // The one read last is forgotten as the first was.
        loader.forget(*again);
        const auto third = loader.openSfz(file);
        REQUIRE(third.has_value());
        CHECK(*third != *again);
    }
    SECTION("a file written again is another instrument") {
        const std::string before = fileKey(file);
        const auto longer = folder.instrument("one", {"a.wav", "a.wav"});
        CHECK(fileKey(longer) != before);
    }
}

TEST_CASE("Bank loader: threads that ask for an instrument at once wait for one reading",
          "[audio][sfz]") {
    const Folder folder("ghostnote-loader-together");
    const auto file = folder.instrument("one", {"*sine"});
    BankLoader loader;
    std::atomic<int> readings{0};
    std::atomic<bool> reading{false};
    std::atomic<bool> go{false};
    const BankLoader::Read read = [&](const LoadLimits& limits) {
        ++readings;
        reading = true;
        waitFor(go);
        return SfzBank::open(file, limits);
    };
    OpenedBank first;
    OpenedBank second;
    std::thread one([&] { first = loader.open("one", read); });
    REQUIRE(waitFor(reading));
    std::thread two([&] { second = loader.open("one", read); });
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    go = true;
    one.join();
    two.join();
    CHECK(readings.load() == 1);
    REQUIRE(first.has_value());
    REQUIRE(second.has_value());
    CHECK(*first == *second);
}

TEST_CASE("Bank loader: a reading stops when no one wants it", "[audio][sfz]") {
    const Folder folder("ghostnote-loader-stop");
    const auto file = folder.instrument("one", {"*sine"});
    BankLoader loader;
    std::atomic<bool> reading{false};
    std::atomic<bool> stopped{false};
    // Reads for as long as it is wanted.
    const BankLoader::Read endless = [&](const LoadLimits& limits) -> OpenedBank {
        reading = true;
        for (int i = 0; i < 5000 && !limits.stop(); ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        stopped = limits.stop();
        return std::unexpected(std::string("stopped"));
    };
    const auto wanted = flag();
    const auto alsoWanted = flag();
    OpenedBank first;
    OpenedBank second;
    std::thread one([&] { first = loader.open("one", endless, wanted); });
    REQUIRE(waitFor(reading));
    std::atomic<bool> left{false};
    std::thread two([&] {
        second = loader.open("one", endless, alsoWanted);
        left = true;
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    // The one that joined leaves; the other still waits for it.
    alsoWanted->store(true);
    CHECK(waitFor(left));
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    CHECK_FALSE(stopped.load());
    wanted->store(true);
    one.join();
    two.join();
    CHECK(stopped.load());
    CHECK_FALSE(first.has_value());
    CHECK_FALSE(second.has_value());

    // One no longer wanted before it starts reads nothing, and the next that
    // asks has it read.
    CHECK_FALSE(loader.openSfz(file, wanted).has_value());
    CHECK(loader.openSfz(file).has_value());
}

TEST_CASE("Bank loader: the samples of an .sfz file are not read once it is not wanted",
          "[audio][sfz]") {
    const Folder folder("ghostnote-loader-files");
    folder.sample("a.wav");
    const auto file = folder.instrument("one", {"a.wav"});
    const auto opened = SfzBank::open(file, {.stopped = [] { return true; }});
    REQUIRE_FALSE(opened.has_value());
    CHECK(opened.error().contains("no longer wanted"));
}

TEST_CASE("Bank loader: all the instruments share one budget of memory", "[audio][sfz]") {
    const Folder folder("ghostnote-loader-budget");
    for (const char* name : {"a.wav", "b.wav", "c.wav"}) {
        folder.sample(name);
    }
    BankLoader loader(2 * kSampleBytes);
    auto two = loader.openSfz(folder.instrument("two", {"a.wav", "b.wav"}));
    REQUIRE(two.has_value());
    CHECK(loader.memory().used() == 2 * kSampleBytes);

    const auto more = folder.instrument("more", {"c.wav"});
    const auto over = loader.openSfz(more);
    REQUIRE_FALSE(over.has_value());
    CHECK(over.error().contains("together"));
    CHECK(loader.memory().used() == 2 * kSampleBytes); // what it had taken went back

    two = std::unexpected(std::string());
    CHECK(loader.openSfz(more).has_value());
}

TEST_CASE("Bank loader: what is kept for a song is not read again when the song comes back",
          "[audio][sfz]") {
    const Folder folder("ghostnote-loader-kept");
    folder.sample("a.wav");
    folder.sample("b.wav");
    const auto first = folder.instrument("first", {"a.wav"});
    const auto second = folder.instrument("second", {"b.wav"});
    BankLoader loader;
    int readings = 0;
    // Plays `file` for as long as the instrument returned is held.
    const auto play = [&](const std::filesystem::path& file) {
        return loader.open(fileKey(file), [&](const LoadLimits& limits) {
            ++readings;
            return SfzBank::open(file, limits);
        });
    };
    // Two songs, each kept as it plays: songs A, B, A.
    const int songs[2] = {};
    for (const int song : {0, 1, 0}) {
        const auto played = play(song == 0 ? first : second);
        REQUIRE(played.has_value());
        loader.keep(&songs[song], {*played});
    }
    CHECK(readings == 2);
    CHECK(loader.memory().used() == 2 * kSampleBytes);

    // A song closed gives its own back; the other's stays.
    loader.keep(&songs[0], {});
    CHECK(loader.memory().used() == kSampleBytes);
    CHECK(play(second).has_value());
    CHECK(readings == 2);
    CHECK(play(first).has_value());
    CHECK(readings == 3);

    CHECK(loader.letKeptGo());
    CHECK_FALSE(loader.letKeptGo());
    CHECK(loader.memory().used() == 0);
}

TEST_CASE("Bank loader: what is only kept makes room for an instrument wanted now",
          "[audio][sfz]") {
    const Folder folder("ghostnote-loader-room");
    for (const char* name : {"a.wav", "b.wav", "c.wav"}) {
        folder.sample(name);
    }
    BankLoader loader(2 * kSampleBytes);
    auto two = loader.openSfz(folder.instrument("two", {"a.wav", "b.wav"}));
    REQUIRE(two.has_value());
    const int song = 0;
    loader.keep(&song, {*two});
    const auto more = folder.instrument("more", {"c.wav"});

    // Still played, it stays whole and there is no room.
    CHECK_FALSE(loader.openSfz(more).has_value());
    CHECK(loader.memory().used() == 2 * kSampleBytes);

    loader.keep(&song, {*two});
    two = std::unexpected(std::string());
    const auto opened = loader.openSfz(more);
    CHECK(opened.has_value());
    CHECK(loader.memory().used() == kSampleBytes);

    // A file that does not open for another reason lets nothing go.
    loader.keep(&song, {*opened});
    CHECK_FALSE(loader.openSfz(folder.path / "none.sfz").has_value());
    CHECK(loader.letKeptGo());
}
