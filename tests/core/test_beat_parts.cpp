// SPDX-License-Identifier: AGPL-3.0-or-later
// What of a beat stays, goes with its notes, is on which part of it when it is
// cut, and is drawn or heard (ADR-0407). Beats with every member set go through
// each operation: a member added fails here until fullNote() or fullBeat()
// gives it a value, and the operations then follow its class.
#include <ghostnote/core/measure.hpp>
#include <ghostnote/core/pitch.hpp>
#include <ghostnote/core/shared_value.hpp>

#include "beat_parts.hpp"
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

using namespace ghostnote::core;
using namespace ghostnote::core::detail;

namespace {

const Duration kHalf(NoteValue::Half);
const Duration kQuarter(NoteValue::Quarter);
const Duration kEighth(NoteValue::Eighth);

NoteEffects fullNote() {
    return {.bend = BendCurve::bend(100),
            .harmonic = {.kind = HarmonicKind::Pinch},
            .timing = {.startOffset = -35},
            .trill = {.semitones = 2},
            .velocity = {.mode = VelocityMode::Value, .value = 90},
            .tiedFromPrevious = true,
            .legatoFromPrevious = true,
            .slideIn = SlideIn::FromBelow,
            .slideOut = SlideOut::Shift,
            .vibrato = Vibrato::Wide,
            .palmMute = true,
            .deadNote = true,
            .ghost = true,
            .letRing = true,
            .staccato = true,
            .staccatissimo = true,
            .tenuto = true,
            .accent = Accent::Marcato,
            .dynamic = Dynamic::FF,
            .ornament = Ornament::Turn,
            .fingering = Finger::Ring,
            .pluck = Finger::Thumb,
            .sticking = Sticking::Left,
            .hatPedal = {90}};
}

BeatEffects fullEffects() {
    return {.whammyBar = BendCurve::bend(-100),
            .pickStroke = PickStroke::Up,
            .strum = Strum::Down,
            .tremoloPicking = NoteValue::Sixteenth,
            .bassTechnique = BassTechnique::Slap,
            .hairpin = Hairpin::Crescendo,
            .fermata = Fermata::Normal,
            .slur = true,
            .ottava = Ottava::Alta,
            .pedal = Pedal::Change,
            .breath = Breath::Comma,
            .wah = Wah::Open,
            .strumTiming = {.ticks = 120},
            .strumStyle = StrumStyle::Arpeggio,
            .fade = Fade::In,
            .stress = Stress::Sforzando,
            .pickScrape = PickScrape::Down,
            .pizzicato = Pizzicato::Pizzicato,
            .barVibrato = Vibrato::Slight,
            .golpe = true,
            .buzzRoll = true};
}

Beat fullBeat() {
    const Note note{.pitch = Pitch::fromMidi(64),
                    .drumArticulation = 3,
                    .drumSource = 2,
                    .effects = fullNote()};
    return {.duration = kHalf,
            .room = 4,
            .notes = {note},
            .effects = fullEffects(),
            .graces = {Grace{.duration = kEighth, .notes = {Note{.pitch = Pitch::fromMidi(62)}}}},
            .chord = SharedOptional<ChordSymbol>(ChordSymbol{.name = "Em"}),
            .text = SharedOptional<std::string>(std::string("solo")),
            .lyrics = SharedOptional<std::vector<Syllable>>(
                std::vector<Syllable>{Syllable{.text = "la"}})};
}

// Members `first` and `second` do not have in common, by their place in
// eachMember().
template <typename T>
std::vector<std::size_t> different(T first, const T& second) {
    std::vector<std::size_t> members;
    std::size_t at = 0;
    eachMember(first, second, [&](const MemberClass&, const auto& mine, const auto& theirs) {
        if (!(mine == theirs)) {
            members.push_back(at);
        }
        ++at;
    });
    return members;
}

// Those whose class satisfies `which`.
template <typename T, typename Which>
std::vector<std::size_t> membersOf(const Which& which) {
    std::vector<std::size_t> members;
    std::size_t at = 0;
    T one{};
    const T other{};
    eachMember(one, other, [&](const MemberClass& of, const auto&, const auto&) {
        if (which(of)) {
            members.push_back(at);
        }
        ++at;
    });
    return members;
}

constexpr auto kAll = [](const MemberClass&) {
    return true;
};

Measure measureWith(Beat beat) {
    Measure measure;
    measure.voices[0].beats = {std::move(beat)};
    return measure;
}

} // namespace

TEST_CASE("Beat parts: the beats the tests cut have every member set", "[core][beat-parts]") {
    CHECK(different(fullNote(), NoteEffects{}) == membersOf<NoteEffects>(kAll));
    CHECK(different(fullEffects(), BeatEffects{}) == membersOf<BeatEffects>(kAll));
    CHECK(different(fullBeat(), Beat{}) == membersOf<Beat>(kAll));
}

TEST_CASE("Beat parts: each part of a beat cut has the members of its class",
          "[core][beat-parts]") {
    Voice voice{.beats = {Beat{.duration = kQuarter}, fullBeat(), Beat{.duration = kQuarter}}};
    const std::array lengths{kQuarter, kEighth, kEighth};
    cutBeat(voice, 1, lengths);
    REQUIRE(voice.beats.size() == 5);
    const Beat& first = voice.beats[1];
    const Beat& middle = voice.beats[2];
    const Beat& last = voice.beats[3];
    CHECK(first.duration == kQuarter);
    CHECK(middle.duration == kEighth);
    CHECK(voice.beats[4] == Beat{.duration = kQuarter});

    const auto notOnFirst = [](const MemberClass& of) {
        return !kOnFirst(of);
    };
    const auto onEvery = [](const MemberClass& of) {
        return of.on == Parts::Every;
    };
    // The first has all but what ends the note.
    CHECK(different(first.effects, fullEffects()) == membersOf<BeatEffects>(kOnLast));
    CHECK(different(first.notes.at(0).effects, fullNote()) == membersOf<NoteEffects>(kOnLast));
    CHECK(first.graces == fullBeat().graces);
    CHECK(first.chord == fullBeat().chord);
    CHECK(first.text == fullBeat().text);
    CHECK(first.lyrics == fullBeat().lyrics);
    CHECK(first.room == 4);

    // The last has what is on every part, and what ends the note.
    CHECK(different(last.effects, BeatEffects{}) == membersOf<BeatEffects>(notOnFirst));
    CHECK(different(middle.effects, BeatEffects{}) == membersOf<BeatEffects>(onEvery));
    for (const Beat* part : {&middle, &last}) {
        const Note& note = part->notes.at(0);
        CHECK(note.pitch == Pitch::fromMidi(64));
        CHECK(note.drumArticulation == 3);
        CHECK(note.drumSource == 2);
        CHECK(note.effects.tiedFromPrevious);
        CHECK(part->effects.pedal == Pedal::Down);
        CHECK(part->graces.empty());
        CHECK_FALSE(part->chord);
        CHECK_FALSE(part->text);
        CHECK_FALSE(part->lyrics);
        CHECK(part->room == 0);
    }
}

TEST_CASE("Beat parts: what is struck is on the first part and what ends on the last",
          "[core][beat-parts]") {
    // Named one by one: what a player reads off each part.
    const NoteEffects head = partOf(fullNote(), {.first = true});
    const NoteEffects tail = partOf(fullNote(), {.last = true});
    CHECK(head.bend == fullNote().bend);
    CHECK(head.staccato);
    CHECK(head.accent == Accent::Marcato);
    CHECK(head.legatoFromPrevious);
    CHECK(head.slideIn == SlideIn::FromBelow);
    CHECK(head.slideOut == SlideOut::None);
    CHECK(tail.slideOut == SlideOut::Shift);
    CHECK(tail.slideIn == SlideIn::None);
    CHECK(tail.bend.isEmpty());
    CHECK_FALSE(tail.legatoFromPrevious);
    CHECK_FALSE(tail.staccato);
    CHECK(tail.letRing);
    CHECK(tail.vibrato == Vibrato::Wide);
    CHECK(tail.dynamic == Dynamic::FF);
    CHECK(tail.velocity == fullNote().velocity);

    const BeatEffects struck = partOf(fullEffects(), {.first = true});
    const BeatEffects end = partOf(fullEffects(), {.last = true});
    CHECK(struck.whammyBar == fullEffects().whammyBar);
    CHECK(struck.strum == Strum::Down);
    CHECK(struck.pedal == Pedal::Change);
    CHECK(struck.breath == Breath::None);
    CHECK(struck.fermata == Fermata::None);
    CHECK(end.breath == Breath::Comma);
    CHECK(end.fermata == Fermata::Normal);
    CHECK(end.hairpin == Hairpin::Crescendo);
    CHECK(end.tremoloPicking == NoteValue::Sixteenth);
    CHECK(end.strum == Strum::None);
    CHECK(end.strumStyle == StrumStyle::Brush);

    // In one part it is as it was.
    CHECK(partOf(fullNote(), {.first = true, .last = true}) == fullNote());
    CHECK(partOf(fullEffects(), {.first = true, .last = true}) == fullEffects());
}

TEST_CASE("Beat parts: a rest keeps the marks of its place", "[core][beat-parts]") {
    Beat beat = fullBeat();
    makeRest(beat);
    CHECK(beat.isRest());
    CHECK(beat.graces.empty());
    CHECK(beat.text == fullBeat().text);
    CHECK(beat.lyrics == fullBeat().lyrics);
    CHECK(beat.effects == restEffects(fullEffects()));
    CHECK(beat.effects == BeatEffects{.hairpin = Hairpin::Crescendo,
                                      .fermata = Fermata::Normal,
                                      .slur = true,
                                      .ottava = Ottava::Alta,
                                      .pedal = Pedal::Change,
                                      .wah = Wah::Open,
                                      .pizzicato = Pizzicato::Pizzicato});
}

TEST_CASE("Beat parts: a line over the beats on both sides is theirs", "[core][beat-parts]") {
    // Every line there is: one added fails here until linesThrough() knows it.
    const BeatEffects full = fullEffects();
    const BeatEffects through = linesThrough(full, full, full);
    CHECK(different(through, BeatEffects{}) == membersOf<BeatEffects>(kIsLine));
    CHECK(linesThrough(BeatEffects{}, full, full) == BeatEffects{});
    // Past its last beat a slur still reaches the next one.
    CHECK(linesThrough(full, full, BeatEffects{}) == BeatEffects{.slur = true});
    BeatEffects other = full;
    other.hairpin = Hairpin::Diminuendo;
    CHECK(linesThrough(full, other, full).hairpin == Hairpin::None);

    BeatEffects rest = full;
    takeOff(rest, through);
    CHECK(different(rest, full) == membersOf<BeatEffects>(kIsLine));
    CHECK(rest.wah == Wah::Open);
}

TEST_CASE("Beat parts: a beat held on is cut only for a mark it lacks", "[core][beat-parts]") {
    const BeatEffects held{.hairpin = Hairpin::Crescendo, .pedal = Pedal::Change};
    CHECK(goesOn(held, {}));
    CHECK(goesOn(held, {.hairpin = Hairpin::Crescendo, .pedal = Pedal::Down}));
    // A new press of the pedal, another line or a wah mark there is a change.
    CHECK_FALSE(goesOn(held, {.pedal = Pedal::Change}));
    CHECK_FALSE(goesOn(held, {.hairpin = Hairpin::Diminuendo}));
    CHECK_FALSE(goesOn(held, {.wah = Wah::Open}));
    // A pause is on its end.
    CHECK(goesOn(held, {.fermata = Fermata::Normal}));
}

TEST_CASE("Beat parts: a beat joined takes what it lacks", "[core][beat-parts]") {
    BeatEffects plain;
    join(plain, fullEffects(), kAll);
    CHECK(plain == fullEffects());

    BeatEffects own{.strum = Strum::Up, .fermata = Fermata::Long};
    join(own, fullEffects(), kAll);
    CHECK(own.fermata == Fermata::Long);
    CHECK(own.stress == Stress::Sforzando);
    // Its strum goes as it went, a brush.
    CHECK(own.strum == Strum::Up);
    CHECK(own.strumStyle == StrumStyle::Brush);
    CHECK(own.strumTiming == StrumTiming{});

    Beat marked{.duration = kQuarter, .text = SharedOptional<std::string>(std::string("mine"))};
    join(marked, fullBeat(), kOfPlace);
    CHECK(marked.text == SharedOptional<std::string>(std::string("mine")));
    CHECK(marked.chord == fullBeat().chord);
    CHECK(marked.graces.empty());
    CHECK(has(marked, kOfPlace));
    take(marked, Beat{}, kOfPlace);
    CHECK_FALSE(has(marked, kOfPlace));
    CHECK(marked == Beat{.duration = kQuarter});
}

TEST_CASE("Beat parts: a member not drawn or not heard changes nothing there",
          "[core][beat-parts]") {
    const Measure full = measureWith(fullBeat());
    CHECK(drawnTheSame(full, full));
    CHECK(heardTheSame(full, full));

    Beat unheard = fullBeat();
    const auto silent = [](const MemberClass& of) {
        return !of.heard;
    };
    take(unheard, Beat{}, silent);
    take(unheard.effects, BeatEffects{}, silent);
    take(unheard.notes[0].effects, NoteEffects{}, silent);
    CHECK_FALSE(unheard.effects.golpe);
    CHECK_FALSE(unheard.effects.slur);
    CHECK(unheard.notes[0].effects.sticking == Sticking::None);
    CHECK(heardTheSame(full, measureWith(unheard)));
    CHECK_FALSE(drawnTheSame(full, measureWith(unheard)));

    Beat undrawn = fullBeat();
    take(undrawn.notes[0].effects, NoteEffects{}, [](const MemberClass& of) { return !of.drawn; });
    CHECK(undrawn.notes[0].effects.velocity == NoteVelocity{});
    CHECK(drawnTheSame(full, measureWith(undrawn)));
    CHECK_FALSE(heardTheSame(full, measureWith(undrawn)));

    // The hand that strikes a drum is drawn; so is a note of a grace.
    Beat hand = fullBeat();
    hand.notes[0].effects.sticking = Sticking::Right;
    CHECK_FALSE(drawnTheSame(full, measureWith(hand)));
    Beat grace = fullBeat();
    grace.graces[0].notes[0].pitch = Pitch::fromMidi(61);
    CHECK_FALSE(drawnTheSame(full, measureWith(grace)));
    CHECK_FALSE(heardTheSame(full, measureWith(grace)));
    Beat loud = fullBeat();
    loud.graces[0].notes[0].effects.velocity = {.mode = VelocityMode::Value, .value = 120};
    CHECK(drawnTheSame(full, measureWith(loud)));
    CHECK_FALSE(heardTheSame(full, measureWith(loud)));
}
