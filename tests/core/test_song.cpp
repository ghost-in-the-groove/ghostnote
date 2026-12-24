// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/names.hpp>
#include <ghostnote/core/performance.hpp>
#include <ghostnote/core/song.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <limits>
#include <random>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

using ghostnote::core::Beat;
using ghostnote::core::Clef;
using ghostnote::core::Duration;
using ghostnote::core::findInstrumentPreset;
using ghostnote::core::FretPosition;
using ghostnote::core::generalMidiFamily;
using ghostnote::core::generalMidiName;
using ghostnote::core::InstrumentKind;
using ghostnote::core::instrumentPresets;
using ghostnote::core::MeasureRepeat;
using ghostnote::core::Note;
using ghostnote::core::NoteValue;
using ghostnote::core::Pitch;
using ghostnote::core::repeatSource;
using ghostnote::core::repeatSources;
using ghostnote::core::Song;
using ghostnote::core::Staff;
using ghostnote::core::Step;
using ghostnote::core::TimeSignature;
using ghostnote::core::Track;
using ghostnote::core::TrackMix;
using ghostnote::core::Tuning;

namespace {

Track presetTrack(std::string_view id) {
    const auto* preset = findInstrumentPreset(id);
    REQUIRE(preset != nullptr);
    return Track::fromPreset(*preset);
}

} // namespace

TEST_CASE("Instrument presets describe each family", "[core][song]") {
    const Track guitar = presetTrack("electric-guitar");
    CHECK(guitar.instrument().kind == InstrumentKind::Fretted);
    CHECK(guitar.instrument().writtenOffset == 12); // written an octave above the sound
    REQUIRE(guitar.staffCount() == 1);
    CHECK(guitar.staff(0).clef() == Clef::Treble8vb);
    CHECK(guitar.staff(0).tuning() == Tuning::standardGuitar());

    const Track bass = presetTrack("electric-bass");
    CHECK(bass.staff(0).clef() == Clef::Bass8vb);
    CHECK(bass.staff(0).tuning() == Tuning::standardBass());

    const Track drums = presetTrack("drum-kit");
    CHECK(drums.instrument().kind == InstrumentKind::Percussion);
    CHECK(drums.staff(0).clef() == Clef::Percussion);
    CHECK_FALSE(drums.staff(0).isFretted());

    const Track piano = presetTrack("piano");
    CHECK(piano.instrument().kind == InstrumentKind::Keyboard);
    REQUIRE(piano.staffCount() == 2);
    CHECK(piano.staff(0).clef() == Clef::Treble);
    CHECK(piano.staff(1).clef() == Clef::Bass);

    CHECK(presetTrack("trumpet").instrument().writtenOffset == 2); // B-flat trumpet
    CHECK(findInstrumentPreset("kazoo-orchestra") == nullptr);
    for (const auto& preset : instrumentPresets()) {
        CHECK_NOTHROW(Track::fromPreset(preset));
    }
}

TEST_CASE("General MIDI names every program and its family of eight", "[core][song]") {
    CHECK(generalMidiName(0) == "Acoustic Grand Piano");
    CHECK(generalMidiName(27) == "Electric Guitar (clean)");
    CHECK(generalMidiName(29) == "Overdriven Guitar");
    CHECK(generalMidiName(30) == "Distortion Guitar");
    CHECK(generalMidiName(33) == "Electric Bass (finger)");
    CHECK(generalMidiName(127) == "Gunshot");
    CHECK(generalMidiName(-1).empty());
    CHECK(generalMidiName(128).empty());
    CHECK(generalMidiFamily(0) == "Piano");
    CHECK(generalMidiFamily(31) == "Guitar");
    CHECK(generalMidiFamily(32) == "Bass");
    CHECK(generalMidiFamily(127) == "Sound Effects");
    CHECK(generalMidiFamily(128).empty());
    std::vector<std::string_view> names;
    for (int program = 0; program < 128; ++program) {
        INFO(program);
        CHECK_FALSE(generalMidiName(program).empty());
        CHECK(generalMidiFamily(program) == generalMidiFamily(program / 8 * 8));
        names.push_back(generalMidiName(program));
    }
    std::ranges::sort(names);
    CHECK(std::ranges::adjacent_find(names) == names.end()); // no name twice
}

TEST_CASE("A track takes another General MIDI program, not on drums", "[core][song]") {
    Track guitar = presetTrack("electric-guitar");
    guitar.setMidiProgram(29);
    CHECK(guitar.instrument().midiProgram == 29);
    guitar.setMidiProgram(0);
    CHECK(guitar.instrument().midiProgram == 0);
    CHECK_THROWS_AS(guitar.setMidiProgram(128), std::invalid_argument);
    CHECK_THROWS_AS(guitar.setMidiProgram(-1), std::invalid_argument);
    CHECK(guitar.instrument().midiProgram == 0);
    Track drums = presetTrack("drum-kit");
    CHECK_THROWS_AS(drums.setMidiProgram(1), std::invalid_argument);
    CHECK(drums.instrument().midiProgram == 0);
}

TEST_CASE("A new song is empty", "[core][song]") {
    const Song song;
    CHECK(song.trackCount() == 0);
    CHECK(song.measureCount() == 0);
    CHECK(song.info().title.empty());
}

TEST_CASE("Every staff of every track has one measure per song measure", "[core][song]") {
    Song song;
    song.info().title = "Etude";
    song.addTrack(presetTrack("electric-guitar"));
    song.appendMeasures(4);
    CHECK(song.measureCount() == 4);
    CHECK(song.track(0).staff(0).measureCount() == 4);

    // Tracks added later catch up with the song.
    song.addTrack(presetTrack("piano"));
    CHECK(song.track(1).staff(0).measureCount() == 4);
    CHECK(song.track(1).staff(1).measureCount() == 4);
    CHECK(song.trackCount() == 2);
    CHECK(song.info().title == "Etude");
}

TEST_CASE("Inserting and removing measures moves content in all staves", "[core][song]") {
    Song song;
    song.addTrack(presetTrack("electric-guitar"));
    song.addTrack(presetTrack("electric-bass"));
    song.appendMeasures(3);
    const Beat marker{.duration = Duration(NoteValue::Whole), .notes = {Note{.pitch = Pitch{}}}};
    song.track(0).staff(0).measure(1).voices[0].beats.push_back(marker);
    song.track(1).staff(0).measure(1).voices[0].beats.push_back(marker);

    song.insertMeasures(1, 2); // two empty measures before the marked one
    CHECK(song.measureCount() == 5);
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        const Staff& staff = song.track(t).staff(0);
        CHECK(staff.measureCount() == 5);
        CHECK(staff.measure(1).isEmpty());
        CHECK(staff.measure(2).isEmpty());
        CHECK_FALSE(staff.measure(3).isEmpty());
    }

    song.removeMeasures(0, 3);
    CHECK(song.measureCount() == 2);
    CHECK_FALSE(song.track(0).staff(0).measure(0).isEmpty());
    CHECK_FALSE(song.track(1).staff(0).measure(0).isEmpty());

    CHECK_THROWS_AS(song.insertMeasures(3), std::out_of_range);
    CHECK_THROWS_AS(song.removeMeasures(1, 2), std::out_of_range);
    CHECK_THROWS_AS(song.track(0).staff(0).measure(2), std::out_of_range);
}

TEST_CASE("A staff's clef holds until a measure changes it", "[core][song][clef]") {
    Song song;
    song.addTrack(presetTrack("piano"));
    song.appendMeasures(6);
    Staff& left = song.track(0).staff(1);
    REQUIRE(left.clef() == Clef::Bass);
    left.measure(2).clef = Clef::Treble;
    left.measure(4).clef = Clef::Bass;

    CHECK(left.clefAt(0) == Clef::Bass);
    CHECK(left.clefAt(1) == Clef::Bass);
    CHECK(left.clefAt(2) == Clef::Treble);
    CHECK(left.clefAt(3) == Clef::Treble);
    CHECK(left.clefAt(4) == Clef::Bass);
    CHECK(left.clefAt(5) == Clef::Bass);
    CHECK(song.track(0).staff(0).clefAt(3) == Clef::Treble); // the other staff
    CHECK_THROWS_AS(left.clefAt(6), std::out_of_range);

    // A change on the first measure overrides the staff's own clef.
    left.measure(0).clef = Clef::Tenor;
    CHECK(left.clefAt(1) == Clef::Tenor);

    // The change goes with its measure.
    song.insertMeasures(1, 2);
    CHECK(left.clefAt(3) == Clef::Tenor);
    CHECK(left.clefAt(4) == Clef::Treble);
    song.removeMeasures(0, 4);
    CHECK(left.clefAt(0) == Clef::Treble);
    CHECK(left.clefAt(2) == Clef::Bass);
}

TEST_CASE("A copy of a song shares its measures until either changes one", "[core][song]") {
    Song song;
    song.addTrack(presetTrack("electric-guitar"));
    song.appendMeasures(3);
    const Beat marker{.duration = Duration(NoteValue::Whole), .notes = {Note{.pitch = Pitch{}}}};
    song.track(0).staff(0).measure(1).voices[0].beats.push_back(marker);

    Song copy = song;
    const Staff& original = std::as_const(song).track(0).staff(0);
    const Staff& copied = std::as_const(copy).track(0).staff(0);
    // ADR-0051: copying a song copies no measure, so an edit's snapshot is cheap.
    for (std::size_t m = 0; m < 3; ++m) {
        CHECK(&copied.measure(m) == &original.measure(m));
    }
    CHECK(copy == song);

    // A change to the copy leaves the song as it was, and the other way round.
    copy.track(0).staff(0).measure(1).voices[0].beats.clear();
    CHECK(original.measure(1).voices[0].beats.size() == 1);
    song.track(0).staff(0).measure(2).voices[0].beats.push_back(marker);
    CHECK(copied.measure(2).isEmpty());
    CHECK(copy != song);
    // What neither changed is still shared.
    CHECK(&copied.measure(0) == &original.measure(0));

    // Measures inserted together start as one empty measure, and filling one
    // leaves the others empty.
    song.insertMeasures(0, 3);
    song.track(0).staff(0).measure(1).voices[0].beats.push_back(marker);
    CHECK(original.measure(0).isEmpty());
    CHECK_FALSE(original.measure(1).isEmpty());
    CHECK(original.measure(2).isEmpty());
}

TEST_CASE("Removing a track keeps the others", "[core][song]") {
    Song song;
    song.addTrack(presetTrack("electric-guitar"));
    song.addTrack(presetTrack("drum-kit"));
    song.appendMeasures(2);
    song.removeTrack(0);
    REQUIRE(song.trackCount() == 1);
    CHECK(song.track(0).instrument().kind == InstrumentKind::Percussion);
    CHECK_THROWS_AS(song.track(1), std::out_of_range);
    CHECK_THROWS_AS(song.removeTrack(1), std::out_of_range);
}

TEST_CASE("A new track sits in the middle of the mix", "[core][song]") {
    const Track guitar = presetTrack("electric-guitar");
    CHECK(guitar.mix() == TrackMix{});
    CHECK(guitar.mix().volume == TrackMix::kDefaultVolume);
    CHECK(guitar.mix().pan == 0.0);
    CHECK_FALSE(guitar.mix().mute);
    CHECK_FALSE(guitar.mix().solo);
}

TEST_CASE("A track's mix keeps volume from 0 to 1 and pan from -1 to 1", "[core][song]") {
    Track guitar = presetTrack("electric-guitar");
    guitar.setMix(TrackMix{.volume = 0.25, .pan = -1.0, .mute = true, .solo = false});
    CHECK(guitar.mix() == TrackMix{.volume = 0.25, .pan = -1.0, .mute = true, .solo = false});
    guitar.setMix(TrackMix{.volume = 1.0, .pan = 1.0, .mute = false, .solo = true});
    CHECK(guitar.mix().solo);

    const TrackMix before = guitar.mix();
    const double nan = std::numeric_limits<double>::quiet_NaN();
    CHECK_THROWS_AS(guitar.setMix(TrackMix{.volume = 1.01}), std::invalid_argument);
    CHECK_THROWS_AS(guitar.setMix(TrackMix{.volume = -0.1}), std::invalid_argument);
    CHECK_THROWS_AS(guitar.setMix(TrackMix{.pan = 1.5}), std::invalid_argument);
    CHECK_THROWS_AS(guitar.setMix(TrackMix{.volume = nan}), std::invalid_argument);
    CHECK_THROWS_AS(guitar.setMix(TrackMix{.pan = nan}), std::invalid_argument);
    CHECK(guitar.mix() == before); // unchanged by a refused mix
}

TEST_CASE("Mute silences a track and solo silences the others", "[core][song]") {
    Song song;
    for (int t = 0; t < 3; ++t) {
        song.addTrack(presetTrack("electric-guitar"));
    }
    CHECK(song.audible(0));
    CHECK(song.audible(1));
    CHECK(song.audible(2));

    song.track(1).setMix(TrackMix{.mute = true});
    CHECK(song.audible(0));
    CHECK_FALSE(song.audible(1));

    // Once a track is soloed, only soloed tracks sound, and mute still wins.
    song.track(2).setMix(TrackMix{.solo = true});
    CHECK_FALSE(song.audible(0));
    CHECK_FALSE(song.audible(1));
    CHECK(song.audible(2));
    song.track(1).setMix(TrackMix{.mute = true, .solo = true});
    CHECK_FALSE(song.audible(1));

    CHECK_THROWS_AS((void)song.audible(3), std::out_of_range);
}

TEST_CASE("A track needs at least one staff", "[core][song]") {
    const auto* preset = findInstrumentPreset("electric-guitar");
    REQUIRE(preset != nullptr);
    CHECK_THROWS_AS(Track("Empty", Track::fromPreset(*preset).instrument(), {}),
                    std::invalid_argument);
}

TEST_CASE("A fretted staff turns string and fret into a note", "[core][song]") {
    const Staff guitar(Clef::Treble8vb, Tuning::standardGuitar(), 0);
    const Note g = guitar.frettedNote(6, 3);
    CHECK(g.pitch == Pitch(Step::G, 0, 2));
    CHECK(g.position == FretPosition{.string = 6, .fret = 3});

    const Staff capo2(Clef::Treble8vb, Tuning::standardGuitar(), 2);
    CHECK(capo2.capo() == 2);
    CHECK(capo2.frettedNote(6, 0).pitch == Pitch(Step::F, 1, 2));
    CHECK(capo2.frettedNote(6, 0, ghostnote::core::SpellingPreference::Flats).pitch ==
          Pitch(Step::G, -1, 2));

    const Staff drums(Clef::Percussion);
    CHECK_THROWS_AS(drums.frettedNote(1, 0), std::logic_error);
    CHECK_THROWS_AS(Staff(Clef::Treble8vb, Tuning::standardGuitar(), -1), std::invalid_argument);
}

TEST_CASE("A measure repeat stands for the measure or two measures before it", "[core][song]") {
    Song song;
    song.addTrack(presetTrack("piano"));
    song.appendMeasures(6);
    Staff& staff = song.track(0).staff(0);
    const Beat whole{.duration = Duration(NoteValue::Whole),
                     .notes = {Note{.pitch = Pitch::fromMidi(60)}}};
    staff.measure(0).voices[0].beats = {whole};
    staff.measure(1).repeat = MeasureRepeat::One;
    staff.measure(2).repeat = MeasureRepeat::One; // a repeat of a repeat
    staff.measure(3).voices[0].beats = {whole};
    staff.measure(4).repeat = MeasureRepeat::TwoFirst;
    staff.measure(5).repeat = MeasureRepeat::TwoSecond;

    CHECK(repeatSource(song, staff, 0) == 0);
    CHECK(repeatSource(song, staff, 1) == 0);
    CHECK(repeatSource(song, staff, 2) == 0);
    CHECK(repeatSource(song, staff, 3) == 3);
    CHECK(repeatSource(song, staff, 4) == 0); // measure 2, which repeats measure 0
    CHECK(repeatSource(song, staff, 5) == 3);
}

TEST_CASE("A measure repeat counts on an empty measure after music of its length", "[core][song]") {
    Song song;
    song.addTrack(presetTrack("piano"));
    song.appendMeasures(5);
    Staff& staff = song.track(0).staff(0);
    // Nothing before it.
    staff.measure(0).repeat = MeasureRepeat::One;
    CHECK(repeatSource(song, staff, 0) == 0);
    // One measure where two are repeated.
    staff.measure(1).repeat = MeasureRepeat::TwoFirst;
    CHECK(repeatSource(song, staff, 1) == 1);
    // Music of its own wins over the sign.
    staff.measure(2).repeat = MeasureRepeat::One;
    staff.measure(2).voices[1].beats = {Beat{.duration = Duration(NoteValue::Whole)}};
    CHECK(repeatSource(song, staff, 2) == 2);
    // A measure of another length cannot be repeated.
    staff.measure(4).repeat = MeasureRepeat::One;
    CHECK(repeatSource(song, staff, 4) == 3);
    song.measureHeader(4).timeSignature = TimeSignature(3, 4);
    CHECK(repeatSource(song, staff, 4) == 4);
}

TEST_CASE("The sources of a whole staff are those of each measure", "[core][song]") {
    std::mt19937 random(1); // NOLINT: the same staves every run
    for (int round = 0; round < 50; ++round) {
        Song song;
        song.addTrack(presetTrack("piano"));
        song.appendMeasures(40);
        Staff& staff = song.track(0).staff(0);
        for (std::size_t m = 0; m < 40; ++m) {
            staff.measure(m).repeat = static_cast<MeasureRepeat>(random() % 4U);
            if (random() % 5U == 0) {
                staff.measure(m).voices[0].beats = {Beat{.duration = Duration(NoteValue::Whole)}};
            }
            if (random() % 6U == 0) {
                // 2/2 is as long as 4/4; 3/4 is not.
                song.measureHeader(m).timeSignature =
                    random() % 2U == 0 ? TimeSignature(3, 4) : TimeSignature(2, 2);
            }
        }
        const std::vector<std::size_t> sources = repeatSources(song, staff);
        REQUIRE(sources.size() == song.measureCount());
        for (std::size_t m = 0; m < sources.size(); ++m) {
            CHECK(sources[m] == repeatSource(song, staff, m));
        }
    }
}

// Walking back from every measure would take minutes.
TEST_CASE("A long run of measure repeats is performed in one pass", "[core][song]") {
    constexpr std::size_t kMeasures = 20000;
    Song song;
    song.addTrack(presetTrack("piano"));
    song.appendMeasures(kMeasures - song.measureCount());
    Staff& staff = song.track(0).staff(0);
    staff.measure(0).voices[0].beats = {Beat{.duration = Duration(NoteValue::Whole),
                                             .notes = {Note{.pitch = Pitch::fromMidi(60)}}}};
    for (std::size_t m = 1; m < kMeasures; ++m) {
        staff.measure(m).repeat = MeasureRepeat::One;
    }
    CHECK(ghostnote::core::soundingNotes(song).size() == kMeasures);
}

TEST_CASE("A measure repeat holds the pedal of the measure it repeats", "[core][song]") {
    Song song;
    song.addTrack(presetTrack("piano"));
    song.appendMeasures(2);
    Staff& left = song.track(0).staff(1);
    Beat held{.duration = Duration(NoteValue::Whole),
              .notes = {Note{.pitch = Pitch::fromMidi(48)}}};
    held.effects.pedal = ghostnote::core::Pedal::Down;
    left.measure(0).voices[0].beats = {held};
    left.measure(1).repeat = MeasureRepeat::One;
    REQUIRE(song.pedalSpans(0, 0).size() == 1);
    CHECK(song.pedalSpans(0, 1) == song.pedalSpans(0, 0));
    const std::vector<std::vector<std::size_t>> sources{repeatSources(song, song.track(0).staff(0)),
                                                        repeatSources(song, left)};
    CHECK(song.pedalSpans(0, 1, sources) == song.pedalSpans(0, 1));
}

TEST_CASE("Measure repeat expansion: re-frets across tuning changes and handles unplayable frets",
          "[core][repeat]") {
    using ghostnote::core::ExpandedMeasureRepeat;
    using ghostnote::core::FretPosition;
    using ghostnote::core::RepeatFretPolicy;
    using ghostnote::core::Tuning;

    Song song;
    song.addTrack(presetTrack("electric-guitar"));
    song.appendMeasures(3);
    Staff& staff = song.track(0).staff(0);
    // Measure 0: E2 (string 6 fret 0) and A2 (string 5 fret 0).
    staff.measure(0).voices[0].beats = {
        Beat{.duration = Duration(NoteValue::Half),
             .notes = {Note{.pitch = Pitch(Step::E, 0, 2), .position = FretPosition{6, 0}}}},
        Beat{.duration = Duration(NoteValue::Half),
             .notes = {Note{.pitch = Pitch(Step::A, 0, 2), .position = FretPosition{5, 0}}}},
    };
    staff.measure(1).repeat = MeasureRepeat::One;
    const auto dropDTuning = Tuning::preset("guitar-drop-d");
    REQUIRE(dropDTuning.has_value());
    staff.measure(2).tuning = ghostnote::core::SharedOptional<Tuning>(*dropDTuning);
    staff.measure(2).repeat = MeasureRepeat::One;

    // Measure 1 keeps the same tuning: voices copied, repeat cleared when asked.
    const ExpandedMeasureRepeat unchanged =
        expandMeasureRepeat(song, staff, 1, RepeatFretPolicy::RequirePlayable, true);
    CHECK(unchanged.source == 0);
    CHECK_FALSE(unchanged.droppedFrets);
    CHECK(unchanged.measure.repeat == MeasureRepeat::None);
    REQUIRE(unchanged.measure.voices[0].beats.size() == 2);
    CHECK(unchanged.measure.voices[0].beats[0].notes[0].position == FretPosition{6, 0});

    const ExpandedMeasureRepeat keptRepeat =
        expandMeasureRepeat(song, staff, 1, RepeatFretPolicy::RequirePlayable, false);
    CHECK(keptRepeat.measure.repeat == MeasureRepeat::One);

    // Measure 2 moves from standard tuning (E2..E4) to Drop D (D2 A2 D3 G3 B3 E4):
    // E2 moves to string 6 fret 2, while A2 on string 5 stays at fret 0.
    const ExpandedMeasureRepeat dropD =
        expandMeasureRepeat(song, staff, 2, RepeatFretPolicy::RequirePlayable, true);
    CHECK(dropD.source == 0);
    CHECK_FALSE(dropD.droppedFrets);
    CHECK(dropD.measure.voices[0].beats[0].notes[0].position == FretPosition{6, 2});
    CHECK(dropD.measure.voices[0].beats[1].notes[0].position == FretPosition{5, 0});

    // Raise measure 2 string 6 above E2: E2 cannot be played (thrown with RequirePlayable,
    // dropped with DropUnplayable while keeping valid A2 on string 5).
    staff.measure(2).tuning = ghostnote::core::SharedOptional<Tuning>(
        Tuning({Pitch(Step::E, 0, 4), Pitch(Step::B, 0, 3), Pitch(Step::G, 0, 3),
                Pitch(Step::D, 0, 3), Pitch(Step::A, 0, 2), Pitch(Step::F, 0, 2)}));
    CHECK_THROWS_AS(expandMeasureRepeat(song, staff, 2, RepeatFretPolicy::RequirePlayable, true),
                    std::invalid_argument);
    const ExpandedMeasureRepeat dropped =
        expandMeasureRepeat(song, staff, 2, RepeatFretPolicy::DropUnplayable, false);
    CHECK(dropped.droppedFrets);
    CHECK(dropped.measure.repeat == MeasureRepeat::One);
    CHECK_FALSE(dropped.measure.voices[0].beats[0].notes[0].position.has_value());
    CHECK(dropped.measure.voices[0].beats[1].notes[0].position == FretPosition{5, 0});
}

TEST_CASE("A track's mix changes are kept in order inside the song", "[core][song]") {
    using ghostnote::core::Fraction;
    using ghostnote::core::MixChange;
    using ghostnote::core::MixParameter;
    Song song;
    song.addTrack(presetTrack("electric-guitar"));
    song.appendMeasures(4);
    CHECK(song.track(0).mixChanges().empty());

    song.setMixChanges(0, {
                              {.measure = 2, .parameter = MixParameter::Pan, .value = -0.5},
                              {.measure = 1,
                               .offset = Fraction(1, 2),
                               .parameter = MixParameter::Volume,
                               .value = 0.25,
                               .gradual = true},
                              {.measure = 2, .parameter = MixParameter::Volume, .value = 1.0},
                          });
    const std::vector<MixChange>& changes = song.track(0).mixChanges();
    REQUIRE(changes.size() == 3);
    CHECK(changes[0].measure == 1); // sorted by measure, offset, then volume before pan
    CHECK(changes[0].gradual);
    CHECK(changes[1].parameter == MixParameter::Volume);
    CHECK(changes[2].parameter == MixParameter::Pan);

    const std::vector<MixChange> before = changes;
    const double nan = std::numeric_limits<double>::quiet_NaN();
    CHECK_THROWS_AS(song.setMixChanges(0, {{.measure = 4}}), std::invalid_argument);
    CHECK_THROWS_AS(song.setMixChanges(0, {{.measure = 0, .offset = Fraction(1)}}),
                    std::invalid_argument); // 4/4: the measure ends there
    CHECK_THROWS_AS(song.setMixChanges(0, {{.measure = 0, .offset = Fraction(-1, 4)}}),
                    std::invalid_argument);
    CHECK_THROWS_AS(song.setMixChanges(0, {{.parameter = MixParameter::Volume, .value = -0.1}}),
                    std::invalid_argument);
    CHECK_THROWS_AS(song.setMixChanges(0, {{.parameter = MixParameter::Pan, .value = 1.5}}),
                    std::invalid_argument);
    CHECK_THROWS_AS(song.setMixChanges(0, {{.value = nan}}), std::invalid_argument);
    CHECK_THROWS_AS(
        song.setMixChanges(0, {{.measure = 3, .value = 0.5}, {.measure = 3, .value = 1}}),
        std::invalid_argument);
    CHECK_THROWS_AS(song.setMixChanges(1, {}), std::out_of_range);
    CHECK(song.track(0).mixChanges() == before); // unchanged by refused changes
}

TEST_CASE("A program change is a whole General MIDI program, at once, on a pitched track",
          "[core][song]") {
    using ghostnote::core::Fraction;
    using ghostnote::core::MixChange;
    using ghostnote::core::MixParameter;
    Song song;
    song.addTrack(presetTrack("electric-guitar"));
    song.addTrack(presetTrack("drum-kit"));
    song.appendMeasures(2);

    song.setMixChanges(
        0,
        {{.measure = 1, .parameter = MixParameter::Program, .value = 29},
         {.measure = 1, .parameter = MixParameter::Pan, .value = 0.5},
         {.measure = 0, .offset = Fraction(1, 2), .parameter = MixParameter::Program, .value = 0}});
    const std::vector<MixChange>& changes = song.track(0).mixChanges();
    REQUIRE(changes.size() == 3);
    CHECK(changes[0].value == 0);                     // sorted with the volume and pan changes
    CHECK(changes[1].parameter == MixParameter::Pan); // pan before program at one place
    CHECK(changes[2].parameter == MixParameter::Program);
    CHECK(changes[2].value == 29);

    const std::vector<MixChange> before = changes;
    const auto refused = [&](double value, bool gradual = false, std::size_t track = 0) {
        CHECK_THROWS_AS(
            song.setMixChanges(
                track, {{.parameter = MixParameter::Program, .value = value, .gradual = gradual}}),
            std::invalid_argument);
    };
    refused(128);
    refused(-1);
    refused(29.5);
    refused(std::numeric_limits<double>::quiet_NaN());
    refused(29, true);     // a sound is changed at once
    refused(29, false, 1); // a drum track plays the kit
    CHECK(song.track(0).mixChanges() == before);
    CHECK(song.track(1).mixChanges().empty());
    CHECK(ghostnote::core::nameOf(MixParameter::Program) == "program");
}

TEST_CASE("Mix changes move with their measures", "[core][song]") {
    using ghostnote::core::MixChange;
    using ghostnote::core::MixParameter;
    Song song;
    song.addTrack(presetTrack("electric-guitar"));
    song.appendMeasures(5);
    song.setMixChanges(0, {{.measure = 1, .value = 0.1},
                           {.measure = 2, .value = 0.2},
                           {.measure = 4, .parameter = MixParameter::Pan, .value = 0.4}});

    song.insertMeasures(1, 2); // before measure 1: everything from there moves on two
    std::vector<std::size_t> at;
    for (const MixChange& change : song.track(0).mixChanges()) {
        at.push_back(change.measure);
    }
    CHECK(at == std::vector<std::size_t>{3, 4, 6});

    song.removeMeasures(2, 3); // measures 2 to 4: the changes in 3 and 4 go with them
    REQUIRE(song.track(0).mixChanges().size() == 1);
    CHECK(song.track(0).mixChanges()[0].measure == 3);
    CHECK(song.track(0).mixChanges()[0].value == 0.4);

    // A track taken out and put back keeps its changes.
    const std::vector<MixChange> kept = song.track(0).mixChanges();
    song.insertTrack(0, song.takeTrack(0));
    CHECK(song.track(0).mixChanges() == kept);
}

TEST_CASE("Song::takeMeasures and restoreMeasures round-trip all slice state", "[core][song]") {
    using ghostnote::core::Break;
    using ghostnote::core::LayoutScope;
    using ghostnote::core::MeasureLayout;
    using ghostnote::core::MeasureLayouts;
    using ghostnote::core::MixChange;
    using ghostnote::core::MixParameter;
    using ghostnote::core::NamedLoop;
    using ghostnote::core::RemovedMeasures;
    using ghostnote::core::SharedOptional;
    using ghostnote::core::Tuning;

    Song song;
    song.addTrack(presetTrack("electric-guitar"));
    song.appendMeasures(6);
    song.measureHeader(1).section = "Verse";
    song.track(0).staff(0).measure(1).tuning =
        SharedOptional<Tuning>(*Tuning::preset("guitar-drop-d"));
    song.setMixChanges(0, {{.measure = 1, .value = 0.25},
                           {.measure = 4, .parameter = MixParameter::Pan, .value = -0.5}});
    song.setLoops({{.name = "Chorus", .first = 1, .last = 4}});

    std::vector<MeasureLayout> songLayouts(6);
    songLayouts[1].breakBefore = Break::System;
    songLayouts[4].spacing = 140;
    song.setMeasureLayouts(LayoutScope::song(), MeasureLayouts(songLayouts));

    std::vector<MeasureLayout> trackLayouts(6);
    trackLayouts[2].spacing = 80;
    song.setMeasureLayouts(LayoutScope::ofTrack(0), MeasureLayouts(trackLayouts));

    const Song original = song;

    // Slice from the middle (at > 0): carries tuning change forward, then restores.
    RemovedMeasures middle = song.takeMeasures(1, 2);
    CHECK(middle.count() == 2);
    CHECK_FALSE(middle.empty());
    CHECK(middle.heldBytes() > 0);
    CHECK(song.measureCount() == 4);
    CHECK(*song.track(0).staff(0).tuningAt(1) == *Tuning::preset("guitar-drop-d"));
    song.restoreMeasures(1, std::move(middle));
    CHECK(middle.empty());
    CHECK(middle.heldBytes() == 0);
    CHECK(song == original);

    // Slice from the start (at == 0): shifts base tuning, then restores.
    RemovedMeasures head = song.takeMeasures(0, 2);
    CHECK(song.measureCount() == 4);
    CHECK(*song.track(0).staff(0).tuning() == *Tuning::preset("guitar-drop-d"));
    CHECK_FALSE(static_cast<bool>(song.track(0).staff(0).measure(0).tuning));
    song.restoreMeasures(0, std::move(head));
    CHECK(song == original);

    // Structural mismatch rejects restoreMeasures without mutating either side.
    RemovedMeasures mismatched = song.takeMeasures(2, 2);
    const Song sliced = song;
    song.addTrack(presetTrack("piano"));
    CHECK_THROWS_AS(song.restoreMeasures(2, std::move(mismatched)), std::invalid_argument);
    CHECK_FALSE(mismatched.empty());
    song.removeTrack(1);
    CHECK(song == sliced);
    song.restoreMeasures(2, std::move(mismatched));
    CHECK(song == original);
}
