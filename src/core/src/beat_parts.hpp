// SPDX-License-Identifier: AGPL-3.0-or-later
// What of a beat stays at its place, what goes with its notes, what each part
// keeps when it is cut, and what of it is drawn or heard (ADR-0407). One
// class for each member of a beat and of its effects, in eachMember(); the
// edits, the measure checks and the commands all ask here. Private to
// ghostnote_core.
#pragma once

#include <ghostnote/core/duration.hpp>
#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/measure.hpp>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <span>
#include <type_traits>

namespace ghostnote::core::detail {

/// Whether a mark is of its place in the song, and stays when the notes go (a
/// rest keeps it), or of the notes, and goes with them.
enum class Owner : std::uint8_t { Place, Notes };

/// Which of the parts of a beat cut in tied parts has a mark: the first, what
/// happens as the notes are struck and what holds from there on; the last,
/// what happens as they end; every one, what lasts as long as they do.
enum class Parts : std::uint8_t { First, Last, Every };

/// The class of one member of Beat, BeatEffects or NoteEffects.
struct MemberClass {
    Owner owner = Owner::Notes;
    Parts on = Parts::First;
    bool drawn = true; ///< the pages show it
    bool heard = true; ///< playback plays it
};

/// Calls `visit(of, mine, theirs)` for each member of `to` and `from`, `of`
/// being its class. A member added does not compile until it has a name in the
/// list; give it its class in the lines under it.
template <typename Visit>
void eachMember(NoteEffects& to, const NoteEffects& from, const Visit& visit) {
    const auto& [bend, harmonic, timing, trill, velocity, tied, legato, slideIn, slideOut, vibrato,
                 palmMute, deadNote, ghost, letRing, staccato, staccatissimo, tenuto, accent,
                 dynamic, ornament, fingering, pluck, sticking, hatPedal] = from;
    constexpr MemberClass kStruck{.on = Parts::First};
    constexpr MemberClass kEnding{.on = Parts::Last};
    constexpr MemberClass kLasting{.on = Parts::Every};
    // The flags are bits: they are changed through a copy.
    const auto flag = [&visit](const MemberClass& of, bool mine, bool theirs) {
        visit(of, mine, theirs);
        return mine;
    };
    visit(kStruck, to.bend, bend); // its curve is over the whole note, from where it is struck
    visit(kLasting, to.harmonic, harmonic);
    visit(MemberClass{.on = Parts::First, .drawn = false}, to.timing, timing);
    visit(kLasting, to.trill, trill);
    visit(MemberClass{.on = Parts::Every, .drawn = false}, to.velocity, velocity);
    to.tiedFromPrevious = flag(kStruck, to.tiedFromPrevious, tied); // partOf() ties the others
    to.legatoFromPrevious = flag(kStruck, to.legatoFromPrevious, legato);
    visit(kStruck, to.slideIn, slideIn);
    visit(kEnding, to.slideOut, slideOut);
    visit(kLasting, to.vibrato, vibrato);
    to.palmMute = flag(kLasting, to.palmMute, palmMute);
    to.deadNote = flag(kLasting, to.deadNote, deadNote);
    to.ghost = flag(kLasting, to.ghost, ghost);
    to.letRing = flag(kLasting, to.letRing, letRing); // "let ring" runs over the beats it is on
    // How long a note sounds is said where it is struck, as its accent is.
    to.staccato = flag(kStruck, to.staccato, staccato);
    to.staccatissimo = flag(kStruck, to.staccatissimo, staccatissimo);
    to.tenuto = flag(kStruck, to.tenuto, tenuto);
    visit(kStruck, to.accent, accent);
    visit(kLasting, to.dynamic, dynamic); // of every note, drawn where it changes
    visit(kStruck, to.ornament, ornament);
    visit(MemberClass{.on = Parts::First, .heard = false}, to.fingering, fingering);
    visit(kStruck, to.pluck, pluck);
    visit(MemberClass{.on = Parts::First, .heard = false}, to.sticking, sticking);
    // The stroke it makes, which the pages show, is the note's own.
    visit(MemberClass{.on = Parts::Every, .drawn = false}, to.hatPedal, hatPedal);
}

template <typename Visit>
void eachMember(BeatEffects& to, const BeatEffects& from, const Visit& visit) {
    const auto& [whammyBar, pickStroke, strum, tremoloPicking, bassTechnique, hairpin, fermata,
                 slur, ottava, pedal, breath, wah, strumTiming, strumStyle, fade, stress,
                 pickScrape, pizzicato, barVibrato, golpe, buzzRoll] = from;
    constexpr MemberClass kStruck{.on = Parts::First};
    constexpr MemberClass kLasting{.on = Parts::Every};
    constexpr MemberClass kSpan{.owner = Owner::Place, .on = Parts::Every};
    constexpr MemberClass kSilentSpan{.owner = Owner::Place, .on = Parts::Every, .heard = false};
    constexpr MemberClass kFromHere{.owner = Owner::Place, .on = Parts::First};
    visit(kStruck, to.whammyBar, whammyBar); // as a bend
    visit(kStruck, to.pickStroke, pickStroke);
    visit(kStruck, to.strum, strum);
    visit(kLasting, to.tremoloPicking, tremoloPicking);
    visit(kStruck, to.bassTechnique, bassTechnique);
    visit(kSpan, to.hairpin, hairpin);
    // Over a note held on, the pause is on its end.
    visit(MemberClass{.owner = Owner::Place, .on = Parts::Last}, to.fermata, fermata);
    // Each beat is slurred to the next: the last part to the beat after.
    visit(kSilentSpan, to.slur, slur);
    visit(kSilentSpan, to.ottava, ottava); // how the notes are written, not their pitch
    visit(kSpan, to.pedal, pedal);         // a change is one press, then down (partOf())
    visit(MemberClass{.on = Parts::Last}, to.breath, breath);
    visit(kFromHere, to.wah, wah);
    visit(kStruck, to.strumTiming, strumTiming);
    visit(kStruck, to.strumStyle, strumStyle);
    visit(kStruck, to.fade, fade); // one sign, over the whole note
    visit(kStruck, to.stress, stress);
    visit(kStruck, to.pickScrape, pickScrape);
    visit(kFromHere, to.pizzicato, pizzicato);
    visit(kLasting, to.barVibrato, barVibrato); // as the vibrato of the hand
    visit(MemberClass{.on = Parts::First, .heard = false}, to.golpe, golpe);
    visit(kLasting, to.buzzRoll, buzzRoll); // a tremolo whose strokes are not counted
}

/// The same for a beat, whose duration, notes and effects are on every part:
/// partOf() and cutBeat() say what of them. `to` may be const, to compare.
template <typename To, typename Visit>
    requires std::same_as<std::remove_const_t<To>, Beat>
void eachMember(To& to, const Beat& from, const Visit& visit) {
    const auto& [duration, room, notes, effects, graces, chord, text, lyrics] = from;
    constexpr MemberClass kLasting{.on = Parts::Every};
    constexpr MemberClass kMark{.owner = Owner::Place, .on = Parts::First, .heard = false};
    visit(kLasting, to.duration, duration);
    visit(kMark, to.room, room);
    visit(kLasting, to.notes, notes);
    visit(kLasting, to.effects, effects);
    visit(MemberClass{.on = Parts::First}, to.graces, graces);
    visit(kMark, to.chord, chord);
    visit(kMark, to.text, text);
    visit(kMark, to.lyrics, lyrics);
}

// ---- Which members ----------------------------------------------------------

inline constexpr auto kOfPlace = [](const MemberClass& of) {
    return of.owner == Owner::Place;
};
inline constexpr auto kOnFirst = [](const MemberClass& of) {
    return of.on == Parts::First;
};
inline constexpr auto kOnLast = [](const MemberClass& of) {
    return of.on == Parts::Last;
};
/// A line drawn over beats: a hairpin, a slur, an octave line, the pedal.
inline constexpr auto kIsLine = [](const MemberClass& of) {
    return kOfPlace(of) && of.on == Parts::Every;
};

/// Gives `to` the members of `from` whose class satisfies `which`, those that
/// are not set as well.
template <typename T, typename Which>
void take(T& to, const T& from, const Which& which) {
    eachMember(to, from, [&which](const MemberClass& of, auto& mine, const auto& theirs) {
        if (which(of)) {
            mine = theirs;
        }
    });
}

/// Gives `to` the members of `from` whose class satisfies `which` and that it
/// has not set itself. How a strum goes comes with the strum. Not for a note,
/// whose dynamic is always set.
template <typename T, typename Which>
    requires(!std::same_as<T, NoteEffects>)
void join(T& to, const T& from, const Which& which) {
    const auto lacking = [&which](const MemberClass& of, auto& mine, const auto& theirs) {
        if (which(of) && mine == std::remove_cvref_t<decltype(mine)>{}) {
            mine = theirs;
        }
    };
    if constexpr (std::same_as<T, BeatEffects>) {
        const Strum strum = to.strum;
        const StrumStyle style = to.strumStyle;
        const StrumTiming timing = to.strumTiming;
        eachMember(to, from, lacking);
        if (strum != Strum::None) {
            to.strumStyle = style;
            to.strumTiming = timing;
        }
    } else {
        eachMember(to, from, lacking);
    }
}

/// Whether `beat` has a member set whose class satisfies `which`.
template <typename Which>
[[nodiscard]] bool has(const Beat& beat, const Which& which) {
    static const Beat kPlain{};
    bool found = false;
    eachMember(beat, kPlain, [&](const MemberClass& of, const auto& mine, const auto& theirs) {
        found = found || (which(of) && !(mine == theirs));
    });
    return found;
}

/// Gives `to` the members of `from` whose class satisfies `which` and that
/// `from` has set, in the place of its own.
template <typename T, typename Which>
void put(T& to, const T& from, const Which& which) {
    eachMember(to, from, [&which](const MemberClass& of, auto& mine, const auto& theirs) {
        if (which(of) && !(theirs == std::remove_cvref_t<decltype(mine)>{})) {
            mine = theirs;
        }
    });
}

/// Gives `to` the marks that end a note of `later`, a part tied on after it,
/// where `later` has them: the last there is counts.
template <typename T>
void endAs(T& to, const T& later) {
    put(to, later, kOnLast);
}

// ---- A beat cut in parts ----------------------------------------------------

/// Where a part is among those of a beat or a note cut; neither is in the
/// middle, both is all of it.
struct Part {
    bool first = false;
    bool last = false;
};

/// What `part` keeps of the effects of the whole; a part after the first is
/// tied to the one before, and the pedal stays down under it.
[[nodiscard]] NoteEffects partOf(const NoteEffects& whole, Part part);
[[nodiscard]] BeatEffects partOf(const BeatEffects& whole, Part part);

/// Cuts beat `index` of `voice` in as many beats as there are `lengths`, its
/// notes tied on from each to the next. Whether the beat may be cut is the
/// caller's question.
void cutBeat(Voice& voice, std::size_t index, std::span<const Duration> lengths);

// ---- A rest in the place of notes -------------------------------------------

/// What a rest keeps of `effects`: those of the place.
[[nodiscard]] BeatEffects restEffects(const BeatEffects& effects);

/// Makes `beat` the rest its notes leave: the marks of its place stay.
void makeRest(Beat& beat);

// ---- A beat that moves ------------------------------------------------------

// Each mark of a place has one owner when notes move, so that none is lost and
// none is left behind as well:
// - A beat whose every note goes takes all its marks with it, those of its
//   place too, and leaves a plain rest.
// - But a line over the beats on both sides of it is theirs: the rest stays
//   under the line and the beat goes without it (linesThrough()).
// - When only some of its notes go, the marks of its place stay.
// - Where notes are written over rests, the marks the rests had stay at their
//   places. A note held over one is cut there for a mark it does not have
//   (goesOn()).

/// The lines over `at` that go on over the beats on both sides, `before` and
/// `after`. A slur goes from a beat to the next, so it reaches `at` when
/// `before` has it.
[[nodiscard]] BeatEffects linesThrough(const BeatEffects& before, const BeatEffects& at,
                                       const BeatEffects& after);

/// Takes off `from` the marks it has as `marks` has them.
void takeOff(BeatEffects& from, const BeatEffects& marks);

/// Whether a beat with the effects `held`, sounding on past its start, has the
/// marks of a place `marks` there: its lines go on over it, and what holds from
/// its start on need not be said again. What ends it is on its end.
[[nodiscard]] bool goesOn(const BeatEffects& held, const BeatEffects& marks);

// ---- Drawn and heard --------------------------------------------------------

/// Whether the pages show `a` and `b` alike: they differ at most in the
/// velocity and the played timing of their notes (ADR-0303, ADR-0306) and in
/// which piece of a kit they came from.
[[nodiscard]] bool drawnTheSame(const Measure& a, const Measure& b);

/// Whether playback plays `a` and `b` alike: they differ at most in marks that
/// do not sound, such as texts, slurs, fingerings and stickings.
[[nodiscard]] bool heardTheSame(const Measure& a, const Measure& b);

} // namespace ghostnote::core::detail
