// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/document.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tempo.hpp>
#include <ghostnote/core/tempo_edit.hpp>
#include <ghostnote/core/tempo_map.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <cstddef>
#include <limits>
#include <memory>
#include <utility>
#include <vector>

using Catch::Matchers::WithinAbs;
using ghostnote::core::Document;
using ghostnote::core::Duration;
using ghostnote::core::Fraction;
using ghostnote::core::Instrument;
using ghostnote::core::NoteValue;
using ghostnote::core::Song;
using ghostnote::core::Staff;
using ghostnote::core::Tempo;
using ghostnote::core::TempoChange;
using ghostnote::core::TempoEditResult;
using ghostnote::core::TempoEditStatus;
using ghostnote::core::TempoMap;
using ghostnote::core::TempoPointKey;
using ghostnote::core::TempoPointSpec;
using ghostnote::core::Track;

namespace {

Song makeSong(std::size_t measures = 6) {
    Song song;
    song.setStartTempo(Tempo(120.0));
    song.addTrack(Track("Guitar", Instrument{.name = "Guitar"}, {Staff{}}));
    song.appendMeasures(measures);
    return song;
}

// The tempo map's own recipe, replacing the point that is there.
std::unique_ptr<ghostnote::core::Command> change(const Song& song, const TempoPointSpec& spec) {
    TempoEditResult result = ghostnote::core::planAddTempoPoint(song, spec, true);
    REQUIRE(result.status == TempoEditStatus::Ok);
    return std::move(result.command);
}

TempoEditStatus status(const Song& song, const TempoPointSpec& spec) {
    return ghostnote::core::planAddTempoPoint(song, spec, true).status;
}

} // namespace

TEST_CASE("Tempo edit: adds interior points and updates TempoMap boundary timings",
          "[core][tempo]") {
    Document doc(makeSong(6));

    const auto quarter = ghostnote::core::tempoBeatUnitFromDenominator(4, false);
    const auto dottedQuarter = ghostnote::core::tempoBeatUnitFromDenominator(4, true);
    REQUIRE(quarter.has_value());
    REQUIRE(dottedQuarter.has_value());

    TempoEditResult addM3 = ghostnote::core::planAddTempoPoint(
        doc.song(), TempoPointSpec{
                        .at = {.measure = 2, .offset = Fraction{}},
                        .bpm = 96.5,
                        .beatUnit = *dottedQuarter,
                        .gradual = true,
                    });
    REQUIRE(addM3.status == TempoEditStatus::Ok);
    REQUIRE(addM3.command != nullptr);
    doc.execute(std::move(addM3.command));
    REQUIRE(doc.undoCount() == 1);

    // Second change inside the same measure inserts in ascending offset order.
    TempoEditResult addMid = ghostnote::core::planAddTempoPoint(
        doc.song(), TempoPointSpec{
                        .at = {.measure = 2, .offset = Fraction(1, 2)},
                        .bpm = 150.0,
                        .beatUnit = *quarter,
                        .gradual = false,
                    });
    REQUIRE(addMid.status == TempoEditStatus::Ok);
    doc.execute(std::move(addMid.command));

    const auto& m3Changes = doc.song().measureHeader(2).tempoChanges;
    REQUIRE(m3Changes.size() == 2);
    CHECK(m3Changes[0].offset == Fraction{});
    CHECK_THAT(m3Changes[0].tempo.bpm(), WithinAbs(96.5, 1e-9));
    CHECK(m3Changes[0].tempo.beatUnit() == *dottedQuarter);
    CHECK(m3Changes[0].gradual);
    CHECK(m3Changes[1].offset == Fraction(1, 2));
    CHECK_THAT(m3Changes[1].tempo.bpm(), WithinAbs(150.0, 1e-9));

    const TempoMap map(doc.song());
    const std::vector<double> starts = map.measureStarts(doc.song());
    REQUIRE(starts.size() == doc.song().measureCount() + 1);
    CHECK_THAT(starts[2], WithinAbs(4.0, 1e-9)); // measures 0..1 still at 120 quarter
    CHECK(starts[4] - starts[3] < 2.0);          // measure 3 runs at 150 quarter (1.6 s)

    doc.undo();
    CHECK(doc.song().measureHeader(2).tempoChanges.size() == 1);
    doc.undo();
    CHECK(doc.song().measureHeader(2).tempoChanges.empty());
}

TEST_CASE("Tempo edit: updates initial tempo atomically and blocks removing or moving it",
          "[core][tempo]") {
    Song song = makeSong(4);
    song.measureHeader(0).tempoChanges.push_back(
        TempoChange{.offset = Fraction{}, .tempo = Tempo(120.0), .gradual = false});
    Document doc(std::move(song));

    // Initial tempo at (0, 0) cannot be removed or moved away from measure 1 start.
    const TempoEditResult removeInitial = ghostnote::core::planRemoveTempoPoint(
        doc.song(), TempoPointKey{.measure = 0, .offset = {}});
    CHECK(removeInitial.status == TempoEditStatus::CannotRemoveInitial);
    CHECK(removeInitial.command == nullptr);

    const TempoEditResult moveInitial = ghostnote::core::planEditTempoPoint(
        doc.song(), TempoPointKey{.measure = 0, .offset = {}},
        TempoPointSpec{.at = {.measure = 1, .offset = {}}, .bpm = 100.0});
    CHECK(moveInitial.status == TempoEditStatus::CannotMoveInitial);
    CHECK(moveInitial.command == nullptr);

    // Changing beat unit and BPM on the first point synchronizes startTempo and clears redundant
    // non-gradual offset-0 header mark in a single undo step.
    const auto eighth = ghostnote::core::tempoBeatUnitFromDenominator(8, false);
    REQUIRE(eighth.has_value());
    TempoEditResult editInitial = ghostnote::core::planEditTempoPoint(
        doc.song(), TempoPointKey{.measure = 0, .offset = {}},
        TempoPointSpec{.at = {.measure = 0, .offset = {}}, .bpm = 84.0, .beatUnit = *eighth});
    REQUIRE(editInitial.status == TempoEditStatus::Ok);
    REQUIRE(editInitial.command != nullptr);
    doc.execute(std::move(editInitial.command));

    CHECK_THAT(doc.song().startTempo().bpm(), WithinAbs(84.0, 1e-9));
    CHECK(doc.song().startTempo().beatUnit() == *eighth);
    CHECK_THAT(doc.song().tempoAt(0).bpm(), WithinAbs(84.0, 1e-9));
    CHECK(doc.song().tempoAt(0).beatUnit() == *eighth);
    CHECK(doc.song().measureHeader(0).tempoChanges.empty());

    doc.undo();
    CHECK_THAT(doc.song().startTempo().bpm(), WithinAbs(120.0, 1e-9));
    CHECK(doc.song().startTempo().beatUnit() == Duration{NoteValue::Quarter});
    CHECK(doc.song().measureHeader(0).tempoChanges.size() == 1);
}

TEST_CASE("Tempo edit: detects occupied targets and replaces or cancels without data loss",
          "[core][tempo]") {
    Document doc(makeSong(6));

    // Add points at measure 2 (index 1) and measure 4 (index 3).
    {
        auto r1 = ghostnote::core::planAddTempoPoint(
            doc.song(), TempoPointSpec{.at = {.measure = 1}, .bpm = 100.0});
        REQUIRE(r1.status == TempoEditStatus::Ok);
        doc.execute(std::move(r1.command));

        auto r2 = ghostnote::core::planAddTempoPoint(
            doc.song(), TempoPointSpec{.at = {.measure = 3}, .bpm = 140.0});
        REQUIRE(r2.status == TempoEditStatus::Ok);
        doc.execute(std::move(r2.command));
    }
    const auto undoBefore = doc.undoCount();

    // Adding without replaceExisting flags PositionOccupied cleanly.
    const auto conflictAdd = ghostnote::core::planAddTempoPoint(
        doc.song(), TempoPointSpec{.at = {.measure = 3}, .bpm = 160.0}, false);
    REQUIRE(conflictAdd.status == TempoEditStatus::PositionOccupied);
    REQUIRE(conflictAdd.existingAtTarget.has_value());
    CHECK(conflictAdd.existingAtTarget->at.measure == 3);
    CHECK_THAT(conflictAdd.existingAtTarget->tempo.bpm(), WithinAbs(140.0, 1e-9));
    CHECK(conflictAdd.command == nullptr);

    // Moving measure 2 onto occupied measure 4 asks first, then atomically moves + replaces in one
    // undo step when confirmed.
    const auto conflictMove = ghostnote::core::planEditTempoPoint(
        doc.song(), TempoPointKey{.measure = 1},
        TempoPointSpec{.at = {.measure = 3}, .bpm = 165.0, .gradual = true}, false);
    REQUIRE(conflictMove.status == TempoEditStatus::PositionOccupied);
    REQUIRE(conflictMove.existingAtTarget.has_value());
    CHECK_THAT(conflictMove.existingAtTarget->tempo.bpm(), WithinAbs(140.0, 1e-9));

    auto replaceMove = ghostnote::core::planEditTempoPoint(
        doc.song(), TempoPointKey{.measure = 1},
        TempoPointSpec{.at = {.measure = 3}, .bpm = 165.0, .gradual = true}, true);
    REQUIRE(replaceMove.status == TempoEditStatus::Ok);
    REQUIRE(replaceMove.command != nullptr);
    doc.execute(std::move(replaceMove.command));

    CHECK(doc.undoCount() == undoBefore + 1);
    CHECK(doc.song().measureHeader(1).tempoChanges.empty());
    REQUIRE(doc.song().measureHeader(3).tempoChanges.size() == 1);
    CHECK_THAT(doc.song().measureHeader(3).tempoChanges.front().tempo.bpm(),
               WithinAbs(165.0, 1e-9));
    CHECK(doc.song().measureHeader(3).tempoChanges.front().gradual);

    // Single undo restores both the moved measure 2 point and replaced measure 4 point.
    doc.undo();
    REQUIRE(doc.song().measureHeader(1).tempoChanges.size() == 1);
    CHECK_THAT(doc.song().measureHeader(1).tempoChanges.front().tempo.bpm(),
               WithinAbs(100.0, 1e-9));
    REQUIRE(doc.song().measureHeader(3).tempoChanges.size() == 1);
    CHECK_THAT(doc.song().measureHeader(3).tempoChanges.front().tempo.bpm(),
               WithinAbs(140.0, 1e-9));
}

TEST_CASE("Tempo edit: rejects invalid measures, offsets, BPMs and beat units untouched",
          "[core][tempo]") {
    Song song = makeSong(4);
    const TempoMap beforeMap(song);

    CHECK(
        ghostnote::core::planAddTempoPoint(song, TempoPointSpec{.at = {.measure = 4}, .bpm = 120.0})
            .status == TempoEditStatus::InvalidMeasure);
    CHECK(ghostnote::core::planAddTempoPoint(
              song, TempoPointSpec{.at = {.measure = 1, .offset = Fraction(1)}, .bpm = 120.0})
              .status == TempoEditStatus::InvalidOffset);
    CHECK(ghostnote::core::planAddTempoPoint(
              song, TempoPointSpec{.at = {.measure = 1, .offset = Fraction(-1, 4)}, .bpm = 120.0})
              .status == TempoEditStatus::InvalidOffset);
    CHECK(ghostnote::core::planAddTempoPoint(song, TempoPointSpec{.at = {.measure = 1}, .bpm = 9.9})
              .status == TempoEditStatus::InvalidBpm);
    CHECK(ghostnote::core::planAddTempoPoint(song,
                                             TempoPointSpec{.at = {.measure = 1}, .bpm = 1000.0})
              .status == TempoEditStatus::InvalidBpm);
    CHECK(ghostnote::core::planAddTempoPoint(
              song,
              TempoPointSpec{.at = {.measure = 1}, .bpm = std::numeric_limits<double>::quiet_NaN()})
              .status == TempoEditStatus::InvalidBpm);
    CHECK(ghostnote::core::planAddTempoPoint(
              song, TempoPointSpec{.at = {.measure = 1},
                                   .bpm = 120.0,
                                   .beatUnit = Duration(NoteValue::DoubleWhole)})
              .status == TempoEditStatus::InvalidBeatUnit);
    CHECK_FALSE(ghostnote::core::tempoBeatUnitFromDenominator(3, false).has_value());

    CHECK(ghostnote::core::planRemoveTempoPoint(song, TempoPointKey{.measure = 2}).status ==
          TempoEditStatus::PointNotFound);

    CHECK(TempoMap(song).measureStarts(song) == beforeMap.measureStarts(song));
}

TEST_CASE("Tempo edit: the first point can be gradual, and its ramp plays", "[core][tempo]") {
    // ADR-0082: the model holds it, playback times it, every caller sets it.
    Document doc(makeSong(3));
    doc.execute(change(doc.song(), {.bpm = 60.0}));
    doc.execute(change(doc.song(), {.at = {.measure = 2}, .bpm = 120.0}));
    doc.execute(change(doc.song(), {.gradual = true}));
    CHECK(doc.song().measureHeader(0).tempoChanges ==
          std::vector<TempoChange>{{.offset = {}, .tempo = Tempo(60.0), .gradual = true}});
    CHECK(doc.undoName() == "Change tempo");
    // Two 4/4 measures from 60 to 120 last 8 ln 2 seconds.
    const TempoMap map(doc.song());
    CHECK_THAT(map.measureStarts(doc.song())[2], WithinAbs(8.0 * std::log(2.0), 1e-9));

    // Another tempo keeps the ramp; it can be sudden again.
    doc.execute(change(doc.song(), {.bpm = 90.0}));
    CHECK(doc.song().startTempo() == Tempo(90.0));
    CHECK(doc.song().measureHeader(0).tempoChanges.front().gradual);
    doc.execute(change(doc.song(), {.gradual = false}));
    CHECK(doc.song().measureHeader(0).tempoChanges.empty());
    CHECK(status(doc.song(), {.gradual = false}) == TempoEditStatus::NoChange);
}

TEST_CASE("Tempo edit: what a change leaves out is kept", "[core][tempo]") {
    const Duration dottedQuarter(NoteValue::Quarter, 1);
    Song song = makeSong(4);
    song.measureHeader(1).tempoChanges = {
        {.offset = Fraction(1, 2), .tempo = Tempo(70.0, dottedQuarter), .gradual = true}};
    Document doc(song);
    const TempoPointKey inside{.measure = 1, .offset = Fraction(1, 2)};

    doc.execute(change(doc.song(), {.at = inside, .bpm = 92.5}));
    CHECK(
        doc.song().measureHeader(1).tempoChanges.front() ==
        TempoChange{.offset = inside.offset, .tempo = Tempo(92.5, dottedQuarter), .gradual = true});
    CHECK(status(doc.song(), {.at = inside, .bpm = 92.5}) == TempoEditStatus::NoChange);

    // A new point takes the tempo in force there.
    doc.execute(change(doc.song(), {.at = {.measure = 3}, .gradual = true}));
    CHECK(doc.song().measureHeader(3).tempoChanges.front() ==
          TempoChange{.offset = {}, .tempo = Tempo(92.5, dottedQuarter), .gradual = true});
    CHECK(status(doc.song(), {.at = {.measure = 2}, .gradual = false}) ==
          TempoEditStatus::NoChange);

    // Moving a point takes its values along.
    TempoEditResult moved = ghostnote::core::planEditTempoPoint(
        doc.song(), inside, TempoPointSpec{.at = {.measure = 2}});
    REQUIRE(moved.status == TempoEditStatus::Ok);
    doc.execute(std::move(moved.command));
    CHECK(doc.song().measureHeader(1).tempoChanges.empty());
    CHECK(doc.song().measureHeader(2).tempoChanges.front() ==
          TempoChange{.offset = {}, .tempo = Tempo(92.5, dottedQuarter), .gradual = true});
}

TEST_CASE("Tempo edit: a change written over the song's tempo", "[core][tempo]") {
    Song song = makeSong(2);
    song.measureHeader(0).tempoChanges = {{.offset = {}, .tempo = Tempo(90.0)}};
    Document doc(song);

    // What plays is 90: asking for it again is no edit.
    CHECK(status(doc.song(), {.bpm = 90.0}) == TempoEditStatus::NoChange);

    // Taking it away leaves the song's own tempo, which stays.
    TempoEditResult removed = ghostnote::core::planRemoveTempoPoint(doc.song(), {});
    REQUIRE(removed.status == TempoEditStatus::Ok);
    doc.execute(std::move(removed.command));
    CHECK(doc.song().tempoAt(0) == Tempo(120.0));
    CHECK(ghostnote::core::planRemoveTempoPoint(doc.song(), {}).status ==
          TempoEditStatus::CannotRemoveInitial);
}

TEST_CASE("Tempo edit: a song with no measures has its first point", "[core][tempo]") {
    Document doc{Song{}};
    doc.execute(change(doc.song(), {.bpm = 90.0}));
    CHECK(doc.song().startTempo() == Tempo(90.0));
    CHECK(status(doc.song(), {.gradual = true}) == TempoEditStatus::InvalidMeasure);
    CHECK(status(doc.song(), {.at = {.measure = 1}, .bpm = 90.0}) ==
          TempoEditStatus::InvalidMeasure);
}
