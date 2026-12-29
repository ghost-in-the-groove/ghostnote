// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/string_choice.hpp>
#include <ghostnote/core/tie_chain.hpp>

#include "hand_place.hpp"
#include "note_edits.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <iterator>
#include <optional>
#include <span>
#include <tuple>
#include <utility>

namespace ghostnote::core {

namespace {

using detail::effortWith;
using detail::HandWindow;

constexpr int kReach = detail::kHandCoverSpan + 1; // frets a hand opens over in a chord
constexpr std::size_t kBeatsBack = 4;              // beats that say where the hand is
constexpr std::int64_t kMoved = 128;               // a note on another string (ADR-0196)
constexpr std::int64_t kOpenAway = 100;            // an open string with the hand up the neck
constexpr int kNearTheNut = 4;

// The stopped frets of a chord: its lowest and highest one, 0 with none.
struct Stopped {
    int low = 0;
    int high = 0;

    void add(int fret) {
        if (fret > 0) {
            low = low == 0 ? fret : std::min(low, fret);
            high = std::max(high, fret);
        }
    }
    [[nodiscard]] int span() const { return high - low; }
};

Stopped stoppedOf(std::span<const FretPosition> places) {
    Stopped found;
    for (const FretPosition& place : places) {
        found.add(place.fret);
    }
    return found;
}

// The frets a hand opens over to stop `places`. On a tapped beat the picking
// hand takes the highest of them, from wherever that leaves both the least.
int spanOf(std::span<const FretPosition> places, bool tapped) {
    int span = stoppedOf(places).span();
    for (std::size_t n = 0; tapped && n < places.size(); ++n) {
        Stopped fretting;
        Stopped picking;
        for (const FretPosition& place : places) {
            (place.fret < places[n].fret ? fretting : picking).add(place.fret);
        }
        span = std::min(span, std::max(fretting.span(), picking.span()));
    }
    return span;
}

// How hard `places` are to play with the hand at `hand`; the lower, the better.
std::int64_t effortOf(std::span<const FretPosition> places, const HandWindow& hand) {
    const Stopped stopped = stoppedOf(places);
    std::int64_t cost = detail::handStretchCost(stopped.span()) +
                        detail::handShiftCost(detail::handShiftDistance(
                            hand, detail::handWindowForRange(stopped.low, stopped.high)));
    for (const FretPosition& place : places) {
        cost += place.fret;
        if (place.fret == 0 && hand.low > kNearTheNut) {
            cost += kOpenAway;
        }
    }
    return cost;
}

// The notes of the caret's beat that a string would lose if they left it: held
// on, hammered or slid from or to a neighbour, or ringing a node of it.
std::vector<bool> boundToString(const Song& song, const Staff& staff, const Caret& caret,
                                const std::vector<Note>& notes) {
    const TieChains chains(song, staff, caret.voice);
    const Beat* const before = chains.beatBefore(caret.measure, caret.beat);
    const Beat* const after = chains.beatAfter(caret.measure, caret.beat);
    const auto on = [](const Beat* beat, int string) -> const Note* {
        return beat != nullptr ? detail::noteOnString(*beat, string) : nullptr;
    };
    std::vector<bool> bound;
    bound.reserve(notes.size());
    for (const Note& note : notes) {
        const int string = note.position ? note.position->string : 0;
        const Note* const from = on(before, string);
        const Note* const to = on(after, string);
        bound.push_back(
            !note.position || note.effects.tiedFromPrevious || note.effects.legatoFromPrevious ||
            note.effects.slideOut != SlideOut::None ||
            note.effects.harmonic.kind == HarmonicKind::Natural ||
            (from != nullptr && from->effects.slideOut != SlideOut::None) ||
            (to != nullptr && (to->effects.tiedFromPrevious || to->effects.legatoFromPrevious)));
    }
    return bound;
}

// The chord on other strings, with the note added first: as few of its notes
// moved as fit within a hand. `at` counts the places given out.
struct Regroup {
    const std::vector<std::vector<FretPosition>>& ways;
    const std::vector<FretPosition>& kept;
    const HandWindow& hand;
    bool tapped = false;
    std::vector<FretPosition> now{};
    std::vector<FretPosition> best{};
    std::int64_t cost = 0;

    void search(std::size_t at, int moved) {
        if (spanOf(now, tapped) > kReach) {
            return;
        }
        if (at == ways.size()) {
            const std::int64_t found = kMoved * moved + effortOf(now, hand);
            if (best.empty() || found < cost) {
                best = now;
                cost = found;
            }
            return;
        }
        for (const FretPosition& place : ways[at]) {
            if (std::ranges::contains(now, place.string, &FretPosition::string)) {
                continue;
            }
            now.push_back(place);
            search(at + 1, moved + (at > 0 && kept[at - 1].string != place.string ? 1 : 0));
            now.pop_back();
        }
    }
};

} // namespace

namespace detail {

HandWindow handAt(const std::function<const Measure&(std::size_t)>& measureAt, std::size_t count,
                  std::size_t measure, std::size_t voice, const Fraction& offset) {
    const auto handOn = [](const Beat& beat) { // unknown with no stopped note
        Stopped stopped;
        for (const Note& note : beat.notes) {
            stopped.add(note.position ? note.position->fret : 0);
        }
        return handWindowForRange(stopped.low, stopped.high);
    };
    const std::vector<Beat>& here = measureAt(measure).voices[voice].beats;
    std::size_t before = 0; // the beats of the measure that start before `offset`
    std::size_t after = 0;  // and those that start there or before
    Fraction start;
    for (const Beat& beat : here) {
        if (start > offset) {
            break;
        }
        if (start < offset) {
            ++before;
        }
        ++after;
        start += beat.duration.length();
    }

    std::vector<HandWindow> last;
    for (std::size_t m = measure + 1; m-- > 0 && last.size() < kBeatsBack;) {
        const std::vector<Beat>& beats = m == measure ? here : measureAt(m).voices[voice].beats;
        for (std::size_t end = m == measure ? before : beats.size();
             end-- > 0 && last.size() < kBeatsBack;) {
            if (const HandWindow hand = handOn(beats[end]); hand.known) {
                last.push_back(hand);
            }
        }
    }
    HandWindow hand{.low = 1, .high = 1, .known = true};
    if (last.empty()) {
        for (std::size_t m = measure; m < count; ++m) {
            const std::vector<Beat>& beats = m == measure ? here : measureAt(m).voices[voice].beats;
            for (std::size_t b = m == measure ? after : 0; b < beats.size(); ++b) {
                if (const HandWindow next = handOn(beats[b]); next.known) {
                    return next;
                }
            }
        }
    }
    while (!last.empty()) {
        hand = followHand(hand, last.back()).first;
        last.pop_back();
    }
    return hand;
}

std::int64_t effortWith(std::vector<FretPosition> chord, const FretPosition& added,
                        const HandWindow& hand) {
    chord.push_back(added);
    return effortOf(chord, hand);
}

std::vector<int> stringsHeard(const Measure& measure, std::size_t voice, const Fraction& from,
                              const Fraction& until) {
    std::vector<int> found;
    for (std::size_t v = 0; v < measure.voices.size(); ++v) {
        if (v == voice) {
            continue;
        }
        Fraction start;
        for (const Beat& beat : measure.voices[v].beats) {
            const Fraction end = start + beat.duration.length();
            if (end > from && (start < until || start == from)) {
                for (const Note& note : beat.notes) {
                    if (note.position) {
                        found.push_back(note.position->string);
                    }
                }
            }
            start = end;
        }
    }
    return found;
}

} // namespace detail

StringPlan planString(const Song& song, const Caret& at, const Pitch& pitch, bool joins,
                      const StringRules& rules) {
    const Caret caret = clampCaret(song, at);
    const Staff& staff = song.track(caret.track).staff(caret.staff);
    if (!staff.isFretted()) {
        return {};
    }
    const Tuning& tuning = *staff.tuningAt(caret.measure);
    const std::vector<FretPosition> all = tuning.positionsFor(pitch, staff.capo());
    if (all.empty()) {
        return {};
    }
    const auto easy = [&](const FretPosition& place) {
        return staff.capo() + place.fret <= kLastEasyFret;
    };

    const Voice& own = staff.measure(caret.measure).voices[caret.voice];
    const std::vector<Beat>& beats = own.beats;
    const bool onBeat = caret.beat < beats.size();
    static const std::vector<Note> kNone;
    const std::vector<Note>& notes = joins && onBeat ? beats[caret.beat].notes : kNone;
    const bool tapped = onBeat && beats[caret.beat].effects.bassTechnique == BassTechnique::Tap;
    std::vector<FretPosition> kept;
    kept.reserve(notes.size());
    for (const Note& note : notes) {
        kept.push_back(note.position.value_or(FretPosition{.string = 0}));
    }
    const auto spanWith = [&](const FretPosition& place) {
        std::vector<FretPosition> places = kept;
        places.push_back(place);
        return spanOf(places, tapped);
    };
    const auto isTaken = [&](const FretPosition& place) {
        return std::ranges::contains(kept, place.string, &FretPosition::string);
    };
    const Fraction from = onBeat ? own.startOf(caret.beat) : own.length();
    const std::vector<int> others =
        detail::stringsHeard(staff.measure(caret.measure), caret.voice, from,
                             onBeat ? from + beats[caret.beat].duration.length() : from);
    const auto isHeard = [&](const FretPosition& place) {
        return std::ranges::contains(others, int{place.string});
    };
    const HandWindow hand =
        rules.handFret > 0
            ? detail::handWindowForRange(rules.handFret, rules.handFret)
            : detail::handAt([&staff](std::size_t m) -> const Measure& { return staff.measure(m); },
                             staff.measureCount(), caret.measure, caret.voice, from);

    const auto regroup = [&](std::optional<FretPosition> fixed) -> std::optional<StringPlan> {
        const std::vector<bool> bound = boundToString(song, staff, caret, notes);
        std::vector<std::vector<FretPosition>> ways;
        const auto waysOf = [&](const Pitch& of) {
            std::vector<FretPosition> found = tuning.positionsFor(of, staff.capo());
            std::erase_if(found, [&](const FretPosition& place) {
                return !easy(place) || (rules.proposal == StringProposal::Hand && isHeard(place));
            });
            return found;
        };
        ways.push_back(fixed ? std::vector{*fixed} : waysOf(pitch));
        for (std::size_t n = 0; n < notes.size(); ++n) {
            ways.push_back(bound[n] ? std::vector{kept[n]} : waysOf(notes[n].pitch));
        }
        Regroup search{.ways = ways, .kept = kept, .hand = hand, .tapped = tapped};
        search.search(0, 0);
        if (search.best.empty()) {
            return std::nullopt;
        }
        return StringPlan{.fit = StringFit::Regrouped,
                          .position = search.best.front(),
                          .stretch = spanOf(search.best, tapped),
                          .others = {search.best.begin() + 1, search.best.end()}};
    };
    const auto planned = [&](StringFit fit, const FretPosition& place) {
        return StringPlan{.fit = fit, .position = place, .stretch = spanWith(place)};
    };
    const auto reached = [&](const FretPosition& place) {
        return !kept.empty() && spanWith(place) > kReach ? StringFit::Stretched : StringFit::Good;
    };

    // The string asked for wins.
    if (const auto asked = std::ranges::find(all, rules.string, &FretPosition::string);
        asked != all.end()) {
        if (isTaken(*asked)) {
            return regroup(*asked).value_or(planned(StringFit::Replaces, *asked));
        }
        if (isHeard(*asked)) {
            return planned(StringFit::OtherVoice, *asked);
        }
        if (!easy(*asked)) {
            return planned(StringFit::HighFret, *asked);
        }
        return planned(reached(*asked), *asked);
    }

    const bool allHigh = std::ranges::none_of(all, easy);
    std::vector<FretPosition> open;
    std::ranges::copy_if(all, std::back_inserter(open), [&](const FretPosition& place) {
        return (allHigh || easy(place)) && !isTaken(place);
    });
    std::vector<FretPosition> free = open;
    if (rules.proposal == StringProposal::Hand) {
        std::erase_if(free, isHeard);
    }
    const auto rank = [&](const FretPosition& place) {
        const int away = std::abs(place.string - caret.string);
        return rules.proposal == StringProposal::Caret
                   ? std::tuple(std::int64_t{away}, 0, int{place.string})
                   : std::tuple(effortWith(kept, place, hand), away, int{place.string});
    };
    std::vector<FretPosition> within = free;
    if (!kept.empty()) {
        std::erase_if(within, [&](const FretPosition& place) { return spanWith(place) > kReach; });
    }
    if (!within.empty()) {
        const FretPosition best = *std::ranges::min_element(within, {}, rank);
        return planned(allHigh ? StringFit::HighFret : reached(best), best);
    }
    if (rules.taken == TakenString::Regroup) {
        if (std::optional<StringPlan> found = regroup(std::nullopt)) {
            return *std::move(found);
        }
    }
    if (rules.taken == TakenString::Replace) {
        std::vector<FretPosition> held = all;
        std::erase_if(held,
                      [&](const FretPosition& place) { return !isTaken(place) || !easy(place); });
        if (!held.empty()) {
            return planned(StringFit::Replaces,
                           *std::ranges::min_element(held, {}, [&](const FretPosition& place) {
                               std::vector<FretPosition> rest = kept;
                               std::erase_if(rest, [&](const FretPosition& other) {
                                   return other.string == place.string;
                               });
                               return effortWith(std::move(rest), place, hand);
                           }));
        }
    }
    if (!free.empty()) {
        return planned(StringFit::Stretched, *std::ranges::min_element(free, {}, spanWith));
    }
    if (!open.empty()) {
        return planned(StringFit::OtherVoice, *std::ranges::min_element(open, {}, rank));
    }
    return {.fit = StringFit::NoRoom};
}

} // namespace ghostnote::core
