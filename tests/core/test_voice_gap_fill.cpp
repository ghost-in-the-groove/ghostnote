// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/document.hpp>
#include <ghostnote/core/validation.hpp>
#include <ghostnote/core/voice_gap_fill.hpp>

#include <catch2/catch_test_macros.hpp>

namespace {

using ghostnote::core::Beat;
using ghostnote::core::Document;
using ghostnote::core::Duration;
using ghostnote::core::Fraction;
using ghostnote::core::Measure;
using ghostnote::core::nameOf;
using ghostnote::core::Note;
using ghostnote::core::NoteValue;
using ghostnote::core::Pitch;
using ghostnote::core::planDeliberateAdvanceFill;
using ghostnote::core::planVoiceGapFill;
using ghostnote::core::previewVoiceGapFill;
using ghostnote::core::ReplaceMeasure;
using ghostnote::core::Song;
using ghostnote::core::Step;
using ghostnote::core::TimeSignature;
using ghostnote::core::Track;
using ghostnote::core::VoiceFill;
using ghostnote::core::voiceFill;
using ghostnote::core::voiceGap;
using ghostnote::core::VoiceGapFillPlan;
using ghostnote::core::VoiceGapFillPreview;
using ghostnote::core::VoiceGapFillStatus;

Song makeSingleTrackSong(TimeSignature time, std::size_t measures) {
    Song song;
    song.addTrack(Track::fromPreset(*ghostnote::core::findInstrumentPreset("piano")));
    song.appendMeasures(measures);
    for (std::size_t m = 0; m < measures; ++m) {
        song.measureHeader(m).timeSignature = time;
    }
    return song;
}

Beat noteBeat(std::string_view durationText, Step step = Step::C) {
    Beat beat;
    beat.duration = *Duration::parse(durationText);
    beat.notes.push_back(Note{Pitch(step, 0, 4), std::nullopt});
    return beat;
}

} // namespace

TEST_CASE("Voice gap fill completes simple, dotted and tuplet passages accurately",
          "[voice_gap_fill][core]") {
    REQUIRE(nameOf(VoiceGapFillStatus::CanFill) == "can-fill");

    SECTION("Simple 4/4 measure") {
        Song song = makeSingleTrackSong(TimeSignature(4, 4), 2);
        Measure m0;
        m0.voices[0].beats.push_back(noteBeat("4"));
        Document doc(std::move(song));
        doc.execute(std::make_unique<ReplaceMeasure>(0, 0, 0, m0));

        VoiceGapFillPlan plan = planVoiceGapFill(doc.song(), 0, 0, 0, 0, false);
        REQUIRE(plan.preview.status == VoiceGapFillStatus::CanFill);
        REQUIRE(plan.preview.gap == Fraction(3, 4));
        REQUIRE(!plan.preview.rests.empty());
        REQUIRE(plan.command != nullptr);

        doc.execute(std::move(plan.command));
        const auto& voice = doc.song().track(0).staff(0).measure(0).voices[0];
        REQUIRE(voiceFill(voice, TimeSignature(4, 4)) == VoiceFill::Complete);
        REQUIRE(voiceGap(voice, TimeSignature(4, 4)) == Fraction(0));
    }

    SECTION("Dotted compound 6/8 measure") {
        Song song = makeSingleTrackSong(TimeSignature(6, 8), 1);
        Measure m0;
        m0.voices[0].beats.push_back(noteBeat("8."));
        Document doc(std::move(song));
        doc.execute(std::make_unique<ReplaceMeasure>(0, 0, 0, m0));

        VoiceGapFillPlan plan = planVoiceGapFill(doc.song(), 0, 0, 0, 0, false);
        REQUIRE(plan.preview.status == VoiceGapFillStatus::CanFill);
        REQUIRE(plan.preview.gap == Fraction(9, 16));
        doc.execute(std::move(plan.command));
        const auto& voice = doc.song().track(0).staff(0).measure(0).voices[0];
        REQUIRE(voiceFill(voice, TimeSignature(6, 8)) == VoiceFill::Complete);
        REQUIRE(voiceGap(voice, TimeSignature(6, 8)) == Fraction(0));
    }

    SECTION("Unfinished triplet passage") {
        Song song = makeSingleTrackSong(TimeSignature(4, 4), 1);
        Measure m0;
        m0.voices[0].beats.push_back(noteBeat("8*3:2"));
        Document doc(std::move(song));
        doc.execute(std::make_unique<ReplaceMeasure>(0, 0, 0, m0));

        VoiceGapFillPlan plan = planVoiceGapFill(doc.song(), 0, 0, 0, 0, false);
        REQUIRE(plan.preview.status == VoiceGapFillStatus::CanFill);
        doc.execute(std::move(plan.command));
        const auto& voice = doc.song().track(0).staff(0).measure(0).voices[0];
        REQUIRE(voiceFill(voice, TimeSignature(4, 4)) == VoiceFill::Complete);
        REQUIRE(voiceGap(voice, TimeSignature(4, 4)) == Fraction(0));
    }
}

TEST_CASE("Voice gap fill isolates indicated voice, keeps navigation read-only, and shares undo "
          "with SE-13",
          "[voice_gap_fill][core]") {
    Song song = makeSingleTrackSong(TimeSignature(4, 4), 2);
    Measure m0;
    m0.voices[0].beats.push_back(noteBeat("4", Step::E)); // voice 0 remains incomplete
    m0.voices[1].beats.push_back(noteBeat("2", Step::G)); // voice 1 has half-note gap
    Measure m1;
    m1.voices[0].beats.push_back(noteBeat("1", Step::A)); // following music in measure 1

    Document doc(std::move(song));
    doc.execute(std::make_unique<ReplaceMeasure>(0, 0, 0, m0));
    doc.execute(std::make_unique<ReplaceMeasure>(0, 0, 1, m1));
    const std::size_t baselineUndo = doc.undoCount();

    // Plain navigation and disabled opt-in remain strictly read-only.
    REQUIRE(planDeliberateAdvanceFill(doc.song(), 0, 0, 0, 1, true, false).command == nullptr);
    REQUIRE(planDeliberateAdvanceFill(doc.song(), 0, 0, 0, 1, false, true).command == nullptr);

    // Filling voice 1 leaves voice 0 and following measure 1 completely untouched.
    VoiceGapFillPlan v1Plan = planVoiceGapFill(doc.song(), 0, 0, 0, 1, false);
    REQUIRE(v1Plan.command != nullptr);
    doc.execute(std::move(v1Plan.command));
    REQUIRE(doc.song().track(0).staff(0).measure(0).voices[0].beats.size() == 1);
    REQUIRE(voiceFill(doc.song().track(0).staff(0).measure(0).voices[1], TimeSignature(4, 4)) ==
            VoiceFill::Complete);
    REQUIRE(doc.song().track(0).staff(0).measure(1).voices[0].beats == m1.voices[0].beats);

    // Incomplete final measure (measure 1, clear voice 0 gap then test fill+append).
    Measure incompleteFinal;
    incompleteFinal.voices[0].beats.push_back(noteBeat("4", Step::B));
    doc.execute(std::make_unique<ReplaceMeasure>(0, 0, 1, incompleteFinal));
    const std::size_t undoBeforeFinal = doc.undoCount();

    VoiceGapFillPlan combo = planDeliberateAdvanceFill(doc.song(), 0, 0, 1, 0, true, true, true);
    REQUIRE(combo.preview.isFinalMeasure);
    REQUIRE(combo.preview.willAppendMeasure);
    REQUIRE(combo.command != nullptr);

    doc.execute(std::move(combo.command));
    REQUIRE(doc.undoCount() == undoBeforeFinal + 1);
    REQUIRE(doc.song().measureCount() == 3);
    REQUIRE(voiceFill(doc.song().track(0).staff(0).measure(1).voices[0], TimeSignature(4, 4)) ==
            VoiceFill::Complete);

    // One undo step reverses both the appended measure and the added rests.
    doc.undo();
    REQUIRE(doc.song().measureCount() == 2);
    REQUIRE(doc.song().track(0).staff(0).measure(1).voices[0].beats.size() == 1);
    REQUIRE(doc.undoCount() == undoBeforeFinal);
    REQUIRE(baselineUndo == 2);
}
