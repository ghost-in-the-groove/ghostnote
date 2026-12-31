// SPDX-License-Identifier: AGPL-3.0-or-later
// The strokes a track's playing style sends to the sound (ADR-0495).
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/percussion.hpp>
#include <ghostnote/core/performance.hpp>
#include <ghostnote/core/playing_style.hpp>
#include <ghostnote/core/song.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <string_view>
#include <vector>

namespace {

using ghostnote::audio::Attack;
namespace core = ghostnote::core;

core::Song eighths(std::string_view preset, int string) {
    core::Song song;
    song.addTrack(core::Track::fromPreset(*core::findInstrumentPreset(preset)));
    song.appendMeasures(1);
    core::Staff& staff = song.track(0).staff(0);
    staff.measure(0).voices[0].beats.assign(
        4, core::Beat{.duration = core::Duration(core::NoteValue::Eighth),
                      .notes = {staff.frettedNote(string, 2)}});
    return song;
}

std::vector<Attack> struck(const core::Song& song) {
    const ghostnote::audio::Sequence sequence(song);
    std::vector<Attack> attacks;
    for (const auto& event : sequence.trackEvents(0)) {
        if (event.kind == ghostnote::audio::EventKind::NoteOn) {
            attacks.push_back(event.note.attack.type());
        }
    }
    return attacks;
}

} // namespace

TEST_CASE("Playing style: the sound is told the stroke of every note") {
    using enum Attack;
    core::Song guitar = eighths("electric-guitar", 5);
    CHECK(struck(guitar) == std::vector{Down, Up, Down, Up});
    guitar.track(0).setPlayingStyle(core::PlayingStyle::PickDown);
    CHECK(struck(guitar) == std::vector{Down, Down, Down, Down});
    guitar.track(0).setPlayingStyle(core::PlayingStyle::Fingers);
    CHECK(struck(guitar) == std::vector{Finger, Finger, Finger, Finger});

    core::Song bass = eighths("electric-bass", 4);
    CHECK(struck(bass) == std::vector{Finger, Middle, Finger, Middle});
    bass.track(0).setPlayingStyle(core::PlayingStyle::Slap);
    CHECK(struck(bass) == std::vector{Slap, Slap, Slap, Slap});
}

TEST_CASE("Playing style: what is written on a note comes first") {
    using enum Attack;
    core::Song song = eighths("electric-guitar", 1);
    song.track(0).setPlayingStyle(core::PlayingStyle::PickDown);
    auto& beats = song.track(0).staff(0).measure(0).voices[0].beats;
    beats[0].effects.pickStroke = core::PickStroke::Up;
    beats[1].notes[0].effects.pluck = core::Finger::Middle;
    beats[2].effects.strum = core::Strum::Up;
    beats[3].effects.bassTechnique = core::BassTechnique::Tap;
    CHECK(struck(song) == std::vector{Up, Middle, Up, Tap});
}

TEST_CASE("Playing style: the sound is told whether repeated notes vary") {
    core::Song song = eighths("electric-guitar", 5);
    // A joined note, which its own kind of event plays.
    core::Staff& staff = song.track(0).staff(0);
    core::Note& joined = staff.measure(0).voices[0].beats[1].notes[0];
    joined = staff.frettedNote(5, 4);
    joined.effects.legatoFromPrevious = true;
    {
        const ghostnote::audio::Sequence sequence(song);
        CHECK(std::ranges::contains(sequence.trackEvents(0), ghostnote::audio::EventKind::Legato,
                                    &ghostnote::audio::NoteEvent::kind));
        CHECK(std::ranges::all_of(sequence.trackEvents(0),
                                  [](const auto& event) { return event.note.varied; }));
    }
    song.track(0).setVariedTakes(false);
    const ghostnote::audio::Sequence sequence(song);
    CHECK(std::ranges::none_of(sequence.trackEvents(0),
                               [](const auto& event) { return event.note.varied; }));
}

TEST_CASE("A hi-hat's pedal moves while it rings, a value at a time and up to its end") {
    core::Song song;
    song.addTrack(core::Track::fromPreset(*core::findInstrumentPreset("drum-kit")));
    song.appendMeasures(1);
    core::Note hat = core::drumNote(46);
    core::setHatPedal(hat, {.value = 20, .to = 120});
    auto& beats = song.track(0).staff(0).measure(0).voices[0].beats;
    beats = {core::Beat{.duration = core::Duration(core::NoteValue::Quarter), .notes = {hat}},
             core::Beat{.duration = core::Duration(core::NoteValue::Quarter),
                        .notes = {core::drumNote(42)}}};
    const auto events = [&song] {
        const ghostnote::audio::Sequence sequence(song);
        const auto played = sequence.trackEvents(0);
        return std::vector(played.begin(), played.end());
    };
    using ghostnote::audio::EventKind;
    const auto moving = events();
    REQUIRE(moving.size() == 104);
    CHECK(moving[0].note.hatPedal() == 20);
    CHECK(moving[1].kind == EventKind::Pedal);
    CHECK(moving[1].note.hatPedal() == 21);
    // Each is of the note struck, however long the list has grown.
    CHECK(std::ranges::all_of(moving.begin() + 1, moving.begin() + 101, [&](const auto& event) {
        return event.kind == EventKind::Pedal && event.note.id == moving[0].note.id &&
               event.note.key == moving[0].note.key;
    }));
    // Shut as the note ends, before it is let go and the next one struck.
    CHECK(moving[100].note.hatPedal() == 120);
    CHECK(moving[100].time == moving[101].time);
    CHECK(moving[101].kind == EventKind::NoteOff);
    CHECK(moving[102].kind == EventKind::NoteOn);

    // Too quick to tell every value, and one that stays where it is.
    beats[0].duration = core::Duration(core::NoteValue::ThirtySecond);
    const auto quick = events();
    CHECK(quick.size() == 4 + 12);
    CHECK(quick[12].note.hatPedal() == 120);
    core::setHatPedal(beats[0].notes[0], {.value = 20, .to = 20});
    CHECK(events().size() == 4);

    // A roll as the pedal goes: each stroke from where the one before left it.
    core::setHatPedal(beats[0].notes[0], {.value = 0, .to = 120});
    beats[0].duration = core::Duration(core::NoteValue::Quarter);
    beats[0].effects.tremoloPicking = core::NoteValue::Sixteenth;
    std::vector<int> struck;
    for (const auto& event : events()) {
        if (event.kind == EventKind::NoteOn) {
            struck.push_back(event.note.hatPedal());
        }
    }
    CHECK(struck == std::vector{0, 30, 60, 90, -1});
}
