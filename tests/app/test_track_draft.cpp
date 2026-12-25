// SPDX-License-Identifier: AGPL-3.0-or-later
// The track set up in the Add track window (ADR-0485) and the measure it is
// seen and heard on.
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/notation/display_list.hpp>

#include "phrase.hpp"
#include "score_document.hpp"
#include "songs_to_edit.hpp"
#include "track_draft.hpp"
#include "track_sample.hpp"
#include <QColor>
#include <QObject>
#include <QString>
#include <QStringList>
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <span>

namespace {

namespace core = ghostnote::core;
using ghostnote::app::ScoreDocument;
using ghostnote::app::TrackDraft;
using ghostnote::app::trackSampleSong;
using ghostnote::app::testing::SongToEdit;

} // namespace

TEST_CASE("track draft: comes as its instrument is, with a name and a colour of its own",
          "[app][instrument]") {
    SongToEdit song("new");
    TrackDraft draft;
    CHECK_FALSE(draft.isReady());
    CHECK(draft.add() == -1);
    draft.setDocument(&song.score);

    draft.choose(QStringLiteral("electric-guitar"));
    REQUIRE(draft.isReady());
    CHECK(draft.name() == QStringLiteral("Electric guitar 2")); // the song has one
    CHECK(draft.view() == static_cast<int>(ScoreDocument::View::Both));
    CHECK(draft.strings() == 6);
    CHECK(draft.openStrings().front() == QStringLiteral("E4"));
    CHECK(draft.tuningName() == QStringLiteral("Standard"));
    CHECK(draft.takesCapo());
    CHECK_FALSE(draft.choosesStaves());
    CHECK(song.score.tracks().size() == 1); // nothing is added yet

    REQUIRE(draft.add() == 1);
    CHECK(draft.name() == QStringLiteral("Electric guitar 3"));
    CHECK(draft.colour() != song.score.trackColours().at(1));

    // What was given stays from one instrument to another, until it is added.
    draft.setName(QStringLiteral("Lead"));
    draft.setColour(QColor(QStringLiteral("#ff5500")));
    draft.choose(QStringLiteral("piano"));
    CHECK(draft.name() == QStringLiteral("Lead"));
    CHECK(draft.colour() == QColor(QStringLiteral("#ff5500")));
    CHECK(draft.staves() == 2);
    CHECK_FALSE(draft.isFretted());
    CHECK(draft.stringChoices().isEmpty());
    draft.setStaves(1);
    REQUIRE(draft.add() == 2);
    const core::Track& piano = song.score.editedSong()->track(2);
    CHECK(piano.name() == "Lead");
    CHECK(piano.staffCount() == 1);
    CHECK(draft.name() == QStringLiteral("Piano"));

    // A bare sound of General MIDI is a track like any other.
    draft.choose(QStringLiteral("midi-104"));
    CHECK(draft.name() == QStringLiteral("Sitar"));
    REQUIRE(draft.add() == 3);
    CHECK(song.score.editedSong()->track(3).instrument().midiProgram == 104);
    // An unknown one changes nothing.
    draft.choose(QStringLiteral("not-a-preset"));
    CHECK(draft.name() == QStringLiteral("Sitar 2"));
}

TEST_CASE("track draft: strings, capo and tuning stay within what the instrument takes",
          "[app][instrument]") {
    TrackDraft draft;
    draft.choose(QStringLiteral("electric-guitar"), QStringLiteral("guitar-drop-d"));
    CHECK(draft.tuning() == QStringLiteral("D2 A2 D3 G3 B3 E4"));
    draft.choose(QStringLiteral("electric-guitar"));
    draft.setStrings(7);
    CHECK(draft.tuning() == QStringLiteral("B1 E2 A2 D3 G3 B3 E4"));
    draft.setStrings(12);
    CHECK(draft.strings() == 7);
    draft.setCapo(40);
    CHECK(draft.capo() == TrackDraft::kMaxCapo);

    // What cannot be read, or is for another number of strings, is told and left.
    CHECK_FALSE(draft.tune(QStringLiteral("E2 A2")).isEmpty());
    CHECK_FALSE(draft.tune(QStringLiteral("whatever")).isEmpty());
    CHECK(draft.tuning() == QStringLiteral("B1 E2 A2 D3 G3 B3 E4"));
    CHECK(draft.tune(QStringLiteral(" A1 D2 G2 C3 F3 A3 D4 ")).isEmpty());
    CHECK(draft.openStrings().back() == QStringLiteral("A1"));

    int changes = 0;
    QObject::connect(&draft, &TrackDraft::changed, &draft, [&changes] { ++changes; });
    draft.turn(7, 1);
    CHECK(draft.openStrings().back() == QStringLiteral("A#1"));
    CHECK(changes == 1);
    draft.turn(7, -40); // past the lowest a string takes
    draft.turn(8, 1);
    CHECK(changes == 1);
    CHECK(draft.tuningName() == QStringLiteral("Custom"));

    draft.choose(QStringLiteral("electric-bass"));
    CHECK(draft.capo() == 0);
    CHECK_FALSE(draft.takesCapo());
    draft.setCapo(3);
    CHECK(draft.capo() == 0);
    draft.choose(QStringLiteral("drum-kit"));
    draft.setProgram(40);
    CHECK(draft.program() == 0);
    CHECK(draft.tune(QStringLiteral("guitar")).isEmpty());
    CHECK_FALSE(draft.isFretted());
}

TEST_CASE("track sample: every instrument has a full measure to be seen and heard on",
          "[app][instrument]") {
    const auto check = [](std::span<const core::InstrumentPreset> presets) {
        for (const core::InstrumentPreset& preset : presets) {
            INFO(preset.id);
            TrackDraft draft;
            draft.choose(
                QString::fromUtf8(preset.id.data(), static_cast<qsizetype>(preset.id.size())));
            REQUIRE(draft.isReady());
            for (const int staves : {1, 2}) {
                draft.setStaves(staves);
                const core::Song song = trackSampleSong(draft.sound());
                REQUIRE(song.trackCount() == 1);
                const core::Track& track = song.track(0);
                CHECK(track.staffCount() == static_cast<std::size_t>(draft.staves()));
                std::size_t notes = 0;
                for (std::size_t s = 0; s < track.staffCount(); ++s) {
                    const auto& voices = track.staff(s).measure(0).voices;
                    core::Fraction filled(0);
                    for (const core::Beat& beat : voices[0].beats) {
                        filled += beat.duration.length();
                        notes += beat.notes.size();
                        for (const core::Note& note : beat.notes) {
                            const int sounding = note.pitch.midiNumber();
                            CHECK(sounding >= 0);
                            CHECK(sounding <= 127);
                        }
                    }
                    CHECK(filled == song.measureStart(1));
                }
                CHECK(notes > 0);
            }
            const auto* font = ScoreDocument::musicFont();
            REQUIRE(font != nullptr);
            const auto list = ghostnote::app::trackSample(
                draft.sound(), static_cast<ghostnote::notation::TrackView>(draft.view()), *font,
                40.0);
            CHECK(list.width >= 38.0); // it fills the room it has
            CHECK(list.width <= 40.5);
            const ghostnote::app::Phrase phrase = ghostnote::app::trackPhrase(draft.sound());
            CHECK(phrase.song != nullptr);
            CHECK(phrase.to > phrase.from);
        }
    };
    check(core::instrumentPresets());
    check(core::soundPresets());
}

TEST_CASE("track sample: one note pressed is played as its track plays it, from the capo",
          "[app][instrument]") {
    core::Track guitar("Guitar",
                       core::Instrument{.name = "Guitar",
                                        .kind = core::InstrumentKind::Fretted,
                                        .midiProgram = 27},
                       {core::Staff(core::Clef::Treble8vb, core::Tuning::standardGuitar(), 2)});
    const auto noteOf = [](const ghostnote::app::Phrase& phrase) {
        const auto& beats = phrase.song->track(0).staff(0).measure(0).voices[0].beats;
        REQUIRE(beats.size() == 1);
        REQUIRE(beats[0].notes.size() == 1);
        return beats[0].notes[0];
    };
    const ghostnote::app::Phrase fretted = ghostnote::app::notePhrase(guitar, 64, 2, 3, false);
    CHECK(fretted.song->track(0).instrument().midiProgram == 27);
    CHECK(noteOf(fretted).pitch.midiNumber() == 64); // B3, the capo's two and three more
    CHECK(noteOf(fretted).position == core::FretPosition{.string = 2, .fret = 3});
    // Where the song has another tuning, its string sounds as told.
    CHECK(noteOf(ghostnote::app::notePhrase(guitar, 40, 6, 0, false)).pitch.midiNumber() == 40);

    const core::Track piano("Piano", core::Instrument{.name = "Piano"},
                            {core::Staff(core::Clef::Treble)});
    const ghostnote::app::Phrase key = ghostnote::app::notePhrase(piano, 60, 0, -1, false);
    CHECK(noteOf(key).pitch.midiNumber() == 60);
    CHECK_FALSE(noteOf(key).position.has_value());
    // The pedal lets it ring.
    CHECK(ghostnote::app::notePhrase(piano, 60, 0, -1, true).to > key.to);
}
