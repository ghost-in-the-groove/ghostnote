// SPDX-License-Identifier: AGPL-3.0-or-later
#include "song_extend_model.hpp"
#include "songs_to_edit.hpp"
#include <catch2/catch_test_macros.hpp>

namespace {

using ghostnote::app::SongExtendModel;
using ghostnote::core::Beat;
using ghostnote::core::Document;
using ghostnote::core::Duration;
using ghostnote::core::findInstrumentPreset;
using ghostnote::core::Measure;
using ghostnote::core::Note;
using ghostnote::core::Pitch;
using ghostnote::core::ReplaceMeasure;
using ghostnote::core::Song;
using ghostnote::core::Step;
using ghostnote::core::Track;

Document makeReadyDocument() {
    Song song;
    song.addTrack(Track::fromPreset(*findInstrumentPreset("piano")));
    song.appendMeasures(1);

    Measure m0;
    Beat whole;
    whole.duration = *Duration::parse("1");
    whole.notes.push_back(Note{Pitch(Step::C, 0, 4), std::nullopt});
    m0.voices[0].beats.push_back(whole);

    Document doc(std::move(song));
    doc.execute(std::make_unique<ReplaceMeasure>(0, 0, 0, m0));
    return doc;
}

} // namespace

TEST_CASE("SongExtendModel enforces preference, auto-repeat, dismissal, click target and undo",
          "[song_extend][app]") {
    Document doc = makeReadyDocument();
    SongExtendModel model;
    REQUIRE(!model.extendOnWriteAdvance());

    model.updateTargetState(doc.song(), 0, 0, 0, 0, true, false);
    REQUIRE(model.showProvisionalTarget());

    // Default preference off blocks KeyAdvance (non-repeat), while click appends cleanly.
    REQUIRE(!model.advanceRight(doc, 0, 0, 0, 0, true, false, false));
    REQUIRE(model.lastOutcome() == QStringLiteral("preference-disabled"));
    REQUIRE(doc.song().measureCount() == 1);

    REQUIRE(model.clickProvisionalTarget(doc, 0, 0, 0, 0, true, false));
    REQUIRE(doc.song().measureCount() == 2);
    REQUIRE(!model.showProvisionalTarget());

    doc.undo();
    REQUIRE(doc.song().measureCount() == 1);

    // Enable UX-14 preference: auto-repeat is ignored, single advance appends 1 bar,
    // and dismissing target keeps the song from growing.
    model.setExtendOnWriteAdvance(true);
    REQUIRE(!model.advanceRight(doc, 0, 0, 0, 0, true, false, true));
    REQUIRE(model.lastOutcome() == QStringLiteral("key-held-ignored"));

    model.dismissTarget();
    REQUIRE(model.targetDismissed());
    REQUIRE(!model.advanceRight(doc, 0, 0, 0, 0, true, false, false));
    REQUIRE(model.lastOutcome() == QStringLiteral("target-dismissed"));

    model.resetDismissal();
    REQUIRE(model.advanceRight(doc, 0, 0, 0, 0, true, false, false));
    REQUIRE(doc.song().measureCount() == 2);

    doc.undo();
    REQUIRE(doc.song().measureCount() == 1);
}

TEST_CASE("Write advance extends the last full voice exactly once through the score",
          "[app][song_extend]") {
    ghostnote::app::testing::SongToEdit fixture("new");
    auto& score = fixture.score;
    const auto last = fixture.opened.measureCount() - 1;
    auto ready = makeReadyDocument();
    REQUIRE(score.executeEdit(
        std::make_unique<ReplaceMeasure>(0, 0, last, ready.song().track(0).staff(0).measure(0))));
    REQUIRE_FALSE(score.canExtendWriting());
    score.caretToMeasure(static_cast<int>(last));
    REQUIRE(score.canExtendWriting());
    REQUIRE(score.extendWriting(false));
    REQUIRE_FALSE(score.extendWriting(false));
    REQUIRE(fixture.laidOut());
    CHECK(score.editedSong()->measureCount() == last + 2);
    score.undo();
    REQUIRE(fixture.laidOut());
    CHECK(score.editedSong()->measureCount() == last + 1);
}
