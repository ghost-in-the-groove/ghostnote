// SPDX-License-Identifier: AGPL-3.0-or-later
// What a run of edit steps changed (ADR-0232), which `edit --changes` replies
// with in place of the song: the measures, the tracks, the rest of the song
// and the issues raised and cleared.
#include <ghostnote/core/document.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/validation.hpp>
#include <ghostnote/steps/edit_steps.hpp>
#include <ghostnote/steps/song_changes.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <initializer_list>
#include <string_view>
#include <utility>
#include <vector>

using ghostnote::core::Document;
using ghostnote::core::IssueKind;
using ghostnote::core::Song;
using ghostnote::steps::MeasureSpan;
using ghostnote::steps::runStep;
using ghostnote::steps::songChanges;
using ghostnote::steps::StepState;

namespace {

// A guitar track of four measures, each with a note of its own, so that no
// two measures are equal.
struct Run {
    Document doc;
    StepState state;

    Run() {
        for (const std::string_view step :
             {"add-track electric-guitar", "append-measures 4", "write 0 0 1 6:0",
              "write 0 1 1 6:1", "write 0 2 1 6:2", "write 0 3 1 6:3"}) {
            runStep(doc, step, state);
        }
    }

    // What `steps` change in the song as it is.
    ghostnote::steps::SongChanges changes(std::initializer_list<std::string_view> steps) {
        const Song before = doc.song();
        for (const std::string_view step : steps) {
            runStep(doc, step, state);
        }
        return songChanges(before, doc.song());
    }
};

} // namespace

TEST_CASE("Song changes: none when the steps change nothing", "[cli][changes]") {
    Run run;
    const auto changes = run.changes({"write 0 1 1 6:1", "caret 0 2 0"});
    CHECK(changes.nothing());
    CHECK(changes.raised.empty());
    CHECK(changes.cleared.empty());
}

TEST_CASE("Song changes: the measures written, as spans", "[cli][changes]") {
    Run run;
    const auto changes = run.changes({"write 0 0 1 5:0", "write 0 1 1 5:1", "write 0 3 1 5:3"});
    CHECK(changes.measures ==
          std::vector<MeasureSpan>{{.first = 0, .last = 1}, {.first = 3, .last = 3}});
    CHECK_FALSE(changes.measureCount);
    CHECK(changes.tracks.empty());
    CHECK(changes.song.empty());
}

TEST_CASE("Song changes: a header changed is its measure changed", "[cli][changes]") {
    Run run;
    CHECK(run.changes({"time 2 3/4"}).measures ==
          std::vector<MeasureSpan>{{.first = 2, .last = 3}});
    CHECK(run.changes({"section 1 Verse"}).measures ==
          std::vector<MeasureSpan>{{.first = 1, .last = 1}});
}

TEST_CASE("Song changes: measures inserted or removed, and how many there are", "[cli][changes]") {
    Run run;
    auto changes = run.changes({"insert-measures 1 2"});
    CHECK(changes.measures == std::vector<MeasureSpan>{{.first = 1, .last = 2}});
    CHECK(changes.measureCount == std::pair<std::size_t, std::size_t>{4, 6});

    changes = run.changes({"remove-measures 1 2"});
    CHECK(changes.measures.empty()); // what is left is what was there
    CHECK(changes.measureCount == std::pair<std::size_t, std::size_t>{6, 4});
}

TEST_CASE("Song changes: a track's own settings, a track added", "[cli][changes]") {
    Run run;
    CHECK(run.changes({"rename-track 0 Lead"}).tracks == std::vector<std::size_t>{0});
    CHECK(run.changes({"tuning 0 guitar-drop-d"}).tracks == std::vector<std::size_t>{0});
    const auto added = run.changes({"add-track electric-bass"});
    CHECK(added.tracks == std::vector<std::size_t>{1});
    CHECK(added.trackCount == std::pair<std::size_t, std::size_t>{1, 2});
    CHECK(added.measures.empty()); // the measures of the tracks both have are the same
}

TEST_CASE("Song changes: the credits, the tempo, the loops, the layout", "[cli][changes]") {
    Run run;
    CHECK(run.changes({"title Song"}).song == std::vector<std::string_view>{"credits"});
    CHECK(run.changes({"tempo 90"}).song == std::vector<std::string_view>{"tempo"});
    CHECK(run.changes({"loop 0 1 Intro"}).song == std::vector<std::string_view>{"loops"});
    CHECK(run.changes({"break 2 system"}).song == std::vector<std::string_view>{"layout"});
}

TEST_CASE("Song changes: the issues raised and cleared", "[cli][changes]") {
    Run run;
    auto changes = run.changes({"write 0 2 2 6:2"});
    REQUIRE(changes.raised.size() == 1);
    CHECK(changes.raised[0].kind == IssueKind::VoiceIncomplete);
    CHECK(changes.raised[0].measure == 2);
    CHECK(changes.cleared.empty());

    changes = run.changes({"fill-rests 0 2"});
    CHECK(changes.raised.empty());
    REQUIRE(changes.cleared.size() == 1);
    CHECK(changes.cleared[0].measure == 2);
    CHECK(changes.measures == std::vector<MeasureSpan>{{.first = 2, .last = 2}});
}

TEST_CASE("Song changes find the same issues as two full checks", "[cli][changes]") {
    using namespace ghostnote::core;
    Run run;
    runStep(run.doc, "add-track piano", run.state);
    Song before = run.doc.song();
    // Keep an unrelated issue on the lower staff. It must not appear on
    // either side of the difference unless that staff also changes.
    auto& lower = before.track(1).staff(1);
    lower.measure(3).voices[0].beats.push_back(
        Beat{.duration = Duration(NoteValue::Half), .notes = {}});
    Song after = before;
    SECTION("A new tuning affects the unchanged measures after it") {
        const auto tuning = Tuning::preset("guitar-drop-d");
        REQUIRE(tuning.has_value());
        after.track(0).staff(0).measure(1).tuning = SharedOptional<Tuning>(*tuning);
    }
    SECTION("A capo affects a whole staff even with all measures shared") {
        auto& staff = after.track(0).staff(0);
        staff.setTuning(staff.tuning(), 2);
    }
    SECTION("A change of meter affects staves with no notes edited") {
        after.measureHeader(0).timeSignature = TimeSignature(3, 4);
    }
    SECTION("A tie loses its predecessor in the previous measure") {
        auto& staff = before.track(0).staff(0);
        auto& tied = staff.measure(1).voices[0].beats.front().notes.front();
        tied = staff.frettedNote(6, 0);
        tied.effects.tiedFromPrevious = true;
        after = before;
        after.track(0).staff(0).measure(0).voices[0].beats.clear();
    }
    SECTION("Only the second staff of the second track changes") {
        after.track(1).staff(1).measure(3).voices[0].beats.clear();
    }
    SECTION("The affected track moves to another index") {
        after.removeTrack(0);
    }
    SECTION("A new measure affects only one staff") {
        after.appendMeasures(1);
        after.track(1).staff(1).measure(4).voices[0].beats = lower.measure(3).voices[0].beats;
    }
    const auto old = validate(before);
    const auto now = validate(after);
    const auto difference = [](std::vector<Issue> issues, const std::vector<Issue>& other) {
        std::erase_if(issues,
                      [&](const Issue& issue) { return std::ranges::contains(other, issue); });
        return issues;
    };
    const auto changes = songChanges(before, after);
    CHECK(changes.raised == difference(now, old));
    CHECK(changes.cleared == difference(old, now));
    CHECK_FALSE((changes.raised.empty() && changes.cleared.empty()));
}
