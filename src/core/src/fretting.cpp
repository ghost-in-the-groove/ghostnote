// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/edit_names.hpp>
#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/fretting.hpp>
#include <ghostnote/core/measure.hpp>
#include <ghostnote/core/tie_chain.hpp>

#include "fret_placement.hpp"
#include "hand_model.hpp"

#include <algorithm>
#include <array>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <memory>
#include <numeric>
#include <optional>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

namespace ghostnote::core {

namespace {

using Cost = std::int64_t;

// What the search weighs (ADR-0196), in units small enough for its
// tie-breaks: the hand's height (a unit a fret) never outweighs a note moved.
// A shift costs more the farther it goes, with the square of the distance:
// a note moved is worth less than a shift of two frets, a long jump is
// worth moving many notes. Hand-window, shift and stretch costs live in
// hand_model.hpp.
constexpr Cost kMoved = 128;      // a note on another string than it was
constexpr Cost kOffString = 256;  // a hammer-on, pull-off or slide off its note's string
constexpr Cost kOpenBend = 960;   // a bent note on an open string, which cannot bend it
constexpr Cost kOpenVibrato = 64; // a note with vibrato on one, which the hand cannot shake

constexpr int kReach = 7;                 // the widest a moment's frets lie while other ways remain
constexpr std::size_t kWays = 32;         // ways kept at each moment
constexpr std::size_t kCandidates = 48;   // ways weighed at each moment
constexpr std::size_t kEnumerated = 4096; // ways tried at most for one set of held notes

// Where a note starts or stops sounding: a time from the first measure
// processed and, at a beat, its grace notes before it (the first the most
// negative). A note stops before the grace notes of the beat after it.
struct Key {
    Fraction time{};
    int order = 0;

    friend constexpr bool operator==(const Key&, const Key&) noexcept = default;
    friend constexpr std::strong_ordering operator<=>(const Key& a, const Key& b) noexcept {
        if (const auto byTime = a.time <=> b.time; byTime != 0) {
            return byTime;
        }
        return a.order <=> b.order;
    }
};

constexpr int kStopped = std::numeric_limits<int>::min();

// A note of the staff: where it is in the song and the item it sounds in.
struct NoteRef {
    std::uint32_t measure = 0;
    std::uint32_t beat = 0;
    std::uint32_t note = 0;
    std::int32_t grace = -1; // the beat's own notes
    std::uint32_t item = 0;
    std::uint8_t voice = 0;
};

// A note and the notes tied to it: one string and fret for all of them.
struct Item {
    Key start{};
    Key end{};
    std::array<FretPosition, Tuning::kMaxStrings> domain{}; // where it may be played
    FretPosition current{};
    FretPosition chosen{};
    std::int32_t joined = -1; // the item a hammer-on, pull-off or slide comes from
    std::uint8_t ways = 0;    // positions in domain
    std::int16_t open = 0;    // what an open string costs it: bent or with vibrato
    std::uint8_t voice = 0;
};

// Which strings the notes of a moment may share. Two notes of a chord on one
// string cannot be played; two voices that meet on one are at least written.
enum class Sharing : std::uint8_t {
    None,          // each note has its own
    BetweenVoices, // the notes of a voice each have their own
    WhereTheyWere, // no way is left: the notes that start stay where they are
};

// A note of the beat (or grace) before in a voice, which a tie or a hammer-on
// joins.
struct Previous {
    std::uint32_t item = 0;
    const Note* note = nullptr; // what a tie continues (continuesTie())
    int pitch = 0;
    int string = 0;
    bool slides = false; // slides on to the next note
};

// A way of playing the moments up to one, ending at it.
struct Way {
    Cost cost = 0;
    detail::HandWindow hand{};
    std::uint32_t from = 0; // the way before
};

// One way to play a moment, before it is joined to the ways before.
struct Candidate {
    std::uint32_t choices = 0; // offset in the candidates' choices
    Cost local = 0;
    std::uint32_t group = 0;
    int low = 0;
    int high = 0;
    bool fretted = false;
};

// A moment: when some note starts, and the notes sounding then.
struct Moment {
    Key key{};
    std::uint32_t present = 0; // offset in present_
    std::uint32_t count = 0;
    std::uint32_t choices = 0; // offset in choices_ of the first kept way
    std::uint32_t ways = 0;    // offset in from_
};

class StaffFretting {
public:
    StaffFretting(const Song& song, std::size_t track, std::size_t staff, std::size_t first,
                  std::size_t last)
        : song_(song), staff_(song.track(track).staff(staff)), capo_(staff_.capo()), track_(track),
          staffIndex_(staff), first_(first), last_(last) {}

    void run(FrettingResult& result, std::vector<std::unique_ptr<Command>>& commands) {
        keepTiesOverChanges();
        gather();
        if (items_.empty()) {
            return;
        }
        slice();
        search();
        const HandMoves before = handMoves(false);
        const HandMoves after = handMoves(true);
        result.before.shifts += before.shifts;
        result.before.frets += before.frets;
        result.before.stretches += before.stretches;
        result.after.shifts += after.shifts;
        result.after.frets += after.frets;
        result.after.stretches += after.stretches;
        apply(result, commands);
    }

private:
    // The notes a tie joins over a barline where gather() cannot hold them as
    // one, both of which keep their places: into or after a measure repeat,
    // which sounds the music of another measure (ADR-0394), as they can be
    // measures apart and one of them outside those processed; and into a
    // change of tuning, where the fret can be another but not the string.
    void keepTiesOverChanges() {
        const std::vector<std::size_t> sources = repeatSources(song_, staff_);
        for (std::size_t v = 0; v < Measure::kMaxVoices; ++v) {
            const TieChains chains(song_, staff_, v, TieReading::Sounding);
            for (std::size_t m = 1; m < sources.size(); ++m) {
                const std::vector<Beat>& beats = staff_.measure(sources[m]).voices[v].beats;
                const bool together =
                    sources[m] == m && sources[m - 1] == m - 1 && !staff_.measure(m).tuning;
                if (together || beats.empty()) {
                    continue;
                }
                for (std::size_t n = 0; n < beats.front().notes.size(); ++n) {
                    if (const auto from = chains.previous({.measure = m, .beat = 0, .note = n})) {
                        kept_[v].push_back({.measure = sources[m], .beat = 0, .note = n});
                        kept_[v].push_back(
                            {.measure = sources[m - 1], .beat = from->beat, .note = from->note});
                    }
                }
            }
            std::ranges::sort(kept_[v]);
        }
    }

    // The notes of the measures processed (the range and one on either side,
    // which keep their places) as items, in the order of the measures, voices
    // and beats.
    void gather() {
        const std::size_t lo = first_ > 0 ? first_ - 1 : first_;
        const std::size_t hi = std::min(last_ + 1, staff_.measureCount() - 1);
        // Per voice, the notes of the beat before, which a tie continues
        // while `tieReaches` (ADR-0394: not over a barline after a voice that
        // does not fill its measure) and a hammer-on or a slide joins; within
        // a beat, its grace notes, which only a hammer-on or a slide joins.
        std::array<std::vector<Previous>, Measure::kMaxVoices> previous{};
        std::array<bool, Measure::kMaxVoices> tieReaches{};
        std::vector<Previous> graceNotes;
        std::vector<Previous> unit;
        Fraction start{};
        for (std::size_t m = lo; m <= hi; ++m) {
            if (m == first_) {
                rangeStart_ = start;
            }
            const Measure& content = staff_.measure(m);
            // The tuning in force in the measure (ADR-0201). A note tied over
            // a change is an item of its own, as its fret plays another pitch
            // there; keepTiesOverChanges() holds both on their string.
            if (m == lo) {
                tuning_ = staff_.tuningAt(m);
            } else if (content.tuning) {
                tuning_ = &*content.tuning;
                for (std::vector<Previous>& notes : previous) {
                    notes.clear();
                }
            }
            const bool inside = m >= first_ && m <= last_;
            const Fraction measureLength = song_.measureHeader(m).timeSignature.measureLength();
            Fraction length = measureLength;
            for (std::size_t v = 0; v < Measure::kMaxVoices; ++v) {
                const Voice& voice = content.voices[v];
                Fraction time = start;
                for (std::size_t b = 0; b < voice.beats.size(); ++b) {
                    const Beat& beat = voice.beats[b];
                    const int graces = static_cast<int>(beat.graces.size());
                    const std::vector<Previous>* before = &previous[v];
                    for (int g = 0; g < graces; ++g) {
                        const auto& notes = beat.graces[static_cast<std::size_t>(g)].notes;
                        unit.clear();
                        for (std::size_t k = 0; k < notes.size(); ++k) {
                            add(notes[k],
                                NoteRef{.measure = static_cast<std::uint32_t>(m),
                                        .beat = static_cast<std::uint32_t>(b),
                                        .note = static_cast<std::uint32_t>(k),
                                        .grace = g,
                                        .voice = static_cast<std::uint8_t>(v)},
                                Key{time, g - graces}, Key{time, g - graces + 1}, inside, *before,
                                nullptr, unit);
                        }
                        graceNotes.swap(unit);
                        before = &graceNotes;
                    }
                    const Fraction end = time + beat.duration.length();
                    unit.clear();
                    for (std::size_t k = 0; k < beat.notes.size(); ++k) {
                        add(beat.notes[k],
                            NoteRef{.measure = static_cast<std::uint32_t>(m),
                                    .beat = static_cast<std::uint32_t>(b),
                                    .note = static_cast<std::uint32_t>(k),
                                    .voice = static_cast<std::uint8_t>(v)},
                            Key{time, 0}, Key{end, kStopped}, inside, *before,
                            b > 0 || tieReaches[v] ? &previous[v] : nullptr, unit);
                    }
                    previous[v].swap(unit);
                    time = end;
                }
                if (voice.isEmpty()) {
                    previous[v].clear(); // a measure rest ends what a slide would join
                }
                // tieCrossesBarline(), from the length already summed.
                tieReaches[v] = !voice.isEmpty() && time - start == measureLength;
                length = std::max(length, time - start);
            }
            start += length;
            if (m == last_) {
                rangeEnd_ = start;
            }
        }
    }

    // `inside`: whether the note is in the range, not in a measure beside it.
    // `tied`: the notes of the beat before that a tie on `note` may continue;
    // null for a grace note, which no tie joins.
    void add(const Note& note, NoteRef ref, Key start, Key end, bool inside,
             const std::vector<Previous>& previous, const std::vector<Previous>* tied,
             std::vector<Previous>& unit) {
        if (!note.position) {
            return;
        }
        inside =
            inside && (ref.grace >= 0 ||
                       !std::ranges::binary_search(
                           kept_[ref.voice],
                           TiePlace{.measure = ref.measure, .beat = ref.beat, .note = ref.note}));
        const int midi = note.pitch.midiNumber();
        const int string = note.position->string;
        const bool slides =
            note.effects.slideOut == SlideOut::Shift || note.effects.slideOut == SlideOut::Legato;
        if (note.effects.tiedFromPrevious && tied != nullptr) {
            const auto from = std::ranges::find_if(
                *tied, [&note](const Previous& p) { return continuesTie(*p.note, note); });
            if (from != tied->end()) {
                Item& item = items_[from->item];
                item.end = std::max(item.end, end);
                if (!inside) { // tied into a note that keeps its place
                    item.domain[0] = *note.position;
                    item.ways = 1;
                }
                ref.item = from->item;
                refs_.push_back(ref);
                unit.push_back(Previous{.item = ref.item,
                                        .note = &note,
                                        .pitch = midi,
                                        .string = string,
                                        .slides = slides});
                return;
            }
        }
        Item item{.start = start, .end = end, .current = *note.position, .voice = ref.voice};
        const bool keeps = !inside || note.effects.harmonic.kind == HarmonicKind::Natural ||
                           note.effects.fingering != Finger::None;
        if (!keeps) {
            for (int s = 1; s <= tuning_->stringCount(); ++s) {
                if (const auto fret = tuning_->fretFor(s, midi, capo_)) {
                    item.domain[item.ways++] =
                        FretPosition{.string = static_cast<std::int8_t>(s),
                                     .fret = static_cast<std::int8_t>(*fret)};
                }
            }
        }
        if (item.ways == 0) {
            item.domain[0] = *note.position;
            item.ways = 1;
        }
        item.open = static_cast<std::int16_t>(!note.effects.bend.isEmpty()            ? kOpenBend
                                              : note.effects.vibrato != Vibrato::None ? kOpenVibrato
                                                                                      : 0);
        // The note a hammer-on, pull-off or slide comes from: the one on its
        // string, else the nearest in pitch (a note written on another string).
        const Previous* joined = nullptr;
        for (const Previous& p : previous) {
            if (p.string == string) {
                joined = &p;
                break;
            }
            if (joined == nullptr || std::abs(p.pitch - midi) < std::abs(joined->pitch - midi)) {
                joined = &p;
            }
        }
        if (joined != nullptr && (note.effects.legatoFromPrevious || joined->slides)) {
            item.joined = static_cast<std::int32_t>(joined->item);
        }
        ref.item = static_cast<std::uint32_t>(items_.size());
        items_.push_back(item);
        refs_.push_back(ref);
        unit.push_back(Previous{
            .item = ref.item, .note = &note, .pitch = midi, .string = string, .slides = slides});
    }

    // The moments, each with the items sounding at it: those that start
    // there last.
    void slice() {
        std::vector<std::uint32_t> order(items_.size());
        std::iota(order.begin(), order.end(), 0U);
        std::ranges::stable_sort(order, [&](std::uint32_t a, std::uint32_t b) {
            return items_[a].start < items_[b].start;
        });
        std::vector<std::uint32_t> sounding;
        for (std::size_t next = 0; next < order.size();) {
            const Key key = items_[order[next]].start;
            std::erase_if(sounding, [&](std::uint32_t i) { return items_[i].end <= key; });
            while (next < order.size() && items_[order[next]].start == key) {
                sounding.push_back(order[next++]);
            }
            moments_.push_back(Moment{.key = key,
                                      .present = static_cast<std::uint32_t>(present_.size()),
                                      .count = static_cast<std::uint32_t>(sounding.size())});
            present_.insert(present_.end(), sounding.begin(), sounding.end());
        }
    }

    [[nodiscard]] std::span<const std::uint32_t> presentAt(const Moment& moment) const {
        return {present_.data() + moment.present, moment.count};
    }

    [[nodiscard]] FretPosition positionOf(std::uint32_t item, std::uint8_t choice) const {
        return items_[item].domain[choice];
    }

    // The best ways through the moments, kept a few at each (a beam search
    // over the ways each moment's notes can be played; ADR-0196).
    void search() {
        std::vector<Way> before{Way{}}; // before the first moment: one way, nothing sounding
        std::vector<Way> now;
        std::vector<std::uint32_t> nowCandidate; // each way now's candidate
        std::vector<std::uint8_t> beforeChoices; // the ways before's choices, `count` each
        std::span<const std::uint32_t> beforePresent;

        std::vector<int> held;   // for each item present: its index the moment before, or -1
        std::vector<int> joined; // for each starting item: its joined item's index before, or -1
        std::vector<std::uint8_t> groupTuples; // held choices of each group, held.size() each
        std::vector<std::uint32_t> groupOf;    // each way before's group
        std::vector<Candidate> candidates;
        std::vector<Candidate> best; // a group's cheapest candidates
        std::vector<Way> kept;       // the ways kept at a moment
        std::vector<std::uint8_t> candidateChoices;
        std::vector<std::uint8_t> pick;
        std::vector<char> released;
        std::vector<std::uint32_t> order;

        for (Moment& moment : moments_) {
            const std::span<const std::uint32_t> present = presentAt(moment);
            const std::size_t count = present.size();
            held.assign(count, -1);
            joined.assign(count, -1);
            std::size_t heldCount = 0;
            for (std::size_t i = 0; i < count; ++i) {
                const Item& item = items_[present[i]];
                const auto at = [&](std::uint32_t wanted) {
                    const auto found = std::ranges::find(beforePresent, wanted);
                    return found == beforePresent.end()
                               ? -1
                               : static_cast<int>(found - beforePresent.begin());
                };
                if (item.start < moment.key) {
                    held[i] = at(present[i]);
                    if (held[i] >= 0) {
                        ++heldCount;
                    }
                } else if (item.joined >= 0) {
                    joined[i] = at(static_cast<std::uint32_t>(item.joined));
                }
            }

            // The ways before, grouped by where the notes held into this
            // moment are: a way now continues only a way of its group.
            const std::size_t beforeCount = beforePresent.size();
            groupTuples.clear();
            groupOf.assign(before.size(), 0);
            std::uint32_t groups = 0;
            for (std::size_t w = 0; w < before.size(); ++w) {
                const std::uint8_t* choices = beforeChoices.data() + w * beforeCount;
                std::uint32_t g = 0;
                for (; g < groups; ++g) {
                    bool same = true;
                    std::size_t h = 0;
                    for (std::size_t i = 0; i < count && same; ++i) {
                        if (held[i] >= 0) {
                            same = groupTuples[g * heldCount + h++] ==
                                   choices[static_cast<std::size_t>(held[i])];
                        }
                    }
                    if (same) {
                        break;
                    }
                }
                if (g == groups) {
                    for (std::size_t i = 0; i < count; ++i) {
                        if (held[i] >= 0) {
                            groupTuples.push_back(choices[static_cast<std::size_t>(held[i])]);
                        }
                    }
                    ++groups;
                }
                groupOf[w] = g;
            }

            // Each group's ways to play the moment: every string free of the
            // held notes, the widest within reach while some way is. Only when
            // no group has one, the strings other voices take as well, and
            // never two notes of a chord on one but where they were.
            candidates.clear();
            candidateChoices.clear();
            pick.assign(count, 0);
            const std::size_t quota = std::max<std::size_t>(4, kCandidates / groups);
            for (const Sharing sharing :
                 {Sharing::None, Sharing::BetweenVoices, Sharing::WhereTheyWere}) {
                if (!candidates.empty()) {
                    break;
                }
                for (std::uint32_t g = 0; g < groups; ++g) {
                    const std::size_t from = candidates.size();
                    const auto playable = [&](bool reach) {
                        enumerate(present, held, g, groupTuples.data() + g * heldCount, sharing,
                                  reach, pick, candidates, candidateChoices);
                        return candidates.size() != from;
                    };
                    (void)((sharing == Sharing::None && playable(true)) || playable(false));
                    order.resize(candidates.size() - from);
                    std::iota(order.begin(), order.end(), static_cast<std::uint32_t>(from));
                    std::ranges::stable_sort(order, [&](std::uint32_t a, std::uint32_t b) {
                        return candidates[a].local < candidates[b].local;
                    });
                    if (order.size() > quota) { // the cheapest, cheapest first
                        best.clear();
                        for (std::size_t i = 0; i < quota; ++i) {
                            best.push_back(candidates[order[i]]);
                        }
                        candidates.resize(from);
                        candidates.insert(candidates.end(), best.begin(), best.end());
                    }
                }
            }

            // Whether the hand is free before this moment in each way before:
            // nothing fretted then, or it all stopped sounding before now.
            released.assign(before.size(), 0);
            for (std::size_t w = 0; w < before.size(); ++w) {
                bool free = before[w].hand.free;
                if (!free) {
                    free = true;
                    const std::uint8_t* choices = beforeChoices.data() + w * beforeCount;
                    for (std::size_t i = 0; i < beforeCount && free; ++i) {
                        const Item& item = items_[beforePresent[i]];
                        free = positionOf(beforePresent[i], choices[i]).fret == 0 ||
                               item.end.time < moment.key.time;
                    }
                }
                released[w] = free ? 1 : 0;
            }

            // Each candidate after the ways before of its group: the
            // cheapest for each place the hand can be in, since where the
            // hand is decides what the moments after cost.
            now.clear();
            nowCandidate.clear();
            for (std::uint32_t c = 0; c < candidates.size(); ++c) {
                const Candidate& candidate = candidates[c];
                const std::uint8_t* choices = candidateChoices.data() + candidate.choices;
                const detail::HandWindow need =
                    candidate.fretted ? detail::handWindowForRange(candidate.low, candidate.high)
                                      : detail::HandWindow{};
                const std::size_t mine = now.size();
                for (std::uint32_t w = 0; w < before.size(); ++w) {
                    if (groupOf[w] != candidate.group) {
                        continue;
                    }
                    Cost cost = before[w].cost;
                    detail::HandWindow hand = before[w].hand;
                    if (candidate.fretted) {
                        const auto [next, frets] = detail::followHand(before[w].hand, need);
                        hand = next;
                        cost += detail::handShiftCost(frets, released[w] != 0);
                    } else {
                        hand.free = true;
                    }
                    const std::uint8_t* old = beforeChoices.data() + w * beforeCount;
                    for (std::size_t i = 0; i < count; ++i) {
                        if (joined[i] >= 0 &&
                            positionOf(present[i], choices[i]).string !=
                                positionOf(beforePresent[static_cast<std::size_t>(joined[i])],
                                           old[static_cast<std::size_t>(joined[i])])
                                    .string) {
                            cost += kOffString;
                        }
                    }
                    cost += candidate.local;
                    const auto same =
                        std::find_if(now.begin() + static_cast<std::ptrdiff_t>(mine), now.end(),
                                     [&](const Way& way) { return way.hand == hand; });
                    if (same == now.end()) {
                        now.push_back(Way{.cost = cost, .hand = hand, .from = w});
                        nowCandidate.push_back(c);
                    } else if (cost < same->cost) {
                        *same = Way{.cost = cost, .hand = hand, .from = w};
                    }
                }
            }
            order.resize(now.size());
            std::iota(order.begin(), order.end(), 0U);
            std::ranges::stable_sort(
                order, [&](std::uint32_t a, std::uint32_t b) { return now[a].cost < now[b].cost; });
            if (order.size() > kWays) {
                order.resize(kWays);
            }

            // Keep the best ways: their choices and where they came from.
            moment.choices = static_cast<std::uint32_t>(choices_.size());
            moment.ways = static_cast<std::uint32_t>(from_.size());
            kept.clear();
            beforeChoices.clear();
            for (const std::uint32_t k : order) {
                const std::uint8_t* choices =
                    candidateChoices.data() + candidates[nowCandidate[k]].choices;
                choices_.insert(choices_.end(), choices, choices + count);
                beforeChoices.insert(beforeChoices.end(), choices, choices + count);
                from_.push_back(static_cast<std::uint16_t>(now[k].from));
                kept.push_back(now[k]);
            }
            before.swap(kept);
            beforePresent = present;
        }

        // The best way through, followed back.
        std::uint32_t way = 0;
        for (std::uint32_t w = 1; w < before.size(); ++w) {
            if (before[w].cost < before[way].cost) {
                way = w;
            }
        }
        for (std::size_t m = moments_.size(); m-- > 0;) {
            const Moment& moment = moments_[m];
            const std::span<const std::uint32_t> present = presentAt(moment);
            const std::uint8_t* choices = choices_.data() + moment.choices + way * moment.count;
            for (std::size_t i = 0; i < present.size(); ++i) {
                Item& item = items_[present[i]];
                if (item.start == moment.key) {
                    item.chosen = item.domain[choices[i]];
                }
            }
            way = from_[moment.ways + way];
        }
    }

    // The ways one group plays the moment: each starting item at each of its
    // positions, on strings no other note of the moment takes but as `sharing`
    // allows, its frets within reach (`reach`).
    void enumerate(std::span<const std::uint32_t> present, const std::vector<int>& held,
                   std::uint32_t group, const std::uint8_t* tuple, Sharing sharing, bool reach,
                   std::vector<std::uint8_t>& pick, std::vector<Candidate>& candidates,
                   std::vector<std::uint8_t>& choices) const {
        // The strings taken, a bit each: of every voice together, or of each.
        using Taken = std::array<std::uint32_t, Measure::kMaxVoices>;
        const auto maskOf = [sharing](const Item& item) -> std::size_t {
            return sharing == Sharing::None ? std::size_t{0} : std::size_t{item.voice};
        };
        Taken used{};
        int low = std::numeric_limits<int>::max();
        int high = 0;
        std::size_t h = 0;
        for (std::size_t i = 0; i < present.size(); ++i) {
            if (held[i] >= 0) {
                pick[i] = tuple[h++];
                const FretPosition at = positionOf(present[i], pick[i]);
                used[maskOf(items_[present[i]])] |= 1U << at.string;
                if (at.fret > 0) {
                    low = std::min(low, static_cast<int>(at.fret));
                    high = std::max(high, static_cast<int>(at.fret));
                }
            }
        }
        std::size_t tried = 0;
        const auto visit = [&](const auto& self, std::size_t i, const Taken& taken, int lo,
                               int hi) -> void {
            if (tried >= kEnumerated) {
                return;
            }
            if (i == present.size()) {
                ++tried;
                record(present, held, group, pick, lo, hi, candidates, choices);
                return;
            }
            if (held[i] >= 0) {
                self(self, i + 1, taken, lo, hi);
                return;
            }
            const Item& item = items_[present[i]];
            const std::size_t mask = maskOf(item);
            const auto known = std::span(item.domain).first(item.ways);
            const bool stays = sharing == Sharing::WhereTheyWere &&
                               std::ranges::find(known, item.current) != known.end();
            for (std::uint8_t c = 0; c < item.ways; ++c) {
                const FretPosition at = item.domain[c];
                const std::uint32_t bit = 1U << at.string;
                if (sharing == Sharing::WhereTheyWere ? stays && at != item.current
                                                      : (taken[mask] & bit) != 0) {
                    continue;
                }
                int l = lo;
                int u = hi;
                if (at.fret > 0) {
                    l = std::min(l, static_cast<int>(at.fret));
                    u = std::max(u, static_cast<int>(at.fret));
                    if (reach && u - l > kReach) {
                        continue;
                    }
                }
                pick[i] = c;
                Taken after = taken;
                after[mask] |= bit;
                self(self, i + 1, after, l, u);
            }
        };
        visit(visit, 0, used, low, high);
    }

    void record(std::span<const std::uint32_t> present, const std::vector<int>& held,
                std::uint32_t group, const std::vector<std::uint8_t>& pick, int low, int high,
                std::vector<Candidate>& candidates, std::vector<std::uint8_t>& choices) const {
        const bool fretted = high > 0;
        Cost local = fretted ? detail::handStretchCost(high - low) + low : 0;
        for (std::size_t i = 0; i < present.size(); ++i) {
            if (held[i] >= 0) {
                continue;
            }
            const Item& item = items_[present[i]];
            const FretPosition at = item.domain[pick[i]];
            if (at != item.current) {
                local += kMoved;
            }
            if (at.fret == 0) {
                local += item.open;
            }
        }
        candidates.push_back(Candidate{.choices = static_cast<std::uint32_t>(choices.size()),
                                       .local = local,
                                       .group = group,
                                       .low = fretted ? low : 0,
                                       .high = high,
                                       .fretted = fretted});
        choices.insert(choices.end(), pick.begin(), pick.end());
    }

    // How the hand moves over the notes where they are, or where they go.
    [[nodiscard]] HandMoves handMoves(bool chosen) const {
        HandMoves moves;
        detail::HandWindow hand{};
        bool handInRange = false;
        for (const Moment& moment : moments_) {
            const bool inRange = moment.key.time >= rangeStart_ && moment.key.time < rangeEnd_;
            int low = std::numeric_limits<int>::max();
            int high = 0;
            for (const std::uint32_t i : presentAt(moment)) {
                const FretPosition at = chosen ? items_[i].chosen : items_[i].current;
                if (at.fret > 0) {
                    low = std::min(low, static_cast<int>(at.fret));
                    high = std::max(high, static_cast<int>(at.fret));
                }
            }
            if (high == 0) {
                continue;
            }
            if (inRange && high - low > detail::kHandCoverSpan) {
                ++moves.stretches;
            }
            const auto [next, frets] =
                detail::followHand(hand, detail::handWindowForRange(low, high));
            if (frets > 0 && (inRange || handInRange)) {
                ++moves.shifts;
                moves.frets += static_cast<std::size_t>(frets);
            }
            hand = next;
            handInRange = inRange;
        }
        return moves;
    }

    // The notes of the range that go elsewhere, measure by measure.
    void apply(FrettingResult& result, std::vector<std::unique_ptr<Command>>& commands) const {
        std::optional<Measure> content;
        std::size_t at = 0;
        const auto flush = [&] {
            if (content) {
                commands.push_back(std::make_unique<ReplaceMeasure>(
                    track_, staffIndex_, at, std::move(*content),
                    std::string(edit_names::kChooseStringsAndFrets)));
                content.reset();
            }
        };
        const auto noteIn = [](auto& measure, const NoteRef& ref) -> auto& {
            auto& beat = measure.voices[ref.voice].beats[ref.beat];
            return ref.grace >= 0 ? beat.graces[static_cast<std::size_t>(ref.grace)].notes[ref.note]
                                  : beat.notes[ref.note];
        };
        for (const NoteRef& ref : refs_) {
            if (ref.measure < first_ || ref.measure > last_) {
                continue;
            }
            if (ref.measure != at) {
                flush();
                at = ref.measure;
            }
            const Note& note = noteIn(staff_.measure(ref.measure), ref);
            const FretPosition to = items_[ref.item].chosen;
            if (*note.position == to) {
                continue;
            }
            if (!content) {
                content = staff_.measure(ref.measure);
            }
            noteIn(*content, ref).position = to;
            result.moves.push_back(FretMove{
                .track = track_,
                .staff = staffIndex_,
                .measure = ref.measure,
                .voice = ref.voice,
                .beat = ref.beat,
                .grace = ref.grace >= 0
                             ? std::optional<std::size_t>(static_cast<std::size_t>(ref.grace))
                             : std::nullopt,
                .note = ref.note,
                .from = *note.position,
                .to = to});
        }
        flush();
    }

    const Song& song_;
    const Staff& staff_;
    const Tuning* tuning_ = nullptr; // in force in the measure gathered
    int capo_ = 0;
    std::size_t track_ = 0;
    std::size_t staffIndex_ = 0;
    std::size_t first_ = 0;
    std::size_t last_ = 0;
    Fraction rangeStart_{};
    Fraction rangeEnd_{};

    std::array<std::vector<TiePlace>, Measure::kMaxVoices> kept_; // sorted
    std::vector<Item> items_;
    std::vector<NoteRef> refs_;
    std::vector<Moment> moments_;
    std::vector<std::uint32_t> present_;
    std::vector<std::uint8_t> choices_; // each moment's kept ways, `count` choices each
    std::vector<std::uint16_t> from_;   // and the way before each came from
};

} // namespace

FrettingResult chooseFrets(const Song& song, const Fretting& what) {
    std::vector<std::size_t> tracks = what.tracks;
    if (tracks.empty()) {
        tracks.resize(song.trackCount());
        std::iota(tracks.begin(), tracks.end(), std::size_t{0});
    }
    for (const std::size_t track : tracks) {
        if (track >= song.trackCount()) {
            throw std::out_of_range("Fretting: no such track");
        }
    }
    FrettingResult result;
    if (what.count == 0 || song.measureCount() == 0) {
        return result;
    }
    if (what.first >= song.measureCount()) {
        throw std::out_of_range("Fretting: no such measure");
    }
    const std::size_t last =
        what.first + std::min(what.count, song.measureCount() - what.first) - 1;
    std::vector<std::unique_ptr<Command>> commands;
    for (const std::size_t track : tracks) {
        const Track& content = song.track(track);
        for (std::size_t staff = 0; staff < content.staffCount(); ++staff) {
            if (content.staff(staff).tuning()) {
                StaffFretting(song, track, staff, what.first, last).run(result, commands);
            }
        }
    }
    if (!commands.empty()) {
        result.command = std::make_unique<CommandGroup>(
            std::string(edit_names::kChooseStringsAndFrets), std::move(commands));
    }
    return result;
}

std::vector<StringlessNotes> giveStrings(Song& song) {
    const auto isLoose = [](const Note& note) {
        return !note.position;
    };
    const auto hasLoose = [&](const Measure& measure) {
        return std::ranges::any_of(measure.voices, [&](const Voice& voice) {
            return std::ranges::any_of(voice.beats, [&](const Beat& beat) {
                return std::ranges::any_of(beat.notes, isLoose) ||
                       std::ranges::any_of(beat.graces, [&](const Grace& grace) {
                           return std::ranges::any_of(grace.notes, isLoose);
                       });
            });
        });
    };
    std::vector<StringlessNotes> left;
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        StringlessNotes here{.track = t};
        for (std::size_t s = 0; s < std::as_const(song).track(t).staffCount(); ++s) {
            const Staff& staff = std::as_const(song).track(t).staff(s);
            if (!staff.tuning()) {
                continue;
            }
            const int capo = staff.capo();
            Tuning tuning = *staff.tuning();
            detail::KeysHeldByVoice held{};
            for (std::size_t m = 0; m < staff.measureCount(); ++m) {
                const Measure& read = staff.measure(m);
                if (m > 0 && read.tuning) {
                    tuning = *read.tuning;
                }
                if (!hasLoose(read)) {
                    held = detail::keysHeldAtEnd(read);
                    continue;
                }
                const std::size_t lost =
                    detail::giveStrings(song.track(t).staff(s).measure(m), tuning, capo, held)
                        .size();
                if (lost > 0 && here.count == 0) {
                    here.measure = m;
                }
                here.count += lost;
            }
        }
        if (here.count > 0) {
            left.push_back(here);
        }
    }
    return left;
}

} // namespace ghostnote::core
