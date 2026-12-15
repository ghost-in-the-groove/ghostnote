// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/document.hpp>
#include <ghostnote/core/song_extend.hpp>

#include <catch2/catch_test_macros.hpp>

namespace {

using ghostnote::core::Beat;
using ghostnote::core::Document;
using ghostnote::core::Duration;
using ghostnote::core::findInstrumentPreset;
using ghostnote::core::KeyMode;
using ghostnote::core::KeySignature;
using ghostnote::core::Measure;
using ghostnote::core::MeasureHeader;
using ghostnote::core::nameOf;
using ghostnote::core::Note;
using ghostnote::core::Pitch;
using ghostnote::core::planExtendSongAtEnd;
using ghostnote::core::ReplaceMeasure;
using ghostnote::core::shouldShowAddMeasureTarget;
using ghostnote::core::Song;
using ghostnote::core::SongExtendContext;
using ghostnote::core::SongExtendOutcome;
using ghostnote::core::SongExtendPlan;
using ghostnote::core::SongExtendTrigger;
using ghostnote::core::Step;
using ghostnote::core::Tempo;
using ghostnote::core::TimeSignature;
using ghostnote::core::Track;
using ghostnote::core::TripletFeel;

Song makeCompletedFinalMeasureSong() {
    Song song;
    song.addTrack(Track::fromPreset(*findInstrumentPreset("electric-guitar")));
    song.addTrack(Track::fromPreset(*findInstrumentPreset("electric-bass")));
    song.setStartTempo(Tempo(140));
    song.appendMeasures(2);

    MeasureHeader& finalHdr = song.measureHeader(1);
    finalHdr.timeSignature = TimeSignature(6, 8);
    finalHdr.keySignature = KeySignature(2, KeyMode::Major); // D major
    finalHdr.tripletFeel = TripletFeel::Eighth;
    finalHdr.repeatStart = true;
    finalHdr.repeatTimes = 2;
    finalHdr.alternateEndings = 1;
    finalHdr.doubleBar = true;
    finalHdr.section = "Chorus";
    song.measureHeader(0) = finalHdr;

    Measure m1;
    Beat fullBar;
    fullBar.duration = *Duration::parse("2.");
    fullBar.notes.push_back(Note{Pitch(Step::D, 0, 4), std::nullopt});
    m1.voices[0].beats.push_back(fullBar);
    Document tmp(std::move(song));
    tmp.execute(std::make_unique<ReplaceMeasure>(0, 0, 1, m1));
    return tmp.song();
}

} // namespace

TEST_CASE("Song extend appends one continuation measure across tracks and supports undo",
          "[song_extend][core]") {
    REQUIRE(nameOf(SongExtendOutcome::CanAppend) == "can-append");
    REQUIRE(nameOf(SongExtendOutcome::KeyHeldIgnored) == "key-held-ignored");

    Document doc(makeCompletedFinalMeasureSong());
    SongExtendContext ctx;
    ctx.preferenceEnabled = true;
    ctx.writeMode = true;
    ctx.playing = false;
    ctx.targetDismissed = false;
    ctx.track = 0;
    ctx.staff = 0;
    ctx.measure = 1;
    ctx.voice = 0;
    ctx.trigger = SongExtendTrigger::KeyAdvance;

    REQUIRE(shouldShowAddMeasureTarget(doc.song(), ctx));
    SongExtendPlan plan = planExtendSongAtEnd(doc.song(), ctx);
    REQUIRE(plan.outcome == SongExtendOutcome::CanAppend);
    REQUIRE(plan.resultingMeasureCount == 3);
    REQUIRE(plan.command != nullptr);

    doc.execute(std::move(plan.command));
    REQUIRE(doc.song().measureCount() == 3);
    REQUIRE(doc.song().track(0).staff(0).measureCount() == 3);
    REQUIRE(doc.song().track(1).staff(0).measureCount() == 3);

    const MeasureHeader& appended = doc.song().measureHeader(2);
    REQUIRE(appended.timeSignature == TimeSignature(6, 8));
    REQUIRE(appended.keySignature == KeySignature(2, KeyMode::Major));
    REQUIRE(appended.tripletFeel == TripletFeel::Eighth);
    REQUIRE(!appended.repeatStart);
    REQUIRE(appended.repeatTimes == 0);
    REQUIRE(appended.alternateEndings == 0);
    REQUIRE(!appended.doubleBar);
    REQUIRE(appended.section.empty());

    doc.undo();
    REQUIRE(doc.song().measureCount() == 2);
}

TEST_CASE("Song extend blocks auto-repeat, Select mode, empty measures, playback and dismissal",
          "[song_extend][core]") {
    const Song completed = makeCompletedFinalMeasureSong();

    SongExtendContext base;
    base.preferenceEnabled = true;
    base.writeMode = true;
    base.measure = 1;

    // Holding Right (auto-repeat) never extends.
    auto held = base;
    held.trigger = SongExtendTrigger::KeyAutoRepeat;
    REQUIRE(planExtendSongAtEnd(completed, held).outcome == SongExtendOutcome::KeyHeldIgnored);
    REQUIRE(planExtendSongAtEnd(completed, held).command == nullptr);

    // Select navigation (writeMode = false) never extends.
    auto selectMode = base;
    selectMode.writeMode = false;
    REQUIRE(!shouldShowAddMeasureTarget(completed, selectMode));
    REQUIRE(planExtendSongAtEnd(completed, selectMode).outcome == SongExtendOutcome::NotWriteMode);
    REQUIRE(planExtendSongAtEnd(completed, selectMode).command == nullptr);

    // Playback active never extends.
    auto playing = base;
    playing.playing = true;
    REQUIRE(!shouldShowAddMeasureTarget(completed, playing));
    REQUIRE(planExtendSongAtEnd(completed, playing).outcome == SongExtendOutcome::PlaybackActive);

    // Preference disabled blocks KeyAdvance, but allows ProvisionalTargetClick.
    auto prefOff = base;
    prefOff.preferenceEnabled = false;
    REQUIRE(planExtendSongAtEnd(completed, prefOff).outcome ==
            SongExtendOutcome::PreferenceDisabled);
    prefOff.trigger = SongExtendTrigger::ProvisionalTargetClick;
    REQUIRE(planExtendSongAtEnd(completed, prefOff).outcome == SongExtendOutcome::CanAppend);

    // Dismissed target hides target and refuses extension.
    auto dismissed = base;
    dismissed.targetDismissed = true;
    REQUIRE(!shouldShowAddMeasureTarget(completed, dismissed));
    REQUIRE(planExtendSongAtEnd(completed, dismissed).outcome ==
            SongExtendOutcome::TargetDismissed);

    // Empty final measure (e.g., on track 1 voice 0) refuses extension.
    auto emptyTrack = base;
    emptyTrack.track = 1;
    REQUIRE(!shouldShowAddMeasureTarget(completed, emptyTrack));
    REQUIRE(planExtendSongAtEnd(completed, emptyTrack).outcome ==
            SongExtendOutcome::FinalMeasureEmpty);
}
