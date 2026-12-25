// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/midi.hpp>
#include <ghostnote/core/parallel.hpp>
#include <ghostnote/core/performance.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tie_chain.hpp>
#include <ghostnote/core/tuplet_group.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <functional>
#include <iterator>
#include <optional>
#include <span>
#include <tuple>
#include <utility>
#include <vector>

namespace ghostnote::core {

namespace {

// Voices times measures from which the voices are read on several threads.
constexpr std::size_t kParallelVoiceMeasures = 4096;

// Beats of one voice under one hairpin, in whole notes from the start of the
// song.
struct HairpinSpan {
    Fraction start{};
    Fraction end{};
    Hairpin hairpin = Hairpin::None;
};

// The loudest velocity struck at one start.
struct Strike {
    Fraction start{};
    int velocity = 0;
};

// From where to where in its measure a group of tuplet beats goes.
struct TupletSpan {
    Fraction start{};
    Fraction end{};

    [[nodiscard]] bool holds(const Fraction& at) const { return start < at && at < end; }
};

// Gives `each` the tuplet groups of a voice in order (TupletGroupCloser), until
// it answers false; one left open by another tuplet, a plain beat or the end
// of the voice ends there.
template <typename Each>
void forEachTuplet(const Voice& voice, Each each) {
    TupletGroupCloser closer;
    Tuplet open;
    Fraction start; // of the open group
    Fraction at;
    const auto endSpan = [&] {
        const TupletSpan span{.start = start, .end = at};
        start = at;
        return open.isNone() || !(span.start < span.end) || each(span);
    };
    for (const Beat& beat : voice.beats) {
        if (const Tuplet tuplet = beat.duration.tuplet(); tuplet != open) {
            if (!endSpan()) {
                return;
            }
            closer.reset();
            open = tuplet;
        }
        at += beat.duration.length();
        if (open.isNone()) {
            start = at;
        } else if (closer.add(beat.duration) && !endSpan()) {
            return;
        }
    }
    (void)endSpan();
}

// The tuplet groups of a voice in order.
std::vector<TupletSpan> tupletSpans(const Voice& voice) {
    std::vector<TupletSpan> spans;
    forEachTuplet(voice, [&spans](const TupletSpan& span) {
        spans.push_back(span);
        return true;
    });
    return spans;
}

// Where `offset` into a measure `length` long is played under `feel`: evenly
// along the tuplet `held` that holds it, if one does.
Fraction playedIn(const TupletSpan* held, TripletFeel feel, const Fraction& offset,
                  const Fraction& length) {
    if (held == nullptr) {
        return swung(feel, offset, length);
    }
    const Fraction from = swung(feel, held->start, length);
    const Fraction to = swung(feel, held->end, length);
    return from + (offset - held->start) / (held->end - held->start) * (to - from);
}

// The same in a voice whose tuplets are `tuplets`.
Fraction playedAmong(std::span<const TupletSpan> tuplets, TripletFeel feel, const Fraction& offset,
                     const Fraction& length) {
    const auto held = std::ranges::find_if(
        tuplets, [&offset](const TupletSpan& span) { return span.holds(offset); });
    return playedIn(held == tuplets.end() ? nullptr : &*held, feel, offset, length);
}

// A note of the previous beat that a tie can continue.
struct OpenNote {
    const Note* note = nullptr;
    std::size_t index = 0;
};

// Appends the grace notes leading into a beat (ADR-0079), whose own notes are
// `at`: those before the beat take their time from the end of the beat before,
// which ends where they begin; those on it, and those before the first beat
// of a measure (`previousLength` 0), from the start of their own beat. The
// graces of each side take at most half of the beat they borrow from, all
// shortened alike when they would take more. Returns how much of its own beat
// they take.
Fraction addGraces(const Beat& beat, const SoundingNote& at, const Fraction& previousLength,
                   const std::vector<OpenNote>& open, std::vector<SoundingNote>& out) {
    const bool canBorrow = previousLength > Fraction(0);
    const auto isOn = [canBorrow](const Grace& grace) {
        return grace.onBeat || !canBorrow;
    };
    Fraction before;
    Fraction on;
    for (const Grace& grace : beat.graces) {
        (isOn(grace) ? on : before) += grace.duration.length();
    }
    const auto share = [](const Fraction& total, const Fraction& room) {
        return total > room ? room / total : Fraction(1);
    };
    const Fraction beforeShare = share(before, previousLength * Fraction(1, 2));
    const Fraction onShare = share(on, at.length * Fraction(1, 2));
    const Fraction cut = at.start - before * beforeShare;
    for (const OpenNote& note : open) {
        SoundingNote& sounding = out[note.index];
        if (sounding.start + sounding.length > cut) {
            sounding.length = cut - sounding.start;
        }
    }
    // Before the beat first, then on it, so the notes stay in start order.
    Fraction when = cut;
    for (const bool onBeat : {false, true}) {
        if (onBeat) {
            when = at.start;
        }
        for (std::size_t g = 0; g < beat.graces.size(); ++g) {
            const Grace& grace = beat.graces[g];
            if (isOn(grace) != onBeat) {
                continue;
            }
            const Fraction length = grace.duration.length() * (onBeat ? onShare : beforeShare);
            for (std::size_t n = 0; n < grace.notes.size(); ++n) {
                SoundingNote sounding = at;
                sounding.start = when;
                sounding.length = length;
                sounding.key = grace.notes[n].pitch.midiNumber();
                sounding.velocity = dynamicVelocity(grace.notes[n].effects.dynamic);
                sounding.note = static_cast<std::uint16_t>(n);
                sounding.grace = static_cast<std::uint16_t>(g + 1);
                out.push_back(sounding);
            }
            when += length;
        }
    }
    return on * onShare;
}

// Appends the notes of one voice of one staff, joining ties, and the spans of
// its hairpins; in start order, whatever a measure holds past its end.
void addVoice(const Song& song, const std::vector<Fraction>& starts, std::size_t t, std::size_t s,
              std::size_t v, std::vector<SoundingNote>& out, std::vector<HairpinSpan>& spans) {
    const Staff& staff = song.track(t).staff(s);
    std::vector<OpenNote> open;
    std::vector<OpenNote> next;
    Fraction position;
    bool overruns = false; // a measure holds notes past the start of a later one
    const std::vector<std::size_t> sources = repeatSources(song, staff);
    for (std::size_t m = 0; m < staff.measureCount(); ++m) {
        // A measure repeat sounds the music of the measure it repeats. A tie
        // reaches back over the barline only after a voice that fills its
        // measure (tieCrossesBarline(), ADR-0394): one that ends where this
        // measure starts.
        const Voice& voice = staff.measure(sources[m]).voices[v];
        if (voice.isEmpty()) {
            open.clear(); // a measure rest
            continue;
        }
        if (!open.empty() && position != starts[m]) {
            open.clear();
        }
        overruns = overruns || position > starts[m];
        position = starts[m];
        // What the notes of the beat before in the measure have left after
        // their own grace notes on it, 0 for no beat: grace notes borrow no
        // time from the measure before, which repeats and jumps do not always
        // play before this one.
        Fraction previousLength;
        for (std::size_t b = 0; b < voice.beats.size(); ++b) {
            const Beat& beat = voice.beats[b];
            const Fraction length = beat.duration.length();
            if (const Hairpin hairpin = beat.effects.hairpin; hairpin != Hairpin::None) {
                if (!spans.empty() && spans.back().hairpin == hairpin &&
                    spans.back().end == position) {
                    spans.back().end = position + length;
                } else {
                    spans.push_back(
                        {.start = position, .end = position + length, .hairpin = hairpin});
                }
            }
            next.clear();
            // Where the beat's own notes start, after grace notes on the beat.
            Fraction start = position;
            Fraction own = length;
            if (!beat.graces.empty()) {
                const Fraction taken = addGraces(beat,
                                                 {.track = t,
                                                  .staff = s,
                                                  .voice = v,
                                                  .start = position,
                                                  .length = length,
                                                  .beat = static_cast<std::uint32_t>(b),
                                                  .measure = m},
                                                 previousLength, open, out);
                start += taken;
                own -= taken;
            }
            for (std::size_t n = 0; n < beat.notes.size(); ++n) {
                const Note& note = beat.notes[n];
                const int key = note.pitch.midiNumber();
                // The first note of the beat before that the tie continues
                // (tiedNoteIn()): `open` holds that beat's notes in order.
                const auto joined =
                    note.effects.tiedFromPrevious
                        ? std::ranges::find_if(open,
                                               [&note](const OpenNote& candidate) {
                                                   return continuesTie(*candidate.note, note);
                                               })
                        : open.end();
                if (joined != open.end()) {
                    SoundingNote& tied = out[joined->index];
                    tied.length = position + length - tied.start;
                    next.push_back({.note = &note, .index = joined->index});
                    continue;
                }
                next.push_back({.note = &note, .index = out.size()});
                out.push_back({.track = t,
                               .staff = s,
                               .voice = v,
                               .start = start,
                               .length = own,
                               .key = key,
                               .velocity = dynamicVelocity(note.effects.dynamic),
                               .beat = static_cast<std::uint32_t>(b),
                               .note = static_cast<std::uint16_t>(n),
                               .measure = m});
            }
            std::swap(open, next);
            position += length;
            previousLength = own;
        }
    }
    if (overruns) {
        std::ranges::stable_sort(out, std::less<>{}, &SoundingNote::start);
    }
}

// Puts the notes of each chord (notes of one voice starting together) of
// `list`, which is in start order, in key order; equal keys keep their order.
void keyOrderChords(std::vector<SoundingNote>& list) {
    for (std::size_t first = 0; first < list.size();) {
        std::size_t last = first + 1;
        while (last < list.size() && list[last].start == list[first].start) {
            ++last;
        }
        if (last - first > 1) {
            std::stable_sort(
                list.begin() + static_cast<std::ptrdiff_t>(first),
                list.begin() + static_cast<std::ptrdiff_t>(last),
                [](const SoundingNote& a, const SoundingNote& b) { return a.key < b.key; });
        }
        first = last;
    }
}

// Adds the notes of `notes`, in start order, to `strikes`, in start order,
// keeping the loudest velocity of each start.
void addStrikes(const std::vector<SoundingNote>& notes, std::vector<Strike>& strikes,
                std::vector<Strike>& scratch) {
    scratch.clear();
    for (const SoundingNote& note : notes) {
        if (!scratch.empty() && scratch.back().start == note.start) {
            scratch.back().velocity = std::max(scratch.back().velocity, note.velocity);
        } else {
            scratch.push_back({.start = note.start, .velocity = note.velocity});
        }
    }
    const auto middle = static_cast<std::ptrdiff_t>(strikes.size());
    strikes.insert(strikes.end(), scratch.begin(), scratch.end());
    std::ranges::inplace_merge(strikes, strikes.begin() + middle, std::less<>{}, &Strike::start);
    std::vector<Strike>::iterator out = strikes.begin();
    for (auto in = strikes.begin(); in != strikes.end(); ++in) {
        if (in != strikes.begin() && std::prev(out)->start == in->start) {
            std::prev(out)->velocity = std::max(std::prev(out)->velocity, in->velocity);
        } else {
            *out++ = *in;
        }
    }
    strikes.erase(out, strikes.end());
}

// Ramps the velocities of the notes of one staff (`voices`, one list per
// voice) under its hairpins (ADR-0078). A wedge leads from the loudest notes
// struck at or before its start to the loudest struck at or after its end
// when they are louder (crescendo) or softer (diminuendo), or else one
// dynamic further; each note under it moves by the share of that change its
// start has reached.
void rampHairpins(std::span<std::vector<SoundingNote>> voices,
                  std::span<const std::vector<HairpinSpan>> spanLists) {
    std::vector<HairpinSpan> wedges;
    for (const std::vector<HairpinSpan>& list : spanLists) {
        wedges.insert(wedges.end(), list.begin(), list.end());
    }
    if (wedges.empty()) {
        return;
    }
    // One wedge per run of the same hairpin, whichever voices hold it.
    std::ranges::stable_sort(wedges, std::less<>{}, &HairpinSpan::start);
    std::size_t kept = 0;
    for (std::size_t i = 1; i < wedges.size(); ++i) {
        HairpinSpan& last = wedges[kept];
        if (wedges[i].hairpin == last.hairpin && wedges[i].start <= last.end) {
            last.end = std::max(last.end, wedges[i].end);
        } else {
            wedges[++kept] = wedges[i];
        }
    }
    wedges.resize(kept + 1);

    std::vector<Strike> strikes;
    std::vector<Strike> scratch;
    for (const std::vector<SoundingNote>& notes : voices) {
        addStrikes(notes, strikes, scratch);
    }
    std::vector<int> changes;
    changes.reserve(wedges.size());
    for (const HairpinSpan& wedge : wedges) {
        const auto upTo =
            std::ranges::upper_bound(strikes, wedge.start, std::less<>{}, &Strike::start);
        const auto after =
            std::ranges::lower_bound(strikes, wedge.end, std::less<>{}, &Strike::start);
        const int from =
            upTo == strikes.begin() ? dynamicVelocity(Dynamic::MF) : std::prev(upTo)->velocity;
        const int direction = wedge.hairpin == Hairpin::Crescendo ? 1 : -1;
        int to = from + direction * kDynamicStep;
        if (after != strikes.end() && (after->velocity - from) * direction > 0) {
            to = after->velocity;
        }
        changes.push_back(clampVelocity(to) - from);
    }
    for (std::vector<SoundingNote>& notes : voices) {
        std::size_t w = 0;
        for (SoundingNote& note : notes) {
            while (w < wedges.size() && wedges[w].end <= note.start) {
                ++w;
            }
            if (w == wedges.size()) {
                break;
            }
            const HairpinSpan& wedge = wedges[w];
            if (note.start < wedge.start) {
                continue;
            }
            const double share =
                ((note.start - wedge.start) / (wedge.end - wedge.start)).toDouble();
            note.velocity =
                clampVelocity(note.velocity + static_cast<int>(std::lround(changes[w] * share)));
        }
    }
}

} // namespace

const Beat& beatOf(const Song& song, const SoundingNote& sounding) {
    const Staff& staff = song.track(sounding.track).staff(sounding.staff);
    return staff.measure(repeatSource(song, staff, sounding.measure))
        .voices.at(sounding.voice)
        .beats.at(sounding.beat);
}

const Note& noteOf(const Song& song, const SoundingNote& sounding) {
    const Beat& beat = beatOf(song, sounding);
    const std::vector<Note>& notes =
        sounding.grace == 0 ? beat.notes : beat.graces.at(sounding.grace - 1U).notes;
    return notes.at(sounding.note);
}

EndMarks endMarksOf(const Song& song, const SoundingNote& sounding) {
    if (sounding.grace != 0) {
        return {.slideOut = noteOf(song, sounding).effects.slideOut};
    }
    const Staff& staff = song.track(sounding.track).staff(sounding.staff);
    const TieChains chains(song, staff, sounding.voice, TieReading::Sounding);
    EndMarks marks;
    for (std::optional<TiePlace> at =
             TiePlace{.measure = sounding.measure, .beat = sounding.beat, .note = sounding.note};
         at; at = chains.next(*at)) {
        const Note* note = chains.noteAt(*at);
        if (note == nullptr) {
            break;
        }
        if (note->effects.slideOut != SlideOut::None) {
            marks.slideOut = note->effects.slideOut;
        }
        const Measure& measure = staff.measure(repeatSource(song, staff, at->measure));
        if (const Breath breath = measure.voices[sounding.voice].beats[at->beat].effects.breath;
            breath != Breath::None) {
            marks.breath = breath;
        }
    }
    return marks;
}

Fraction playedOffset(const Song& song, std::size_t measure, const Fraction& offset) {
    const MeasureHeader& header = song.measureHeader(measure);
    return swung(header.tripletFeel, offset, header.timeSignature.measureLength());
}

Fraction playedOffset(const Song& song, const SoundingNote& note, std::size_t measure,
                      const Fraction& offset) {
    const MeasureHeader& header = song.measureHeader(measure);
    if (header.tripletFeel == TripletFeel::None) {
        return offset;
    }
    const Fraction length = header.timeSignature.measureLength();
    const Staff& staff = song.track(note.track).staff(note.staff);
    const Voice& voice = staff.measure(repeatSource(song, staff, measure)).voices.at(note.voice);
    // Asked twice for every note of a swung song, so nothing is listed: most
    // voices have no tuplet, and the others are read as far as the place.
    std::optional<TupletSpan> held;
    if (std::ranges::any_of(voice.beats,
                            [](const Beat& beat) { return !beat.duration.tuplet().isNone(); })) {
        forEachTuplet(voice, [&held, &offset](const TupletSpan& span) {
            if (span.holds(offset)) {
                held = span;
            }
            return span.end < offset;
        });
    }
    return playedIn(held ? &*held : nullptr, header.tripletFeel, offset, length);
}

std::vector<PlayedPlace> playedPlaces(const Song& song, std::size_t measure) {
    const MeasureHeader& header = song.measureHeader(measure);
    std::vector<PlayedPlace> places;
    if (header.tripletFeel == TripletFeel::None) {
        return places;
    }
    const Fraction length = header.timeSignature.measureLength();
    std::vector<TupletSpan> tuplets; // of every voice
    // One voice of each rhythm: most of a measure's share a few, and those
    // written alike are played alike.
    std::vector<const Voice*> rhythms;
    const auto isNew = [&rhythms](const Voice& voice) {
        return !voice.beats.empty() && std::ranges::none_of(rhythms, [&voice](const Voice* read) {
            return std::ranges::equal(voice.beats, read->beats, {}, &Beat::duration,
                                      &Beat::duration);
        });
    };
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        const Track& track = song.track(t);
        for (std::size_t s = 0; s < track.staffCount(); ++s) {
            const Staff& staff = track.staff(s);
            for (const Voice& voice : staff.measure(repeatSource(song, staff, measure)).voices) {
                if (!isNew(voice)) {
                    continue;
                }
                rhythms.push_back(&voice);
                const std::vector<TupletSpan> own = tupletSpans(voice);
                Fraction at;
                for (const Beat& beat : voice.beats) {
                    if (at >= length) {
                        break;
                    }
                    places.push_back(
                        {.written = at.toDouble(),
                         .played = playedAmong(own, header.tripletFeel, at, length).toDouble()});
                    at += beat.duration.length();
                }
                tuplets.insert(tuplets.end(), own.begin(), own.end());
            }
        }
    }
    // The feels' pairs turn at multiples of a sixteenth; inside a tuplet only
    // what a voice writes there counts.
    constexpr Fraction kTurn(1, 16);
    for (Fraction at; at < length; at += kTurn) {
        if (std::ranges::none_of(tuplets,
                                 [&at](const TupletSpan& span) { return span.holds(at); })) {
            places.push_back({.written = at.toDouble(),
                              .played = swung(header.tripletFeel, at, length).toDouble()});
        }
    }
    places.push_back({.written = length.toDouble(), .played = length.toDouble()});
    std::ranges::sort(places, std::less<>{}, &PlayedPlace::written);
    for (std::size_t i = places.size() - 1; i-- > 0;) {
        places[i].played = std::min(places[i].played, places[i + 1].played);
    }
    places.erase(std::ranges::unique(places, {}, &PlayedPlace::written).begin(), places.end());
    return places;
}

void applyTripletFeel(const Song& song, std::span<SoundingNote> notes) {
    const std::size_t count = song.measureCount();
    bool swings = false;
    std::vector<Fraction> starts(count + 1);
    for (std::size_t m = 0; m < count; ++m) {
        const MeasureHeader& header = song.measureHeader(m);
        swings = swings || header.tripletFeel != TripletFeel::None;
        starts[m + 1] = starts[m] + header.timeSignature.measureLength();
    }
    if (!swings) {
        return;
    }
    // Where `at` is played in the voice of `note`, in its measure or after it;
    // an end on a measure's barline stays there.
    const auto played = [&](const SoundingNote& note, const Fraction& at) {
        std::size_t m = std::min(note.measure, count - 1);
        while (m + 1 < count && at > starts[m + 1]) {
            ++m;
        }
        return starts[m] + playedOffset(song, note, m, at - starts[m]);
    };
    for (SoundingNote& note : notes) {
        const Fraction start = played(note, note.start);
        note.length = played(note, note.start + note.length) - start;
        note.start = start;
    }
}

std::vector<SoundingNote> soundingNotes(const Song& song) {
    std::vector<Fraction> starts(song.measureCount());
    Fraction start;
    for (std::size_t m = 0; m < starts.size(); ++m) {
        starts[m] = start;
        start += song.measureHeader(m).timeSignature.measureLength();
    }
    // One list per voice of every staff, read on all cores. Each is in start
    // order once the notes of each chord are put in key order.
    struct Part {
        std::size_t track = 0;
        std::size_t staff = 0;
        std::size_t voice = 0;
    };
    std::vector<Part> parts;
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        for (std::size_t s = 0; s < song.track(t).staffCount(); ++s) {
            for (std::size_t v = 0; v < Measure::kMaxVoices; ++v) {
                parts.push_back({.track = t, .staff = s, .voice = v});
            }
        }
    }
    std::vector<std::vector<SoundingNote>> lists(parts.size());
    std::vector<std::vector<HairpinSpan>> spans(parts.size());
    const std::size_t work = parts.size() * song.measureCount();
    forEachIndex(0, parts.size(), threadsFor(0, work, kParallelVoiceMeasures, parts.size()),
                 [&](std::size_t i) {
                     std::vector<SoundingNote>& list = lists[i];
                     addVoice(song, starts, parts[i].track, parts[i].staff, parts[i].voice, list,
                              spans[i]);
                     keyOrderChords(list);
                 });
    // The voices of a staff are consecutive parts.
    for (std::size_t first = 0; first < parts.size(); first += Measure::kMaxVoices) {
        rampHairpins(
            std::span(lists).subspan(first, Measure::kMaxVoices),
            std::span<const std::vector<HairpinSpan>>(spans).subspan(first, Measure::kMaxVoices));
    }
    // Merged pairwise, neighbours first: the lists are in track, staff and
    // voice order, so the result is ordered by start, then track, staff, voice
    // and key.
    const auto earlier = [](const SoundingNote& a, const SoundingNote& b) {
        return std::tie(a.start, a.track, a.staff, a.voice, a.key) <
               std::tie(b.start, b.track, b.staff, b.voice, b.key);
    };
    std::erase_if(lists, [](const std::vector<SoundingNote>& list) { return list.empty(); });
    while (lists.size() > 1) {
        std::vector<std::vector<SoundingNote>> merged((lists.size() + 1) / 2);
        forEachIndex(0, merged.size(), threadsFor(0, work, kParallelVoiceMeasures, merged.size()),
                     [&](std::size_t i) {
                         if (2 * i + 1 == lists.size()) {
                             merged[i] = std::move(lists[2 * i]);
                             return;
                         }
                         const std::vector<SoundingNote>& a = lists[2 * i];
                         const std::vector<SoundingNote>& b = lists[2 * i + 1];
                         merged[i].resize(a.size() + b.size());
                         std::ranges::merge(a, b, merged[i].begin(), earlier);
                     });
        lists = std::move(merged);
    }
    return lists.empty() ? std::vector<SoundingNote>{} : std::move(lists.front());
}

} // namespace ghostnote::core
