// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/chord_identify.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <stdexcept>
#include <vector>

namespace core = ghostnote::core;
using core::ChordIdentifyOptions;
using core::Pitch;
using core::Step;

namespace {

bool hasCandidateName(const core::ChordMomentIdentification& id, std::string_view name) {
    return std::ranges::any_of(
        id.candidates, [name](const core::IdentifiedChordCandidate& c) { return c.name == name; });
}

core::Song makePitchedSong(std::size_t measures) {
    core::Song song;
    song.addTrack(core::Track(
        "Piano", core::Instrument{.name = "Piano", .kind = core::InstrumentKind::Pitched},
        {core::Staff(core::Clef::Treble)}));
    song.appendMeasures(measures);
    return song;
}

} // namespace

TEST_CASE("Chord identify handles root position, inversions, doubled tones, and spellings",
          "[core][chord_identify]") {
    {
        const std::array notes{Pitch{Step::C, 0, 4}, Pitch{Step::E, 0, 4}, Pitch{Step::G, 0, 4}};
        const auto id = core::identifyChordFromPitches(notes);
        REQUIRE_FALSE(id.candidates.empty());
        CHECK(id.candidates.front().name == "C");
        CHECK(id.candidates.front().exact);
        CHECK(id.candidates.front().inversion == 0);
        CHECK_FALSE(id.candidates.front().bassOutsideChord);
        CHECK(id.candidates.front().doubledTones.empty());
        CHECK_FALSE(id.ambiguous);
    }

    {
        const std::array firstInv{Pitch{Step::E, 0, 3}, Pitch{Step::G, 0, 3}, Pitch{Step::C, 0, 4}};
        const auto id = core::identifyChordFromPitches(firstInv);
        REQUIRE_FALSE(id.candidates.empty());
        CHECK(id.candidates.front().name == "C/E");
        CHECK(id.candidates.front().inversion == 1);
        REQUIRE(id.bassNote.has_value());
        CHECK(id.bassNote->pitch == Pitch{Step::E, 0, 3});
    }

    {
        const std::array doubled{Pitch{Step::C, 0, 3}, Pitch{Step::G, 0, 3}, Pitch{Step::C, 0, 4},
                                 Pitch{Step::E, 0, 4}};
        const auto id = core::identifyChordFromPitches(doubled);
        REQUIRE_FALSE(id.candidates.empty());
        CHECK(id.candidates.front().name == "C");
        REQUIRE(id.candidates.front().doubledTones.size() == 1);
        CHECK(id.candidates.front().doubledTones.front() == core::ChordPitch{Step::C, 0});
    }

    {
        const std::array dbMajor{Pitch{Step::D, -1, 3}, Pitch{Step::F, 0, 3},
                                 Pitch{Step::A, -1, 3}};
        const auto dbId = core::identifyChordFromPitches(dbMajor);
        REQUIRE_FALSE(dbId.candidates.empty());
        CHECK(dbId.candidates.front().name == "Db");

        const std::array cSharpMajor{Pitch{Step::C, 1, 3}, Pitch{Step::E, 1, 3},
                                     Pitch{Step::G, 1, 3}};
        const auto cSharpId = core::identifyChordFromPitches(cSharpMajor);
        REQUIRE_FALSE(cSharpId.candidates.empty());
        CHECK(cSharpId.candidates.front().name == "C#");
    }

    {
        const std::array single{Pitch{Step::C, 0, 4}};
        CHECK(core::identifyChordFromPitches(single).candidates.empty());
        CHECK(core::identifyChordFromNotes({}).candidates.empty());
    }
}

TEST_CASE("Chord identify flags ambiguity and explains incomplete or extra tones",
          "[core][chord_identify]") {
    {
        // C-E-G-A is both C6 and Am7/C.
        const std::array ambiguousSet{Pitch{Step::C, 0, 4}, Pitch{Step::E, 0, 4},
                                      Pitch{Step::G, 0, 4}, Pitch{Step::A, 0, 4}};
        const auto id = core::identifyChordFromPitches(ambiguousSet);
        CHECK(id.ambiguous);
        CHECK(hasCandidateName(id, "C6"));
        CHECK(hasCandidateName(id, "Am7/C"));
    }

    {
        // C-E-Bb is C7 missing the fifth.
        const std::array shell7{Pitch{Step::C, 0, 3}, Pitch{Step::E, 0, 3}, Pitch{Step::B, -1, 3}};
        const auto id = core::identifyChordFromPitches(shell7);
        REQUIRE_FALSE(id.candidates.empty());
        CHECK(id.candidates.front().name == "C7");
        CHECK_FALSE(id.candidates.front().exact);
        CHECK(std::ranges::any_of(
            id.candidates.front().missingTones,
            [](const core::ChordInterval& iv) { return iv == core::ChordInterval{5, 0}; }));

        ChordIdentifyOptions exactOnly;
        exactOnly.allowIncomplete = false;
        exactOnly.allowExtraTones = false;
        CHECK(core::identifyChordFromPitches(shell7, exactOnly).candidates.empty());
    }

    {
        // C-E-G-F# can be read as C with extra F#.
        const std::array extraSet{Pitch{Step::C, 0, 4}, Pitch{Step::E, 0, 4}, Pitch{Step::G, 0, 4},
                                  Pitch{Step::F, 1, 4}};
        const auto id = core::identifyChordFromPitches(extraSet);
        REQUIRE_FALSE(id.candidates.empty());
        const auto majorMatch =
            std::ranges::find(id.candidates, "C", &core::IdentifiedChordCandidate::name);
        REQUIRE(majorMatch != id.candidates.end());
        CHECK(majorMatch->extraTones == std::vector{core::ChordPitch{Step::F, 1}});
    }
}

TEST_CASE("Chord identify reads tied notes at a beat and combines voices only when requested",
          "[core][chord_identify]") {
    core::Song song = makePitchedSong(1);
    auto& measure = song.track(0).staff(0).measure(0);

    // Voice 0: beat 0 plays G3 (tied into beat 1), beat 1 holds tied G3 plus B3 and D4 (G major).
    core::Note gHead{.pitch = {Step::G, 0, 3}};
    core::Note gCont{.pitch = {Step::G, 0, 3}};
    gCont.effects.tiedFromPrevious = true;

    measure.voices[0].beats = {
        core::Beat{.duration = core::Duration(core::NoteValue::Quarter), .notes = {gHead}},
        core::Beat{.duration = core::Duration(core::NoteValue::Quarter),
                   .notes = {gCont, core::Note{.pitch = {Step::B, 0, 3}},
                             core::Note{.pitch = {Step::D, 0, 4}}}},
    };
    // Voice 1 adds F#4 on beat 1 (half note from start, so beating across 0..1/2): turns beat 1
    // into Gmaj7 only when combineVoices is enabled.
    measure.voices[1].beats = {
        core::Beat{.duration = core::Duration(core::NoteValue::Half),
                   .notes = {core::Note{.pitch = {Step::F, 1, 4}}}},
    };

    const auto voice0Only = core::identifyChordAtBeat(song, 0, 0, 0, 1);
    REQUIRE_FALSE(voice0Only.candidates.empty());
    CHECK(voice0Only.candidates.front().name == "G");
    CHECK(voice0Only.notes.size() == 3);
    CHECK(voice0Only.notes.front().tied);

    ChordIdentifyOptions combined;
    combined.combineVoices = true;
    const auto withVoice1 = core::identifyChordAtBeat(song, 0, 0, 0, 1, combined);
    REQUIRE_FALSE(withVoice1.candidates.empty());
    CHECK(withVoice1.candidates.front().name == "Gmaj7");
    CHECK(withVoice1.notes.size() == 4);
}

TEST_CASE(
    "Chord identify in passage separates harmonic changes and never merges successive melody notes",
    "[core][chord_identify]") {
    // 1. Melody notes C4 -> E4 -> G4 on consecutive beats must NOT merge into C major.
    {
        core::Song melody = makePitchedSong(1);
        melody.track(0).staff(0).measure(0).voices[0].beats = {
            core::Beat{.duration = core::Duration(core::NoteValue::Quarter),
                       .notes = {core::Note{.pitch = {Step::C, 0, 4}}}},
            core::Beat{.duration = core::Duration(core::NoteValue::Quarter),
                       .notes = {core::Note{.pitch = {Step::E, 0, 4}}}},
            core::Beat{.duration = core::Duration(core::NoteValue::Quarter),
                       .notes = {core::Note{.pitch = {Step::G, 0, 4}}}},
        };

        const auto moments = core::identifyChordsInPassage(melody, 0, 0, 0, 0);
        REQUIRE(moments.size() == 3);
        for (const auto& moment : moments) {
            CHECK(moment.notes.size() == 1);
            CHECK(moment.candidates.empty());
        }
    }

    // 2. Tied chord sustains coalesce, while harmonic changes split cleanly.
    {
        core::Song prog = makePitchedSong(1);
        auto makeTriad = [](Pitch a, Pitch b, Pitch c, bool tied = false) {
            core::Note n1{.pitch = a};
            core::Note n2{.pitch = b};
            core::Note n3{.pitch = c};
            n1.effects.tiedFromPrevious = tied;
            n2.effects.tiedFromPrevious = tied;
            n3.effects.tiedFromPrevious = tied;
            return std::vector<core::Note>{n1, n2, n3};
        };

        prog.track(0).staff(0).measure(0).voices[0].beats = {
            core::Beat{.duration = core::Duration(core::NoteValue::Quarter),
                       .notes = makeTriad({Step::C, 0, 4}, {Step::E, 0, 4}, {Step::G, 0, 4})},
            core::Beat{.duration = core::Duration(core::NoteValue::Quarter),
                       .notes = makeTriad({Step::C, 0, 4}, {Step::E, 0, 4}, {Step::G, 0, 4}, true)},
            core::Beat{.duration = core::Duration(core::NoteValue::Half),
                       .notes = makeTriad({Step::F, 0, 3}, {Step::A, 0, 3}, {Step::C, 0, 4})},
        };

        const auto moments = core::identifyChordsInPassage(prog, 0, 0, 0, 0);
        REQUIRE(moments.size() == 2);
        CHECK(moments[0].offset == core::Fraction(0, 1));
        CHECK(moments[0].duration == core::Fraction(1, 2));
        REQUIRE_FALSE(moments[0].candidates.empty());
        CHECK(moments[0].candidates.front().name == "C");

        CHECK(moments[1].offset == core::Fraction(1, 2));
        CHECK(moments[1].duration == core::Fraction(1, 2));
        REQUIRE_FALSE(moments[1].candidates.empty());
        CHECK(moments[1].candidates.front().name == "F");
    }

    // 3. Re-struck identical chords (tied == false) remain separate moments.
    {
        core::Song restruck = makePitchedSong(1);
        auto makeTriad = [] {
            return std::vector<core::Note>{core::Note{.pitch = {Step::C, 0, 4}},
                                           core::Note{.pitch = {Step::E, 0, 4}},
                                           core::Note{.pitch = {Step::G, 0, 4}}};
        };
        restruck.track(0).staff(0).measure(0).voices[0].beats = {
            core::Beat{.duration = core::Duration(core::NoteValue::Quarter), .notes = makeTriad()},
            core::Beat{.duration = core::Duration(core::NoteValue::Quarter), .notes = makeTriad()},
        };
        const auto moments = core::identifyChordsInPassage(restruck, 0, 0, 0, 0);
        REQUIRE(moments.size() == 2);
        CHECK(moments[0].offset == core::Fraction(0, 1));
        CHECK(moments[0].duration == core::Fraction(1, 4));
        CHECK(moments[1].offset == core::Fraction(1, 4));
        CHECK(moments[1].duration == core::Fraction(1, 4));
    }
}

TEST_CASE("Chord identify covers extended vocabulary, outside bass, filtering, and bounds",
          "[core][chord_identify]") {
    {
        const std::array power{Pitch{Step::C, 0, 3}, Pitch{Step::G, 0, 3}};
        const auto id = core::identifyChordFromPitches(power);
        REQUIRE_FALSE(id.candidates.empty());
        CHECK(id.candidates.front().name == "C5");
        CHECK(id.candidates.front().exact);
    }

    {
        const std::array sixNine{Pitch{Step::C, 0, 3}, Pitch{Step::E, 0, 3}, Pitch{Step::G, 0, 3},
                                 Pitch{Step::A, 0, 3}, Pitch{Step::D, 0, 4}};
        const auto id = core::identifyChordFromPitches(sixNine);
        CHECK(hasCandidateName(id, "C6/9"));
    }

    {
        const std::array halfDim{Pitch{Step::B, 0, 3}, Pitch{Step::D, 0, 4}, Pitch{Step::F, 0, 4},
                                 Pitch{Step::A, 0, 4}};
        const auto halfDimId = core::identifyChordFromPitches(halfDim);
        REQUIRE_FALSE(halfDimId.candidates.empty());
        CHECK(halfDimId.candidates.front().name == "Bm7b5");
        CHECK(halfDimId.candidates.front().exact);

        const std::array fullDim{Pitch{Step::B, 0, 3}, Pitch{Step::D, 0, 4}, Pitch{Step::F, 0, 4},
                                 Pitch{Step::A, -1, 4}};
        const auto fullDimId = core::identifyChordFromPitches(fullDim);
        REQUIRE_FALSE(fullDimId.candidates.empty());
        CHECK(fullDimId.candidates.front().name == "Bdim7");
        CHECK(fullDimId.candidates.front().exact);
    }

    {
        const std::array add9{Pitch{Step::C, 0, 3}, Pitch{Step::E, 0, 3}, Pitch{Step::G, 0, 3},
                              Pitch{Step::D, 0, 4}};
        const auto id = core::identifyChordFromPitches(add9);
        REQUIRE_FALSE(id.candidates.empty());
        CHECK(id.candidates.front().name == "Cadd9");
        CHECK(id.candidates.front().exact);
    }

    {
        const std::array outsideBass{Pitch{Step::F, 1, 2}, Pitch{Step::C, 0, 4},
                                     Pitch{Step::E, 0, 4}, Pitch{Step::G, 0, 4}};
        const auto id = core::identifyChordFromPitches(outsideBass);
        REQUIRE_FALSE(id.candidates.empty());
        CHECK(id.candidates.front().name == "C/F#");
        CHECK(id.candidates.front().bassOutsideChord);
        CHECK_FALSE(id.candidates.front().inversion.has_value());
    }

    {
        const std::array extraSet{Pitch{Step::C, 0, 4}, Pitch{Step::E, 0, 4}, Pitch{Step::G, 0, 4},
                                  Pitch{Step::F, 1, 4}};
        ChordIdentifyOptions noExtra;
        noExtra.allowExtraTones = false;
        const auto filtered = core::identifyChordFromPitches(extraSet, noExtra);
        CHECK_FALSE(hasCandidateName(filtered, "C"));

        ChordIdentifyOptions capped;
        capped.maxCandidates = 2;
        const auto limited =
            core::identifyChordFromPitches(std::array{Pitch{Step::C, 0, 4}, Pitch{Step::E, 0, 4},
                                                      Pitch{Step::G, 0, 4}, Pitch{Step::A, 0, 4}},
                                           capped);
        CHECK(limited.candidates.size() <= 2);
    }

    {
        core::Song song = makePitchedSong(1);
        song.track(0).staff(0).measure(0).voices[0].beats = {
            core::Beat{.duration = core::Duration(core::NoteValue::Quarter), .notes = {}},
        };
        CHECK_THROWS_AS(core::identifyChordAtBeat(song, 1, 0, 0, 0), std::out_of_range);
        CHECK_THROWS_AS(core::identifyChordAtBeat(song, 0, 1, 0, 0), std::out_of_range);
        CHECK_THROWS_AS(core::identifyChordAtBeat(song, 0, 0, 1, 0), std::out_of_range);
        CHECK_THROWS_AS(core::identifyChordAtBeat(song, 0, 0, 0, 1), std::out_of_range);
        ChordIdentifyOptions badVoice;
        badVoice.voice = 4;
        CHECK_THROWS_AS(core::identifyChordAtBeat(song, 0, 0, 0, 0, badVoice), std::out_of_range);
        CHECK_THROWS_AS(core::identifyChordsInPassage(song, 0, 0, 0, 1), std::out_of_range);
    }
}
