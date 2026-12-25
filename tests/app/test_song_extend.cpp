// SPDX-License-Identifier: AGPL-3.0-or-later
#include "songs_to_edit.hpp"
#include <catch2/catch_test_macros.hpp>

namespace {

using ghostnote::core::Beat;
using ghostnote::core::Duration;
using ghostnote::core::Measure;
using ghostnote::core::Note;
using ghostnote::core::Pitch;
using ghostnote::core::ReplaceMeasure;
using ghostnote::core::Step;

Measure fullMeasure() {
    Beat whole;
    whole.duration = *Duration::parse("1");
    whole.notes.push_back(Note{Pitch(Step::C, 0, 4), std::nullopt});
    Measure measure;
    measure.voices[0].beats.push_back(whole);
    return measure;
}

} // namespace

TEST_CASE("Write advance extends the last full voice exactly once through the score",
          "[app][song_extend]") {
    ghostnote::app::testing::SongToEdit fixture("new");
    auto& score = fixture.score;
    const auto last = fixture.opened.measureCount() - 1;
    REQUIRE(score.executeEdit(std::make_unique<ReplaceMeasure>(0, 0, last, fullMeasure())));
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
