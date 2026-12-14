// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/chord_description.hpp>
#include <ghostnote/core/chord_fingering.hpp>
#include <ghostnote/core/duration.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/measure.hpp>
#include <ghostnote/core/pitch.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tuning.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <optional>
#include <string_view>
#include <vector>

namespace {

using ghostnote::core::Beat;
using ghostnote::core::ChordAnalysis;
using ghostnote::core::describeChordName;
using ghostnote::core::Duration;
using ghostnote::core::findInstrumentPreset;
using ghostnote::core::FingeringValidation;
using ghostnote::core::Fraction;
using ghostnote::core::FretPosition;
using ghostnote::core::HandLimits;
using ghostnote::core::Note;
using ghostnote::core::NoteValue;
using ghostnote::core::parseFretShape;
using ghostnote::core::Pitch;
using ghostnote::core::reservedStringsAt;
using ghostnote::core::Song;
using ghostnote::core::Step;
using ghostnote::core::Track;
using ghostnote::core::Tuning;
using ghostnote::core::validateChordFingering;

bool hasRejection(const FingeringValidation& validation, std::string_view code) {
    return std::ranges::any_of(validation.rejections,
                               [code](const auto& r) { return r.code == code; });
}

} // namespace

TEST_CASE("Chord fingering accepts open C and recomputes sounding pitches", "[core][chord]") {
    const Tuning guitar = Tuning::standardGuitar();
    const auto shape = parseFretShape("x32010", guitar.stringCount());
    REQUIRE(shape.has_value());
    const std::optional<ChordAnalysis> cMajor = describeChordName("C");
    REQUIRE(cMajor.has_value());

    const FingeringValidation v = validateChordFingering(guitar, *shape, 0, {}, {}, &*cMajor);
    CHECK(v.playable);
    CHECK(v.barres.empty());
    CHECK(v.fingersUsed == 3);
    CHECK(v.stoppedSpan == 2);
    CHECK(v.assumedLimits == HandLimits{});
    REQUIRE(v.strings.size() == 6);
    CHECK(v.strings[0].pitch->toString() == "E4");
    CHECK(v.strings[1].pitch->toString() == "C4");
    CHECK(v.strings[2].pitch->toString() == "G3");
    CHECK(v.strings[3].pitch->toString() == "E3");
    CHECK(v.strings[4].pitch->toString() == "C3");
    CHECK_FALSE(v.strings[5].pitch.has_value());
}

TEST_CASE("Chord fingering proves full and partial barres and recomputes pitches",
          "[core][chord]") {
    const Tuning guitar = Tuning::standardGuitar();

    // Full F barre: 133211
    const auto fullF = parseFretShape("133211", guitar.stringCount());
    REQUIRE(fullF.has_value());
    const std::optional<ChordAnalysis> fMajor = describeChordName("F");
    REQUIRE(fMajor.has_value());
    const FingeringValidation fv = validateChordFingering(guitar, *fullF, 0, {}, {}, &*fMajor);
    CHECK(fv.playable);
    CHECK(fv.fingersUsed == 4);
    REQUIRE(fv.barres.size() == 1);
    CHECK(fv.barres[0].finger == 1);
    CHECK(fv.barres[0].fret == 1);
    CHECK(fv.barres[0].highString == 1);
    CHECK(fv.barres[0].lowString == 6);
    CHECK(fv.strings[5].pitch->toString() == "F2");

    // Partial barre on strings 1..2: xx3211
    const auto partialF = parseFretShape("xx3211", guitar.stringCount());
    REQUIRE(partialF.has_value());
    const FingeringValidation pfv = validateChordFingering(guitar, *partialF, 0, {}, {}, &*fMajor);
    CHECK(pfv.playable);
    CHECK(pfv.fingersUsed <= 4);

    // Double barre Bb major: x13331 (with 2-finger limit requires 2 barres: 1..5@1 and 2..4@3)
    const auto bb = parseFretShape("x13331", guitar.stringCount());
    REQUIRE(bb.has_value());
    const std::optional<ChordAnalysis> bbMajor = describeChordName("Bb");
    REQUIRE(bbMajor.has_value());
    HandLimits twoFingers;
    twoFingers.maxFingers = 2;
    const FingeringValidation bbv =
        validateChordFingering(guitar, *bb, 0, twoFingers, {}, &*bbMajor);
    CHECK(bbv.playable);
    CHECK(bbv.fingersUsed == 2);
    CHECK(bbv.barres.size() == 2);
}

TEST_CASE("Chord fingering rejects impossible stretches, too many fingers, and obstructed open "
          "strings",
          "[core][chord]") {
    const Tuning guitar = Tuning::standardGuitar();

    // Impossible stretch: span 6 > default maxSpan 4
    const auto stretch = parseFretShape("1xxxx7", guitar.stringCount());
    REQUIRE(stretch.has_value());
    const FingeringValidation sv = validateChordFingering(guitar, *stretch);
    CHECK_FALSE(sv.playable);
    CHECK(hasRejection(sv, "impossible-stretch"));
    CHECK(sv.assumedLimits.maxSpan == 4);

    HandLimits wideReach;
    wideReach.maxSpan = 6;
    CHECK(validateChordFingering(guitar, *stretch, 0, wideReach).playable);

    // Too many independent fingers: x43212 has 5 stopped notes with fret 1 blocking fret 2 barre
    const auto fiveFingers = parseFretShape("x43212", guitar.stringCount());
    REQUIRE(fiveFingers.has_value());
    const FingeringValidation ffv = validateChordFingering(guitar, *fiveFingers);
    CHECK_FALSE(ffv.playable);
    CHECK(hasRejection(ffv, "too-many-fingers"));

    // Forbidding barres rejects 133211
    const auto fullF = parseFretShape("133211", guitar.stringCount());
    REQUIRE(fullF.has_value());
    HandLimits noBarres;
    noBarres.allowBarres = false;
    const FingeringValidation nbv = validateChordFingering(guitar, *fullF, 0, noBarres);
    CHECK_FALSE(nbv.playable);
    CHECK(hasRejection(nbv, "too-many-fingers"));

    // Obstructed open string: 134201 needs a fret-1 barre from string 1 to 6, blocked by open s2
    const auto obstructed = parseFretShape("134201", guitar.stringCount());
    REQUIRE(obstructed.has_value());
    const FingeringValidation ov = validateChordFingering(guitar, *obstructed);
    CHECK_FALSE(ov.playable);
    CHECK(hasRejection(ov, "barre-obstructs-open-string"));
}

TEST_CASE("Chord fingering rejects out-of-range frets, missing required tones, and reserved "
          "strings",
          "[core][chord]") {
    const Tuning guitar = Tuning::standardGuitar();

    // Out-of-range fret (capo 5 + relative fret 20 = physical 25 > maxFret 24)
    const auto highShape = parseFretShape("x-20-x-x-x-x", guitar.stringCount());
    REQUIRE(highShape.has_value());
    const FingeringValidation hv = validateChordFingering(guitar, *highShape, 5);
    CHECK_FALSE(hv.playable);
    CHECK(hasRejection(hv, "fret-out-of-range"));

    // Missing required tone: open C (x32010) lacks Eb for Cm and B for Cmaj7
    const auto cShape = parseFretShape("x32010", guitar.stringCount());
    REQUIRE(cShape.has_value());
    const std::optional<ChordAnalysis> cMin = describeChordName("Cm");
    REQUIRE(cMin.has_value());
    const FingeringValidation mv = validateChordFingering(guitar, *cShape, 0, {}, {}, &*cMin);
    CHECK_FALSE(mv.playable);
    CHECK(hasRejection(mv, "missing-required-tone"));

    // Reserved strings held by another voice and by a tie in the active voice
    Song song;
    song.appendMeasures(1);
    const auto* guitarPreset = findInstrumentPreset("electric-guitar");
    REQUIRE(guitarPreset != nullptr);
    song.addTrack(Track::fromPreset(*guitarPreset));
    auto& measure = song.track(0).staff(0).measure(0);

    // Voice 1 holds string 6 (E2) over the entire measure.
    measure.voices[1].beats.push_back(Beat{
        .duration = Duration{NoteValue::Whole},
        .notes = {Note{.pitch = Pitch(Step::E, 0, 2),
                       .position = FretPosition{.string = 6, .fret = 0}}},
    });
    // Voice 0 has a quarter note on string 4 tied into the second quarter beat.
    measure.voices[0].beats.push_back(Beat{
        .duration = Duration{NoteValue::Quarter},
        .notes = {Note{.pitch = Pitch(Step::D, 0, 3),
                       .position = FretPosition{.string = 4, .fret = 0}}},
    });
    Note tiedD;
    tiedD.pitch = Pitch(Step::D, 0, 3);
    tiedD.position = FretPosition{.string = 4, .fret = 0};
    tiedD.effects.tiedFromPrevious = true;
    measure.voices[0].beats.push_back(Beat{
        .duration = Duration{NoteValue::Quarter},
        .notes = {tiedD},
    });

    const std::vector<int> reserved = reservedStringsAt(song, 0, 0, 0, Fraction(1, 4), 0);
    CHECK(reserved == std::vector<int>{4, 6});

    // Open C (x32010) uses string 4 (reserved by tie), so it must be rejected.
    const FingeringValidation rv = validateChordFingering(guitar, *cShape, 0, {}, reserved);
    CHECK_FALSE(rv.playable);
    CHECK(hasRejection(rv, "reserved-string-conflict"));

    // Muting strings 4 and 6 makes the remaining shape avoid reserved strings.
    const auto avoided = parseFretShape("x3x010", guitar.stringCount());
    REQUIRE(avoided.has_value());
    CHECK(validateChordFingering(guitar, *avoided, 0, {}, reserved).playable);
}
