// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/chord_description.hpp>
#include <ghostnote/core/chord_instrument.hpp>
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/pitch.hpp>
#include <ghostnote/core/retune.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tuning.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <optional>
#include <stdexcept>

namespace {

using ghostnote::core::ChordAnalysis;
using ghostnote::core::describeChordName;
using ghostnote::core::findInstrumentPreset;
using ghostnote::core::Instrument;
using ghostnote::core::InstrumentKind;
using ghostnote::core::lowestSoundingMidi;
using ghostnote::core::makeTuningChange;
using ghostnote::core::Pitch;
using ghostnote::core::resolveChordInstrument;
using ghostnote::core::ResolvedInstrument;
using ghostnote::core::Retune;
using ghostnote::core::Song;
using ghostnote::core::Staff;
using ghostnote::core::Step;
using ghostnote::core::Track;
using ghostnote::core::Tuning;
using ghostnote::core::TuningChange;

Song songWithPreset(std::string_view presetId, std::size_t measures = 2) {
    Song song;
    if (song.measureCount() < measures) {
        song.appendMeasures(measures - song.measureCount());
    }
    const auto* preset = findInstrumentPreset(presetId);
    REQUIRE(preset != nullptr);
    song.addTrack(Track::fromPreset(*preset));
    return song;
}

} // namespace

TEST_CASE("Chord instrument resolves mid-song tuning changes", "[core][chord]") {
    Song song = songWithPreset("electric-guitar", 3);
    const auto dropD = Tuning::preset("guitar-drop-d");
    REQUIRE(dropD.has_value());

    auto cmd = makeTuningChange(song, TuningChange{
                                          .track = 0,
                                          .staff = 0,
                                          .measure = 1,
                                          .tuning = dropD,
                                          .keep = Retune::Pitches,
                                      });
    REQUIRE(cmd != nullptr);
    cmd->apply(song);

    const ResolvedInstrument m0 = resolveChordInstrument(song, 0, 0);
    CHECK(m0.showFrettingControls);
    CHECK(m0.supportsHarmony);
    CHECK_FALSE(m0.reentrant);
    CHECK(m0.capo == 0);
    CHECK(m0.availableFrets == 24);
    CHECK(m0.strings.size() == 6);
    CHECK(m0.lowestSoundingMidi == 40); // E2
    REQUIRE(m0.lowestSoundingPitch.has_value());
    CHECK(m0.lowestSoundingPitch->toString() == "E2");

    const ResolvedInstrument m1 = resolveChordInstrument(song, 0, 1);
    CHECK(m1.showFrettingControls);
    CHECK_FALSE(m1.reentrant);
    CHECK(m1.lowestSoundingMidi == 38); // D2
    REQUIRE(m1.lowestSoundingPitch.has_value());
    CHECK(m1.lowestSoundingPitch->toString() == "D2");
    CHECK(m1.strings.back().openMidi == 38);
    CHECK(m1.strings.back().positions.front().midi == 38);
    CHECK(m1.strings.back().positions.front().relativeFret == 0);
}

TEST_CASE("Chord instrument displays capo-relative and physical frets", "[core][chord]") {
    Song song = songWithPreset("electric-guitar", 1);
    song.track(0).staff(0).setTuning(Tuning::standardGuitar(), 2);

    const ResolvedInstrument capo2 = resolveChordInstrument(song, 0, 0, 0, 24);
    CHECK(capo2.capo == 2);
    CHECK(capo2.availableFrets == 22);
    CHECK(capo2.lowestSoundingMidi == 42); // F#2
    REQUIRE(capo2.lowestSoundingPitch.has_value());
    CHECK(capo2.lowestSoundingPitch->toString() == "F#2");
    CHECK(capo2.strings[5].openPitch.toString() == "E2");
    CHECK(capo2.strings[5].soundingOpenPitch.toString() == "F#2");
    CHECK(capo2.strings[5].positions.size() == 23);
    CHECK(capo2.strings[5].positions[0].relativeFret == 0);
    CHECK(capo2.strings[5].positions[0].physicalFret == 2);
    CHECK(capo2.strings[5].positions[3].relativeFret == 3);
    CHECK(capo2.strings[5].positions[3].physicalFret == 5);
    CHECK(capo2.strings[5].positions[3].midi == 45); // A2

    song.track(0).staff(0).setTuning(Tuning::standardGuitar(), 5);
    const ResolvedInstrument capo5 = resolveChordInstrument(song, 0, 0, 0, 24);
    CHECK(capo5.capo == 5);
    CHECK(capo5.availableFrets == 19);
    CHECK(capo5.lowestSoundingMidi == 45); // A2
}

TEST_CASE("Chord instrument resolves bass and re-entrant tunings from sounding pitch",
          "[core][chord]") {
    const Song bassSong = songWithPreset("electric-bass", 1);
    const ResolvedInstrument bass = resolveChordInstrument(bassSong, 0, 0);
    CHECK(bass.showFrettingControls);
    CHECK(bass.supportsHarmony);
    CHECK_FALSE(bass.reentrant);
    CHECK(bass.strings.size() == 4);
    CHECK(bass.lowestSoundingMidi == 28); // E1
    REQUIRE(bass.lowestSoundingPitch.has_value());
    CHECK(bass.lowestSoundingPitch->toString() == "E1");

    // Standard high-G ukulele: A4 (69), E4 (64), C4 (60), G4 (67) -> C4 on string 3 is lowest.
    Song ukeSong;
    ukeSong.appendMeasures(1);
    const Tuning highGUke{Pitch(Step::A, 0, 4), Pitch(Step::E, 0, 4), Pitch(Step::C, 0, 4),
                          Pitch(Step::G, 0, 4)};
    ukeSong.addTrack(Track("Ukulele",
                           Instrument{.name = "Ukulele", .kind = InstrumentKind::Fretted},
                           {Staff(ghostnote::core::Clef::Treble, highGUke, 0)}));

    const ResolvedInstrument uke = resolveChordInstrument(ukeSong, 0, 0);
    CHECK(uke.showFrettingControls);
    CHECK(uke.reentrant);
    CHECK(uke.lowestSoundingMidi == 60); // C4 on string 3, not G4 (67) on string 4
    REQUIRE(uke.lowestSoundingPitch.has_value());
    CHECK(uke.lowestSoundingPitch->toString() == "C4");

    constexpr std::array<int, 4> kOpenUke{0, 0, 0, 0};
    CHECK(lowestSoundingMidi(highGUke, 0, kOpenUke) == 60);

    // Stopping string 3 at fret 3 (Eb4=63) leaves E4 (64) and Eb4 (63) below G4 (67).
    constexpr std::array<int, 4> kFrettedUke{0, 0, 3, 0};
    CHECK(lowestSoundingMidi(highGUke, 0, kFrettedUke) == 63);

    constexpr std::array<int, 4> kMuted{-1, -1, -1, -1};
    CHECK_FALSE(lowestSoundingMidi(highGUke, 0, kMuted).has_value());
}

TEST_CASE("Chord instrument resolves keyboard, unfretted pitched, and percussion",
          "[core][chord]") {
    const Song pianoSong = songWithPreset("piano", 1);
    const ResolvedInstrument piano = resolveChordInstrument(pianoSong, 0, 0);
    CHECK_FALSE(piano.showFrettingControls);
    CHECK(piano.supportsHarmony);
    CHECK(piano.limitation.empty());
    CHECK(piano.strings.empty());
    CHECK(piano.keyboardPositions.size() == 88);
    CHECK(piano.keyboardPositions.front().midi == 21); // A0
    CHECK(piano.keyboardPositions.back().midi == 108); // C8
    CHECK(piano.lowestSoundingMidi == 21);

    const std::optional<ChordAnalysis> cMajor = describeChordName("C");
    REQUIRE(cMajor.has_value());
    const auto keys = piano.keyboardPositionsForChord(*cMajor, 60, 67);
    REQUIRE(keys.size() == 3);
    CHECK(keys[0].midi == 60);
    CHECK_FALSE(keys[0].blackKey);
    CHECK(keys[1].midi == 64);
    CHECK(keys[2].midi == 67);

    // Unfretted pitched instrument hides fretting controls without percussion limitation.
    const Song violinSong = songWithPreset("violin", 1);
    const ResolvedInstrument violin = resolveChordInstrument(violinSong, 0, 0);
    CHECK_FALSE(violin.showFrettingControls);
    CHECK(violin.supportsHarmony);
    CHECK(violin.limitation.empty());
    CHECK(violin.strings.empty());
    CHECK(violin.keyboardPositions.empty());

    // Percussion hides fretting controls and explains why pitched chords are unsupported.
    const Song drumsSong = songWithPreset("drum-kit", 1);
    const ResolvedInstrument drums = resolveChordInstrument(drumsSong, 0, 0);
    CHECK_FALSE(drums.showFrettingControls);
    CHECK_FALSE(drums.supportsHarmony);
    CHECK_FALSE(drums.limitation.empty());
    CHECK(drums.strings.empty());
    CHECK(drums.keyboardPositions.empty());
}

TEST_CASE("Chord instrument filters valid chord positions and checks bounds", "[core][chord]") {
    Song song = songWithPreset("electric-guitar", 1);
    song.track(0).staff(0).setTuning(Tuning::standardGuitar(), 2);
    const ResolvedInstrument guitar = resolveChordInstrument(song, 0, 0, 0, 14);
    const std::optional<ChordAnalysis> cMajor = describeChordName("C");
    REQUIRE(cMajor.has_value());

    const auto positions = guitar.positionsForChord(*cMajor);
    CHECK_FALSE(positions.empty());
    for (const auto& pos : positions) {
        CHECK(pos.physicalFret == guitar.capo + pos.relativeFret);
        CHECK(pos.physicalFret <= 14);
        CHECK((pos.pitchClass == 0 || pos.pitchClass == 4 || pos.pitchClass == 7));
    }

    CHECK_THROWS_AS(resolveChordInstrument(song, 1, 0), std::out_of_range);
    CHECK_THROWS_AS(resolveChordInstrument(song, 0, 1), std::out_of_range);
    CHECK_THROWS_AS(resolveChordInstrument(song, 0, 0, 1), std::out_of_range);
    CHECK_THROWS_AS(resolveChordInstrument(song, 0, 0, 0, -1), std::out_of_range);
}
