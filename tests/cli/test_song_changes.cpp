// SPDX-License-Identifier: AGPL-3.0-or-later
// What a run of edit steps changed (ADR-0232), which `edit --changes` replies
// with in place of the song: the measures, the tracks, the rest of the song
// and the issues raised and cleared.
#include <ghostnote/core/document.hpp>
#include <ghostnote/core/percussion.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/validation.hpp>
#include <ghostnote/steps/edit_steps.hpp>
#include <ghostnote/steps/replies.hpp>
#include <ghostnote/steps/song_changes.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <filesystem>
#include <initializer_list>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using ghostnote::core::Document;
using ghostnote::core::IssueKind;
using ghostnote::core::Song;
using ghostnote::core::TrackChange;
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

std::vector<TrackChange> changed(std::size_t track, std::vector<std::string_view> parts) {
    return {{.track = track, .parts = std::move(parts)}};
}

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
    CHECK(run.changes({"rename-track 0 Lead"}).tracks == changed(0, {"name"}));
    CHECK(run.changes({"tuning 0 guitar-drop-d"}).tracks == changed(0, {"staves"}));
    const auto added = run.changes({"add-track electric-bass"});
    CHECK(added.tracks == changed(1, {"new"}));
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

TEST_CASE("Song changes: a track's colour, send, effects and rigs, and the buses",
          "[cli][changes]") {
    Run run;
    CHECK(run.changes({"track-colour 0 #ff8800"}).tracks == changed(0, {"colour"}));
    CHECK(run.changes({"playing-style 0 pick-down"}).tracks == changed(0, {"playing-style"}));
    CHECK(run.changes({"vary-takes 0 off"}).tracks == changed(0, {"varied-takes"}));
    CHECK(run.changes({"doubled 0 on"}).tracks == changed(0, {"doubled"}));
    CHECK(run.changes({"human-touch 0 on"}).tracks == changed(0, {"human-touch"}));
    CHECK(run.changes({"smart-articulations 0 on"}).tracks == changed(0, {"smart-articulations"}));
    CHECK(run.changes({"send 0 reverb 0.4"}).tracks == changed(0, {"sends"}));
    CHECK(run.changes({"effect-add 0 compressor"}).tracks == changed(0, {"effects"}));
    CHECK(run.changes({"rig-add 0 Crunch"}).tracks == changed(0, {"rigs"}));
    CHECK(run.changes({"rig-change 0 1 1"}).tracks == changed(0, {"rig-changes"}));
    const auto bus = run.changes({"effect-add master limiter"});
    CHECK(bus.tracks.empty());
    CHECK(bus.song == std::vector<std::string_view>{"master-bus"});
}

TEST_CASE("Song changes: the reply names the parts that changed", "[cli][changes]") {
    for (const bool json : {false, true}) {
        Run run;
        const Song before = run.doc.song();
        runStep(run.doc, "track-colour 0 #ff8800", run.state);
        runStep(run.doc, "rename-track 0 Lead", run.state);
        const std::string reply =
            ghostnote::steps::changesReply(json, before, run.doc, run.state, 4096);
        CHECK(reply.starts_with(
            json
                ? R"({"changed":{"measures":[],"tracks":[{"track":0,"parts":["name","colour"]}],"song":[]})"
                : "changed: tracks 0 (name, colour)\n"));
    }
}

namespace {

// One run of a step: what it needs done first, then the step.
struct Example {
    std::string_view step;
    std::vector<std::string_view> setup{};
};

constexpr std::string_view kStored = "snapshot-store 0 1 0 Clean";
constexpr std::string_view kDrums = "caret 1 0 0";

// Every step at least once. A new step needs its line here.
std::vector<Example> examples() {
    return {
        {.step = "add-track piano"},
        {.step = "remove-track 1"},
        {.step = "rename-track 0 Lead"},
        {.step = "short-name 0 Ld"},
        {.step = "track-colour 0 #ff8800"},
        {.step = "track-icon 0 acoustic-guitar"},
        {.step = "playing-style 0 pick-down"},
        {.step = "vary-takes 0 off"},
        {.step = "doubled 0 on"},
        {.step = "human-touch 0 on"},
        {.step = "smart-articulations 0 on"},
        {.step = "program 0 30"},
        {.step = "insert-measures 1"},
        {.step = "append-measures 1"},
        {.step = "remove-measures 1"},
        {.step = "time 2 3/4"},
        {.step = "key 1 D"},
        {.step = "mix 0 0.5 0.25"},
        {.step = "mix-change 0 1 volume 0.5"},
        {.step = "effect-add 0 compressor"},
        {.step = "effect-add master limiter"},
        {.step = "effect-add reverb eq"},
        {.step = "effect-add delay eq"},
        {.step = "effect-remove 0 0"},
        {.step = "effect-move 0 0 1"},
        {.step = "effect-bypass 0 0 on"},
        {.step = "effect-set 0 0 ratio 8"},
        {.step = "effect-preset 0 0 pedal"},
        {.step = "chain-preset 0 clean-guitar"},
        {.step = "effect-reset 0 0", .setup = {"effect-set 0 0 ratio 8"}},
        {.step = "effect-macro 0 0 amount 0.9"},
        {.step = "effect-change 0 0 ratio 1 8"},
        {.step = "eq-band-add 0 1 bell 500 gain 3"},
        {.step = "eq-band-set 0 1 4 gain 6", .setup = {"eq-band-add 0 1 bell 500 gain 3"}},
        {.step = "eq-band-remove 0 1 4", .setup = {"eq-band-add 0 1 bell 500 gain 3"}},
        {.step = "send 0 reverb 0.4"},
        {.step = "rig-add 0 Crunch"},
        {.step = "rig-copy 0 1 Other"},
        {.step = "rig-rename 0 1 Clean"},
        {.step = "rig-trim 0 1 -4"},
        {.step = "rig-remove 0 1"},
        {.step = "rig-change 0 1 1"},
        {.step = "block-add 0 1 reverb"},
        {.step = "block-remove 0 1 1"},
        {.step = "block-move 0 1 2 before 1"},
        {.step = "block-set 0 1 1 ratio 8"},
        {.step = "block-values 0 1 1 ratio 8"},
        {.step = "block-macro 0 1 1 amount 0.9"},
        {.step = "block-preset 0 1 1 pedal"},
        {.step = "block-reset 0 1 1", .setup = {"block-set 0 1 1 ratio 8"}},
        {.step = "block-kind 0 1 1 limiter"},
        {.step = "block-follow 0 1 3 position wah", .setup = {"block-add 0 1 wah"}},
        {.step = "block-change 0 1 1 ratio 1 8"},
        {.step = "macro-set 0 1 0 Level 0.5"},
        {.step = "macro-clear 0 1 0", .setup = {"macro-set 0 1 0 Level 0.5"}},
        {.step = "macro-assign 0 1 0 1 threshold -30 -10", .setup = {"macro-set 0 1 0 Level 0.5"}},
        {.step = "macro-unassign 0 1 0 1 threshold",
         .setup = {"macro-set 0 1 0 Level 0.5", "macro-assign 0 1 0 1 threshold -30 -10"}},
        {.step = "macro-change 0 1 0 1 0.8", .setup = {"macro-set 0 1 0 Level 0.5"}},
        {.step = kStored},
        {.step = "snapshot-set 0 1 0 1 ratio 8", .setup = {kStored}},
        {.step = "snapshot-values 0 1 0 1 ratio 8", .setup = {kStored}},
        {.step = "snapshot-reset 0 1 0", .setup = {kStored, "snapshot-set 0 1 0 1 ratio 8"}},
        {.step = "snapshot-give 0 1 0 1 ratio", .setup = {kStored, "snapshot-set 0 1 0 1 ratio 8"}},
        {.step = "snapshot-clear 0 1 0", .setup = {kStored}},
        {.step = "block-bypass 0 1 1 on"},
        {.step = "block-file 0 1 3 1 builtin:4x12-closed", .setup = {"block-add 0 1 cabinet"}},
        {.step = "file-find ."},
        {.step = "file-about 0 1 3 1 author Someone",
         .setup = {"block-add 0 1 cabinet", "block-file 0 1 3 1 builtin:4x12-closed"}},
        {.step = "rig-load 0 builtin:lead"},
        {.step = "rig-replace 0 1 builtin:metal"},
        {.step = "rig-order 0 2 1", .setup = {"rig-add 0 Crunch"}},
        {.step = "cable-add 0 1 input 2"},
        {.step = "cable-remove 0 1 input 2", .setup = {"cable-add 0 1 input 2"}},
        {.step = "cable-connect 0 1 input 2"},
        {.step = "cable-move 0 1 input 3 from 1",
         .setup = {"block-add 0 1 eq", "cable-add 0 1 input 3"}},
        {.step = "block-insert 0 1 limiter output"},
        {.step = "path-add 0 1 1 2"},
        {.step = "block-place 0 1 1 2 2"},
        {.step = "rig-layout 0 1", .setup = {"block-place 0 1 1 3 3"}},
        {.step = "tempo 90"},
        {.step = "tempo-from 1 90"},
        {.step = "tempo-gradual 1 on", .setup = {"tempo-from 1 90"}},
        {.step = "feel 0 eighth"},
        {.step = "sign 1 segno"},
        {.step = "jump 3 da-capo"},
        {.step = "repeat 1 start"},
        {.step = "ending 1 1", .setup = {"repeat 0 start", "repeat 2 end 2"}},
        {.step = "barline 1 double"},
        {.step = "section 1 Verse"},
        {.step = "loop 0 1 Intro"},
        {.step = "unloop Intro", .setup = {"loop 0 1 Intro"}},
        {.step = "break 2 system"},
        {.step = "lock-breaks"},
        {.step = "unlock-breaks", .setup = {"lock-breaks"}},
        {.step = "measure-spacing 1 120"},
        {.step = "reset-layout 0 3 spacing", .setup = {"measure-spacing 1 120"}},
        {.step = "layout-settings margin 20"},
        {.step = "title Song"},
        {.step = "credit artist Someone"},
        {.step = "tuning 0 guitar-drop-d"},
        {.step = "note 0 2 5 1 4"},
        {.step = "write 0 0 1 6:7"},
        {.step = "rest 0 0 1"},
        {.step = "fill 0 2", .setup = {"write 0 2 2 6:2"}},
        {.step = "fill-rests 0 2", .setup = {"write 0 2 2 6:2"}},
        {.step = "copy 0 1"},
        {.step = "paste 2", .setup = {"copy 0 1"}},
        {.step = "transpose 2"},
        {.step = "fretting", .setup = {"write 0 0 4 6:12 1:0 6:12 1:0"}},
        {.step = "roll-add 0 2 1/4 C3 4"},
        {.step = "roll-move 0 0 0 0 1 0 E3"},
        {.step = "roll-length 0 0 0 0 8"},
        {.step = "roll-remove 0 0 0 0"},
        {.step = "caret 0 1 0"},
        {.step = "voice 2"},
        {.step = "swap-voices 1 2"},
        {.step = "move-voice 1 2"},
        {.step = "clear-voice"},
        {.step = "right"},
        {.step = "left", .setup = {"right"}},
        {.step = "up"},
        {.step = "down", .setup = {"up"}},
        {.step = "next-measure"},
        {.step = "previous-measure", .setup = {"next-measure"}},
        {.step = "typing insert"},
        {.step = "fret 7"},
        {.step = "pitch C", .setup = {"caret 0 0 0 6"}},
        {.step = "shift 1"},
        {.step = "string down", .setup = {"caret 0 0 1 5"}},
        {.step = "shift-string up", .setup = {"write 0 0 1 6:7"}},
        {.step = "duration 8"},
        {.step = "delete"},
        {.step = "delete-beat"},
        {.step = "insert-rest"},
        {.step = "percussion hit 42", .setup = {kDrums}},
        {.step = "percussion extract 2", .setup = {kDrums, "percussion hit 42"}},
        {.step = "percussion mix 9 75 -25 0 0", .setup = {kDrums}},
        {.step = "percussion brushes 1", .setup = {kDrums}},
        {.step = "percussion microphone 25 90", .setup = {kDrums}},
        {.step = "percussion assign 1 46", .setup = {kDrums}},
        {.step = "drum 38", .setup = {kDrums}},
        {.step = "effect palm-mute"},
        {.step = "bend bend"},
        {.step = "strum down"},
        {.step = "pick down"},
        {.step = "scrape down"},
        {.step = "golpe on"},
        {.step = "stress sf"},
        {.step = "fade in"},
        {.step = "bowing pizzicato"},
        {.step = "bar-vibrato wide"},
        {.step = "sticking right", .setup = {kDrums, "percussion hit 42"}},
        {.step = "hat-pedal 20", .setup = {kDrums, "percussion hit 42"}},
        {.step = "hat-pedal 20 127", .setup = {kDrums, "percussion hit 42"}},
        {.step = "buzz-roll on", .setup = {kDrums, "percussion hit 42"}},
        {.step = "tremolo 16"},
        {.step = "whammy dive"},
        {.step = "bass tap"},
        {.step = "grace 2"},
        {.step = "dynamic ff"},
        {.step = "velocity 100"},
        {.step = "timing start +3"},
        {.step = "hairpin crescendo"},
        {.step = "fermata normal"},
        {.step = "slur on"},
        {.step = "ottava 8va"},
        {.step = "pedal down"},
        {.step = "breath comma"},
        {.step = "wah open"},
        {.step = "chord Am7"},
        {.step = "text Hi"},
        {.step = "room 2"},
        {.step = "lyrics 1 0 la"},
        {.step = "lyric spanish line 0 la"},
        {.step = "clef bass"},
        {.step = "simile 1", .setup = {"caret 0 2 0"}},
        {.step = "slide-in from-below"},
        {.step = "slide-out downwards"},
        {.step = "vibrato wide"},
        {.step = "palm-mute 70"},
        {.step = "accent marcato"},
        {.step = "trill on"},
        {.step = "ornament turn"},
        {.step = "fingering 1"},
        {.step = "pluck p"},
        {.step = "harmonic natural", .setup = {"write 0 0 1 6:12"}},
        {.step = "save"},
        {.step = "undo", .setup = {"title Song"}},
        {.step = "redo", .setup = {"title Song", "undo"}},
    };
}

// The steps that move the caret, copy, save or look: they leave the song.
constexpr std::array<std::string_view, 10> kLeaveTheSong{
    "caret",  "voice", "right", "left",     "next-measure", "previous-measure",
    "typing", "copy",  "save",  "file-find"};
constexpr std::array<std::string_view, 2> kMoveTheString{"up", "down"};

// A guitar with notes, a rig and effects, and drums whose kit names a sound.
Document aBand() {
    Run run;
    for (const std::string_view step :
         {"add-track drum-kit", "write 0 0 4 6:0 5:2 4:2 3:2", "write 0 1 4 6:1 5:3 4:3 3:3",
          "write 0 2 4 6:3 r r r", "write 0 3 4 6:5 5:5 4:5 3:5", "rig-add 0 Amp",
          "block-add 0 1 compressor", "block-add 0 1 eq", "effect-add 0 compressor",
          "effect-add 0 eq"}) {
        runStep(run.doc, step, run.state);
    }
    Song song = run.doc.song();
    ghostnote::core::DrumKit kit;
    kit.sources.push_back({.piece = "Snare", .technique = "Hit", .midi = 38, .id = 38});
    ghostnote::core::SharedOptional<ghostnote::core::DrumKit> shared(std::move(kit));
    song.track(1).swapDrumKit(shared);
    return Document(std::move(song));
}

} // namespace

TEST_CASE("Song changes: every step that changes the song says how", "[cli][changes]") {
    const std::vector<Example> all = examples();
    for (const std::string_view verb : ghostnote::steps::stepVerbs()) {
        CAPTURE(verb);
        CHECK(std::ranges::any_of(all, [verb](const Example& example) {
            return example.step.substr(0, example.step.find(' ')) == verb;
        }));
    }
    const Document band = aBand();
    for (const Example& example : all) {
        CAPTURE(example.step);
        Document doc(band.song());
        StepState state;
        state.fontMetadata = std::filesystem::path(GHOSTNOTE_FONT_DIR) / "Bravura.json";
        runStep(doc, "caret 0 0 0 6", state);
        for (const std::string_view step : example.setup) {
            runStep(doc, step, state);
        }
        const Song before = doc.song();
        runStep(doc, example.step, state);
        const auto changes = songChanges(before, doc.song());
        // Never "nothing" for a song that did change.
        CHECK(changes.nothing() == (before == doc.song()));
        const std::string_view verb = example.step.substr(0, example.step.find(' '));
        CHECK(changes.nothing() == (std::ranges::contains(kLeaveTheSong, verb) ||
                                    std::ranges::contains(kMoveTheString, verb)));
        CHECK_FALSE(std::ranges::contains(changes.song, "other"));
        for (const TrackChange& track : changes.tracks) {
            CHECK_FALSE(std::ranges::contains(track.parts, "other"));
        }
    }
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
