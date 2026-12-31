// SPDX-License-Identifier: AGPL-3.0-or-later
#include "roll_guide.hpp"

#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/song.hpp>

#include <algorithm>
#include <map>
#include <optional>
#include <utility>

namespace ghostnote::app {

namespace {

/// Two moments of a sequence closer than this are one.
constexpr double kSame = 1e-4;

/// A beat with notes as it is played.
struct PlayedBeat {
    double start = 0.0;
    double end = 0.0;
    const core::Beat* beat = nullptr;
    core::RollNoteRef ref{};
};

/// Calls `use` with the beats of each played measure with one that `matters`,
/// rests too, the voices together in the order they start.
template <typename Matters, typename Use>
void forEachMeasure(const audio::Sequence& sequence, const core::Song& song, std::size_t track,
                    std::size_t staff, Matters&& matters, Use&& use) {
    if (track >= song.trackCount() || staff >= song.track(track).staffCount()) {
        return;
    }
    const core::Staff& written = song.track(track).staff(staff);
    const auto& measures = sequence.measures();
    std::vector<PlayedBeat> beats;
    for (std::size_t pass = 0; pass < measures.size(); ++pass) {
        const std::size_t measure = measures[pass].measure;
        if (measure >= written.measureCount() || measure >= song.measureCount()) {
            continue;
        }
        const double length = song.measureHeader(measure).timeSignature.measureLength().toDouble();
        if (!(length > 0.0)) {
            continue;
        }
        const std::size_t source = core::repeatSource(song, written, measure);
        const auto& voices = written.measure(source).voices;
        if (std::ranges::none_of(voices, [&](const core::Voice& voice) {
                return std::ranges::any_of(voice.beats, matters);
            })) {
            continue;
        }
        beats.clear();
        for (std::size_t voice = 0; voice < voices.size(); ++voice) {
            core::Fraction at{};
            for (std::size_t index = 0; index < voices[voice].beats.size(); ++index) {
                const core::Beat& beat = voices[voice].beats[index];
                const core::Fraction next = at + beat.duration.length();
                beats.push_back({.start = sequence.secondsIn(pass, at.toDouble() / length),
                                 .end = sequence.secondsIn(pass, next.toDouble() / length),
                                 .beat = &beat,
                                 .ref = {.track = track,
                                         .staff = staff,
                                         .measure = source,
                                         .voice = voice,
                                         .beat = index}});
                at = next;
            }
        }
        std::ranges::stable_sort(beats, {}, &PlayedBeat::start);
        use(std::span<const PlayedBeat>(beats));
    }
}

constexpr auto kAnyBeat = [](const core::Beat&) {
    return true;
};

std::vector<RollPart> partsOf(const audio::Sequence& sequence, const core::Song& song) {
    // The section each written measure is in.
    std::vector<std::size_t> starts(song.measureCount(), song.measureCount());
    for (std::size_t measure = 0; measure < starts.size(); ++measure) {
        starts[measure] = !song.measureHeader(measure).section.empty() ? measure
                          : measure > 0                                ? starts[measure - 1]
                                                                       : starts.size();
    }
    std::vector<RollPart> parts;
    std::size_t before = 0;
    std::size_t section = starts.size();
    for (const audio::PlayedMeasure& played : sequence.measures()) {
        if (played.measure >= starts.size()) {
            continue;
        }
        const std::size_t now = starts[played.measure];
        const bool goesOn = !parts.empty() && now == section && played.measure > before;
        before = played.measure;
        section = now;
        if (goesOn) {
            parts.back().end = played.end;
        } else {
            parts.push_back({.start = played.start,
                             .end = played.end,
                             .measure = played.measure,
                             .name = now < starts.size() ? song.measureHeader(now).section : ""});
        }
    }
    if (std::ranges::all_of(parts, [](const RollPart& part) { return part.name.empty(); })) {
        return {};
    }
    std::map<std::size_t, int> times;
    for (RollPart& part : parts) {
        part.pass = ++times[part.measure];
    }
    for (RollPart& part : parts) {
        part.of = times[part.measure];
    }
    return parts;
}

std::vector<RollChord> chordsOf(const audio::Sequence& sequence, const core::Song& song,
                                std::size_t track, std::size_t staff) {
    std::vector<RollChord> chords;
    const auto named = [](const core::Beat& beat) {
        return beat.chord && !beat.chord->name.empty();
    };
    const auto read = [&](std::size_t from, std::size_t of) {
        forEachMeasure(sequence, song, from, of, named, [&](std::span<const PlayedBeat> beats) {
            for (const PlayedBeat& played : beats) {
                if (named(*played.beat) &&
                    (chords.empty() || played.start > chords.back().at + kSame)) {
                    chords.push_back({.at = played.start, .name = played.beat->chord->name});
                }
            }
        });
    };
    read(track, staff);
    for (std::size_t other = 0; chords.empty() && other < song.trackCount(); ++other) {
        for (std::size_t of = 0; chords.empty() && of < song.track(other).staffCount(); ++of) {
            read(other, of);
        }
    }
    return chords;
}

bool has(const core::Beat& beat, TechniqueRun::Kind kind) {
    return std::ranges::any_of(beat.notes, [kind](const core::Note& note) {
        return kind == TechniqueRun::Kind::PalmMute ? bool{note.effects.palmMute}
                                                    : note.effects.letRing;
    });
}

// `open` is the last run of `kind`.
void addRun(std::vector<TechniqueRun>& runs, TechniqueRun::Kind kind,
            std::optional<std::size_t>& open, std::span<const PlayedBeat> together) {
    double end = -1.0;
    for (const PlayedBeat& played : together) {
        if (has(*played.beat, kind)) {
            end = std::max(end, played.end);
        }
    }
    TechniqueRun* const last = open ? &runs[*open] : nullptr;
    if (end < 0.0) {
        // Something else is struck without it: a run stops there.
        const bool struck = std::ranges::any_of(
            together, [](const PlayedBeat& played) { return !played.beat->isRest(); });
        if (struck && last != nullptr) {
            last->end = std::min(last->end, std::max(last->start, together.front().start));
        }
        return;
    }
    if (last != nullptr && together.front().start <= last->end + kSame) {
        last->end = std::max(last->end, end);
    } else {
        open = runs.size();
        runs.push_back({.kind = kind, .start = together.front().start, .end = end});
    }
}

void addHand(std::vector<HandSpan>& hand, std::span<const PlayedBeat> together) {
    int low = 0;
    int high = 0;
    double end = together.front().end;
    bool sounds = false;
    for (const PlayedBeat& played : together) {
        end = std::max(end, played.end);
        for (const core::Note& note : played.beat->notes) {
            sounds = true;
            if (note.position && note.position->fret > 0 && !note.effects.deadNote) {
                const int fret = note.position->fret;
                low = low == 0 ? fret : std::min(low, fret);
                high = std::max(high, fret);
            }
        }
    }
    if (!sounds) {
        return;
    }
    const double start = together.front().start;
    HandSpan* const last = hand.empty() ? nullptr : &hand.back();
    if (last != nullptr && (low == 0 || last->low == 0 ||
                            std::max(last->high, high) - std::min(last->low, low) < kHandJump)) {
        if (low > 0) {
            last->low = last->low == 0 ? low : std::min(last->low, low);
            last->high = std::max(last->high, high);
        }
    } else {
        if (last != nullptr) {
            last->end = start; // the hand leaves as the next position is played
        }
        hand.push_back({.start = start, .low = low, .high = high});
    }
    hand.back().end = std::max(hand.back().end, end);
    // The picking hand takes the far frets of what is tapped.
    const bool tapped = std::ranges::any_of(together, [](const PlayedBeat& played) {
        return played.beat->effects.bassTechnique == core::BassTechnique::Tap;
    });
    hand.back().wide = hand.back().wide || (high - low >= kHandJump && !tapped);
}

} // namespace

RollGuide rollGuide(const audio::Sequence& sequence, const core::Song& song, std::size_t track,
                    std::size_t staff) {
    RollGuide guide{.parts = partsOf(sequence, song),
                    .chords = chordsOf(sequence, song, track, staff)};
    if (track >= song.trackCount() || staff >= song.track(track).staffCount() ||
        !song.track(track).staff(staff).isFretted()) {
        return guide;
    }
    std::optional<std::size_t> muted;
    std::optional<std::size_t> ringing;
    forEachMeasure(sequence, song, track, staff, kAnyBeat, [&](std::span<const PlayedBeat> beats) {
        for (std::size_t first = 0; first < beats.size();) {
            std::size_t last = first + 1;
            while (last < beats.size() && beats[last].start <= beats[first].start + kSame) {
                ++last;
            }
            const std::span<const PlayedBeat> together = beats.subspan(first, last - first);
            addHand(guide.hand, together);
            addRun(guide.runs, TechniqueRun::Kind::PalmMute, muted, together);
            addRun(guide.runs, TechniqueRun::Kind::LetRing, ringing, together);
            for (const PlayedBeat& played : together) {
                const core::BeatEffects& effects = played.beat->effects;
                const bool strum = effects.strum != core::Strum::None;
                if (!played.beat->isRest() &&
                    (strum || effects.pickStroke != core::PickStroke::None)) {
                    guide.strokes.push_back(
                        {.at = played.start,
                         .note = played.ref,
                         .down = strum ? effects.strum == core::Strum::Down
                                       : effects.pickStroke == core::PickStroke::Down,
                         .strum = strum,
                         .ticks = strum ? effects.strumTiming.ticksOf(effects.strumStyle) : 0});
                    break; // one sign a moment
                }
            }
            first = last;
        }
    });
    std::ranges::stable_sort(guide.runs, {}, &TechniqueRun::start);
    // Only now are the frets of each position all known.
    for (std::size_t at = 1; at < guide.hand.size(); ++at) {
        const int before = guide.hand[at - 1].low;
        guide.hand[at].jump = before > 0 ? guide.hand[at].low - before : 0;
    }
    return guide;
}

std::vector<core::RollNoteRef> rollNotesBetween(const audio::Sequence& sequence,
                                                const core::Song& song, std::size_t track,
                                                std::size_t staff, double from, double to,
                                                const TechniqueRun::Kind* only) {
    std::vector<core::RollNoteRef> notes;
    forEachMeasure(sequence, song, track, staff, kAnyBeat, [&](std::span<const PlayedBeat> beats) {
        for (const PlayedBeat& played : beats) {
            if (played.start < from - kSame || played.start >= to - kSame) {
                continue;
            }
            for (std::size_t index = 0; index < played.beat->notes.size(); ++index) {
                const core::NoteEffects& effects = played.beat->notes[index].effects;
                if (effects.tiedFromPrevious ||
                    (only != nullptr &&
                     !(*only == TechniqueRun::Kind::PalmMute ? bool{effects.palmMute}
                                                             : effects.letRing))) {
                    continue;
                }
                core::RollNoteRef ref = played.ref;
                ref.note = index;
                notes.push_back(ref);
            }
        }
    });
    // A passage played twice is written once.
    std::ranges::sort(notes);
    const auto repeated = std::ranges::unique(notes);
    notes.erase(repeated.begin(), repeated.end());
    return notes;
}

} // namespace ghostnote::app
