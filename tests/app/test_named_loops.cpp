// SPDX-License-Identifier: AGPL-3.0-or-later
// Named loops in the window (ADR-0197): saved by name from the A-B loop or the
// selected measures, chosen to loop their measures, removed, each one undo
// step that lays out and sequences nothing.
#include "score_document.hpp"
#include "songs_to_edit.hpp"
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstdint>
#include <string>

namespace {

using ghostnote::app::ScoreDocument;
using ghostnote::app::testing::SongToEdit;

// The loops as the window lists them, "name first-last; ...".
std::string loops(const ScoreDocument& score) {
    std::string out;
    for (const QVariant& item : score.loops()) {
        const QVariantMap loop = item.toMap();
        out += (out.empty() ? "" : "; ") +
               loop.value(QStringLiteral("name")).toString().toStdString() + " " +
               std::to_string(loop.value(QStringLiteral("first")).toInt()) + "-" +
               std::to_string(loop.value(QStringLiteral("last")).toInt());
    }
    return out;
}

bool samePlace(double a, double b) {
    return std::abs(a - b) < 1e-6;
}

} // namespace

TEST_CASE("named loops: saved by name, removed, each one undo step that changes no page") {
    SongToEdit song("new");
    ScoreDocument& score = song.score;
    REQUIRE(score.measureCount() == 8);
    QStringList said;
    QStringList failed;
    QObject::connect(&score, &ScoreDocument::notice,
                     [&said](const QString& message) { said.append(message); });
    QObject::connect(&score, &ScoreDocument::editFailed,
                     [&failed](const QString& message) { failed.append(message); });
    const auto sequence = score.sequence();
    const std::uint64_t layouts = score.layoutWork().asked;

    // Saved with its name trimmed, in the order of the measures, and said.
    score.saveLoop(QStringLiteral("  Solo "), 4, 7);
    score.saveLoop(QStringLiteral("Riff"), 0, 1);
    CHECK(loops(score) == "Riff 0-1; Solo 4-7");
    CHECK(score.undoName() == QStringLiteral("Save loop"));
    REQUIRE(said.size() == 2);
    CHECK(said.front().toStdString() == "Saved the loop Solo: measures 5 to 8.");
    CHECK(score.modified());

    // A name saved again replaces its loop.
    score.saveLoop(QStringLiteral("Riff"), 1, 2);
    CHECK(loops(score) == "Riff 1-2; Solo 4-7");

    // No name, or measures outside the song, are refused and change nothing.
    score.saveLoop(QStringLiteral("   "), 0, 1);
    score.saveLoop(QStringLiteral("Coda"), 3, 2);
    score.saveLoop(QStringLiteral("Coda"), 6, 8);
    REQUIRE(failed.size() == 3);
    CHECK(failed[0].toStdString() == "Enter a name to save this loop.");
    CHECK(failed[1].toStdString() == "Select measures in this song, then save the loop again.");
    CHECK(failed[2].toStdString() == "Select measures in this song, then save the loop again.");
    CHECK(loops(score) == "Riff 1-2; Solo 4-7");

    // Removed by name; a name with no loop changes nothing.
    score.removeLoop(QStringLiteral("Solo"));
    CHECK(loops(score) == "Riff 1-2");
    CHECK(score.undoName() == QStringLiteral("Remove loop"));
    score.removeLoop(QStringLiteral("Solo"));
    CHECK(score.undoName() == QStringLiteral("Remove loop"));
    CHECK(loops(score) == "Riff 1-2");

    // None of it laid out the pages again or sequenced the song.
    CHECK(score.sequence() == sequence);
    CHECK(score.layoutWork().asked == layouts);

    // Undone step by step, back to the song as it was.
    score.undo();
    CHECK(loops(score) == "Riff 1-2; Solo 4-7");
    score.undo();
    CHECK(loops(score) == "Riff 0-1; Solo 4-7");
    REQUIRE(song.undoAll());
    CHECK(loops(score).empty());
    CHECK(song.unchanged());
}

TEST_CASE("named loops: a loop's seconds, from the first time its first measure plays") {
    SongToEdit song("new");
    ScoreDocument& score = song.score;
    const double measure = score.duration() / score.measureCount();

    const QVariantList span = score.loopSpan(1, 2);
    REQUIRE(span.size() == 2);
    CHECK(samePlace(span[0].toDouble(), measure));
    CHECK(samePlace(span[1].toDouble(), 3.0 * measure));
    // Reversed, or past the end, there is nothing to loop.
    CHECK(score.loopSpan(2, 1).isEmpty());
    CHECK(score.loopSpan(7, 8).isEmpty());
    CHECK(score.loopSpan(-1, 2).isEmpty());
}

TEST_CASE("app.score timeline loop preserves the second occurrence and saved ranges") {
    SongToEdit song("new");
    auto& score = song.score;
    score.setRepeats(0, {{QStringLiteral("start"), true}, {QStringLiteral("times"), 2}});
    REQUIRE(song.laidOut());
    score.saveLoop(QStringLiteral("Verse"), 1, 2);
    const auto saved = loops(score);
    const auto span = score.playedLoopSpan(1, 1);
    REQUIRE(span.size() == 2);
    CHECK(score.measureAt(span[0].toDouble()) == 0);
    CHECK(span[0].toDouble() > 0);
    CHECK(span[1].toDouble() > span[0].toDouble());
    CHECK(score.playedLoopSpan(2, 1).isEmpty());
    CHECK(score.playedLoopSpan(-1, 0).isEmpty());
    CHECK(loops(score) == saved);
}
