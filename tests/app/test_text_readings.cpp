// SPDX-License-Identifier: AGPL-3.0-or-later
// What a song read from text tablature keeps to read it again (ADR-0256,
// ADR-0262): the options asked last, what to do about new ones, and the
// options and warnings undo and redo return to.
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/document.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/io/text_tab.hpp>

#include "text_readings.hpp"
#include <QStringList>
#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace {

using ghostnote::app::TextReadings;
using Ask = TextReadings::Ask;

// A guitar staff, a bass staff and another guitar staff in another tuning:
// three tracks, two sizes of staff.
const std::string kText = "e|-0-2-|\nB|-----|\nG|-----|\nD|-----|\nA|-----|\nE|-----|\n\n"
                          "G|-----|\nD|-----|\nA|-3-5-|\nE|-----|\n\n"
                          "e|-0-2-|\nB|-----|\nG|-----|\nD|-----|\nA|-----|\nD|-----|\n";

struct Read {
    std::shared_ptr<const std::string> text;
    ghostnote::core::Song song;
};

Read readText() {
    auto read = ghostnote::io::importTextTab(kText);
    REQUIRE(read.has_value());
    return {std::make_shared<const std::string>(kText), std::move(read->song)};
}

ghostnote::io::TextTabOptions inColumns(int columns) {
    return {.tunings = {}, .time = {}, .beatColumns = columns};
}

} // namespace

TEST_CASE("text readings: a song read from text keeps it and the sizes of its staves") {
    const Read read = readText();
    REQUIRE(read.song.trackCount() == 3);
    TextReadings readings;
    CHECK_FALSE(readings.readable());

    readings.start(read.text, read.song, 1, {QStringLiteral("guessed")});
    CHECK(readings.readable());
    CHECK(readings.text() == read.text);
    CHECK(readings.asked() == ghostnote::io::TextTabOptions{});
    // Each size once, in track order.
    CHECK(readings.strings() == std::vector<int>{6, 4});

    // Another song, not read from text, has nothing to read again.
    readings.start(nullptr, read.song, 2, {});
    CHECK_FALSE(readings.readable());
    CHECK(readings.strings().empty());
    CHECK_FALSE(readings.returnTo(1).has_value());
}

TEST_CASE("text readings: options asked while a read runs are what the next builds on") {
    const Read read = readText();
    TextReadings readings;
    readings.start(read.text, read.song, 1, {});

    CHECK(readings.ask({}) == Ask::Nothing);
    CHECK(readings.ask(inColumns(4)) == Ask::Read);
    CHECK(readings.asked() == inColumns(4));
    CHECK(readings.ask(inColumns(4)) == Ask::Nothing);
    CHECK(readings.ask(inColumns(8)) == Ask::Read);
    // Back to the options the song was read with: the read that runs is dropped.
    CHECK(readings.ask({}) == Ask::Drop);
    CHECK(readings.asked() == ghostnote::io::TextTabOptions{});
    CHECK(readings.ask({}) == Ask::Nothing);

    // A read that could not be put in place gives back the options read with.
    CHECK(readings.ask(inColumns(3)) == Ask::Read);
    readings.failed();
    CHECK(readings.asked() == ghostnote::io::TextTabOptions{});
    CHECK(readings.ask(inColumns(3)) == Ask::Read);
}

TEST_CASE("text readings: undo and redo return to the options and warnings of each reading") {
    const Read read = readText();
    TextReadings readings;
    const QStringList first{QStringLiteral("rhythm guessed")};
    readings.start(read.text, read.song, 1, first);

    CHECK(readings.ask(inColumns(4)) == Ask::Read);
    readings.replaced(inColumns(4), {}, 1, first, 2);
    CHECK(readings.asked() == inColumns(4));
    // Read with: asking for them again reads nothing.
    CHECK(readings.ask(inColumns(4)) == Ask::Nothing);
    CHECK(readings.ask({}) == Ask::Read);
    readings.replaced({}, first, 2, {}, 3);

    const auto undone = readings.returnTo(2);
    REQUIRE(undone.has_value());
    CHECK(undone->isEmpty());
    CHECK(readings.asked() == inColumns(4));
    CHECK(readings.ask(inColumns(4)) == Ask::Nothing);
    CHECK(readings.returnTo(1) == first);
    CHECK(readings.asked() == ghostnote::io::TextTabOptions{});
    // A state no reading left: an edit made since.
    CHECK_FALSE(readings.returnTo(7).has_value());
    CHECK(readings.asked() == ghostnote::io::TextTabOptions{});

    // A read that ends after an undo is the reading shown, and asked.
    CHECK(readings.ask(inColumns(6)) == Ask::Read);
    CHECK(readings.returnTo(2).has_value());
    readings.replaced(inColumns(6), {}, 2, {}, 4);
    CHECK(readings.asked() == inColumns(6));
    CHECK(readings.ask(inColumns(6)) == Ask::Nothing);
}

TEST_CASE("text readings: a reread after undo discards readings on the old branch") {
    const Read read = readText();
    const QStringList first{QStringLiteral("original guess")};
    const QStringList second{QStringLiteral("second guess")};
    TextReadings readings;
    readings.start(read.text, read.song, 1, first);
    readings.replaced(inColumns(4), second, 1, first, 2);
    REQUIRE(readings.returnTo(1) == first);
    REQUIRE(readings.returnTo(2) == second);
    REQUIRE(readings.returnTo(1) == first);

    readings.discardHistory(1, 1);
    readings.replaced(inColumns(8), {}, 1, first, 3);

    CHECK_FALSE(readings.returnTo(2).has_value());
    CHECK(readings.returnTo(1) == first);
    CHECK(readings.returnTo(3) == QStringList{});
    CHECK(readings.asked() == inColumns(8));
}

TEST_CASE("text readings: ordinary edits release readings dropped from undo history") {
    const Read read = readText();
    const QStringList first{QStringLiteral("original guess")};
    const QStringList second{QStringLiteral("second guess")};
    TextReadings readings;
    using ghostnote::core::Document;
    using ghostnote::core::ReplaceSong;
    using ghostnote::core::SetSongInfo;
    const bool countLimit = GENERATE(true, false);
    Document document(read.song, countLimit ? 1 : Document::kDefaultUndoLimit,
                      countLimit ? Document::kDefaultUndoBytes : 0);
    readings.start(read.text, document.song(), document.revision(), first);
    const auto original = document.revision();

    document.execute(std::make_unique<ReplaceSong>(read.song, "Reading options"));
    readings.discardHistory(document.oldestRevision(), original);
    const auto reread = document.revision();
    readings.replaced(inColumns(4), second, original, first, reread);
    REQUIRE(readings.returnTo(original) == first);
    REQUIRE(readings.returnTo(reread) == second);

    auto info = document.song().info();
    info.title = "An edit after rereading";
    document.execute(std::make_unique<SetSongInfo>(std::move(info)));
    readings.discardHistory(document.oldestRevision(), reread);
    CHECK_FALSE(readings.returnTo(original).has_value());
    document.undo();
    CHECK(document.revision() == reread);
    CHECK_FALSE(document.canUndo());
    CHECK(readings.returnTo(document.revision()) == second);
    CHECK(readings.asked() == inColumns(4));
}

TEST_CASE("Text readings benchmarks", "[!benchmark][app][.]") {
    const Read read = readText();
    TextReadings readings;
    readings.start(read.text, read.song, 1, {QStringLiteral("rhythm guessed")});
    int columns = 4;
    BENCHMARK("options asked for, not those read with") {
        columns = columns == 4 ? 8 : 4;
        return readings.ask(inColumns(columns));
    };
    BENCHMARK("a reading put in place, then undone") {
        columns = columns == 4 ? 8 : 4;
        const auto options = inColumns(columns);
        (void)readings.ask(options);
        readings.replaced(options, {}, 1, {QStringLiteral("rhythm guessed")}, 2);
        return readings.returnTo(1);
    };
    // What each reading costs besides: the text read again, on a worker.
    BENCHMARK("the text read again") {
        return ghostnote::io::importTextTab(*readings.text(), inColumns(4));
    };
}
