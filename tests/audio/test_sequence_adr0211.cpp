// SPDX-License-Identifier: AGPL-3.0-or-later
// Regression checks for ADR-0211, ADR-0303 and ADR-0306: played-to-written
// coordinates, played timing overrides and per-note velocity overrides keep
// PlayedNote at 64 bytes and cost zero extra model/sequence memory when unused.
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/piano_roll.hpp>
#include <ghostnote/core/song.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace {

using ghostnote::audio::NoteEvent;
using ghostnote::audio::PlayedMeasure;
using ghostnote::audio::PlayedNote;
using ghostnote::audio::Sequence;
using ghostnote::core::Beat;
using ghostnote::core::Duration;
using ghostnote::core::Grace;
using ghostnote::core::Instrument;
using ghostnote::core::InstrumentKind;
using ghostnote::core::MeasureRepeat;
using ghostnote::core::Note;
using ghostnote::core::NoteTiming;
using ghostnote::core::NoteValue;
using ghostnote::core::NoteVelocity;
using ghostnote::core::Pitch;
using ghostnote::core::Song;
using ghostnote::core::Staff;
using ghostnote::core::Track;
using ghostnote::core::Tuning;
using ghostnote::core::VelocityMode;

std::size_t trackBytes(const Song& song) noexcept {
    std::size_t total = 0;
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        total += ghostnote::core::approximateBytes(song.track(t));
    }
    return total;
}

Song makeFixtureSong() {
    Song song;
    song.addTrack(Track("Guitar", Instrument{.name = "Guitar", .kind = InstrumentKind::Fretted},
                        {Staff(ghostnote::core::Clef::Treble8vb, Tuning::preset("guitar"))}));
    song.addTrack(
        Track("Piano", Instrument{.name = "Piano", .kind = InstrumentKind::Keyboard}, {Staff{}}));
    song.appendMeasures(3);

    // Measure 0: repeated twice; includes a grace note, a chord and a tied attack.
    song.measureHeader(0).repeatStart = true;
    song.measureHeader(0).repeatTimes = 2;

    const auto fretted = [&](int string, int fret) {
        return song.track(0).staff(0).frettedNote(string, fret);
    };

    Beat gBeat0{.duration = Duration(NoteValue::Quarter), .notes = {fretted(6, 0), fretted(5, 2)}};
    gBeat0.graces.push_back(
        Grace{.duration = Duration(NoteValue::Sixteenth), .notes = {fretted(4, 2)}});

    Note tiedHead = fretted(3, 2);
    Note tiedTail = fretted(3, 2);
    tiedTail.effects.tiedFromPrevious = true;

    song.track(0).staff(0).measure(0).voices[0].beats = {
        std::move(gBeat0),
        Beat{.duration = Duration(NoteValue::Quarter), .notes = {tiedHead}},
        Beat{.duration = Duration(NoteValue::Half), .notes = {tiedTail}},
    };
    // Measure 1: measure repeat of measure 0.
    song.track(0).staff(0).measure(1).repeat = MeasureRepeat::One;
    // Measure 2: plain chord.
    song.track(0).staff(0).measure(2).voices[0].beats = {
        Beat{.duration = Duration(NoteValue::Whole), .notes = {fretted(2, 0), fretted(1, 0)}},
    };

    // Track 1 (keyboard, string == 0).
    for (std::size_t m = 0; m < 3; ++m) {
        song.track(1).staff(0).measure(m).voices[0].beats = {
            Beat{.duration = Duration(NoteValue::Half),
                 .notes = {Note{.pitch = Pitch::fromMidi(60)}}},
            Beat{.duration = Duration(NoteValue::Half),
                 .notes = {Note{.pitch = Pitch::fromMidi(64)}}},
        };
    }
    return song;
}

void applyOverrides(Song& song, std::int16_t startOffset, std::uint16_t playedLength) {
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        auto& track = song.track(t);
        for (std::size_t s = 0; s < track.staffCount(); ++s) {
            auto& staff = track.staff(s);
            for (std::size_t m = 0; m < staff.measureCount(); ++m) {
                auto& measure = staff.measure(m);
                if (measure.repeat != MeasureRepeat::None) {
                    continue;
                }
                for (auto& voice : measure.voices) {
                    for (std::size_t b = 0; b < voice.beats.size(); ++b) {
                        auto& beat = voice.beats[b];
                        for (auto& grace : beat.graces) {
                            for (auto& note : grace.notes) {
                                note.effects.velocity =
                                    NoteVelocity{.mode = VelocityMode::Offset, .value = 10};
                                note.effects.timing = NoteTiming{.startOffset = startOffset,
                                                                 .playedLength = playedLength};
                            }
                        }
                        for (std::size_t n = 0; n < beat.notes.size(); ++n) {
                            Note& note = beat.notes[n];
                            note.effects.velocity =
                                (n % 2 == 0)
                                    ? NoteVelocity{.mode = VelocityMode::Offset, .value = 12}
                                    : NoteVelocity{.mode = VelocityMode::Value, .value = 95};
                            if (!note.effects.tiedFromPrevious) {
                                note.effects.timing = NoteTiming{.startOffset = startOffset,
                                                                 .playedLength = playedLength};
                            }
                        }
                    }
                }
            }
        }
    }
}

} // namespace

// ADR-0211 / ADR-0303 / ADR-0306 size invariants: neither the played-to-written
// link nor per-note timing/velocity overrides inflate PlayedNote or NoteEvent.
static_assert(sizeof(PlayedNote) == 64);
static_assert(sizeof(NoteEvent) == 32);
static_assert(sizeof(NoteTiming) == sizeof(std::uint32_t));
static_assert(sizeof(NoteVelocity) == 2);

TEST_CASE("Sequence: ADR-0211 link and overrides cost zero extra memory when unused",
          "[audio][sequence][adr0211]") {
    STATIC_REQUIRE(sizeof(PlayedNote) == 64);
    STATIC_REQUIRE(sizeof(NoteEvent) == 32);
    STATIC_REQUIRE(sizeof(NoteTiming) == sizeof(std::uint32_t));
    STATIC_REQUIRE(sizeof(NoteVelocity) == 2);
    const Song plain = makeFixtureSong();

    Song lenAndVel = plain;
    applyOverrides(lenAndVel, /*startOffset=*/0, /*playedLength=*/480);

    Song startLenAndVel = plain;
    applyOverrides(startLenAndVel, /*startOffset=*/60, /*playedLength=*/480);

    // Inline overrides in NoteEffects never allocate or change approximateBytes().
    const std::size_t plainBytes = trackBytes(plain);
    CHECK(trackBytes(lenAndVel) == plainBytes);
    CHECK(trackBytes(startLenAndVel) == plainBytes);

    const Sequence seqPlain(plain);
    const Sequence seqLenVel(lenAndVel);
    const Sequence seqStartOff(startLenAndVel);

    // Sequence note and measure storage scales solely with played note/measure count.
    REQUIRE(seqPlain.notes().size() == seqLenVel.notes().size());
    REQUIRE(seqPlain.notes().size() == seqStartOff.notes().size());
    CHECK(seqPlain.notes().size() * sizeof(PlayedNote) ==
          seqLenVel.notes().size() * sizeof(PlayedNote));
    CHECK(seqPlain.notes().size() * sizeof(PlayedNote) ==
          seqStartOff.notes().size() * sizeof(PlayedNote));
    CHECK(seqPlain.measures().size() * sizeof(PlayedMeasure) ==
          seqLenVel.measures().size() * sizeof(PlayedMeasure));
    CHECK(seqPlain.eventCount() == seqLenVel.eventCount());

    // Unused overrides leave every PlayedNote with default timing/velocity overrides
    // while carrying the ADR-0211 written place (including repeatSource on measure 1).
    bool sawRepeatPass = false;
    bool sawMeasureRepeatSource = false;
    bool sawGrace = false;
    for (const PlayedNote& pn : seqPlain.notes()) {
        CHECK(pn.timingOverride == NoteTiming{});
        CHECK(pn.velocityOverride == NoteVelocity{});
        if (pn.track == 0 && pn.pass == 1) {
            sawRepeatPass = true;
            CHECK(pn.measure == 0);
        }
        if (pn.track == 0 && pn.pass == 2) {
            sawMeasureRepeatSource = true;
            CHECK(seqPlain.measures()[pn.pass].measure == 1);
            CHECK(pn.measure == 0); // repeated from written measure 0
            CHECK(pn.string > 0);
        }
        if (pn.track == 0 && pn.grace > 0) {
            sawGrace = true;
            CHECK(pn.beat == 0);
            CHECK(pn.note == 0);
        }
        if (pn.track == 1) {
            CHECK(pn.string == 0);
        }
    }
    CHECK(sawRepeatPass);
    CHECK(sawMeasureRepeatSource);
    CHECK(sawGrace);

    // Overrides enabled: written place remains intact even after startOffset reordering.
    bool sawOverriddenRepeatSource = false;
    for (const PlayedNote& pn : seqStartOff.notes()) {
        CHECK(pn.timingOverride == NoteTiming{.startOffset = 60, .playedLength = 480});
        CHECK(pn.velocityOverride.isCustom());
        if (pn.track == 0 && pn.pass == 2) {
            sawOverriddenRepeatSource = true;
            CHECK(pn.measure == 0);
        }
    }
    CHECK(sawOverriddenRepeatSource);
}
