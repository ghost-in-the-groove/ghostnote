// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/validation.hpp>

#include "voice_gap_fill_model.hpp"
#include <catch2/catch_test_macros.hpp>

namespace {

using ghostnote::app::VoiceGapFillModel;
using ghostnote::core::Beat;
using ghostnote::core::Document;
using ghostnote::core::Duration;
using ghostnote::core::Measure;
using ghostnote::core::Note;
using ghostnote::core::Pitch;
using ghostnote::core::ReplaceMeasure;
using ghostnote::core::Song;
using ghostnote::core::Step;
using ghostnote::core::TimeSignature;
using ghostnote::core::Track;
using ghostnote::core::VoiceFill;
using ghostnote::core::voiceFill;

} // namespace

TEST_CASE("VoiceGapFillModel previews markers, gates Write advance, and shares final-measure undo",
          "[voice_gap_fill][app]") {
    Song song;
    song.addTrack(Track::fromPreset(*ghostnote::core::findInstrumentPreset("piano")));
    song.appendMeasures(1);
    song.measureHeader(0).timeSignature = TimeSignature(4, 4);

    Measure m0;
    Beat note;
    note.duration = *Duration::parse("4");
    note.notes.push_back(Note{Pitch(Step::C, 0, 4), std::nullopt});
    m0.voices[1].beats.push_back(note);

    Document doc(std::move(song));
    doc.execute(std::make_unique<ReplaceMeasure>(0, 0, 0, m0));

    VoiceGapFillModel model;
    REQUIRE(!model.autoFillOnWriteAdvance());

    model.inspectGapMarker(doc.song(), 0, 0, 0, 1, true);
    REQUIRE(model.status() == QStringLiteral("can-fill"));
    REQUIRE(model.canFill());
    REQUIRE(model.isFinalMeasure());
    REQUIRE(model.willAppendMeasure());
    REQUIRE(model.gapNumerator() == 3);
    REQUIRE(model.gapDenominator() == 4);
    REQUIRE(!model.restDurations().isEmpty());
    REQUIRE(!model.summary().isEmpty());

    // Plain navigation and default opt-in leave document unchanged.
    REQUIRE(!model.onDeliberateAdvance(doc, 0, 0, 0, 1, false, true));
    REQUIRE(!model.onDeliberateAdvance(doc, 0, 0, 0, 1, true, true));
    REQUIRE(doc.song().measureCount() == 1);

    // Explicit opt-in + Write mode fills voice 1 and appends a bar in one undo step.
    model.setAutoFillOnWriteAdvance(true);
    REQUIRE(model.onDeliberateAdvance(doc, 0, 0, 0, 1, true, true));
    REQUIRE(doc.song().measureCount() == 2);
    REQUIRE(voiceFill(doc.song().track(0).staff(0).measure(0).voices[1], TimeSignature(4, 4)) ==
            VoiceFill::Complete);
    REQUIRE(doc.song().track(0).staff(0).measure(0).voices[0].isEmpty());

    doc.undo();
    REQUIRE(doc.song().measureCount() == 1);
    REQUIRE(doc.song().track(0).staff(0).measure(0).voices[1].beats.size() == 1);
}
