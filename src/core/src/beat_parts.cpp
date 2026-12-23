// SPDX-License-Identifier: AGPL-3.0-or-later
#include "beat_parts.hpp"

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <span>
#include <type_traits>
#include <utility>
#include <vector>

namespace ghostnote::core::detail {

namespace {

// Whether a part keeps the members of a class.
auto keptBy(Part part) {
    return [part](const MemberClass& of) {
        return of.on == Parts::Every || (of.on == Parts::First && part.first) ||
               (of.on == Parts::Last && part.last);
    };
}

} // namespace

NoteEffects partOf(const NoteEffects& whole, Part part) {
    NoteEffects own;
    take(own, whole, keptBy(part));
    if (!part.first) {
        own.tiedFromPrevious = true;
    }
    return own;
}

BeatEffects partOf(const BeatEffects& whole, Part part) {
    BeatEffects own;
    take(own, whole, keptBy(part));
    if (!part.first && own.pedal == Pedal::Change) {
        own.pedal = Pedal::Down;
    }
    return own;
}

void cutBeat(Voice& voice, std::size_t index, std::span<const Duration> lengths) {
    if (lengths.empty()) {
        return;
    }
    const Beat whole = std::move(voice.beats[index]);
    std::vector<Beat> parts;
    parts.reserve(lengths.size());
    for (const Duration& length : lengths) {
        const Part part{.first = parts.empty(), .last = parts.size() + 1 == lengths.size()};
        Beat& own = parts.emplace_back();
        take(own, whole, keptBy(part));
        own.duration = length;
        own.effects = partOf(whole.effects, part);
        for (Note& note : own.notes) {
            note.effects = partOf(note.effects, part);
        }
    }
    voice.beats[index] = std::move(parts.front());
    voice.beats.insert(voice.beats.begin() + static_cast<std::ptrdiff_t>(index) + 1,
                       std::make_move_iterator(parts.begin() + 1),
                       std::make_move_iterator(parts.end()));
}

BeatEffects restEffects(const BeatEffects& effects) {
    BeatEffects kept;
    take(kept, effects, kOfPlace);
    return kept;
}

void makeRest(Beat& beat) {
    beat.notes.clear();
    beat.graces.clear();
    beat.effects = restEffects(beat.effects);
}

BeatEffects linesThrough(const BeatEffects& before, const BeatEffects& at,
                         const BeatEffects& after) {
    BeatEffects lines;
    if (before.hairpin == at.hairpin && at.hairpin == after.hairpin) {
        lines.hairpin = at.hairpin;
    }
    if (before.ottava == at.ottava && at.ottava == after.ottava) {
        lines.ottava = at.ottava;
    }
    lines.slur = before.slur && at.slur;
    if (before.pedal != Pedal::None && after.pedal != Pedal::None) {
        lines.pedal = at.pedal;
    }
    return lines;
}

void takeOff(BeatEffects& from, const BeatEffects& marks) {
    eachMember(from, marks, [](const MemberClass& /*of*/, auto& mine, const auto& theirs) {
        if (mine == theirs) {
            mine = std::remove_cvref_t<decltype(mine)>{};
        }
    });
}

bool goesOn(const BeatEffects& held, const BeatEffects& marks) {
    BeatEffects now = partOf(held, {});
    take(now, held, kOnFirst);
    bool all = true;
    eachMember(now, marks, [&all](const MemberClass& of, const auto& mine, const auto& theirs) {
        all = all && (!kOfPlace(of) || kOnLast(of) || mine == theirs ||
                      theirs == std::remove_cvref_t<decltype(theirs)>{});
    });
    return all;
}

namespace {

// What a comparison looks at: MemberClass::drawn or MemberClass::heard.
using Sense = bool MemberClass::*;

template <typename T>
bool theSame(const T& a, const T& b, Sense /*sense*/) {
    return a == b;
}

bool theSame(const NoteEffects& a, const NoteEffects& b, Sense sense) {
    if (a == b) {
        return true;
    }
    NoteEffects other = b;
    take(other, a, [sense](const MemberClass& of) { return !(of.*sense); });
    return a == other;
}

bool theSame(const BeatEffects& a, const BeatEffects& b, Sense sense) {
    if (a == b) {
        return true;
    }
    BeatEffects other = b;
    take(other, a, [sense](const MemberClass& of) { return !(of.*sense); });
    return a == other;
}

bool theSame(const Note& a, const Note& b, Sense sense) {
    // Where in a kit a hit came from is not drawn; it may choose its sound.
    return a.pitch == b.pitch && a.position == b.position &&
           a.drumArticulation == b.drumArticulation &&
           (sense == &MemberClass::drawn || a.drumSource == b.drumSource) &&
           theSame(a.effects, b.effects, sense);
}

bool theSame(const std::vector<Note>& a, const std::vector<Note>& b, Sense sense) {
    return std::ranges::equal(
        a, b, [sense](const Note& x, const Note& y) { return theSame(x, y, sense); });
}

bool theSame(const std::vector<Grace>& a, const std::vector<Grace>& b, Sense sense) {
    return std::ranges::equal(a, b, [sense](const Grace& x, const Grace& y) {
        return x.duration == y.duration && x.onBeat == y.onBeat && theSame(x.notes, y.notes, sense);
    });
}

bool theSame(const Beat& a, const Beat& b, Sense sense) {
    if (a == b) {
        return true;
    }
    bool same = true;
    eachMember(a, b, [&same, sense](const MemberClass& of, const auto& mine, const auto& theirs) {
        same = same && (!(of.*sense) || theSame(mine, theirs, sense));
    });
    return same;
}

bool voicesTheSame(const Measure& a, const Measure& b, Sense sense) {
    return std::ranges::equal(a.voices, b.voices, [sense](const Voice& x, const Voice& y) {
        return std::ranges::equal(x.beats, y.beats, [sense](const Beat& one, const Beat& other) {
            return theSame(one, other, sense);
        });
    });
}

} // namespace

bool drawnTheSame(const Measure& a, const Measure& b) {
    return a.tuning == b.tuning && a.clef == b.clef && a.repeat == b.repeat &&
           voicesTheSame(a, b, &MemberClass::drawn);
}

bool heardTheSame(const Measure& a, const Measure& b) {
    return a.clef == b.clef && a.repeat == b.repeat && voicesTheSame(a, b, &MemberClass::heard);
}

} // namespace ghostnote::core::detail
