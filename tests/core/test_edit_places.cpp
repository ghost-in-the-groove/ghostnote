// SPDX-License-Identifier: AGPL-3.0-or-later
// Which notes an edit goes to (edit_places.hpp): those the caret is on, and
// every one chosen or their beats as one undo step.
#include <ghostnote/core/document.hpp>
#include <ghostnote/core/edit_places.hpp>
#include <ghostnote/core/edit_session.hpp>
#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/percussion.hpp>
#include <ghostnote/core/song.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

using namespace ghostnote::core;

namespace {

const Duration kQuarter(NoteValue::Quarter);

Song withPreset(const char* preset, std::size_t measures) {
    Song song;
    song.appendMeasures(measures);
    song.addTrack(Track::fromPreset(*findInstrumentPreset(preset)));
    return song;
}

std::vector<Beat>& beatsOf(Song& song, std::size_t measure) {
    return song.track(0).staff(0).measure(measure).voices[0].beats;
}

/// A guitar's quarters over a barline: a chord on strings 1 and 2, a note, a
/// rest and a note, then a note and a rest, those notes all on string 1.
Song phrase() {
    Song song = withPreset("electric-guitar", 2);
    const Staff& staff = song.track(0).staff(0);
    const auto on = [&staff](int fret) {
        return Beat{.duration = kQuarter, .notes = {staff.frettedNote(1, fret)}};
    };
    beatsOf(song, 0) = {
        Beat{.duration = kQuarter, .notes = {staff.frettedNote(1, 5), staff.frettedNote(2, 5)}},
        on(7), Beat{.duration = kQuarter}, on(8)};
    beatsOf(song, 1) = {on(10), Beat{.duration = kQuarter}};
    return song;
}

RollNoteRef note(std::size_t measure, std::size_t beat, std::size_t index = 0) {
    return {.measure = measure, .beat = beat, .note = index};
}

Caret at(std::size_t measure, std::size_t beat, int string = 1) {
    return {.measure = measure, .beat = beat, .string = string};
}

/// The beats of the phrase, 'x' where `has` says so and '-' where not.
std::string marks(const Song& song, bool (*has)(const Beat&)) {
    std::string out;
    for (std::size_t m = 0; m < song.measureCount(); ++m) {
        for (const Beat& beat : song.track(0).staff(0).measure(m).voices[0].beats) {
            out += has(beat) ? 'x' : '-';
        }
    }
    return out;
}

bool isMuted(const Beat& beat) {
    return !beat.notes.empty() && beat.notes.front().effects.palmMute;
}

/// Toggles `effect` of the notes at each place, as the caret does at one.
PlaceToggle toggled(const Song& song, const std::vector<Caret>& places, NoteEffect effect) {
    const auto toggle = [effect](const Song& in, const Caret& place) {
        return toggleEffect(in, place, effect);
    };
    return togglePlaces(
        song, places,
        [effect](const Song& in, const Caret& place) {
            return hasEffectAtCaret(in, place, effect);
        },
        toggle, toggle);
}

} // namespace

TEST_CASE("edit places: the caret is on the note of its string, or the whole chord") {
    const Song guitar = phrase();
    CHECK(notesAtCaret(guitar, at(0, 0, 2)) == std::vector{note(0, 0, 1)});
    CHECK(noteAtCaret(guitar, at(0, 0, 2)) == noteAt(guitar, note(0, 0, 1)));
    CHECK(notesAtCaret(guitar, at(0, 0, 3)).empty()); // a string without a note
    CHECK(noteAtCaret(guitar, at(0, 2)) == nullptr);  // a rest
    CHECK(noteAtCaret(guitar, at(1, 2)) == nullptr);  // the free slot

    Song piano = withPreset("piano", 1);
    beatsOf(piano, 0) = {
        Beat{.duration = kQuarter,
             .notes = {Note{.pitch = Pitch::fromMidi(60)}, Note{.pitch = Pitch::fromMidi(64)}}}};
    CHECK(notesAtCaret(piano, at(0, 0)) == std::vector{note(0, 0, 0), note(0, 0, 1)});
}

TEST_CASE("edit places: a drum is on its stroke's lane, not on that of the key it sounds") {
    Song song = withPreset("drum-kit", 1);
    // A half-open hat sounds an open one's key and a rimshot another snare's.
    const auto stroke = [](int id) {
        Note hit{.pitch = Pitch::fromMidi(drumSound(id).output)};
        if (id != drumSound(id).output) {
            hit.drumArticulation = static_cast<std::uint8_t>(id);
        }
        return hit;
    };
    constexpr int kConga = 63;
    beatsOf(song,
            0) = {Beat{.duration = kQuarter, .notes = {stroke(92), stroke(91), stroke(kConga)}}};
    CHECK(notesAtCaret(song, at(0, 0, drumLaneOf(42))) == std::vector{note(0, 0, 0)});
    CHECK(notesAtCaret(song, at(0, 0, drumLaneOf(46))).empty());
    CHECK(notesAtCaret(song, at(0, 0, drumLaneOf(38))) == std::vector{note(0, 0, 1)});
    // No lane is a conga's: an effect goes to no other drum in its place.
    const std::vector chosen{note(0, 0, 0), note(0, 0, 1), note(0, 0, 2)};
    CHECK(effectPlaces(song, at(0, 0), chosen, EffectScope::Note) ==
          std::vector{at(0, 0, drumLaneOf(42)), at(0, 0, drumLaneOf(38))});
}

TEST_CASE("edit places: an effect goes to each note chosen, or to each of their beats once") {
    const Song song = phrase();
    const std::vector chosen{note(0, 0, 0), note(0, 0, 1), note(1, 0)};
    CHECK(effectPlaces(song, at(0, 1), chosen, EffectScope::Note) ==
          std::vector{at(0, 0, 1), at(0, 0, 2), at(1, 0)});
    CHECK(effectPlaces(song, at(0, 1), chosen, EffectScope::Beat) ==
          std::vector{at(0, 0), at(1, 0)});
    for (const EffectScope scope :
         {EffectScope::Note, EffectScope::Beat, EffectScope::Line, EffectScope::Join}) {
        // The caret with nothing chosen, or nothing the song still has.
        CHECK(effectPlaces(song, at(0, 1), {}, scope) == std::vector{at(0, 1)});
        CHECK(effectPlaces(song, at(0, 1), std::vector{note(1, 1)}, scope) ==
              std::vector{at(0, 1)});
        // The one chosen, wherever the caret is.
        CHECK(effectPlaces(song, at(0, 1), std::vector{note(1, 0)}, scope) ==
              std::vector{at(1, 0)});
    }

    // A chord on a staff without strings is one place.
    Song piano = withPreset("piano", 1);
    beatsOf(piano, 0) = {
        Beat{.duration = kQuarter,
             .notes = {Note{.pitch = Pitch::fromMidi(60)}, Note{.pitch = Pitch::fromMidi(64)}}}};
    CHECK(effectPlaces(piano, at(0, 0), std::vector{note(0, 0, 0), note(0, 0, 1)},
                       EffectScope::Note) == std::vector{at(0, 0)});
}

TEST_CASE("edit places: a line goes over the rests between, and a slur ends on the last") {
    const Song song = phrase();
    const std::vector all{note(0, 0), note(0, 1), note(0, 3), note(1, 0)};
    CHECK(effectPlaces(song, at(0, 0), all, EffectScope::Line) ==
          std::vector{at(0, 0), at(0, 1), at(0, 2), at(0, 3), at(1, 0)});
    CHECK(effectPlaces(song, at(0, 0), all, EffectScope::Join) ==
          std::vector{at(0, 0), at(0, 1), at(0, 2), at(0, 3)});

    // A note left out between two parts them: two lines, and the last note
    // alone is joined to the next, as at the caret.
    const std::vector apart{note(0, 0), note(0, 1), note(1, 0)};
    CHECK(effectPlaces(song, at(0, 0), apart, EffectScope::Line) ==
          std::vector{at(0, 0), at(0, 1), at(1, 0)});
    CHECK(effectPlaces(song, at(0, 0), apart, EffectScope::Join) ==
          std::vector{at(0, 0), at(1, 0)});

    // Each voice has lines of its own.
    Song voices = song;
    voices.track(0).staff(0).measure(0).voices[1].beats = beatsOf(voices, 0);
    const std::vector both{note(0, 0), RollNoteRef{.voice = 1}, note(1, 0)};
    CHECK(effectPlaces(voices, at(0, 0), both, EffectScope::Line) ==
          std::vector{at(0, 0), at(1, 0), Caret{.voice = 1}});
}

TEST_CASE("edit places: a mixed group all gets the effect, then all loses it, a step each") {
    Document doc(phrase());
    const std::vector chosen{note(0, 0, 0), note(0, 0, 1), note(0, 1), note(1, 0)};
    doc.execute(toggleEffect(doc.song(), at(0, 1), NoteEffect::PalmMute).command);
    REQUIRE(marks(doc.song(), isMuted) == "-x----");
    const Song mixed = doc.song();
    EditSession session;
    session.selectNotes(doc.song(), chosen);
    const auto toggle = [&] {
        PlaceToggle done = toggled(doc.song(), session.places(doc.song(), EffectScope::Note),
                                   NoteEffect::PalmMute);
        REQUIRE(done.entry.command);
        doc.execute(std::move(done.entry.command));
        return done.on;
    };
    CHECK(toggle());
    CHECK(marks(doc.song(), isMuted) == "xx--x-");
    CHECK(noteAt(doc.song(), note(0, 0, 1))->effects.palmMute);
    doc.undo();
    CHECK(doc.song() == mixed);
    doc.redo();
    CHECK_FALSE(toggle());
    CHECK(marks(doc.song(), isMuted) == "------");
    doc.undo();
    CHECK(marks(doc.song(), isMuted) == "xx--x-");
}

TEST_CASE("edit places: a palm mute opens over the notes chosen, evenly and as one step") {
    Document doc(phrase());
    const Song before = doc.song();
    const std::vector places{at(0, 0), at(0, 1), at(0, 3), at(1, 0)};
    doc.execute(rampPalmMute(doc.song(), places, PalmMute(true), PalmMute()).command);
    std::vector<int> palms;
    for (const Caret& place : places) {
        palms.push_back(
            noteAt(doc.song(), note(place.measure, place.beat))->effects.palmMute.percent);
    }
    CHECK(palms == std::vector{100, 67, 33, 0});
    CHECK_FALSE(noteAt(doc.song(), note(0, 0, 1))->effects.palmMute); // the string below
    doc.undo();
    CHECK(doc.song() == before);
}

TEST_CASE("palm mute: every percent comes back from its controller") {
    CHECK(PalmMute(true).controller() == 127);
    CHECK(PalmMute(false).controller() == 0);
    for (int percent = 0; percent <= PalmMute::kWhole; ++percent) {
        const PalmMute palm = PalmMute::of(percent);
        CHECK(PalmMute::ofController(palm.controller()) == palm);
        CHECK(palm.partial() == (percent > 0 && percent < 100));
    }
}

TEST_CASE("edit places: a place that refuses is left out, and is told when nothing changes") {
    Document doc(phrase());
    // Nothing is before the first note to join it to.
    const std::vector<Caret> first{at(0, 0)};
    const std::vector<Caret> both{at(0, 0), at(0, 1)};
    const std::vector<Caret> none{at(0, 2), at(0, 2, 4)};
    CHECK(toggled(doc.song(), first, NoteEffect::Legato).entry.refused == Refusal::NoNoteBefore);
    PlaceToggle on = toggled(doc.song(), both, NoteEffect::Legato);
    CHECK(on.on);
    CHECK_FALSE(on.entry.refused);
    REQUIRE(on.entry.command);
    doc.execute(std::move(on.entry.command));
    CHECK(noteAt(doc.song(), note(0, 1))->effects.legatoFromPrevious);

    // The one that cannot have it does not keep the other from losing it.
    PlaceToggle off = toggled(doc.song(), both, NoteEffect::Legato);
    CHECK_FALSE(off.on);
    REQUIRE(off.entry.command);
    doc.execute(std::move(off.entry.command));
    CHECK_FALSE(noteAt(doc.song(), note(0, 1))->effects.legatoFromPrevious);

    CHECK(toggled(doc.song(), none, NoteEffect::Accent).entry.refused == Refusal::NothingAtCaret);
    CHECK(editPlaces(doc.song(), {}, {}).refused == Refusal::NothingAtCaret);
}

TEST_CASE("edit places: an edit at several places is over what the ones before it did") {
    Document doc(phrase());
    const std::vector chosen{note(0, 0), note(0, 1), note(0, 3), note(1, 0)};
    Entry entry =
        editPlaces(doc.song(), effectPlaces(doc.song(), {}, chosen, EffectScope::Line),
                   [](const Song& song, const Caret& place) {
                       return setBeatEffect(song, place, &BeatEffects::hairpin, Hairpin::Crescendo);
                   });
    REQUIRE(entry.command);
    doc.execute(std::move(entry.command));
    CHECK(marks(doc.song(), [](const Beat& beat) {
              return beat.effects.hairpin == Hairpin::Crescendo;
          }) == "xxxxx-");
    doc.undo();
    CHECK(doc.song() == phrase());
}
