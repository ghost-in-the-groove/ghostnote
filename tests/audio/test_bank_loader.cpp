// SPDX-License-Identifier: AGPL-3.0-or-later
// Opening sampled instruments: read once however many ask for one, stopped when
// no one wants it, within one budget of memory (ADR-0481).
#include <ghostnote/audio/bank_loader.hpp>
#include <ghostnote/audio/wav_writer.hpp>

#include "../temporary_path.hpp"
#include "audio_budgets.hpp"
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <format>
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
using ghostnote::audio::SampleBudget;
using ghostnote::audio::SfzBank;
using ghostnote::audio::SharedSamples;
using ghostnote::audio::detail::openSfzBankBounded;

constexpr std::size_t kSampleBytes = std::size_t{4800} * sizeof(std::int16_t);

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

    void sample(const std::string& name, std::size_t length = 4800) const {
        const std::vector<float> frames(length, 0.25f);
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
        folder.sample("a.wav", 2400); // written again since
        loader.forget(*guitars);
        const auto again = loader.openSfz(file);
        REQUIRE(again.has_value());
        CHECK(*again != *guitars);
        CHECK((*again)->sampleBytes() == kSampleBytes / 2);
        CHECK((*guitars)->sampleBytes() == kSampleBytes);
        CHECK(loader.memory().used() == kSampleBytes + kSampleBytes / 2);

        // The other part that plays the one before asks anew too: it shares
        // what was read since, and no more is read.
        loader.forget(*basses);
        const auto shared = loader.openSfz(file);
        REQUIRE(shared.has_value());
        CHECK(*shared == *again);
        CHECK(loader.memory().used() == kSampleBytes + kSampleBytes / 2);
        guitars = std::unexpected(std::string());
        basses = std::unexpected(std::string());
        CHECK(loader.memory().used() == kSampleBytes / 2);

        // The one read last is forgotten as the first was, and its sample, the
        // same as it was, is not read again.
        loader.forget(*again);
        const auto third = loader.openSfz(file);
        REQUIRE(third.has_value());
        CHECK(*third != *again);
        CHECK(loader.memory().used() == kSampleBytes / 2);

        // One written again with the same length is.
        const auto sample = folder.path / "a.wav";
        std::filesystem::last_write_time(sample, std::filesystem::last_write_time(sample) +
                                                     std::chrono::seconds(5));
        loader.forget(*third);
        const auto fourth = loader.openSfz(file);
        REQUIRE(fourth.has_value());
        CHECK(loader.memory().used() == kSampleBytes);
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

TEST_CASE("Bank loader: without room for both sides a stereo sample is averaged", "[audio][sfz]") {
    const Folder folder("ghostnote-loader-sides");
    folder.sample("a.wav");
    std::vector<float> frames(std::size_t{2} * 4800, 0.25f);
    for (std::size_t i = 1; i < frames.size(); i += 2) {
        frames[i] = -0.5f;
    }
    REQUIRE(ghostnote::audio::writeWavPcm16(folder.path / "wide.wav", frames,
                                            {.sampleRate = 48000, .channels = 2})
                .has_value());
    const auto wide = folder.instrument("wide", {"wide.wav"});
    BankLoader loader(2 * kSampleBytes);
    auto one = loader.openSfz(folder.instrument("one", {"a.wav"}));
    REQUIRE(one.has_value());
    auto averaged = loader.openSfz(wide);
    REQUIRE(averaged.has_value());
    CHECK((*averaged)->sampleBytes() == kSampleBytes);

    // What is only kept goes before a side does.
    averaged = std::unexpected(std::string());
    const int song = 0;
    loader.keep(&song, {*one});
    one = std::unexpected(std::string());
    const auto both = loader.openSfz(wide);
    REQUIRE(both.has_value());
    CHECK((*both)->sampleBytes() == 2 * kSampleBytes);
}

TEST_CASE("Bank loader: a sample several instruments play is in memory once", "[audio][sfz]") {
    const Folder folder("ghostnote-loader-samples");
    for (const char* name : {"a.wav", "b.wav", "c.wav"}) {
        folder.sample(name);
    }
    const auto pick = folder.instrument("pick", {"a.wav", "b.wav"});
    const auto fingers = folder.instrument("fingers", {"./b.wav", "a.wav"});
    BankLoader loader(2 * kSampleBytes);
    auto first = loader.openSfz(pick);
    REQUIRE(first.has_value());

    // There is no room for a sample more, and it needs none.
    auto second = loader.openSfz(fingers);
    REQUIRE(second.has_value());
    CHECK(*second != *first);
    CHECK(loader.memory().used() == 2 * kSampleBytes);
    for (const auto& bank : {*first, *second}) {
        CHECK(bank->sampleCount() == 2);
        CHECK(bank->sampleBytes() == 2 * kSampleBytes); // what it would take alone
    }

    SECTION("it stays while one of them plays it") {
        first = std::unexpected(std::string());
        CHECK(loader.memory().used() == 2 * kSampleBytes);
        second = std::unexpected(std::string());
        CHECK(loader.memory().used() == 0);
    }
    SECTION("one that does not fit beside it gives back only its own") {
        CHECK_FALSE(loader.openSfz(folder.instrument("more", {"a.wav", "c.wav"})).has_value());
        CHECK(loader.memory().used() == 2 * kSampleBytes);
        second = std::unexpected(std::string());
        CHECK(loader.memory().used() == 2 * kSampleBytes);
    }
    SECTION("the limit of each instrument counts it whole") {
        const LoadLimits limits{.memory = std::make_shared<SampleBudget>(4 * kSampleBytes),
                                .samples = std::make_shared<SharedSamples>()};
        const auto small = folder.instrument("small", {"a.wav"});
        const auto open = [&](const std::filesystem::path& file) {
            return openSfzBankBounded(file, {.maxBytes = kSampleBytes}, limits);
        };
        const auto fits = open(small);
        REQUIRE(fits.has_value());
        const auto over = open(pick);
        REQUIRE_FALSE(over.has_value());
        CHECK(over.error().contains("byte sample limit"));
        CHECK(limits.memory->used() == kSampleBytes);
    }
}

TEST_CASE("Bank loader: instruments read at the same time share their samples", "[audio][sfz]") {
    const Folder folder("ghostnote-loader-samples-together");
    std::vector<std::string> names;
    for (int i = 0; i < 24; ++i) {
        folder.sample(names.emplace_back(std::format("{}.wav", i)));
    }
    std::vector<std::filesystem::path> files;
    for (int i = 0; i < 4; ++i) {
        files.push_back(folder.instrument(std::format("instrument-{}", i), names));
    }
    // Room for each sample once: any counted twice would leave one out.
    BankLoader loader(names.size() * kSampleBytes);
    for (int round = 0; round < 10; ++round) {
        std::vector<OpenedBank> opened(files.size());
        std::vector<std::thread> threads;
        for (std::size_t i = 0; i < files.size(); ++i) {
            threads.emplace_back([&, i] { opened[i] = loader.openSfz(files[i]); });
        }
        for (std::thread& thread : threads) {
            thread.join();
        }
        for (const OpenedBank& bank : opened) {
            CHECK(bank.has_value());
        }
        CHECK(loader.memory().used() == names.size() * kSampleBytes);
        opened.clear();
        CHECK(loader.memory().used() == 0);
    }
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

TEST_CASE("Bank loader: how much is read of what is asked for", "[audio][sfz]") {
    const Folder folder("ghostnote-bank-loader-progress");
    std::vector<std::string> files;
    for (int i = 0; i < 200; ++i) { // more than any computer reads at once
        files.push_back(std::format("{}.wav", i));
        folder.sample(files.back());
    }
    const auto played = folder.instrument("played", files);
    BankLoader loader;
    CHECK(loader.reading().asked == 0);

    // Asked before each file: some are read, and never more than are asked for.
    std::atomic<std::size_t> most{0};
    std::atomic<bool> over{false};
    const auto opened = loader.open("played", [&](LoadLimits limits) {
        limits.stopped = [&] {
            const auto at = loader.reading();
            over = over || at.asked != files.size() || at.read >= at.asked;
            most = std::max(most.load(), at.read);
            return false;
        };
        return SfzBank::open(played, limits);
    });
    REQUIRE(opened.has_value());
    CHECK_FALSE(over);
    CHECK(most > 0);
    CHECK(loader.reading().read == files.size());

    // One stopped halfway leaves nothing to wait for.
    const auto other = folder.instrument("other", files);
    static_cast<void>(loader.open("other", [&](LoadLimits limits) {
        limits.stopped = [] {
            return true;
        };
        return SfzBank::open(other, limits);
    }));
    CHECK(loader.reading().read == loader.reading().asked);
}
