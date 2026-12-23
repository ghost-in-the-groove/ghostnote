// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/chord_browser.hpp>
#include <ghostnote/core/chord_description.hpp>
#include <ghostnote/core/chord_filters.hpp>
#include <ghostnote/core/chord_instrument.hpp>
#include <ghostnote/core/chord_rank.hpp>
#include <ghostnote/core/entry.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/song.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

using ghostnote::core::ChordAnalysis;
using ghostnote::core::ChordBrowsePage;
using ghostnote::core::ChordDifficulty;
using ghostnote::core::ChordDifficultyLabel;
using ghostnote::core::ChordPositionCard;
using ghostnote::core::ChordPreviewSnapshot;
using ghostnote::core::ChordSearchBounds;
using ghostnote::core::ChordSearchStatus;
using ghostnote::core::Clef;
using ghostnote::core::Instrument;
using ghostnote::core::InstrumentKind;
using ghostnote::core::ResolvedInstrument;
using ghostnote::core::Song;
using ghostnote::core::SpellingPreference;
using ghostnote::core::Staff;
using ghostnote::core::Track;
using ghostnote::core::Tuning;

namespace {

Song makeGuitarSong() {
    Song song;
    song.addTrack(Track(
        "Lead Guitar",
        Instrument{.name = "Electric Guitar", .kind = InstrumentKind::Fretted, .midiProgram = 27},
        {Staff{Clef::Treble, Tuning::standardGuitar()}}));
    song.appendMeasures(2);
    return song;
}

Song makePianoSong() {
    Song song;
    song.addTrack(Track("Grand Piano",
                        Instrument{.name = "Acoustic Grand Piano",
                                   .kind = InstrumentKind::Keyboard,
                                   .midiProgram = 0},
                        {Staff{Clef::Treble}}));
    song.appendMeasures(2);
    return song;
}

Song makeDrumSong() {
    Song song;
    song.addTrack(Track(
        "Drums",
        Instrument{.name = "Standard Kit", .kind = InstrumentKind::Percussion, .midiProgram = 0},
        {Staff{Clef::Percussion}}));
    song.appendMeasures(2);
    return song;
}

} // namespace

TEST_CASE("Chord browser: builds ranked fretted position cards and distinct pages",
          "[core][chord]") {
    const Song song = makeGuitarSong();
    const ResolvedInstrument instrument = ghostnote::core::resolveChordInstrument(song, 0, 0);
    const auto chord = ghostnote::core::describeChordName("C");
    REQUIRE(chord.has_value());

    const ChordSearchBounds bounds{.pageSize = 4};
    const ChordBrowsePage page1 = ghostnote::core::browseChordPositions(
        instrument, *chord, ghostnote::core::chordFilterPreset(ChordDifficulty::Intermediate), {},
        {}, SpellingPreference::Sharps, bounds, 0);
    REQUIRE(page1.status == ChordSearchStatus::Complete);
    REQUIRE(page1.cards.size() == 4);
    REQUIRE(page1.hasMore);
    CHECK(page1.nextPageOffset == 4);

    // First-ranked open C position includes string numbers, muted/open strings, fingers and notes.
    const ChordPositionCard& first = page1.cards.front();
    CHECK(first.rank == 1);
    CHECK(first.fretted);
    CHECK(first.baseFret == 1);
    REQUIRE(first.strings.size() == 6);
    CHECK(first.strings.front().string == 1);
    CHECK(first.strings.back().string == 6);
    CHECK_FALSE(first.soundingMidi.empty());
    CHECK(first.soundingMidi.size() == first.soundingNoteNames.size());
    CHECK(std::ranges::is_sorted(first.soundingMidi));
    CHECK_FALSE(first.explanation.empty());
    CHECK(first.difficulty == ChordDifficultyLabel::Easy);

    const ChordBrowsePage page2 = ghostnote::core::browseChordPositions(
        instrument, *chord, ghostnote::core::chordFilterPreset(ChordDifficulty::Intermediate), {},
        {}, SpellingPreference::Sharps, bounds, page1.nextPageOffset);
    REQUIRE(page2.status == ChordSearchStatus::Complete);
    REQUIRE_FALSE(page2.cards.empty());
    CHECK(page2.cards.front().rank == 5);

    std::set<std::string> seenShapes;
    for (const ChordPositionCard& c : page1.cards) {
        CHECK(seenShapes.insert(c.shapeText).second);
    }
    for (const ChordPositionCard& c : page2.cards) {
        CHECK(seenShapes.insert(c.shapeText).second);
    }
}

TEST_CASE(
    "Chord browser: synchronises preview and track-sound audition song for fretted & keyboard",
    "[core][chord]") {
    // 1. Fretted guitar preview & audition song.
    const Song guitarSong = makeGuitarSong();
    const ResolvedInstrument guitar = ghostnote::core::resolveChordInstrument(guitarSong, 0, 0);
    const auto gChord = ghostnote::core::describeChordName("G");
    REQUIRE(gChord.has_value());
    const ChordBrowsePage gPage = ghostnote::core::browseChordPositions(
        guitar, *gChord, ghostnote::core::chordFilterPreset(ChordDifficulty::Intermediate), {}, {},
        SpellingPreference::Sharps, ChordSearchBounds{.pageSize = 3}, 0);
    REQUIRE_FALSE(gPage.cards.empty());

    const ChordPreviewSnapshot guitarPreview =
        ghostnote::core::buildChordPreview(&gPage.cards.front(), guitar, "G");
    CHECK(guitarPreview.hasSelection);
    CHECK(guitarPreview.fretted);
    CHECK_FALSE(guitarPreview.keyboard);
    CHECK(guitarPreview.staffMidi == gPage.cards.front().soundingMidi);
    CHECK(guitarPreview.auditionMidi == gPage.cards.front().soundingMidi);
    CHECK(guitarPreview.tablatureStrings == gPage.cards.front().strings);
    CHECK(guitarPreview.fretboardBarres == gPage.cards.front().barres);

    const Song auditionSong =
        ghostnote::core::buildChordAuditionSong(guitarSong, 0, 0, 0, gPage.cards.front());
    REQUIRE(auditionSong.trackCount() == 1);
    CHECK(auditionSong.track(0).instrument().midiProgram == 27);
    const auto& beats = auditionSong.track(0).staff(0).measure(0).voices[0].beats;
    REQUIRE(beats.size() == 1);
    CHECK_FALSE(beats.front().notes.empty());
    CHECK(beats.front().notes.front().position.has_value());

    // 2. Keyboard pitched instrument builds compact root + inversion voicings.
    const Song pianoSong = makePianoSong();
    const ResolvedInstrument piano = ghostnote::core::resolveChordInstrument(pianoSong, 0, 0);
    const auto cChord = ghostnote::core::describeChordName("Cmaj7");
    REQUIRE(cChord.has_value());
    const ChordBrowsePage kPage = ghostnote::core::browseChordPositions(
        piano, *cChord, {}, {}, {}, SpellingPreference::Sharps, ChordSearchBounds{.pageSize = 6},
        0);
    REQUIRE(kPage.status == ChordSearchStatus::Complete);
    REQUIRE(kPage.cards.size() >= 2);
    CHECK_FALSE(kPage.cards.front().fretted);
    CHECK(kPage.cards.front().soundingMidi.size() == 4);

    const ChordPreviewSnapshot pianoPreview =
        ghostnote::core::buildChordPreview(&kPage.cards.front(), piano, "Cmaj7");
    CHECK(pianoPreview.hasSelection);
    CHECK(pianoPreview.keyboard);
    CHECK_FALSE(pianoPreview.fretted);
    CHECK(pianoPreview.keyboardMidi == kPage.cards.front().soundingMidi);
    CHECK(pianoPreview.staffMidi == kPage.cards.front().soundingMidi);

    // 3. Drums return unsupported limitation.
    const Song drumSong = makeDrumSong();
    const ResolvedInstrument drums = ghostnote::core::resolveChordInstrument(drumSong, 0, 0);
    const ChordBrowsePage dPage = ghostnote::core::browseChordPositions(drums, *cChord);
    CHECK(dPage.status == ChordSearchStatus::UnsupportedInstrument);
    CHECK(dPage.cards.empty());
    CHECK_FALSE(dPage.limitation.empty());
}

TEST_CASE("core.chordSearchPlaceAt reads the strings other voices hold and the key's spelling",
          "[core][chord][browser]") {
    using ghostnote::core::Beat;
    using ghostnote::core::Caret;
    using ghostnote::core::Duration;
    using ghostnote::core::FretPosition;
    using ghostnote::core::Note;
    using ghostnote::core::NoteValue;
    using ghostnote::core::Pitch;
    using ghostnote::core::Step;

    Song song = makeGuitarSong();
    // Voice 2 holds string 6 over the whole first measure.
    song.track(0).staff(0).measure(0).voices[1].beats.push_back(Beat{
        .duration = Duration{NoteValue::Whole},
        .notes = {Note{.pitch = Pitch(Step::E, 0, 2),
                       .position = FretPosition{.string = 6, .fret = 0}}},
    });

    const ghostnote::core::ChordSearchPlace first =
        ghostnote::core::chordSearchPlaceAt(song, Caret{.voice = 0});
    CHECK(first.reservedStrings == std::vector<int>{6});
    CHECK(first.spelling == SpellingPreference::Sharps);
    REQUIRE(first.instrument.tuning);
    CHECK(first.instrument.tuning->stringCount() == 6);

    // The voice that holds the string may use it, and the next measure is free.
    CHECK(ghostnote::core::chordSearchPlaceAt(song, Caret{.voice = 1}).reservedStrings.empty());
    CHECK(ghostnote::core::chordSearchPlaceAt(song, Caret{.measure = 1}).reservedStrings.empty());

    // The search leaves the reserved string out, as the app does.
    const std::optional<ChordAnalysis> chord = ghostnote::core::describeChordName("C");
    REQUIRE(chord);
    const ChordBrowsePage page = ghostnote::core::browseChordPositions(
        first.instrument, *chord, ghostnote::core::chordFilterPreset(ChordDifficulty::Advanced), {},
        first.reservedStrings, first.spelling);
    REQUIRE_FALSE(page.cards.empty());
    CHECK(std::ranges::all_of(
        page.cards, [](const ChordPositionCard& card) { return card.shapeText.front() == 'x'; }));

    CHECK_THROWS_AS(ghostnote::core::chordSearchPlaceAt(song, Caret{.track = 3}),
                    std::out_of_range);
    CHECK_THROWS_AS(ghostnote::core::chordSearchPlaceAt(song, Caret{.measure = 9}),
                    std::out_of_range);
}

TEST_CASE("Chord browser: positions name their notes by the chord's degrees", "[core][chord]") {
    const Song song = makeGuitarSong();
    const ResolvedInstrument guitar = ghostnote::core::resolveChordInstrument(song, 0, 0);

    // The names, octave left out, of every position of `name` under a key
    // signature that spells with `spelling`.
    const auto namesOf = [](const ResolvedInstrument& instrument, const char* name,
                            SpellingPreference spelling) {
        const auto chord = ghostnote::core::describeChordName(name);
        REQUIRE(chord.has_value());
        const ChordBrowsePage page = ghostnote::core::browseChordPositions(
            instrument, *chord, {}, {}, {}, spelling, ChordSearchBounds{.pageSize = 12}, 0);
        std::set<std::string> names;
        for (const ChordPositionCard& card : page.cards) {
            for (const std::string& note : card.soundingNoteNames) {
                names.insert(note.substr(0, note.find_first_of("-0123456789")));
            }
        }
        return names;
    };
    const Song pianoSong = makePianoSong();
    const ResolvedInstrument piano = ghostnote::core::resolveChordInstrument(pianoSong, 0, 0);

    for (const ResolvedInstrument& instrument : {guitar, piano}) {
        CHECK(namesOf(instrument, "Cm", SpellingPreference::Sharps) ==
              std::set<std::string>{"C", "Eb", "G"});
        CHECK(namesOf(instrument, "E", SpellingPreference::Flats) ==
              std::set<std::string>{"B", "E", "G#"});
    }
}
