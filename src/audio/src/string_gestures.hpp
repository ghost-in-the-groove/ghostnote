// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <ghostnote/audio/sfz_bank.hpp>
#include <ghostnote/audio/track_sound.hpp>
#include <ghostnote/core/performance.hpp>

#include "playback.hpp"

#include <map>
#include <numeric>
#include <set>
#include <tuple>
#include <utility>

namespace ghostnote::audio::detail {

// Seconds of travel. Short movements land almost immediately. Long ones
// cover more frets per second under a stronger stroke.
inline double slideTravel(int distance, int velocity) noexcept {
    const auto atForce = [velocity](double soft, double medium, double hard) {
        return velocity <= 75
                   ? std::lerp(soft, medium, std::clamp((velocity - 25) / 50.0, 0.0, 1.0))
                   : std::lerp(medium, hard, std::clamp((velocity - 75) / 45.0, 0.0, 1.0));
    };
    const double two = atForce(distance < 0 ? 0.060 : 0.050, 0.050, 0.050);
    const double four = atForce(0.360, 0.230, distance < 0 ? 0.110 : 0.105);
    const double seven = atForce(0.640, distance < 0 ? 0.380 : 0.370, distance < 0 ? 0.170 : 0.160);
    const int frets = std::abs(distance);
    if (frets < 2) {
        return 0.050;
    }
    return frets <= 4 ? std::lerp(two, four, (frets - 2) / 2.0)
                      : std::lerp(four, seven, std::min(1.0, (frets - 4) / 3.0));
}

// When the finger drags to each fret of a slide of `frets` frets struck at
// `from` whose note comes at `arrival`: in one go over one or two frets, fret by
// fret over more, faster to a stronger note and as it goes. One that would take
// over half of the note it leaves goes faster, as to a stronger note. The last
// sound starts 40 ms before the note, or just before the note's own `rub`, the
// frames of it that come before its time. Empty for a note too short to slide from.
inline std::vector<std::int64_t> dragStarts(int frets, int velocity, std::int64_t from,
                                            std::int64_t arrival, std::int64_t rub, double rate) {
    const double lead = std::max(0.040, (static_cast<double>(rub) / rate) + 0.004);
    constexpr double kFaster = 0.004;
    constexpr double kShortest = 0.019;
    const double first =
        velocity <= 75 ? std::lerp(0.108, 0.064, std::clamp((velocity - 25) / 50.0, 0.0, 1.0))
                       : std::lerp(0.064, kShortest, std::clamp((velocity - 75) / 45.0, 0.0, 1.0));
    std::vector<double> gaps(frets > 2 ? static_cast<std::size_t>(frets) - 1 : 0);
    for (std::size_t i = 0; i < gaps.size(); ++i) {
        gaps[i] = std::max(first - (kFaster * static_cast<double>(i)), kShortest);
    }
    const double length = static_cast<double>(arrival - from) / rate;
    const double room = length - lead;
    if (room <= 0.0) {
        return {};
    }
    const double wished = std::accumulate(gaps.begin(), gaps.end(), 0.0);
    const double fastest = kShortest * static_cast<double>(gaps.size());
    const double half = (length / 2.0) - lead;
    if (wished > half && wished > fastest) {
        const double kept = std::max((half - fastest) / (wished - fastest), 0.0);
        for (double& gap : gaps) {
            gap = std::lerp(kShortest, gap, kept);
        }
    }
    const double whole = std::accumulate(gaps.begin(), gaps.end(), 0.0);
    // Only where the fastest slide there is does not fit either.
    const double shrunk = whole > room ? room / whole : 1.0;
    std::vector<std::int64_t> starts(gaps.size() + 1);
    double before = lead;
    for (std::size_t i = starts.size(); i-- > 0;) {
        starts[i] = std::max(arrival - std::llround(before * rate), from);
        if (i > 0) {
            before += gaps[i - 1] * shrunk;
        }
    }
    return starts;
}

// How the note that rings slides by itself, where the library has the noise of
// the finger: `kFret` on each fret, the last one too before a note struck again.
struct Passing {
    static constexpr double kFret = 0.045;
    static constexpr double kStep = 0.008;  // from one fret to the next
    static constexpr double kHeard = 0.012; // the finger, before it is on the fret
};

// The written note `note` plays.
inline core::SoundingNote writtenAs(const PlayedNote& note) {
    return {.track = note.track,
            .staff = note.staff,
            .voice = note.voice,
            .beat = note.beat,
            .note = note.note,
            .grace = note.grace,
            .measure = note.measure};
}

// Plays the shift and legato slides of track `t` as the finger dragging along
// the string where `sound` has it: a Pitch event with slideJoin at each fret,
// in place of the glide. Where `sound` has the finger passing each, its own
// string goes there fret by fret. Not from a note bent or moved by the bar,
// whose pitch is not its fret's.
inline void dragSlides(const core::Song& song, const Sequence& sequence, std::size_t t,
                       std::vector<FrameEvent>& events, const TrackSound& sound, double rate) {
    // The longest a slide's glide is (core::pitchLine()).
    const std::int64_t glide = std::llround(0.2 * rate);
    struct Start {
        std::size_t event;
        const FrameEvent* moved = nullptr; // the last thing that moves its pitch
    };
    const auto semitones = [](int cents) {
        return static_cast<int>(std::lround(static_cast<double>(cents) / 100.0));
    };
    // The key a strike or a joined note sounds at.
    const auto keyOf = [&](const FrameEvent& event) {
        return event.note.key + (event.kind == EventKind::Legato ? semitones(event.cents) : 0);
    };
    // Whether the note that starts with `event` may be dragged from, and for
    // one struck again after it, slides there.
    const auto slides = [&](const FrameEvent& event, bool struckAgain) {
        const auto& notes = sequence.notes();
        const double time = static_cast<double>(event.frame) / rate;
        for (auto note =
                 std::ranges::lower_bound(notes, time - (1.0 / rate), {}, &PlayedNote::start);
             note != notes.end() && note->start <= time + (1.0 / rate); ++note) {
            if (note->track != t || note->string != event.note.string ||
                (note->staff & 127U) != event.note.staff) {
                continue;
            }
            const core::SoundingNote written = writtenAs(*note);
            const core::BeatEffects& beat = core::beatOf(song, written).effects;
            return core::noteOf(song, written).effects.bend.isEmpty() &&
                   (note->grace != 0 ||
                    (beat.whammyBar.isEmpty() && beat.barVibrato == core::Vibrato::None)) &&
                   (!struckAgain ||
                    core::endMarksOf(song, written).slideOut == core::SlideOut::Shift);
        }
        return false;
    };
    std::map<std::pair<int, int>, Start> strings; // the last start on each staff's
    std::vector<FrameEvent> dragged;
    std::vector<char> gone(events.size(), 0);
    for (std::size_t i = 0; i < events.size(); ++i) {
        const FrameEvent& event = events[i];
        if (event.note.string <= 0 || event.kind == EventKind::Program ||
            event.kind == EventKind::NoteOff) {
            continue;
        }
        const std::pair<int, int> string{int{event.note.staff}, event.note.string};
        const auto last = strings.find(string);
        if (event.kind == EventKind::Pitch) {
            if (last != strings.end() && isOf(event, events[last->second.event].note)) {
                last->second.moved = &event;
            }
            continue;
        }
        const auto start =
            last == strings.end() ? Start{.event = i} : std::exchange(last->second, {.event = i});
        if (last == strings.end()) {
            strings.emplace(string, start);
            continue;
        }
        const FrameEvent& left = events[start.event];
        const bool struckAgain = event.kind == EventKind::NoteOn;
        const int from = keyOf(left);
        const int to = keyOf(event);
        // The glide to it ends where it comes, and at its pitch but for a vibrato.
        const bool reached = start.moved != nullptr && start.moved->glide > 0.0f &&
                             std::abs(start.moved->frame +
                                      std::llround(static_cast<double>(start.moved->glide) * rate) -
                                      event.frame) <= 1 &&
                             semitones(start.moved->cents) == to - left.note.key;
        if (from == to || !reached || (!struckAgain && !event.note.slideJoin) ||
            !slides(left, struckAgain)) {
            continue;
        }
        const int step = to > from ? 1 : -1;
        const int frets = std::abs(to - from);
        const auto replace = [&](std::int64_t first) {
            for (std::size_t at = start.event + 1; at < i; ++at) {
                gone[at] = gone[at] != 0 ||
                           (events[at].kind == EventKind::Pitch && isOf(events[at], left.note) &&
                            events[at].frame >= std::min(first, event.frame - glide - 1));
            }
        };
        NoteStrike rings = left.note;
        rings.slideIn = false;
        rings.slideJoin = false;
        NoteStrike passing = rings;
        passing.slideIn = true;
        passing.slideOut = false;
        passing.slideJoin = true;
        const std::int64_t arrival = event.frame - (struckAgain ? sound.leadOf(event.note) : 0);
        bool passes = arrival > left.frame;
        for (int k = 1; passes && k <= frets; ++k) {
            passes = sound.drags(passing, from + (step * k), step > 0);
        }
        if (passes) {
            // In no more than half of the note.
            const double fret =
                std::min(Passing::kFret, static_cast<double>(arrival - left.frame) / rate / 2.0 /
                                             static_cast<double>(frets));
            const double moving = std::min(Passing::kStep, fret);
            const auto before = [&](double seconds) {
                return std::max(arrival - std::llround(seconds * rate), left.frame);
            };
            for (int k = 1; k <= frets; ++k) {
                // On the last one a fret before its stroke, or just as its time comes.
                const double at = (fret * (frets - k)) + (struckAgain ? fret : moving / 2.0);
                const auto cents =
                    static_cast<std::int16_t>(100 * (from + (step * k) - left.note.key));
                dragged.push_back({.frame = before(at + Passing::kHeard),
                                   .cents = cents,
                                   .note = passing,
                                   .kind = EventKind::Pitch});
                dragged.push_back({.frame = before(at + (moving / 2.0)),
                                   .glide = static_cast<float>(moving),
                                   .cents = cents,
                                   .note = rings,
                                   .kind = EventKind::Pitch});
            }
            replace(before((fret * (frets - 1)) + (struckAgain ? fret : moving / 2.0) +
                           Passing::kHeard));
            continue;
        }
        const std::vector<std::int64_t> starts = dragStarts(
            frets, event.note.velocity, left.frame, event.frame, event.frame - arrival, rate);
        const auto keyAt = [&](std::size_t k) {
            return to - (step * static_cast<int>(starts.size() - 1 - k));
        };
        NoteStrike drag(left.note.key, frets > 2 ? left.note.velocity : event.note.velocity,
                        Touch::Normal, left.note.string, Attack::Auto, left.note.staff,
                        left.note.id);
        drag.varied = left.note.varied;
        drag.written = frets > 2 ? left.note.written : event.note.written;
        drag.slideJoin = true;
        bool whole = !starts.empty();
        for (std::size_t k = 0; whole && k < starts.size(); ++k) {
            whole = sound.drags(rings, keyAt(k), step > 0);
        }
        if (!whole) {
            continue;
        }
        for (std::size_t k = 0; k < starts.size(); ++k) {
            dragged.push_back({.frame = starts[k],
                               .cents = static_cast<std::int16_t>(100 * (keyAt(k) - left.note.key)),
                               .note = drag,
                               .kind = EventKind::Pitch});
        }
        replace(starts.front());
    }
    if (dragged.empty()) {
        return;
    }
    std::size_t kept = 0;
    for (std::size_t i = 0; i < events.size(); ++i) {
        if (gone[i] == 0) {
            events[kept++] = events[i];
        }
    }
    events.resize(kept);
    events.insert(events.end(), dragged.begin(), dragged.end());
    std::ranges::stable_sort(events, {}, &FrameEvent::frame);
}

// Prepare once for playback and export, before computing the seek indices.
// Only move a plain slide's start. Compound pitch curves keep their timing.
inline void prepareStringGestures(const core::Song& song, const Sequence& sequence,
                                  std::vector<std::vector<FrameEvent>>& tracks, double rate) {
    struct Move {
        std::size_t index;
        std::int64_t start;
        float duration;
    };
    std::vector<char> guitars(tracks.size());
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        guitars[t] = !tracks[t].empty() && sfzPlays(SfzTracks::Guitars, song.track(t).instrument());
    }
    if (std::ranges::none_of(guitars, [](char enabled) { return enabled != 0; })) {
        return;
    }
    // A delayed, tied or repeated string must not add another contact.
    using Brush =
        std::tuple<std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t>;
    std::set<Brush> brushes;
    std::vector<std::vector<Move>> moves(tracks.size());
    for (const auto& note : sequence.notes()) {
        auto& events = tracks[note.track];
        if (note.string <= 0 || note.grace != 0 || !guitars[note.track]) {
            continue;
        }
        const auto& staff = song.track(note.track).staff(note.staff);
        const auto& beat = staff.measure(note.measure).voices.at(note.voice).beats.at(note.beat);
        const auto& fx = beat.notes.at(note.note).effects;
        const auto direction = beat.effects.strum;
        const bool brush = note.struck && direction != core::Strum::None && beat.notes.size() > 1 &&
                           beat.effects.strumStyle != core::StrumStyle::Arpeggio;
        const bool slide =
            (fx.slideOut == core::SlideOut::Legato || fx.slideOut == core::SlideOut::Shift) &&
            fx.bend.isEmpty() && fx.vibrato == core::Vibrato::None &&
            fx.slideIn == core::SlideIn::None && beat.effects.whammyBar.isEmpty() &&
            beat.effects.barVibrato == core::Vibrato::None;
        if (!brush && !slide) {
            continue;
        }
        const auto from = std::llround(note.start * rate);
        for (auto i = firstAt(events, from); i < events.size() && events[i].frame == from; ++i) {
            auto& attack = events[i];
            if (attack.kind != (note.struck ? EventKind::NoteOn : EventKind::Legato) ||
                attack.note.string != note.string || attack.note.staff != (note.staff & 127U)) {
                continue;
            }
            if (brush &&
                brushes.emplace(note.track, note.staff, note.voice, note.pass, note.beat).second) {
                attack.note.strum = true;
                attack.note.strumUp = direction == core::Strum::Up;
            }
            if (!slide) {
                break;
            }
            for (auto j = i + 1; j < events.size(); ++j) {
                const auto& pitch = events[j];
                if (!isOf(pitch, attack.note)) {
                    continue;
                }
                const int delta = pitch.cents - attack.cents;
                if (pitch.kind == EventKind::Pitch && pitch.glide > 0 && delta != 0 &&
                    delta % 100 == 0) {
                    const auto end =
                        pitch.frame + std::llround(static_cast<double>(pitch.glide) * rate);
                    const auto length = std::min(
                        end - from, std::llround(slideTravel(delta / 100, note.velocity) * rate));
                    if (length > 0) {
                        moves[note.track].push_back(
                            {j, end - length,
                             static_cast<float>(static_cast<double>(length) / rate)});
                    }
                }
                break;
            }
            break;
        }
    }
    for (std::size_t t = 0; t < tracks.size(); ++t) {
        if (!moves[t].empty()) {
            for (const auto& move : moves[t]) {
                auto& event = tracks[t][move.index];
                event.frame = move.start;
                event.glide = move.duration;
            }
            if (!std::ranges::is_sorted(tracks[t], {}, &FrameEvent::frame)) {
                std::ranges::stable_sort(tracks[t], {}, &FrameEvent::frame);
            }
        }
    }
}

// How a slide into a note goes: picked up to three frets away, `kPicked` later
// the finger is on the next fret, and on each other `kFret` after.
struct SlideIn {
    static constexpr double kPicked = 0.035;
    static constexpr double kFret = 0.025;
    static constexpr double kStep = 0.008; // from one fret to the next
    static constexpr double kWhole = 0.16; // the shortest note for a slide the library has whole
    int step = 0;                          // towards the note, a semitone up or down
    double length = 0.0;                   // the note's seconds
    bool stopped = false;                  // whether it can start on a fret, not the open string
};

// From how many frets away `strike` is slid into on `sound`: never from the open
// string, and in no more than half of the note. 0 where it cannot.
inline int slideInFrets(const TrackSound& sound, NoteStrike strike, const SlideIn& slide) {
    strike.slideIn = false;
    strike.slideOut = false;
    for (int frets = 3; frets > 0; --frets) {
        const double takes = SlideIn::kPicked + (SlideIn::kFret * (frets - 1)) + SlideIn::kStep;
        bool whole = takes <= slide.length / 2.0;
        // Up, from the one it is picked at, which so is not the open string.
        for (int k = slide.step > 0 ? 0 : 1; whole && k <= frets; ++k) {
            whole = sound.drags(strike, strike.key - (slide.step * (frets - k)), slide.step > 0);
        }
        if (whole) {
            return frets;
        }
    }
    return 0;
}

// A slide off a note: the finger leaves its fret `kFirst` after it starts to go,
// and passes the others in the time it would take to reach the nut.
struct SlideOut {
    static constexpr double kLongest = 0.35;
    static constexpr double kFirst = 0.036;
    static constexpr double kNeck = 0.3;
    int key = 0;           // the note it leaves
    int step = 0;          // a semitone up or down
    int frets = 0;         // how many it passes
    bool whole = false;    // whether the library has it in one sample
    double fret = 0.0;     // the seconds on each
    std::int64_t from = 0; // the frame where it starts
};

// How the finger slides off `note`, which `sound` has the frets of; 0 frets where
// it has not.
inline SlideOut slideOff(const TrackSound& sound, const PlayedNote& note, int step, double rate) {
    NoteStrike strike(note.key, note.velocity, Touch::Normal, note.string, note.pick,
                      static_cast<int>(note.staff & 127U));
    strike.written = note.written;
    NoteStrike left = strike;
    left.slideOut = true;
    const bool whole = sound.drags(left, note.key, step > 0);
    const auto beyond = [&](int way) {
        int frets = 0;
        while (core::isMidi(note.key + (way * (frets + 1))) &&
               sound.drags(strike, note.key + (way * (frets + 1)), way > 0)) {
            ++frets;
        }
        return frets;
    };
    const double takes = std::min((note.end - note.start) / 2.0, SlideOut::kLongest);
    const double fret = std::clamp(SlideOut::kNeck / std::max(beyond(-1), 1), 0.019, 0.055);
    const double after = takes - SlideOut::kFirst - SlideIn::kStep;
    return {.key = note.key,
            .step = step,
            .frets = after < 0.0 ? 0
                     : whole     ? 1
                                 : std::min(beyond(step), 1 + static_cast<int>(after / fret)),
            .whole = whole,
            .fret = fret,
            .from = std::llround((note.end - takes) * rate)};
}

// Makes one stroke of what the hand plays with one, where the track's sound has
// it: a trill, a mordent or a turn is picked once and its quick notes hammered
// on and pulled off; a beat scraped with the pick is one scrape; a note slid
// into is the library's whole slide, or picked up to three frets away and goes to
// its own fret by fret, and one slid off leaves it whole too, or fret by fret.
// Last of all, as it renames the strikes that later events are about.
inline void joinStrokes(const core::Song& song, const Sequence& sequence,
                        std::vector<std::vector<FrameEvent>>& tracks,
                        std::span<const std::shared_ptr<TrackSound>> sounds, double rate) {
    enum class Becomes : std::uint8_t { Joined, Scrape, Silent };
    using Place = std::tuple<std::int64_t, int, int>; // the frame, the staff and the string
    std::vector<std::map<Place, Becomes>> strikes(sounds.size());
    std::vector<std::map<Place, SlideIn>> slidesIn(sounds.size());
    // By the staff, the string and the frame where the note ends.
    std::vector<std::map<std::tuple<int, int, std::int64_t>, SlideOut>> slidesOut(sounds.size());
    std::map<std::tuple<std::uint32_t, std::uint32_t, int>, const PlayedNote*> strings;
    const auto beatOf = [](const PlayedNote& note) {
        return std::tuple(note.track, note.staff, note.voice, note.pass, note.measure, note.beat,
                          note.grace);
    };
    std::map<decltype(beatOf(PlayedNote{})), std::uint16_t> scraped; // the note that sounds it
    for (const PlayedNote& note : sequence.notes()) {
        if (note.string <= 0 || note.track >= sounds.size() || sounds[note.track] == nullptr) {
            continue;
        }
        const PlayedNote* const before =
            std::exchange(strings[{note.track, note.staff, note.string}], &note);
        const core::SoundingNote written = writtenAs(note);
        const core::BeatEffects& beat = core::beatOf(song, written).effects;
        const core::NoteEffects& effects = core::noteOf(song, written).effects;
        const bool straight = note.touch == Touch::Normal && effects.bend.isEmpty() &&
                              (note.grace != 0 || (beat.whammyBar.isEmpty() &&
                                                   beat.barVibrato == core::Vibrato::None));
        if (note.slideOut && straight) {
            const bool up = core::endMarksOf(song, written).slideOut == core::SlideOut::Upwards;
            const SlideOut out = slideOff(*sounds[note.track], note, up ? 1 : -1, rate);
            if (out.frets > 0) {
                slidesOut[note.track][{static_cast<int>(note.staff & 127U), note.string,
                                       std::llround(note.end * rate)}] = out;
            }
        }
        if (!note.struck) {
            continue;
        }
        const Place place{std::llround(note.start * rate), static_cast<int>(note.staff & 127U),
                          note.string};
        if (note.grace == 0 && beat.pickScrape != core::PickScrape::None) {
            if (sounds[note.track]->scrapeKey() >= 0) {
                const bool first =
                    scraped.try_emplace(beatOf(note), note.note).first->second == note.note;
                strikes[note.track][place] = first ? Becomes::Scrape : Becomes::Silent;
            }
            continue;
        }
        // A stroke of a tremolo, a trill or an ornament after its first.
        const bool again =
            before != nullptr && beatOf(*before) == beatOf(note) && before->note == note.note;
        if (note.slideIn && straight && !again) {
            const bool up = effects.slideIn == core::SlideIn::FromBelow;
            const auto& staff = song.track(note.track).staff(note.staff);
            const core::Tuning* const tuning = staff.tuningAt(note.measure);
            const int fret =
                tuning == nullptr
                    ? 0
                    : tuning
                          ->fretFor(note.string, core::noteOf(song, written).pitch.midiNumber(),
                                    staff.capo())
                          .value_or(0);
            slidesIn[note.track][place] = {
                .step = up ? 1 : -1, .length = note.end - note.start, .stopped = !up || fret > 1};
        }
        if (again && note.touch == Touch::Normal && effects.bend.isEmpty() &&
            (note.grace != 0 || beat.whammyBar.isEmpty()) &&
            (effects.trill.isTrill() || effects.ornament != core::Ornament::None)) {
            strikes[note.track][place] = Becomes::Joined;
        }
    }
    // The slide off a note that `event` moves, if it is one.
    const auto leaving = [](auto& slides, const FrameEvent& event) -> SlideOut* {
        const std::tuple place{int{event.note.staff}, int{event.note.string}, event.frame};
        const auto next = slides.upper_bound(place);
        return event.kind == EventKind::Pitch && next != slides.end() &&
                       std::get<0>(next->first) == std::get<0>(place) &&
                       std::get<1>(next->first) == std::get<1>(place) &&
                       event.frame >= next->second.from - 1
                   ? &next->second
                   : nullptr;
    };
    struct Strike {
        NoteStrike written; // as its events name it
        NoteStrike played;  // the strike they are about now
        int cents = 0;      // from the key of the one to that of the other
        std::optional<std::size_t> released{};
        std::int64_t arrives = 0; // until when the slide into it moves it
    };
    for (std::size_t t = 0; t < strikes.size(); ++t) {
        if (strikes[t].empty() && slidesIn[t].empty() && slidesOut[t].empty()) {
            continue;
        }
        std::vector<FrameEvent>& events = tracks[t];
        std::vector<char> gone(events.size(), 0);
        std::vector<FrameEvent> slid;
        std::map<std::pair<int, int>, Strike> held;              // by key and strike, as written
        std::map<std::pair<int, int>, std::pair<int, int>> last; // on each staff's string
        for (std::size_t i = 0; i < events.size(); ++i) {
            FrameEvent& event = events[i];
            if (event.note.string <= 0 || event.kind == EventKind::Program) {
                continue;
            }
            const std::pair<int, int> name{event.note.key, event.note.id};
            if (event.kind != EventKind::NoteOn) {
                const auto found = held.find(name);
                if (found == held.end()) {
                    continue;
                }
                Strike& strike = found->second;
                if (event.kind == EventKind::NoteOff) {
                    strike.released = i;
                } else if (event.kind == EventKind::Pitch && event.frame < strike.arrives) {
                    gone[i] = 1; // the glide into the note
                } else if (SlideOut* const out = leaving(slidesOut[t], event); out != nullptr) {
                    gone[i] = 1;                                    // the glide off it
                    const int frets = std::exchange(out->frets, 0); // told once
                    if (out->whole && frets > 0) {
                        FrameEvent leaves{.frame = out->from,
                                          .cents = static_cast<std::int16_t>(
                                              100 * (out->key + out->step - strike.played.key)),
                                          .note = strike.played,
                                          .kind = EventKind::Pitch};
                        leaves.note.slideOut = true;
                        leaves.note.slideJoin = true;
                        slid.push_back(leaves);
                    }
                    for (int k = 1; k <= frets && !out->whole; ++k) {
                        slid.push_back({.frame = out->from + std::llround((SlideOut::kFirst +
                                                                           (out->fret * (k - 1))) *
                                                                          rate),
                                        .glide = static_cast<float>(SlideIn::kStep),
                                        .cents = static_cast<std::int16_t>(
                                            100 * (out->key + (out->step * k) - strike.played.key)),
                                        .note = strike.played,
                                        .kind = EventKind::Pitch});
                    }
                } else {
                    // A note joined to a scrape has a key of its own again.
                    if (event.kind == EventKind::Legato) {
                        strike.cents = 100 * (strike.written.key - strike.played.key);
                    }
                    event.cents = static_cast<std::int16_t>(event.cents + strike.cents);
                }
                event.note.key = strike.played.key;
                event.note.id = strike.played.id;
                continue;
            }
            const std::pair<int, int> string{int{event.note.staff}, event.note.string};
            const auto found = strikes[t].find({event.frame, string.first, string.second});
            const auto on = last.find(string);
            const Strike* const before = on == last.end() ? nullptr : &held.at(on->second);
            Strike now{.written = event.note, .played = event.note};
            if (found != strikes[t].end() && found->second == Becomes::Silent) {
                gone[i] = 1;
            } else if (found != strikes[t].end() && found->second == Becomes::Scrape) {
                now.played =
                    NoteStrike(sounds[t]->scrapeKey(), event.note.velocity, Touch::Normal,
                               event.note.string, Attack::Auto, event.note.staff, event.note.id);
                now.played.varied = event.note.varied;
                now.played.written = event.note.written;
                event.note = now.played;
            } else if (found != strikes[t].end() && before != nullptr && before->released &&
                       events[*before->released].frame == event.frame) {
                const NoteStrike first = before->played;
                NoteStrike joined(first.key, event.note.velocity, Touch::Normal, event.note.string,
                                  Attack::Auto, event.note.staff, first.id);
                joined.varied = event.note.varied;
                joined.written = event.note.written;
                joined.slideOut = event.note.slideOut;
                const int key = event.note.key;
                if (key != before->written.key &&
                    sounds[t]->joins(joined, key, key > before->written.key)) {
                    gone[*before->released] = 1;
                    now.played = first;
                    now.cents = 100 * (key - first.key);
                    event.note = joined;
                    event.cents = static_cast<std::int16_t>(now.cents);
                    event.kind = EventKind::Legato;
                }
            }
            const auto slide = slidesIn[t].find({event.frame, string.first, string.second});
            if (slide != slidesIn[t].end() && event.kind == EventKind::NoteOn &&
                now.played.key == now.written.key) {
                const SlideIn& in = slide->second;
                const bool picked = event.note.attack.type() <= Attack::Up;
                const bool own = sounds[t]->joins(event.note, event.note.key, in.step > 0);
                const bool whole = own && in.stopped && in.length >= SlideIn::kWhole;
                const int frets = slideInFrets(*sounds[t], event.note, in);
                const auto at = [&](double seconds) {
                    return event.frame + std::llround(seconds * rate);
                };
                if (whole || frets > 0) {
                    event.note.slideIn = whole ? in.step > 0 : picked && !own;
                    now.played = event.note;
                    event.note.slideJoin = whole;
                    // As long as the glide of core::pitchLine() takes.
                    now.arrives = at(std::min(in.length / 2.0, 0.1)) - 1;
                    for (int k = 0; k <= frets && !whole; ++k) {
                        slid.push_back(
                            {.frame = k == 0 ? event.frame
                                             : at(SlideIn::kPicked + (SlideIn::kFret * (k - 1))),
                             .glide = k == 0 ? 0.0f : static_cast<float>(SlideIn::kStep),
                             .cents = static_cast<std::int16_t>(-100 * in.step * (frets - k)),
                             .note = event.note,
                             .kind = EventKind::Pitch});
                    }
                }
            }
            held.insert_or_assign(name, now);
            last.insert_or_assign(string, name);
        }
        std::size_t kept = 0;
        for (std::size_t i = 0; i < events.size(); ++i) {
            if (gone[i] == 0) {
                events[kept++] = events[i];
            }
        }
        events.resize(kept);
        if (!slid.empty()) {
            events.insert(events.end(), slid.begin(), slid.end());
            std::ranges::stable_sort(events, {}, &FrameEvent::frame);
        }
    }
}
} // namespace ghostnote::audio::detail
