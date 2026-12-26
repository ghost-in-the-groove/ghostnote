// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/string_choice.hpp>
#include <ghostnote/core/tie_chain.hpp>

#include "hand_model.hpp"
#include "note_edits.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <iterator>
#include <optional>
#include <span>
#include <tuple>
#include <utility>

namespace ghostnote::core {

namespace {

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

int spanWith(std::vector<FretPosition> places, const FretPosition& one) {
    places.push_back(one);
    return stoppedOf(places).span();
}

HandWindow handBefore(const Staff& staff, const Caret& caret) {
    std::vector<HandWindow> last;
    for (std::size_t m = caret.measure + 1; m-- > 0 && last.size() < kBeatsBack;) {
        const std::vector<Beat>& beats = staff.measure(m).voices[caret.voice].beats;
        std::size_t end = m == caret.measure ? std::min(caret.beat, beats.size()) : beats.size();
        while (end-- > 0 && last.size() < kBeatsBack) {
            Stopped stopped;
            for (const Note& note : beats[end].notes) {
                stopped.add(note.position ? note.position->fret : 0);
            }
            if (stopped.high > 0) {
                last.push_back(detail::handWindowForRange(stopped.low, stopped.high));
            }
        }
    }
    HandWindow hand{.low = 1, .high = 1, .known = true};
    while (!last.empty()) {
        hand = detail::followHand(hand, last.back()).first;
        last.pop_back();
    }
    return hand;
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

std::int64_t effortWith(std::vector<FretPosition> places, const FretPosition& one,
                        const HandWindow& hand) {
    places.push_back(one);
    return effortOf(places, hand);
}

// The strings other voices sound on while the caret's beat does.
std::vector<int> otherVoiceStrings(const Staff& staff, const Caret& caret) {
    std::vector<int> found;
    const Measure& measure = staff.measure(caret.measure);
    const Voice& own = measure.voices[caret.voice];
    const Fraction from = caret.beat < own.beats.size() ? own.startOf(caret.beat) : own.length();
    const Fraction until =
        caret.beat < own.beats.size() ? from + own.beats[caret.beat].duration.length() : from;
    for (std::size_t v = 0; v < measure.voices.size(); ++v) {
        if (v == caret.voice) {
            continue;
        }
        Fraction start(0);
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
    std::vector<FretPosition> now{};
    std::vector<FretPosition> best{};
    std::int64_t cost = 0;

    void search(std::size_t at, int moved) {
        if (stoppedOf(now).span() > kReach) {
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

    const std::vector<Beat>& beats = staff.measure(caret.measure).voices[caret.voice].beats;
    static const std::vector<Note> kNone;
    const std::vector<Note>& notes =
        joins && caret.beat < beats.size() ? beats[caret.beat].notes : kNone;
    std::vector<FretPosition> kept;
    kept.reserve(notes.size());
    for (const Note& note : notes) {
        kept.push_back(note.position.value_or(FretPosition{.string = 0}));
    }
    const auto isTaken = [&](const FretPosition& place) {
        return std::ranges::contains(kept, place.string, &FretPosition::string);
    };
    const std::vector<int> others = otherVoiceStrings(staff, caret);
    const auto isHeard = [&](const FretPosition& place) {
        return std::ranges::contains(others, int{place.string});
    };
    const HandWindow hand = rules.handFret > 0
                                ? detail::handWindowForRange(rules.handFret, rules.handFret)
                                : handBefore(staff, caret);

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
        Regroup search{.ways = ways, .kept = kept, .hand = hand};
        search.search(0, 0);
        if (search.best.empty()) {
            return std::nullopt;
        }
        return StringPlan{.fit = StringFit::Regrouped,
                          .position = search.best.front(),
                          .stretch = stoppedOf(search.best).span(),
                          .others = {search.best.begin() + 1, search.best.end()}};
    };
    const auto planned = [&](StringFit fit, const FretPosition& place) {
        return StringPlan{.fit = fit, .position = place, .stretch = spanWith(kept, place)};
    };
    const auto reached = [&](const FretPosition& place) {
        return !kept.empty() && spanWith(kept, place) > kReach ? StringFit::Stretched
                                                               : StringFit::Good;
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

    const bool anyFree = rules.taken == TakenString::Skip;
    const bool allHigh = std::ranges::none_of(all, easy);
    std::vector<FretPosition> open;
    std::ranges::copy_if(all, std::back_inserter(open), [&](const FretPosition& place) {
        return (anyFree || allHigh || easy(place)) && !isTaken(place);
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
    if (!anyFree && !kept.empty()) {
        std::erase_if(within,
                      [&](const FretPosition& place) { return spanWith(kept, place) > kReach; });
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
        return planned(StringFit::Stretched,
                       *std::ranges::min_element(free, {}, [&](const FretPosition& place) {
                           return spanWith(kept, place);
                       }));
    }
    if (!open.empty()) {
        return planned(StringFit::OtherVoice, *std::ranges::min_element(open, {}, rank));
    }
    return {.fit = StringFit::NoRoom};
}

} // namespace ghostnote::core
