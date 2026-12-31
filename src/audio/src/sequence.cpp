// SPDX-License-Identifier: AGPL-3.0-or-later
// The sequencer (ADR-0017): positions are exact whole notes along the play
// order until they are turned into seconds, so notes that meet in the score
// meet in time.
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/duration.hpp>
#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/midi.hpp>
#include <ghostnote/core/mix_changes.hpp>
#include <ghostnote/core/parallel.hpp>
#include <ghostnote/core/performance.hpp>
#include <ghostnote/core/performer.hpp>
#include <ghostnote/core/pitch_line.hpp>
#include <ghostnote/core/playing_style.hpp>
#include <ghostnote/core/signature.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/stray.hpp>
#include <ghostnote/core/tempo.hpp>
#include <ghostnote/core/tempo_map.hpp>

#include "source_layers.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iterator>
#include <limits>
#include <map>
#include <numeric>
#include <optional>
#include <span>
#include <tuple>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

namespace ghostnote::audio {

namespace {

using core::Fraction;

constexpr int kKeys = core::kMidiMax + 1;
// No note: a pitch event that joins none (ADR-0443).
constexpr std::size_t kNoNote = std::numeric_limits<std::size_t>::max();
constexpr std::size_t kParallelNotes = 20'000; // notes from which work goes on several threads
constexpr std::size_t kNotesPerBlock = 8192;   // written notes timed together on one thread
constexpr int kDynamicStep = 16;               // velocity between two dynamics (mf 80, f 96)
constexpr double kClick = 0.05;                // seconds a metronome click is held at most
constexpr int kAccentClick = 100;              // velocity of the first click of a measure
constexpr int kClickVelocity = 80;
constexpr double kPedalStep = 0.005; // seconds at least between two places of a hi-hat's pedal
constexpr double kMeet = 1e-9;       // seconds within which two places of the score are one
constexpr double kUnderGhost = 0.05; // seconds the finger leaving a string is heard, at most

// A hand that repeats a note (ADR-0513): how unevenly where it is slow, in seconds, how much
// softer the second of each two and how unevenly, in velocity.
constexpr double kRepeatStrays = 0.003;
constexpr int kSecondStroke = -3;
constexpr double kRepeatForce = 2.0;
// Seconds a note strays by as it is let go for one on another string or key, and what a note
// must sound into a pedalling to ring with it.
constexpr double kLetsGo = 0.007;
constexpr double kPedalLate = 0.03;
// Seconds from one string of a chord to the next as a hand lets go of them, and how unevenly:
// by ear, about the time a pick takes from string to string.
constexpr double kStringLeft = 0.008;
constexpr double kLeavingStrays = 0.3;
// The seconds of a note that a hand cuts as often as it lifts with care: a shorter one it cuts
// more, and a longer one less.
constexpr double kMiddling = 0.5;
// Seconds that are a moment to a hand: a string of a chord that comes later after it is spread
// by what is written, and a note joined to one that ends earlier before it is struck. More
// than half of the widest chord a player spreads by itself, 21 ms.
constexpr double kMoment = 0.025;
// The velocity from which a player strays in full, mf; softer notes are closer together.
constexpr double kFullForce = 80.0;
// How soon after the note a foot on the sustain pedal goes with it: the two are written on one
// beat, and a note may be played a little early or late.
constexpr double kPedalWithNote = 0.03;

bool earlier(const NoteEvent& a, const NoteEvent& b) {
    if (a.time != b.time) {
        return a.time < b.time;
    }
    if (a.kind != b.kind) {
        return a.kind < b.kind;
    }
    return a.track != b.track ? a.track < b.track : a.note.key < b.note.key;
}

// How a note is struck, as the sounds are told.
NoteStrike strikeOf(const PlayedNote& note) noexcept {
    Stroke attack = note.pick;
    switch (note.bass) {
    case core::BassTechnique::None:
        break;
    case core::BassTechnique::Tap:
    case core::BassTechnique::LeftTap:
        attack = Attack::Tap;
        break;
    case core::BassTechnique::Slap:
        attack = Attack::Slap;
        break;
    case core::BassTechnique::Pop:
        attack = Attack::Pop;
        break;
    }
    NoteStrike strike(note.strikeKey(), note.velocity, note.touch,
                      note.drumArticulation != 0 ? note.kitKey() : note.string, attack,
                      static_cast<int>(note.staff));
    strike.slideIn = note.slideIn;
    strike.slideOut = note.slideOut;
    strike.artificial = note.artificial;
    strike.eased = note.eased;
    strike.written = note.written;
    strike.palm = note.palm;
    strike.sustained = note.sustained;
    if (note.hatPedal >= 0) {
        strike.setHatPedal(note.hatPedal);
    }
    return strike;
}

// Numbers the strikes of a track in turn (ADR-0486), passing over the numbers
// of those still held. Not 0, which names a note by its key alone.
class StrikeIds {
public:
    std::uint16_t take() {
        // Every number held is past what a song can sound: then one is shared.
        for (std::size_t tried = 0; tried < held_.size(); ++tried) {
            ++last_;
            if (last_ != 0 && !held_[last_]) {
                break;
            }
        }
        last_ = std::max<std::uint16_t>(last_, 1);
        held_[last_] = true;
        return last_;
    }
    void giveBack(std::uint16_t id) { held_[id] = false; }

private:
    std::vector<bool> held_ = std::vector<bool>(std::numeric_limits<std::uint16_t>::max() + 1U);
    std::uint16_t last_ = 0;
};

// The note-on and note-off events of one track from its notes (`mine`,
// indices into `notes` in start order): a key struck on a string while it
// sounds there is released first, unless it was struck at that very time, and
// released when its last note ends (`ends`: a struck note's end, or that of the
// last note joined to it; empty when no note is joined). On another string it
// is another note (ADR-0486); the notes on no string share their keys. Notes
// that are not struck have no events. Releases at a time come before attacks.
// Ordered as events() are. `ids` takes the strike each note struck sounds on.
std::vector<NoteEvent> noteEventsOf(const std::vector<PlayedNote>& notes,
                                    std::span<const double> ends, std::span<const std::size_t> mine,
                                    std::size_t track, std::span<std::uint16_t> ids) {
    struct Release {
        double time = 0.0;
        std::uint32_t place = 0; // in places
        std::uint32_t note = 0;
    };
    // A key of one string, or of the notes on no string.
    struct Place {
        int sounding = 0;
        std::uint16_t id = 0; // of its last strike
        double struck = 0.0;
    };
    const auto plays = [](const PlayedNote& note) {
        return note.struck && core::isMidi(note.strikeKey());
    };
    std::size_t strings = 0;
    std::size_t staves = 0;
    for (const std::size_t i : mine) {
        if (notes[i].string > 0) {
            strings = std::max(strings, static_cast<std::size_t>(notes[i].string));
            staves = std::max(staves, std::size_t{notes[i].staff} + 1);
        }
    }
    const auto placeOf = [&](const PlayedNote& note) {
        const std::size_t string = note.string > 0 ? (std::size_t{note.staff} * strings) +
                                                         static_cast<std::size_t>(note.string)
                                                   : 0;
        const int key = note.kitKey() != 0 ? note.kitKey() : note.strikeKey();
        return static_cast<std::uint32_t>((string * core::kMidiValues) +
                                          static_cast<std::size_t>(key));
    };
    std::vector<Place> places((1 + (staves * strings)) * core::kMidiValues);
    std::vector<Release> releases;
    releases.reserve(mine.size());
    for (const std::size_t i : mine) {
        if (plays(notes[i])) {
            releases.push_back({.time = ends.empty() ? notes[i].end : ends[i],
                                .place = placeOf(notes[i]),
                                .note = static_cast<std::uint32_t>(i)});
        }
    }
    std::ranges::sort(releases, [](const Release& a, const Release& b) {
        return a.time != b.time ? a.time < b.time : a.note < b.note;
    });

    std::vector<NoteEvent> events;
    events.reserve(2 * releases.size() + releases.size() / 8);
    StrikeIds strikes;
    const auto letGo = [&](const PlayedNote& note, std::uint16_t id, double time) {
        events.push_back(
            {.time = time,
             .track = static_cast<std::uint32_t>(track),
             .note = {note.strikeKey(), 0, Touch::Normal, std::max<int>(note.string, 0),
                      Attack::Auto, static_cast<int>(note.staff), id},
             .kind = EventKind::NoteOff});
        events.back().note.leaves = note.leaves;
        events.back().note.hushed = note.hushed;
        events.back().note.palm = note.palmed ? core::PalmMute::kWhole : 0;
        strikes.giveBack(id);
    };
    const auto release = [&](const Release& edge) {
        Place& place = places[edge.place];
        if (place.sounding > 0 && --place.sounding == 0) {
            letGo(notes[edge.note], place.id, edge.time);
        }
    };
    std::size_t next = 0;
    for (const std::size_t i : mine) {
        const PlayedNote& note = notes[i];
        if (!plays(note)) {
            continue;
        }
        while (next < releases.size() && releases[next].time <= note.start) {
            release(releases[next++]);
        }
        Place& place = places[placeOf(note)];
        if (place.sounding > 0 && place.struck == note.start) {
            ++place.sounding;
            ids[i] = place.id;
            continue;
        }
        if (place.sounding > 0) {
            letGo(note, place.id, note.start);
        }
        place.id = strikes.take();
        place.struck = note.start;
        ++place.sounding;
        ids[i] = place.id;
        NoteEvent& on = events.emplace_back();
        on = {.time = note.start,
              .track = static_cast<std::uint32_t>(track),
              .note = strikeOf(note),
              .kind = EventKind::NoteOn};
        on.note.id = place.id;
        // The pedal goes a value at a time, as an electronic kit sends it, and no
        // quicker than the ear follows.
        if (const int to = note.hatPedalTo(); to >= 0) {
            const int values = std::abs(to - note.hatPedal);
            const int steps =
                std::min(values, static_cast<int>((note.end - note.start) / kPedalStep));
            NoteEvent moved = on; // a copy: `on` goes as the list grows
            moved.kind = EventKind::Pedal;
            moved.note.velocity = 0;
            for (int s = 1; s <= steps; ++s) {
                moved.time = note.start + ((note.end - note.start) * s / steps);
                moved.note.setHatPedal(note.hatPedal + ((to - note.hatPedal) * s / steps));
                events.push_back(moved);
            }
        }
    }
    while (next < releases.size()) {
        release(releases[next++]);
    }
    // Two strings of one key at one time, in the order they were struck.
    std::ranges::sort(events, [](const NoteEvent& a, const NoteEvent& b) {
        return earlier(a, b) || (!earlier(b, a) && a.note.id < b.note.id);
    });
    return events;
}

// Whether a rig of `track` reads the score lane of `source` (ADR-0427): a
// gate and a wah in its notes mode read the notes (ADR-0431); any block
// reads the lane one of its parameters follows.
bool readsLane(const core::Track& track, core::LaneSource source) {
    return std::ranges::any_of(track.rigs(), [&](const core::Rig& rig) {
        return std::ranges::any_of(rig.blocks, [&](const core::RigBlock& block) {
            return (source == core::LaneSource::Notes &&
                    (block.effect.kind == core::EffectKind::Gate ||
                     (block.effect.kind == core::EffectKind::Wah &&
                      static_cast<core::WahMode>(block.effect.values[core::WahParameter::kMode]) ==
                          core::WahMode::Notes))) ||
                   std::ranges::any_of(block.follows, [&](const core::RigFollow& follow) {
                       return follow.source == source;
                   });
        });
    });
}

// Where the whammy bar's `cents` put its lane (ADR-0410, section 7): 0.5 at
// rest, 0 and 1 at BendCurve::kMaxCents down and up.
double whammyBarValue(double cents) {
    constexpr auto most = static_cast<double>(core::BendCurve::kMaxCents);
    return std::clamp(0.5 + (cents / (2.0 * most)), 0.0, 1.0);
}

// One beat's whammy bar as it is played: over [start, end) in seconds.
struct BarSpan {
    double start = 0.0;
    double end = 0.0;
    const core::BendCurve* curve = nullptr;
};

// The whammy bar lane of one track from the spans of its bars (ADR-0410,
// section 7): at rest from the start, each curve's points in a straight line
// between, at rest again from the end of its beat; a bar that starts before
// the last one ends cuts it there.
std::vector<MixPoint> whammyBarLane(std::vector<BarSpan> spans) {
    std::ranges::stable_sort(spans, {}, &BarSpan::start);
    // At rest from the start of the song.
    std::vector<MixPoint> lane{{.time = 0.0, .value = 0.5, .gradual = false}};
    for (const BarSpan& span : spans) {
        while (!lane.empty() && lane.back().time >= span.start) {
            lane.pop_back();
        }
        const std::vector<core::BendPoint>& points = span.curve->points();
        const double length = span.end - span.start;
        // Each point moves in a straight line to the next (MixPoint), the
        // last held.
        lane.push_back(
            {.time = span.start, .value = whammyBarValue(points.front().cents), .gradual = true});
        for (const core::BendPoint& point : points) {
            const double time = span.start + (length * point.position / 100.0);
            if (time > lane.back().time) {
                lane.push_back(
                    {.time = time, .value = whammyBarValue(point.cents), .gradual = true});
            } else {
                lane.back().value = whammyBarValue(point.cents);
            }
        }
        lane.back().gradual = false;
        if (lane.back().value != 0.5) {
            lane.push_back(
                {.time = std::max(span.end, lane.back().time), .value = 0.5, .gradual = false});
        }
    }
    return lane;
}

// The notes lane of one track from its events (ADR-0427): a point where
// "whether a note sounds, and how hard the latest was struck" changes, one
// for each time at which something does.
std::vector<MixPoint> notesLane(std::span<const NoteEvent> events) {
    std::vector<MixPoint> lane;
    int sounding = 0;
    double value = 0.0;
    for (std::size_t i = 0; i < events.size();) {
        const double time = events[i].time;
        for (; i < events.size() && events[i].time == time; ++i) {
            if (events[i].kind == EventKind::NoteOn) {
                ++sounding;
                value = std::max<int>(events[i].note.velocity, 1) / 127.0;
            } else if (events[i].kind == EventKind::NoteOff) {
                sounding = std::max(sounding - 1, 0);
            }
        }
        const double now = sounding > 0 ? value : 0.0;
        if (now != (lane.empty() ? 0.0 : lane.back().value)) {
            lane.push_back({.time = time, .value = now, .gradual = false});
        }
    }
    return lane;
}

// The wah lane of one track (ADR-0429): 1 from each mark that opens the
// pedal and 0 from each that closes it, in the order the measures are played,
// with the first mark's value from 0 s; a point only where the value changes.
template <typename Seconds>
std::vector<MixPoint> wahLane(const core::Song& song, std::size_t track,
                              std::span<const PlayedMeasure> played, const Seconds& seconds) {
    std::vector<MixPoint> lane;
    for (const PlayedMeasure& measure : played) {
        for (const core::WahMark& mark : song.wahMarks(track, measure.measure)) {
            const double time = measure.start + seconds(measure.measure, mark.start);
            const double value = mark.wah == core::Wah::Open ? 1.0 : 0.0;
            if (lane.empty()) {
                // The first mark's value holds from the start of the song.
                lane.push_back({.time = std::min(time, 0.0), .value = value, .gradual = false});
            } else if (lane.back().time >= time) {
                // Two marks at one place: the later, which may undo the change.
                lane.back().value = value;
                if (lane.size() > 1 && lane[lane.size() - 2].value == value) {
                    lane.pop_back();
                }
            } else if (lane.back().value != value) {
                lane.push_back({.time = time, .value = value, .gradual = false});
            }
        }
    }
    return lane;
}

// A written note once for every time it is played: seconds from the start of
// its measure to its attack and, when it ends in that measure, to its end;
// otherwise where it ends in whole notes from that measure's start. `late` when
// it starts past the end of its measure.
struct Timing {
    double start = 0.0;
    double end = 0.0;
    double spread = 0.0; // seconds a strum takes over its chord, 0 for a plain brush (ADR-0478)
    bool crosses = false;
    bool late = false;
    Fraction endOffset{};
};

// The whole notes the longest voice of written measure `measure` takes.
Fraction filledLength(const core::Song& song, std::size_t measure) {
    Fraction filled;
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        const core::Track& track = song.track(t);
        for (std::size_t s = 0; s < track.staffCount(); ++s) {
            const core::Staff& staff = track.staff(s);
            for (const core::Voice& voice :
                 staff.measure(core::repeatSource(song, staff, measure)).voices) {
                filled = std::max(filled, voice.length());
            }
        }
    }
    return filled;
}

// How a written note is played (ADR-0022).
struct Articulation {
    std::uint8_t drumArticulation = 0;
    core::HatPedal hatPedal{};
    int key = 60;
    int velocity = 80;
    int swell = 0; // what a hairpin adds to it by the note's end
    Touch touch = Touch::Normal;
    std::uint8_t palm = 0; // of a palm mute, in percent (ADR-0523)
    bool staccato = false;
    bool staccatissimo = false; // ADR-0094
    bool tenuto = false;        // with staccato, portato (ADR-0088)
    bool letRing = false;
    bool moves = false; // a bend, whammy bar, slide, hammer-on or vibrato (ADR-0023)
    bool open = false;  // no finger holds its string down as it sounds: open, or a harmonic
    int string = 0;     // 0 when the note has no fret position
    int strum = 0;      // place in the order its chord is strummed (ADR-0025)
    int strummed = 0;   // how many notes that chord has, 0 without a strum
    Fraction tremolo{}; // whole notes between tremolo-picked attacks; 0 for none
    int trill = 0;      // semitones to a trill's other note, struck every `tremolo`
    // The semitones from the note of a mordent's or a turn's quick notes (ADR-0091).
    std::array<int, 3> ornament{};
    std::size_t ornamentNotes = 0;
    const core::NoteEffects* effects = nullptr;
    const core::BeatEffects* beat = nullptr;
    std::size_t measure = 0; // where the note is written: a measure repeat's source (ADR-0211)
    core::NoteVelocity velocityOverride{};
    core::NoteTiming timingOverride{};
    Attack pick = Attack::Auto;
    core::BassTechnique bass = core::BassTechnique::None; // of its beat, graces included
    core::EndMarks end{}; // of the last note tied on, not of `effects` or `beat`
};

// One string as it sounds from a stroke until it is let go.
struct Ringing {
    double start = 0.0;
    double end = 0.0;
    std::size_t note = 0; // the note struck...
    std::size_t last = 0; // ...and the last one joined to it
    std::uint64_t beat = 0;
    bool open = false; // as it ends
    bool palm = false; // the picking hand's palm is on it already
};

// When the palm of the picking hand comes down on `it`, on string `own` of `strings`, or none
// where the fretting finger that leaves it stops it. A finger can only leave a string it holds
// down: an open one, or a harmonic, needs a hand laid on it. Before a rest that hand takes the
// whole chord at once, unless other strings go on. As the music moves to other strings, the edge
// of the hand rests on those thicker than them, and the fretting fingers touch the thinner ones.
std::optional<double> palmComes(const std::map<int, std::vector<Ringing>>& strings, int own,
                                const Ringing& it) {
    constexpr double kSoon = 0.03; // seconds
    constexpr double kRest = 0.08; // less than this between two notes is no rest
    constexpr double kAlike = 0.1; // how much the lengths of the notes of a chord may stray
    if (it.palm) {
        return it.end;
    }
    bool open = it.open;
    bool others = false; // that go on
    int next = 0;        // the thickest string struck next
    double chord = it.end;
    for (const auto& [string, rung] : strings) {
        const auto after = std::ranges::upper_bound(rung, it.end - kSoon, {}, &Ringing::start);
        if (after != rung.end() && after->start < it.end + kRest) {
            next = std::max(next, string);
        }
        if (string == own || after == rung.begin()) {
            continue;
        }
        const Ringing& before = *std::prev(after);
        // Strummed, the strings of a chord end one after another.
        const bool mates = before.beat == it.beat;
        const double longer =
            mates ? (before.end - before.start) - (it.end - it.start) : before.end - it.end;
        const double alike = mates ? kAlike : kSoon;
        if (longer > alike) {
            others = true;
        } else if (longer >= -alike) { // sooner, it was stopped by itself
            open = open || before.open;
            chord = std::min(chord, before.end);
        }
    }
    if (next > 0) {
        return it.open && own > next ? std::optional(it.end) : std::nullopt;
    }
    return open && !others ? std::optional(chord) : std::nullopt;
}

// How long a note of written length `length` sounds: a quarter of it
// staccatissimo (ADR-0094), half of it staccato, three quarters portato
// (ADR-0088), all of it otherwise.
Fraction articulatedLength(const Fraction& length, const Articulation& articulation) {
    if (articulation.staccatissimo) {
        return length / Fraction(4);
    }
    if (!articulation.staccato) {
        return length;
    }
    return articulation.tenuto ? length * Fraction(3, 4) : length / Fraction(2);
}

// The same, less what a breath mark (a sixteenth) or a caesura (an eighth)
// after the note's beat takes off its end, never more than half of it
// (ADR-0095).
Fraction heldLength(const Fraction& length, const Articulation& articulation) {
    const Fraction held = articulatedLength(length, articulation);
    if (articulation.end.breath == core::Breath::None) {
        return held;
    }
    const Fraction cut =
        articulation.end.breath == core::Breath::Caesura ? Fraction(1, 8) : Fraction(1, 16);
    return std::max(held - cut, held / Fraction(2));
}

// Hand-set played length overrides staccato/staccatissimo/tenuto/breath/letRing.
Fraction effectiveLength(const Fraction& length, const Articulation& articulation) {
    return articulation.timingOverride.hasPlayedLength()
               ? articulation.timingOverride.playedLengthWholes()
               : heldLength(length, articulation);
}

// The place of `note` in the order a strum strikes its beat: a downstroke
// from the lowest string up, an upstroke from the highest down. Without fret
// positions, pitch stands in for strings.
int strumPlace(const core::Beat& beat, const core::Note& note, core::Strum strum) {
    const auto lower = [](const core::Note& a, const core::Note& b) {
        if (a.position && b.position) {
            return a.position->string > b.position->string; // string 1 is the highest
        }
        return a.pitch.midiNumber() < b.pitch.midiNumber();
    };
    int place = 0;
    for (const core::Note& other : beat.notes) {
        if (strum == core::Strum::Down ? lower(other, note) : lower(note, other)) {
            ++place;
        }
    }
    return place;
}

using core::PitchPoint;

// A note whose volume moves within its beat (ADR-0478), in seconds.
struct FadedNote {
    std::uint32_t track = 0;
    double start = 0.0;
    double end = 0.0;
    double due = 0.0; // the same as written, before a human touch
    double over = 0.0;
    core::Fade fade = core::Fade::None; // none: a fortepiano's fall
};

// The volume of each track over its faded notes (Sequence::swell()): a note
// that starts before the one before it ends follows that one's. What fades out
// stays out until the track's next attack, so that a sound still dying away
// does not come back.
std::vector<std::vector<MixPoint>> swellsOf(std::vector<FadedNote>& faded, const Sequence& sequence,
                                            std::size_t tracks) {
    constexpr double kLoud = 0.05;  // seconds a fortepiano stays loud
    constexpr double kFall = 0.1;   // seconds it falls in, at most half the note in all
    constexpr double kPiano = 0.55; // of the fader: about 10 dB under
    const std::vector<PlayedNote>& notes = sequence.notes();
    std::vector<std::vector<MixPoint>> swells(tracks);
    std::ranges::stable_sort(faded, {}, &FadedNote::start);
    std::vector<double> until(tracks, -1.0);
    for (FadedNote& note : faded) {
        if (note.due + kMeet < until[note.track] || note.end <= note.start) {
            continue;
        }
        until[note.track] = note.over;
        // The track's next attack: a human touch may strike it a little before this one ends.
        auto next = std::ranges::lower_bound(notes, note.start, {}, &PlayedNote::start);
        while (next != notes.end() &&
               (next->track != note.track || sequence.writtenAt(static_cast<std::size_t>(
                                                 next - notes.begin())) < note.over - kMeet)) {
            ++next;
        }
        if (next != notes.end() && next->start < note.end - kMeet) {
            note.end = std::max(next->start, note.start);
        }
        std::vector<MixPoint>& points = swells[note.track];
        const double length = note.end - note.start;
        double left = 1.0; // where the note leaves the volume
        if (note.fade == core::Fade::None) {
            const double loud = std::min(kLoud, length / 6.0);
            points.push_back({.time = note.start + loud, .value = 1.0, .gradual = true});
            points.push_back(
                {.time = note.start + loud + std::min(kFall, length / 3.0), .value = kPiano});
            left = kPiano;
        } else {
            const bool in = note.fade != core::Fade::Out;
            const bool out = note.fade != core::Fade::In;
            points.push_back({.time = note.start, .value = in ? 0.0 : 1.0, .gradual = true});
            if (in && out) {
                points.push_back(
                    {.time = note.start + (length / 2.0), .value = 1.0, .gradual = true});
            }
            left = out ? 0.0 : 1.0;
            points.push_back({.time = note.end, .value = left});
        }
        if (left < 1.0 && next != notes.end()) {
            points.push_back({.time = std::max(next->start, note.end), .value = 1.0});
        }
    }
    return swells;
}

// When a note's pitch line starts and ends, in seconds.
struct Span {
    double start = 0.0;
    double end = 0.0;
};

// A note of a player with a human touch, as it is written.
struct HeldNote {
    std::size_t first = 0; // its attacks among the played notes
    std::size_t last = 0;
    std::size_t written = 0; // the sounding note it is
    double start = 0.0;
    double end = 0.0;
    double hand = 0.0; // seconds its player's hand comes late
    std::uint64_t seed = 0;
};

// Lets go the notes `held` of `notes`, whose attacks are where they sound (ADR-0513). A hand
// needs a moment before it plays a string or a key again, and a mouth or a bow before any
// note; a slur, a hammer-on and a slide go on until the next, and the rest end about where
// the next one starts, or as late as their own attack came. A length set by hand stays, or
// goes on to the note it reaches when that one is joined to it.
void letGo(std::span<const HeldNote> held, const core::Performer& performer,
           std::span<const Articulation> articulations, double duration,
           std::vector<PlayedNote>& notes, std::vector<Span>& spans) {
    // What starts on each string or key, and in each voice.
    struct Onset {
        double written = 0.0;
        double played = 0.0;
        bool hammered = false;
    };
    constexpr std::uint64_t kVoices = 0x8000; // past the strings and the keys
    const auto line = [](const PlayedNote& note, std::uint64_t staff, std::uint64_t place) {
        return (std::uint64_t{note.track} << 40U) | (staff << 16U) | place;
    };
    const auto ownLine = [&line](const PlayedNote& note) {
        return note.string > 0 ? line(note, note.staff, static_cast<std::uint64_t>(note.string))
                               : line(note, 0, static_cast<std::uint64_t>(kKeys + note.key));
    };
    const auto voiceLine = [&line](const PlayedNote& note) {
        return line(note, note.staff, kVoices + note.voice);
    };
    std::unordered_map<std::uint64_t, std::vector<Onset>> lines;
    for (const HeldNote& note : held) {
        const PlayedNote& first = notes[note.first];
        const core::NoteEffects* const effects = articulations[note.written].effects;
        const Onset onset{.written = note.start,
                          .played = std::min(first.start, note.start + note.hand + kMoment),
                          .hammered = effects != nullptr && effects->legatoFromPrevious};
        lines[ownLine(first)].push_back(onset);
        lines[voiceLine(first)].push_back(onset);
    }
    for (auto& [place, onsets] : lines) {
        std::ranges::sort(
            onsets, {}, [](const Onset& onset) { return std::pair(onset.written, onset.played); });
    }
    // What starts on a line at `time` of the score, null for nothing.
    const auto startAt = [&lines](std::uint64_t place, double time) -> const Onset* {
        const std::vector<Onset>& onsets = lines[place];
        const auto found = std::ranges::lower_bound(onsets, time - kMeet, {}, &Onset::written);
        return found != onsets.end() && found->written <= time + kMeet ? &*found : nullptr;
    };
    // What the string of `note` goes on into before its end or a moment after it, where one of
    // them was moved by hand.
    const auto joined = [&lines, &ownLine](const HeldNote& note, const PlayedNote& first,
                                           bool slides) -> const Onset* {
        const std::vector<Onset>& onsets = lines[ownLine(first)];
        const auto next = std::ranges::upper_bound(onsets, note.start + kMeet, {}, &Onset::written);
        return first.string > 0 && next != onsets.end() && next->written < note.end + kMoment &&
                       (slides || next->hammered)
                   ? &*next
                   : nullptr;
    };
    // The strings a hand lets go at one time, from the highest to the lowest.
    struct Hand {
        int high = 0;
        int low = 0;
        std::uint64_t seed = 0;
    };
    std::map<std::pair<std::uint64_t, std::int64_t>, Hand> hands;
    const auto handOf = [&](const HeldNote& note) -> Hand& {
        const PlayedNote& first = notes[note.first];
        return hands[{line(first, first.staff, 0), std::llround(note.end * 1e6)}];
    };
    for (const HeldNote& note : held) {
        const int string = notes[note.first].string;
        if (string <= 0 || performer.release(note.written).line) {
            continue;
        }
        Hand& hand = handOf(note);
        if (hand.low == 0) {
            hand = {.high = string, .low = string, .seed = note.seed};
        }
        hand.high = std::min(hand.high, string);
        hand.low = std::max(hand.low, string);
    }
    // How long before the last string of its chord that of `note` is left: from the bass up, as
    // the palm rolls over them, or one time in four from the treble down.
    const auto before = [&](const HeldNote& note) {
        const Hand& hand = handOf(note);
        if (hand.low == hand.high) {
            return 0.0;
        }
        const int string = notes[note.first].string;
        const bool up = core::strayed(core::mixed(hand.seed, 4)) > -0.67;
        return (up ? string - hand.high : hand.low - string) * kStringLeft *
               (1.0 + (kLeavingStrays * core::strayed(core::mixed(hand.seed, 5), 2.0)));
    };
    for (const HeldNote& note : held) {
        const Articulation& articulation = articulations[note.written];
        const PlayedNote& first = notes[note.first];
        PlayedNote& last = notes[note.last];
        const core::Release release = performer.release(note.written);
        const core::SlideOut slide = articulation.end.slideOut;
        const bool slides = slide == core::SlideOut::Shift || slide == core::SlideOut::Legato;
        const double length = note.end - note.start;
        const double strays =
            std::min(kLetsGo, length / 20.0) * core::strayed(core::mixed(note.seed, 2), 2.0);
        if (first.string > 0 && !release.line) {
            const double leans =
                std::clamp(std::log2(kMiddling / std::max(length, 0.01)) / 2.0, -1.0, 1.0);
            const double dry =
                0.5 * (leans + core::strayed(core::mixed(handOf(note).seed, 6), 2.0));
            last.leaves =
                static_cast<unsigned>(8 + std::lround(7.0 * std::clamp(dry, -1.0, 1.0))) & 15U;
        }
        const Onset* own = startAt(ownLine(first), note.end);
        if (own == nullptr) {
            own = joined(note, first, slides);
        }
        const bool set = articulation.timingOverride.hasPlayedLength();
        const bool goesOn = own != nullptr && own->written <= note.end + kMeet &&
                            (own->hammered || slide == core::SlideOut::Legato);
        if (set && !goesOn) {
            continue;
        }
        const Onset* const next = own != nullptr ? own : startAt(voiceLine(first), note.end);
        double end = 0.0;
        if (set) {
            end = std::max(last.end, own->played);
        } else if (next == nullptr) {
            end = std::min(note.end + note.hand + strays, std::max(duration, note.end)) -
                  std::min(before(note), length / 5.0);
        } else if (articulation.end.slurred || slides || (own != nullptr && own->hammered)) {
            end = next->played;
        } else if (own != nullptr || release.line) {
            const double gap = static_cast<double>(release.gap) *
                               (1.0 + (0.2 * core::strayed(core::mixed(note.seed, 3), 2.0)));
            end = next->played - std::min(gap + before(note), length / 5.0);
        } else {
            end = next->played + strays - std::min(before(note), length / 5.0);
        }
        const double attacks = static_cast<double>(note.last - note.first + 1);
        last.end = std::max(end, last.start + (length / (4.0 * attacks)));
        for (std::size_t p = note.first; p <= note.last && p < spans.size(); ++p) {
            spans[p].end = last.end;
        }
    }
}

// Keeps the part of `line` from `from` to `to` seconds, timed from `from`:
// each attack of a tremolo-picked note takes its part of the note's line.
void clipLine(std::vector<PitchPoint>& line, double from, double to,
              std::vector<PitchPoint>& part) {
    if (line.empty() || (from <= 0.0 && to >= line.back().time)) {
        return;
    }
    const auto at = [&](double t) { // straight between the points
        const auto next = std::ranges::upper_bound(line, t, {}, &PitchPoint::time);
        if (next == line.begin()) {
            return line.front().cents;
        }
        if (next == line.end()) {
            return line.back().cents;
        }
        const PitchPoint& before = *(next - 1);
        return before.cents +
               ((next->cents - before.cents) * (t - before.time) / (next->time - before.time));
    };
    part.clear();
    part.push_back({.time = 0.0, .cents = at(from)});
    for (const PitchPoint& point : line) {
        if (point.time > from && point.time < to) {
            part.push_back({.time = point.time - from, .cents = point.cents});
        }
    }
    if (to > from) {
        part.push_back({.time = to - from, .cents = at(to)});
    }
    line.swap(part);
}

// The metronome (ADR-0024): a click on every beat of every played measure,
// a high block on the first. A beat is the time signature's pulse, so a
// compound meter clicks its dotted beats. Each click is held kClick seconds,
// or until the next one when that comes sooner.
std::vector<NoteEvent> metronomeEvents(const core::Song& song,
                                       const std::vector<PlayedMeasure>& measures,
                                       const core::TempoMap& tempo, std::size_t track) {
    struct Click {
        double time = 0.0;
        bool accent = false;
    };
    std::vector<Click> clicks;
    for (const PlayedMeasure& measure : measures) {
        const core::TimeSignature& time = song.measureHeader(measure.measure).timeSignature;
        const Fraction pulse = time.pulseLength();
        const Fraction length = time.measureLength();
        bool first = true;
        for (Fraction offset; offset < length; offset += pulse) {
            clicks.push_back(
                {.time = measure.start + tempo.secondsInto(measure.measure, offset.toDouble()),
                 .accent = first});
            first = false;
        }
    }
    std::vector<NoteEvent> events;
    events.reserve(2 * clicks.size());
    for (std::size_t i = 0; i < clicks.size(); ++i) {
        const int key = clicks[i].accent ? kMetronomeAccentKey : kMetronomeKey;
        const double next = i + 1 < clicks.size() ? clicks[i + 1].time : clicks[i].time + kClick;
        events.push_back({.time = clicks[i].time,
                          .track = static_cast<std::uint32_t>(track),
                          .note = {key, clicks[i].accent ? kAccentClick : kClickVelocity},
                          .kind = EventKind::NoteOn});
        events.push_back({.time = std::min(clicks[i].time + kClick, next),
                          .track = static_cast<std::uint32_t>(track),
                          .note = {key, 0},
                          .kind = EventKind::NoteOff});
    }
    return events;
}

// `voice`: the note struck whose voice moves, by its strike.
NoteEvent pitchEvent(double time, std::size_t track, const NoteStrike& voice, double cents,
                     double glide) {
    return {
        .time = time,
        .track = static_cast<std::uint32_t>(track),
        .glide = static_cast<float>(glide),
        .cents = static_cast<std::int16_t>(std::clamp(std::lround(cents), -32767L, 32767L)),
        .note = {voice.key, 0, Touch::Normal, voice.string, Attack::Auto, voice.staff, voice.id},
        .kind = EventKind::Pitch};
}

// A note joined to `voice` (ADR-0070).
NoteEvent legatoEvent(double time, std::size_t track, const NoteStrike& voice, double cents,
                      int velocity) {
    NoteEvent event = pitchEvent(time, track, voice, cents, 0.0);
    event.kind = EventKind::Legato;
    event.note.velocity = static_cast<std::uint8_t>(velocity);
    return event;
}

// The key a harmonic sounds: a partial of the open string (natural) or of
// the fretted note (artificial, pinch, tapped). A semi-harmonic keeps the
// fretted pitch, and so does a node that is not one.
int harmonicKey(const core::Note& note, int key) {
    const core::Harmonic& harmonic = note.effects.harmonic;
    const std::optional<int> semitones =
        core::naturalHarmonicSemitones(static_cast<double>(harmonic.fretTenths) / 10.0);
    int sounding = key;
    switch (harmonic.kind) {
    case core::HarmonicKind::Natural:
        if (note.position && semitones) {
            sounding = key - note.position->fret + *semitones;
        }
        break;
    case core::HarmonicKind::Artificial:
    case core::HarmonicKind::Pinch:
    case core::HarmonicKind::Tapped:
        if (semitones) {
            sounding = key + *semitones;
        }
        break;
    case core::HarmonicKind::None:
    case core::HarmonicKind::Semi:
        break;
    }
    return sounding >= 0 && sounding < kKeys ? sounding : key;
}

Attack attackOf(core::HandStroke stroke) noexcept {
    switch (stroke) {
    case core::HandStroke::Down:
        return Attack::Down;
    case core::HandStroke::Up:
        return Attack::Up;
    case core::HandStroke::Thumb:
    case core::HandStroke::Index:
    case core::HandStroke::Ring:
        return Attack::Finger;
    case core::HandStroke::Middle:
        return Attack::Middle;
    case core::HandStroke::Slap:
        return Attack::Slap;
    case core::HandStroke::Pop:
        return Attack::Pop;
    case core::HandStroke::None:
        break;
    }
    return Attack::Auto;
}
Attack attackOf(core::DrumPlace place) noexcept {
    switch (place) {
    case core::DrumPlace::Edge:
        return Attack::HatEdge;
    case core::DrumPlace::Rim:
        return Attack::Rimshot;
    case core::DrumPlace::OffCentre:
        return Attack::OffCentre;
    case core::DrumPlace::Own:
        break;
    }
    return Attack::Auto;
}

// A velocity that strays by `change`, by less where it is soft. The samples of a fretted
// instrument answer the hardest stroke with an accent: a note does not become one by chance,
// nor stops being one.
int strayedVelocity(int velocity, int change, bool fretted) noexcept {
    const int strays = static_cast<int>(std::lround(change * std::min(1.0, velocity / kFullForce)));
    if (!fretted) {
        return core::clampVelocity(velocity + strays);
    }
    return velocity == core::kMidiMax ? velocity
                                      : std::clamp(velocity + strays, 1, core::kMidiMax - 1);
}

Articulation articulationOf(const core::Song& song, const core::PlayedStrokes& strokes,
                            const core::SoundingNote& sounding) {
    const core::Track& track = song.track(sounding.track);
    const core::Beat& beat = core::beatOf(song, sounding);
    const core::Note& note = core::noteOf(song, sounding);
    // A grace note (ADR-0079) has none of its beat's strum, tremolo or whammy.
    static const core::BeatEffects kGraceBeat{};
    const core::BeatEffects& beatEffects = sounding.grace == 0 ? beat.effects : kGraceBeat;
    const core::NoteEffects& effects = note.effects;
    // Most notes have none tied on: no chain to walk for what ends them.
    const bool tiedOn = !beat.graces.empty() || sounding.length > beat.duration.length();
    Articulation result{
        .key = sounding.key,
        .velocity = sounding.velocity,
        .swell = sounding.swell,
        .staccato = effects.staccato,
        .staccatissimo = effects.staccatissimo,
        .tenuto = effects.tenuto,
        .letRing = effects.letRing && !effects.timing.hasPlayedLength(),
        .open = note.position &&
                (note.position->fret == 0 || effects.harmonic.kind == core::HarmonicKind::Natural),
        .string = note.position ? note.position->string : 0,
        .effects = &effects,
        .beat = &beatEffects,
        .measure = core::repeatSource(song, track.staff(sounding.staff), sounding.measure),
        .velocityOverride = effects.velocity,
        .timingOverride = effects.timing,
        .pick = Attack::Auto,
        .bass = beat.effects.bassTechnique,
        .end = tiedOn ? core::endMarksOf(song, sounding)
                      : core::EndMarks{.slideOut = effects.slideOut,
                                       .breath = beatEffects.breath,
                                       .slurred = beatEffects.slur}};
    result.pick = attackOf(
        core::strokeOf(beatEffects, effects, strokes.of(sounding, result.measure, result.string)));
    if (effects.accent == core::Accent::Accent) {
        result.velocity += kDynamicStep;
    } else if (effects.accent == core::Accent::Marcato) {
        result.velocity += 2 * kDynamicStep;
    }
    // A stress over the beat (ADR-0478): sf between an accent and a marcato,
    // sfz a marcato, fp a loud attack that fadesOf() lets fall.
    if (beatEffects.stress != core::Stress::None) {
        result.velocity +=
            beatEffects.stress == core::Stress::Sforzato ? 2 * kDynamicStep : 3 * kDynamicStep / 2;
    }
    if (beatEffects.bassTechnique == core::BassTechnique::LeftTap || beatEffects.buzzRoll) {
        result.velocity -= kDynamicStep; // nothing picked, or strokes that bounce
    }
    if (effects.ghost) {
        result.velocity -= 2 * kDynamicStep;
    }
    result.velocity = core::clampVelocity(result.velocity);
    if (effects.velocity.mode == core::VelocityMode::Offset) {
        result.velocity = core::clampVelocity(result.velocity + effects.velocity.value);
    } else if (effects.velocity.mode == core::VelocityMode::Value) {
        result.velocity = core::clampVelocity(effects.velocity.value);
        result.swell = 0;
    }
    if (beatEffects.tremoloPicking) {
        result.tremolo = core::Duration(*beatEffects.tremoloPicking).length();
    } else if (beatEffects.buzzRoll) {
        result.tremolo = Fraction(1, 64);
    }
    if (track.instrument().kind == core::InstrumentKind::Percussion) {
        result.bass = core::BassTechnique::None;
        // A key of the kit's own is one even with no stroke said for it.
        result.drumArticulation = note.drumArticulation == 0 && core::drumKitKey(result.key)
                                      ? static_cast<std::uint8_t>(result.key)
                                      : note.drumArticulation;
        if (effects.hatPedal.isSet() && core::drumOnPedal(core::drumId(note))) {
            result.hatPedal = effects.hatPedal;
            result.drumArticulation = static_cast<std::uint8_t>(core::drumId(note));
        }
        return result; // keys are drums: no partials, no touches, no strings to strum
    }
    if (beatEffects.strum != core::Strum::None) {
        result.strum = strumPlace(beat, note, beatEffects.strum);
        result.strummed = static_cast<int>(beat.notes.size());
    }
    // A trill alternates with its other note at its own speed (ADR-0090).
    if (effects.trill.isTrill()) {
        result.trill = effects.trill.semitones;
        result.tremolo = core::Duration(effects.trill.speed).length();
    } else if (const core::OrnamentSteps steps = core::ornamentSteps(effects.ornament);
               steps.count > 0) {
        // A mordent or a turn starts with quick notes on the steps of the key
        // next to it (ADR-0091).
        const core::KeySignature& key = song.measureHeader(sounding.measure).keySignature;
        const int up = core::semitonesToNextStep(note.pitch, key);
        const int down = core::semitonesToPreviousStep(note.pitch, key);
        for (std::size_t i = 0; i < steps.count; ++i) {
            result.ornament[i] = steps.steps[i] > 0 ? up : (steps.steps[i] < 0 ? -down : 0);
        }
        result.ornamentNotes = steps.count;
    }
    result.key = harmonicKey(note, sounding.key);
    result.moves = !effects.bend.isEmpty() || !beatEffects.whammyBar.isEmpty() ||
                   effects.slideIn != core::SlideIn::None ||
                   result.end.slideOut != core::SlideOut::None || effects.legatoFromPrevious ||
                   effects.vibrato != core::Vibrato::None ||
                   beatEffects.barVibrato != core::Vibrato::None;
    if (effects.deadNote || beatEffects.pickScrape != core::PickScrape::None) {
        result.touch = Touch::Dead;
    } else if (effects.harmonic.kind != core::HarmonicKind::None) {
        result.touch = Touch::Harmonic;
    } else if (effects.palmMute) {
        result.touch = Touch::PalmMute;
        result.palm = effects.palmMute.percent;
    }
    return result;
}

// The sustain pedal (ADR-0092): a note whose sound reaches into a pedalling of
// its track rings until the pedal comes up; never shorter. A pedalling goes on
// into the next played measure only where that is the next written one: where
// a repeat or a jump goes back, the pedal comes up and goes down again. A note
// struck with it down says so, for a library recorded that way too (ADR-0516).
void sustain(const core::Song& song, const core::TempoMap& tempo,
             std::span<const PlayedMeasure> played, std::vector<PlayedNote>& notes) {
    struct Pedalling {
        double start = 0.0;
        double end = 0.0;
    };
    const std::size_t measureCount = song.measureCount();
    const std::size_t trackCount = song.trackCount();
    std::vector<std::vector<Pedalling>> pedallings(trackCount);
    // Reading every beat for its pedal is most of the work, even for a song
    // without any: one track per core.
    const auto pedalsOf = [&](std::size_t t) {
        std::vector<std::vector<core::PedalSpan>> written; // by measure, when any
        for (std::size_t m = 0; m < measureCount; ++m) {
            if (std::vector<core::PedalSpan> spans = song.pedalSpans(t, m); !spans.empty()) {
                written.resize(measureCount);
                written[m] = std::move(spans);
            }
        }
        if (written.empty()) {
            return;
        }
        std::vector<Pedalling>& spans = pedallings[t];
        const PlayedMeasure* before = nullptr;
        for (const PlayedMeasure& measure : played) {
            const bool follows = before != nullptr && before->measure + 1 == measure.measure;
            const auto at = [&](const Fraction& offset) {
                return measure.start +
                       tempo.secondsInto(
                           measure.measure,
                           core::playedOffset(song, measure.measure, offset).toDouble());
            };
            for (const core::PedalSpan& span : written[measure.measure]) {
                const Pedalling pedalling{.start = at(span.start), .end = at(span.end)};
                if (!span.change && !spans.empty() && spans.back().end + kMeet >= pedalling.start &&
                    (follows || !span.start.isZero())) {
                    spans.back().end = std::max(spans.back().end, pedalling.end);
                } else {
                    spans.push_back(pedalling);
                }
            }
            before = &measure;
        }
    };
    core::forEachIndex(0, trackCount, core::threadsFor(0, notes.size(), kParallelNotes, trackCount),
                       pedalsOf);
    if (std::ranges::all_of(pedallings, [](const auto& spans) { return spans.empty(); })) {
        return;
    }
    for (PlayedNote& note : notes) {
        const std::vector<Pedalling>& spans = pedallings[note.track];
        // The last pedalling to go down before the note ends. A person lets a chord go a
        // little after the pedal that takes the next one is down.
        const core::Track& track = song.track(note.track);
        const double late = track.humanTouch() && core::hasPlayer(track.instrument())
                                ? std::min(kPedalLate, (note.end - note.start) / 2.0)
                                : 0.0;
        const auto after = std::ranges::lower_bound(spans, note.end - late, {}, &Pedalling::start);
        if (after != spans.begin() && std::prev(after)->end > note.start) {
            note.end = std::max(note.end, std::prev(after)->end);
        }
        const double foot = note.start + kPedalWithNote;
        const auto later = std::ranges::upper_bound(spans, foot, {}, &Pedalling::start);
        note.sustained = later != spans.begin() && std::prev(later)->end > foot;
    }
}

// One change of rig as played: when, to which rig, and its snapshot.
struct PlayedRigChange {
    double time = 0.0;
    core::RigId rig = 0;
    std::optional<std::uint8_t> snapshot{};
};

// A list of changes during the song as points, every time their measure is
// played, of `parameter` only.
template <class SecondsInto>
std::vector<MixPoint> pointsOf(const std::vector<core::EffectChange>& list, std::size_t parameter,
                               std::span<const std::size_t> order,
                               std::span<const PlayedMeasure> measures,
                               const SecondsInto& secondsInto) {
    std::vector<MixPoint> points;
    core::forEachPlayedChange(
        std::span<const core::EffectChange>(list), order,
        [&](std::size_t k, const core::EffectChange& change) {
            if (change.parameter != parameter) {
                return;
            }
            const PlayedMeasure& played = measures[k];
            points.push_back({.time = played.start + secondsInto(played.measure, change.offset),
                              .value = change.value,
                              .gradual = change.gradual});
        });
    return points;
}

// Whether a lane is on a gradual stretch at `seconds`: the point it last
// passed is gradual and there is one to go on to.
bool gradualAt(std::span<const MixPoint> points, double seconds) noexcept {
    const auto after = std::ranges::upper_bound(points, seconds, {}, &MixPoint::time);
    return after != points.begin() && after != points.end() && std::prev(after)->gradual;
}

// How the blocks of `rig` move as the song is played (ADR-0410, section 2):
// a lane for each parameter that has changes of its own, is driven by a
// macro or holds a value in a snapshot, and for each block a snapshot
// switches, worked out at every moment one of them moves: core::rigValue()
// there. Those that stand still at the rig's own values have none.
template <class SecondsInto>
std::vector<RigMotionLane>
rigMotionOf(const core::Rig& rig, std::span<const PlayedRigChange> changes,
            std::span<const std::size_t> order, std::span<const PlayedMeasure> measures,
            const SecondsInto& secondsInto) {
    if (rig.macros.empty() && rig.snapshots.empty() &&
        std::ranges::all_of(
            rig.blocks, [](const core::RigBlock& block) { return block.effect.changes.empty(); })) {
        return {};
    }
    // The lanes written in the score: a block's parameters', a macro's.
    struct Lane {
        core::RigBlockId block = 0;
        std::size_t parameter = 0;
        std::vector<MixPoint> points{};
    };
    std::vector<Lane> blockLanes;
    for (const core::RigBlock& block : rig.blocks) {
        std::vector<std::size_t> parameters;
        for (const core::EffectChange& change : block.effect.changes) {
            if (!std::ranges::contains(parameters, change.parameter)) {
                parameters.push_back(change.parameter);
            }
        }
        for (const std::size_t parameter : parameters) {
            blockLanes.push_back({.block = block.id,
                                  .parameter = parameter,
                                  .points = pointsOf(block.effect.changes, parameter, order,
                                                     measures, secondsInto)});
        }
    }
    std::vector<Lane> macroLanes; // `parameter` is the macro's slot
    for (const core::RigMacro& macro : rig.macros) {
        if (!macro.changes.empty()) {
            macroLanes.push_back(
                {.parameter = macro.slot,
                 .points = pointsOf(macro.changes, 0, order, measures, secondsInto)});
        }
    }
    // The moments something may move: the start, each change to this rig and
    // each point of a lane.
    std::vector<double> moments{0.0};
    for (const PlayedRigChange& change : changes) {
        if (change.rig == rig.id) {
            moments.push_back(change.time);
        }
    }
    for (const std::vector<Lane>* lanes : {&blockLanes, &macroLanes}) {
        for (const Lane& lane : *lanes) {
            for (const MixPoint& point : lane.points) {
                moments.push_back(point.time);
            }
        }
    }
    std::ranges::sort(moments);
    moments.erase(std::ranges::unique(moments).begin(), moments.end());
    // What each moment says: the snapshot of the last change to this rig
    // there, and the value of each lane that has begun.
    struct Moment {
        double time = 0.0;
        core::RigMoment says{};
        std::vector<core::RigLaneValue> lanes{};
        std::vector<core::RigMacroLaneValue> macros{};
    };
    std::vector<Moment> said;
    said.reserve(moments.size());
    for (const double time : moments) {
        Moment moment{.time = time};
        for (const PlayedRigChange& change : changes) {
            if (change.rig == rig.id && change.time <= time) {
                moment.says.snapshot = change.snapshot;
            }
        }
        for (const Lane& lane : blockLanes) {
            if (!lane.points.empty() && time >= lane.points.front().time) {
                moment.lanes.push_back({.block = lane.block,
                                        .parameter = lane.parameter,
                                        .value = mixValueAt(lane.points, time, 0.0)});
            }
        }
        for (const Lane& lane : macroLanes) {
            if (!lane.points.empty() && time >= lane.points.front().time) {
                moment.macros.push_back({.macro = static_cast<std::uint8_t>(lane.parameter),
                                         .value = mixValueAt(lane.points, time, 0.0)});
            }
        }
        said.push_back(std::move(moment));
    }
    for (Moment& moment : said) {
        moment.says.lanes = moment.lanes;
        moment.says.macroLanes = moment.macros;
    }
    // The parameters that may move: those with a lane, those a macro drives,
    // those a snapshot holds.
    std::vector<std::pair<core::RigBlockId, std::size_t>> candidates;
    const auto candidate = [&](core::RigBlockId block, std::size_t parameter) {
        const std::pair<core::RigBlockId, std::size_t> key{block, parameter};
        if (!std::ranges::contains(candidates, key)) {
            candidates.push_back(key);
        }
    };
    for (const Lane& lane : blockLanes) {
        candidate(lane.block, lane.parameter);
    }
    for (const core::RigMacro& macro : rig.macros) {
        for (const core::MacroTarget& target : macro.targets) {
            candidate(target.block, target.parameter);
        }
    }
    for (const core::RigSnapshot& snapshot : rig.snapshots) {
        for (const core::SnapshotValue& value : snapshot.values) {
            candidate(value.block, value.parameter);
        }
    }
    std::ranges::sort(candidates);
    std::vector<RigMotionLane> out;
    for (const auto& [id, parameter] : candidates) {
        const std::optional<std::size_t> index = rig.indexOf(id);
        if (!index) {
            continue;
        }
        const double standing = core::rigValue(rig, *index, parameter);
        const core::MacroDriver driver = core::macroDriving(rig, id, parameter);
        RigMotionLane lane{.block = id, .parameter = parameter};
        bool moves = false;
        for (const Moment& moment : said) {
            const double value = core::rigValue(rig, *index, parameter, moment.says);
            // Gradual where the lane that gives the value is: the macro's
            // when a macro drives it, else its own.
            bool gradual = false;
            if (driver.macro != nullptr) {
                const auto own =
                    std::ranges::find(macroLanes, driver.macro->slot, &Lane::parameter);
                gradual = own != macroLanes.end() && !own->points.empty() &&
                          moment.time >= own->points.front().time &&
                          gradualAt(own->points, moment.time);
            } else {
                for (const Lane& own : blockLanes) {
                    if (own.block == id && own.parameter == parameter && !own.points.empty() &&
                        moment.time >= own.points.front().time) {
                        gradual = gradualAt(own.points, moment.time);
                    }
                }
            }
            moves = moves || value != standing || gradual;
            // A point that says what the one before says is left out.
            if (!lane.points.empty() && lane.points.back().value == value &&
                !lane.points.back().gradual && !gradual) {
                continue;
            }
            lane.points.push_back({.time = moment.time, .value = value, .gradual = gradual});
        }
        if (moves) {
            out.push_back(std::move(lane));
        }
    }
    // The blocks a snapshot switches: 1 while bypassed.
    std::vector<core::RigBlockId> switched;
    for (const core::RigSnapshot& snapshot : rig.snapshots) {
        for (const core::SnapshotSwitch& entry : snapshot.switches) {
            if (!std::ranges::contains(switched, entry.block)) {
                switched.push_back(entry.block);
            }
        }
    }
    std::ranges::sort(switched);
    for (const core::RigBlockId id : switched) {
        const std::optional<std::size_t> index = rig.indexOf(id);
        if (!index) {
            continue;
        }
        const bool standing = core::rigBypassed(rig, *index);
        RigMotionLane lane{.block = id, .parameter = kBypassLane};
        bool moves = false;
        for (const Moment& moment : said) {
            const bool off = core::rigBypassed(rig, *index, {.snapshot = moment.says.snapshot});
            moves = moves || off != standing;
            const double value = off ? 1.0 : 0.0;
            if (lane.points.empty() || lane.points.back().value != value) {
                lane.points.push_back({.time = moment.time, .value = value});
            }
        }
        if (moves) {
            out.push_back(std::move(lane));
        }
    }
    std::ranges::sort(out, [](const RigMotionLane& a, const RigMotionLane& b) {
        return std::tie(a.block, a.parameter) < std::tie(b.block, b.parameter);
    });
    return out;
}

} // namespace

Sequence::Sequence(const core::Song& song, SequenceOptions options)
    : speed_(std::isnan(options.speed) ? 1.0 : std::clamp(options.speed, kMinSpeed, kMaxSpeed)),
      tempo_(song, speed_), metronome_(options.metronome), metronomeTrack_(song.trackCount()) {
    const std::size_t count = song.measureCount();
    const core::TempoMap& tempo = tempo_;
    std::vector<Fraction> lengths;
    std::vector<Fraction> written; // where each written measure starts
    lengths.reserve(count);
    written.reserve(count);
    written_.reserve(count);
    Fraction position;
    for (std::size_t m = 0; m < count; ++m) {
        lengths.push_back(song.measureHeader(m).timeSignature.measureLength());
        written.push_back(position);
        written_.push_back(
            {.length = lengths.back().toDouble(), .places = core::playedPlaces(song, m)});
        position += lengths.back();
    }
    // Seconds from the start of measure m to `offset` whole notes into it,
    // played with its triplet feel (ADR-0104).
    const auto secondsInto = [&](std::size_t m, const Fraction& offset) {
        return tempo.secondsInto(m, core::playedOffset(song, m, offset).toDouble());
    };
    // The same for a place in the voice of `note`, whose tuplets do not swing.
    const auto noteSecondsInto = [&](const core::SoundingNote& note, std::size_t m,
                                     const Fraction& offset) {
        return tempo.secondsInto(m, core::playedOffset(song, note, m, offset).toDouble());
    };

    // The measures as played.
    const std::vector<std::size_t> order = song.playOrder();
    measures_.reserve(order.size());
    duration_ =
        tempo.forEachPlayedMeasure(song, order, [&](std::size_t m, double start, double end) {
            measures_.push_back(PlayedMeasure{.measure = m, .start = start, .end = end});
        });
    if (measures_.empty()) {
        return;
    }

    // Each track's mix changes every time their measure is played (ADR-0191),
    // timed as notes are.
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        if (song.track(t).mixChanges().empty()) {
            continue;
        }
        static_assert(std::to_underlying(core::MixParameter::DelaySend) + 1 ==
                      std::tuple_size_v<decltype(mixPoints_)::value_type>);
        mixPoints_.resize(song.trackCount());
        core::forEachPlayed(
            song.track(t), order, [&](std::size_t k, const core::MixChange& change) {
                const PlayedMeasure& played = measures_[k];
                mixPoints_[t][std::to_underlying(change.parameter)].push_back(
                    {.time = played.start + secondsInto(played.measure, change.offset),
                     .value = change.value,
                     .gradual = change.gradual});
            });
    }

    // Bowed strings plucked from a mark on, or bowed again (ADR-0478): the
    // program of plucked strings in the place of the track's own meanwhile.
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        const core::Instrument& instrument = song.track(t).instrument();
        if (!core::isBowed(instrument)) {
            continue;
        }
        std::vector<std::pair<double, bool>> marks; // whether plucked, from each time on
        for (const PlayedMeasure& played : measures_) {
            for (const core::PizzicatoMark& mark : song.pizzicatoMarks(t, played.measure)) {
                marks.emplace_back(played.start + secondsInto(played.measure, mark.start),
                                   mark.pizzicato == core::Pizzicato::Pizzicato);
            }
        }
        if (marks.empty()) {
            continue;
        }
        mixPoints_.resize(song.trackCount());
        std::vector<MixPoint>& programs =
            mixPoints_[t][std::to_underlying(core::MixParameter::Program)];
        const std::vector<MixPoint> own = std::exchange(programs, {});
        double program = instrument.midiProgram;
        double sounding = program;
        bool plucked = false;
        for (std::size_t i = 0, j = 0; i < own.size() || j < marks.size();) {
            const double time = std::min(i < own.size() ? own[i].time : marks[j].first,
                                         j < marks.size() ? marks[j].first : own[i].time);
            for (; i < own.size() && own[i].time <= time; ++i) {
                program = own[i].value;
            }
            for (; j < marks.size() && marks[j].first <= time; ++j) {
                plucked = marks[j].second;
            }
            const double now = plucked ? core::kPizzicatoProgram : program;
            if (now != sounding) {
                programs.push_back({.time = time, .value = now});
                sounding = now;
            }
        }
    }

    // Each track's rig changes every time their measure is played (ADR-0410,
    // section 5), timed as mix changes are: the rig in force from each
    // time, then a lane into each rig the track plays.
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        const core::Track& track = song.track(t);
        if (track.rigChanges().empty() || track.rigs().empty()) {
            continue;
        }
        std::vector<std::pair<double, core::RigId>> inForce{{0.0, track.rigs().front().id}};
        core::forEachPlayedChange(std::span<const core::RigChange>(track.rigChanges()), order,
                                  [&](std::size_t k, const core::RigChange& change) {
                                      const PlayedMeasure& played = measures_[k];
                                      const double time =
                                          played.start + secondsInto(played.measure, change.offset);
                                      if (time <= inForce.back().first) {
                                          // At the very start: the track starts on it.
                                          inForce.back().second = change.rig;
                                      } else if (change.rig != inForce.back().second) {
                                          inForce.emplace_back(time, change.rig);
                                      }
                                  });
        rigLanes_.resize(song.trackCount());
        for (const std::size_t r : core::usedRigs(track.rigs(), track.rigChanges())) {
            RigLane lane{.rig = track.rigs()[r].id};
            for (const auto& [time, rig] : inForce) {
                const double value = rig == lane.rig ? 1.0 : 0.0;
                if (lane.points.empty() || lane.points.back().value != value) {
                    lane.points.push_back({.time = time, .value = value});
                }
            }
            rigLanes_[t].push_back(std::move(lane));
        }
    }

    // Each rig's motion (ADR-0410, section 2): what core::rigValue() answers
    // for each parameter and bypass flag that does not stand still, worked
    // out at every moment something moves.
    std::vector<std::vector<double>> changedAt(song.trackCount()); // when a track's sound changes
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        const core::Track& track = song.track(t);
        if (track.rigs().empty()) {
            continue;
        }
        // The rig changes as played, each with its time.
        std::vector<PlayedRigChange> changes;
        core::forEachPlayedChange(
            std::span<const core::RigChange>(track.rigChanges()), order,
            [&](std::size_t k, const core::RigChange& change) {
                const PlayedMeasure& played = measures_[k];
                changes.push_back(
                    {.time = played.start + secondsInto(played.measure, change.offset),
                     .rig = change.rig,
                     .snapshot = change.snapshot});
                changedAt[t].push_back(changes.back().time);
            });
        for (const std::size_t r : core::usedRigs(track.rigs(), track.rigChanges())) {
            std::vector<RigMotionLane> lanes =
                rigMotionOf(track.rigs()[r], changes, order, measures_, secondsInto);
            if (lanes.empty()) {
                continue;
            }
            // The blocks made at the source are not run in the chain: their
            // lanes are kept apart, for the track's sound.
            const core::Rig& rig = track.rigs()[r];
            const auto atSource = [&rig](const RigMotionLane& lane) {
                const core::RigBlock* block = rig.find(lane.block);
                return block != nullptr && core::madeAtSource(block->effect.kind);
            };
            const auto split = std::ranges::stable_partition(lanes, std::not_fn(atSource));
            std::vector<RigMotionLane> source(std::make_move_iterator(split.begin()),
                                              std::make_move_iterator(split.end()));
            lanes.erase(split.begin(), split.end());
            rigMotion_.resize(song.trackCount());
            rigMotion_[t].push_back(
                {.rig = rig.id, .lanes = std::move(lanes), .source = std::move(source)});
        }
    }

    // Each effect's changes every time their measure is played (ADR-0342),
    // timed as mix changes are, a lane for each parameter.
    const auto lanesOf = [&](const std::vector<core::Effect>& chain) {
        std::vector<EffectLane> lanes;
        for (std::size_t e = 0; e < chain.size(); ++e) {
            const std::size_t first = lanes.size();
            core::forEachPlayedChange(
                std::span<const core::EffectChange>(chain[e].changes), order,
                [&](std::size_t k, const core::EffectChange& change) {
                    const auto own =
                        std::ranges::find(lanes.begin() + static_cast<std::ptrdiff_t>(first),
                                          lanes.end(), change.parameter, &EffectLane::parameter);
                    EffectLane& lane = own != lanes.end()
                                           ? *own
                                           : lanes.emplace_back(EffectLane{
                                                 .effect = e, .parameter = change.parameter});
                    const PlayedMeasure& played = measures_[k];
                    lane.points.push_back(
                        {.time = played.start + secondsInto(played.measure, change.offset),
                         .value = change.value,
                         .gradual = change.gradual});
                });
            std::sort(
                lanes.begin() + static_cast<std::ptrdiff_t>(first), lanes.end(),
                [](const EffectLane& a, const EffectLane& b) { return a.parameter < b.parameter; });
        }
        return lanes;
    };
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        std::vector<EffectLane> lanes = lanesOf(song.track(t).effects());
        if (!lanes.empty()) {
            trackLanes_.resize(song.trackCount());
            trackLanes_[t] = std::move(lanes);
        }
    }
    for (std::size_t b = 0; b < busLanes_.size(); ++b) {
        busLanes_[b] = lanesOf(song.effects(core::ChainPlace::ofBus(static_cast<core::Bus>(b))));
    }

    // Where every played measure's tempi start and how it is counted, for
    // count-ins.
    pulses_.reserve(measures_.size());
    tempi_.reserve(measures_.size());
    for (const PlayedMeasure& measure : measures_) {
        const core::TimeSignature& time = song.measureHeader(measure.measure).timeSignature;
        const Fraction beats = time.measureLength() / time.pulseLength();
        pulses_.push_back({.length = time.pulseLength().toDouble(),
                           .count = static_cast<int>((beats.numerator() + beats.denominator() - 1) /
                                                     beats.denominator())});
        // A count-in keeps the written tempo, also where a fermata holds.
        for (const core::TempoMap::Segment& segment : tempo.segments(measure.measure)) {
            tempi_.push_back({.time = measure.start + segment.seconds,
                              .perWhole = 1.0 / (segment.speed * segment.stretch)});
        }
    }

    // Every written note articulated and timed once in its measure. By measure,
    // which is the order they come in unless one holds notes past its end.
    std::vector<core::SoundingNote> sounding = core::soundingNotes(song);
    if (!std::ranges::is_sorted(sounding, {}, &core::SoundingNote::measure)) {
        std::ranges::stable_sort(sounding, {}, &core::SoundingNote::measure);
    }
    std::vector<Timing> timings(sounding.size());
    std::vector<Articulation> articulations(sounding.size());
    const core::PlayedStrokes strokes(song);
    const core::Performer performer(song, tempo, strokes, sounding, written);
    const std::size_t blocks = (sounding.size() + kNotesPerBlock - 1) / kNotesPerBlock;
    core::forEachIndex(
        0, blocks, core::threadsFor(0, sounding.size(), kParallelNotes, blocks),
        [&](std::size_t block) {
            const std::size_t last = std::min(sounding.size(), (block + 1) * kNotesPerBlock);
            for (std::size_t i = block * kNotesPerBlock; i < last; ++i) {
                const core::SoundingNote& note = sounding[i];
                const Articulation& art = articulations[i] = articulationOf(song, strokes, note);
                if (!art.timingOverride.isCustom()) [[likely]] {
                    const Fraction offset = note.start - written[note.measure];
                    const Fraction end = offset + heldLength(note.length, art);
                    Timing& timing = timings[i];
                    timing.start = noteSecondsInto(note, note.measure, offset);
                    timing.late = offset > lengths[note.measure];
                    timing.crosses = end > lengths[note.measure];
                    if (timing.crosses) {
                        timing.endOffset = end;
                    } else {
                        timing.end = noteSecondsInto(note, note.measure, end);
                    }
                }
                const int ticks =
                    art.strummed > 1 ? art.beat->strumTiming.ticksOf(art.beat->strumStyle) : 0;
                if (ticks > 0) {
                    const Fraction offset = note.start - written[note.measure];
                    timings[i].spread =
                        noteSecondsInto(note, note.measure,
                                        offset +
                                            Fraction(ticks, core::NoteTiming::kTicksPerWhole)) -
                        noteSecondsInto(note, note.measure, offset);
                }
            }
        });
    // When a place in the voice of `note`, `into` whole notes from the start of
    // played measure k, is played: past that measure's end, as far into the
    // measures played after it, the last one going on past its end.
    const auto timeAfter = [&](const core::SoundingNote& note, std::size_t k, Fraction into) {
        while (k + 1 < measures_.size() && into > lengths[measures_[k].measure]) {
            into -= lengths[measures_[k].measure];
            ++k;
        }
        return measures_[k].start + noteSecondsInto(note, measures_[k].measure, into);
    };
    // Where the furthest of what the played measures hold ends, each past its own
    // end when it holds too much. Looked for only once a note is let go after
    // the last measure, which is rare.
    std::optional<double> overflowEnd;
    const auto lastOverflow = [&]() -> double {
        if (!overflowEnd) {
            std::vector<Fraction> filled;
            filled.reserve(count);
            for (std::size_t m = 0; m < count; ++m) {
                filled.push_back(filledLength(song, m));
            }
            overflowEnd = duration_;
            for (std::size_t k = 0; k < measures_.size(); ++k) {
                Fraction into = filled[measures_[k].measure];
                std::size_t ends = k;
                while (ends + 1 < measures_.size() && into > lengths[measures_[ends].measure]) {
                    into -= lengths[measures_[ends].measure];
                    ++ends;
                }
                const std::size_t m = measures_[ends].measure;
                if (ends + 1 == measures_.size() && into > lengths[m]) {
                    overflowEnd = std::max(*overflowEnd, measures_[ends].start +
                                                             tempo.secondsInto(m, into.toDouble()));
                }
            }
        }
        return *overflowEnd;
    };

    // The notes of every played measure.
    std::vector<std::size_t> firstOf(count + 1);
    for (std::size_t m = 0; m <= count; ++m) {
        firstOf[m] = static_cast<std::size_t>(
            std::ranges::lower_bound(sounding, m, {}, &core::SoundingNote::measure) -
            sounding.begin());
    }
    std::size_t played = 0;
    for (const PlayedMeasure& measure : measures_) {
        played += firstOf[measure.measure + 1] - firstOf[measure.measure];
    }
    notes_.reserve(played);
    std::vector<std::size_t> writtenAs; // the sounding note each played note is
    writtenAs.reserve(played);
    bool letRing = false;
    bool moves = false;
    bool reorder = false; // strums and tremolo picking move attacks out of order
    std::vector<FadedNote> faded;
    // Once a note is tremolo-picked, the span of every note's pitch line: the
    // whole written note, over all its attacks.
    bool tremolo = false;
    std::vector<Span> spans;
    std::vector<HeldNote> held; // of the players with a human touch
    for (std::size_t t = 0; t < mixPoints_.size(); ++t) {
        for (const MixPoint& point :
             mixPoints_[t][std::to_underlying(core::MixParameter::Program)]) {
            changedAt[t].push_back(point.time);
        }
    }
    std::ranges::for_each(changedAt, [](std::vector<double>& times) { std::ranges::sort(times); });
    const auto changedBefore = [&changedAt](std::size_t track, double time) {
        const auto after = std::ranges::upper_bound(changedAt[track], time + kMeet);
        return after == changedAt[track].begin() ? 0.0 : *std::prev(after);
    };
    for (std::size_t k = 0; k < measures_.size(); ++k) {
        const std::size_t m = measures_[k].measure;
        const double base = measures_[k].start;
        for (std::size_t i = firstOf[m]; i < firstOf[m + 1]; ++i) {
            const core::SoundingNote& note = sounding[i];
            const Timing& timing = timings[i];
            const Articulation& articulation = articulations[i];
            // Every attack below points at the written note (ADR-0211).
            PlayedNote attack{.track = static_cast<std::uint32_t>(note.track),
                              .staff = static_cast<std::uint32_t>(note.staff),
                              .voice = static_cast<std::uint8_t>(note.voice),
                              .pass = static_cast<std::uint32_t>(k),
                              .measure = static_cast<std::uint32_t>(articulation.measure),
                              .beat = note.beat,
                              .grace = note.grace,
                              .note = note.note,
                              .timingOverride = articulation.timingOverride,
                              .key = articulation.key,
                              .velocity = articulation.velocity,
                              .touch = articulation.touch,
                              .string = static_cast<std::int8_t>(articulation.string),
                              .hatPedal = articulation.hatPedal.value,
                              .velocityOverride = articulation.velocityOverride,
                              .bass = articulation.bass,
                              .pick = articulation.pick,
                              .drumArticulation = articulation.drumArticulation};
            attack.palm = articulation.palm & 127U;
            if (articulation.effects != nullptr) {
                attack.slideIn = articulation.effects->slideIn != core::SlideIn::None;
                attack.slideOut = articulation.end.slideOut == core::SlideOut::Upwards ||
                                  articulation.end.slideOut == core::SlideOut::Downwards;
                const auto kind = articulation.effects->harmonic.kind;
                attack.artificial = kind == core::HarmonicKind::Artificial ||
                                    kind == core::HarmonicKind::Pinch ||
                                    kind == core::HarmonicKind::Tapped;
            }
            if (articulation.hatPedal.moves()) {
                attack.setHatPedalTo(articulation.hatPedal.to);
            }
            if (!articulation.timingOverride.isCustom()) [[likely]] {
                attack.start =
                    timing.late ? timeAfter(note, k, note.start - written[m]) : base + timing.start;
                attack.end =
                    timing.crosses ? timeAfter(note, k, timing.endOffset) : base + timing.end;
                if (timing.crosses && attack.end > duration_) {
                    duration_ = std::max(duration_, std::min(attack.end, lastOverflow()));
                }
            } else {
                const Fraction writtenOffset = note.start - written[m];
                Fraction startInto =
                    writtenOffset + articulation.timingOverride.startOffsetWholes();
                std::size_t startMeasure = k;
                while (startMeasure > 0 && startInto < Fraction(0)) {
                    --startMeasure;
                    startInto += lengths[measures_[startMeasure].measure];
                }
                while (startMeasure + 1 < measures_.size() &&
                       startInto > lengths[measures_[startMeasure].measure]) {
                    startInto -= lengths[measures_[startMeasure].measure];
                    ++startMeasure;
                }
                if (startMeasure == 0 && startInto < Fraction(0)) {
                    startInto = Fraction(0);
                    attack.start = 0.0;
                } else {
                    attack.start =
                        measures_[startMeasure].start +
                        noteSecondsInto(note, measures_[startMeasure].measure, startInto);
                }
                const Fraction dur = effectiveLength(note.length, articulation);
                attack.end = timeAfter(note, startMeasure, startInto + dur);
                if (attack.end < attack.start) {
                    attack.end = attack.start;
                }
                if (articulation.timingOverride.hasStartOffset()) {
                    reorder = true;
                }
                duration_ = std::max(duration_, attack.end);
            }
            letRing = letRing || articulation.letRing;
            moves = moves || articulation.moves ||
                    (articulation.string > 0 && articulation.effects != nullptr &&
                     articulation.effects->ghost);
            const double due = attack.start;
            const double over = attack.end;
            // A strum delays each string, by at most half the note (ADR-0025);
            // one that lasts a written time spreads its strings evenly over it,
            // part of it before the beat (ADR-0478).
            if (timing.spread > 0.0) {
                const double all = std::min(timing.spread, (attack.end - attack.start) / 2.0);
                const double early =
                    std::min(all * articulation.beat->strumTiming.before / 100.0, attack.start);
                attack.start += (all * articulation.strum / (articulation.strummed - 1)) - early;
                reorder = true;
            } else if (articulation.strum > 0) {
                attack.start += std::min(articulation.strum * core::StrumTiming::kBrushStep,
                                         (attack.end - attack.start) / 2.0);
                reorder = true;
            }
            const double plain = attack.start; // without its player
            const bool human = performer.touches(note.track);
            const bool drum =
                song.track(note.track).instrument().kind == core::InstrumentKind::Percussion;
            // Struck on the sound it is written on, never before that one comes: only the light
            // strokes of a flam are, to leave the beat to the one they lead to.
            const bool leads = drum && note.grace != 0 && core::isFlam(core::beatOf(song, note));
            const double from = human && !leads ? changedBefore(note.track, due) : 0.0;
            const core::Rendition made = performer.of(i, k, due, from);
            const bool fretted = !drum && song.track(note.track).staff(note.staff).isFretted();
            if (human) {
                // A plain strum is its player's, from the beat, but for a string moved by hand.
                const core::NoteTiming& byHand = articulation.timingOverride;
                const bool strums = made.strummed && !byHand.hasStartOffset();
                attack.start = std::max(from, (strums ? due : plain) + made.seconds);
                // A length set by hand counts from where the note is struck.
                attack.end = byHand.hasPlayedLength()
                                 ? std::min(attack.start + (over - plain), duration_)
                                 : std::max(over, attack.start + ((over - due) / 4.0));
                // The next force a sound was recorded at can be 16 dB louder: a melody keeps to
                // the one written. A drum has the one of each stroke.
                attack.written = drum ? std::uint8_t{} : static_cast<std::uint8_t>(attack.velocity);
                attack.velocity = strayedVelocity(attack.velocity, made.velocity, fretted);
                reorder = true;
                moves = moves || !drum; // their pitch may be off, where they make it
            }
            if (made.place != core::DrumPlace::Own) {
                attack.pick = attackOf(made.place);
            }
            attack.vibrates = made.vibrato;
            attack.barShakes = made.barVibrato;
            attack.eased = made.eased;
            moves = moves || made.vibrato || made.barVibrato;
            if (articulation.beat->fade != core::Fade::None ||
                articulation.beat->stress == core::Stress::Fortepiano) {
                faded.push_back({.track = attack.track,
                                 .start = attack.start,
                                 .end = attack.end,
                                 .due = human ? due : attack.start,
                                 .over = human ? over : attack.end,
                                 .fade = articulation.beat->fade});
            }
            // Tremolo picking strikes the note again at its speed: as many
            // times as that value fits in the note, rounded, evenly. A trill
            // does the same, every other attack on its other note.
            std::int64_t repeats = 1;
            if (articulation.tremolo > Fraction(0)) {
                const Fraction fits =
                    effectiveLength(note.length, articulation) / articulation.tremolo;
                repeats = std::max<std::int64_t>(1, (2 * fits.numerator() + fits.denominator()) /
                                                        (2 * fits.denominator()));
                reorder = reorder || repeats > 1;
            }
            // A mordent or a turn (ADR-0091): its quick notes, each a
            // thirty-second or an equal share of a shorter note, then the note.
            double quick = 0.0;
            if (repeats == 1 && articulation.ornamentNotes > 0) {
                const auto quickNotes = static_cast<std::int64_t>(articulation.ornamentNotes);
                repeats = quickNotes + 1;
                const Fraction share =
                    std::min(Fraction(1, 32) / effectiveLength(note.length, articulation),
                             Fraction(1, quickNotes + 1));
                quick = (attack.end - attack.start) * share.toDouble();
                reorder = true;
            }
            if (repeats > 1 && !tremolo) {
                tremolo = true;
                spans.reserve(notes_.capacity());
                for (const PlayedNote& before : notes_) {
                    spans.push_back({.start = before.start, .end = before.end});
                }
            }
            const Span span{.start = attack.start, .end = attack.end};
            const double step =
                quick > 0.0 ? quick : (span.end - span.start) / static_cast<double>(repeats);
            if (human && !drum) {
                held.push_back({.first = notes_.size(),
                                .last = notes_.size() + static_cast<std::size_t>(repeats) - 1,
                                .written = i,
                                .start = due,
                                .end = over,
                                .hand = made.hand,
                                .seed = made.seed});
            }
            double even = attack.start; // where a machine strikes each of them
            const int struck = attack.velocity;
            const int asked = attack.written;
            // The strokes of a tremolo, a roll or a trill go on under a hairpin; an ornament is
            // over at once.
            const auto swollen = [&](int velocity, std::int64_t stroke) {
                const double share =
                    quick > 0.0 ? 0.0 : static_cast<double>(stroke) / static_cast<double>(repeats);
                return core::clampVelocity(
                    velocity + static_cast<int>(std::lround(articulation.swell * share)));
            };
            for (std::int64_t r = 0; r < repeats; ++r) {
                if (repeats > 1) {
                    attack.end = r + 1 == repeats ? span.end : attack.start + step;
                }
                if (articulation.trill != 0) {
                    attack.key = r % 2 == 0 ? articulation.key
                                            : std::clamp(articulation.key + articulation.trill, 0,
                                                         kKeys - 1);
                } else if (quick > 0.0) {
                    const auto at = static_cast<std::size_t>(r);
                    attack.key =
                        at < articulation.ornamentNotes
                            ? std::clamp(articulation.key + articulation.ornament[at], 0, kKeys - 1)
                            : articulation.key;
                }
                if (repeats > 1 && articulation.hatPedal.moves()) { // a roll as the pedal goes
                    const auto pedalAt = [&](std::int64_t of) {
                        const core::HatPedal& pedal = articulation.hatPedal;
                        return pedal.value +
                               static_cast<int>((pedal.to - pedal.value) * of / repeats);
                    };
                    attack.hatPedal = static_cast<std::int8_t>(pedalAt(r));
                    attack.setHatPedalTo(pedalAt(r + 1));
                }
                if (r > 0 && articulation.tremolo > Fraction(0)) {
                    if (attack.pick == Attack::Up) {
                        attack.pick = Attack::Down;
                    } else if (attack.pick == Attack::Down) {
                        attack.pick = Attack::Up;
                    }
                }
                notes_.push_back(attack);
                writtenAs.push_back(i);
                if (tremolo) {
                    spans.push_back(span);
                }
                if (performer.touchesAny()) {
                    due_.push_back(human ? plain + (even - span.start) : attack.start);
                }
                even += step;
                attack.start = even;
                const int force = swollen(struck, r + 1);
                attack.velocity = force;
                if (asked > 0) {
                    attack.written = static_cast<std::uint8_t>(swollen(asked, r + 1));
                }
                if (human && r + 1 < repeats) {
                    const std::uint64_t again = 0x400U + static_cast<std::uint64_t>(r);
                    attack.start += kRepeatStrays * core::looseness(step) *
                                    core::strayed(core::mixed(made.together, again), 2.0);
                    notes_.back().end = attack.start;
                    if (made.force > 0.0f) {
                        const bool second = articulation.tremolo > Fraction(0) && r % 2 == 0;
                        const double strays =
                            kRepeatForce * core::strayed(core::mixed(made.seed, again));
                        attack.velocity = strayedVelocity(force,
                                                          (second ? kSecondStroke : 0) +
                                                              static_cast<int>(std::lround(strays)),
                                                          fretted);
                    }
                }
            }
        }
    }
    letGo(held, performer, articulations, duration_, notes_, spans);
    // Whatever else moved an attack (a measure that holds too much, tuplets
    // beside swung notes), the events are made from notes in order.
    const auto earlierNote = [](const PlayedNote& a, const PlayedNote& b) {
        return std::tie(a.start, a.track, a.staff, a.voice) <
               std::tie(b.start, b.track, b.staff, b.voice);
    };
    if (reorder || !std::ranges::is_sorted(notes_, earlierNote)) {
        // Back in order: by start, then track, staff, voice and key.
        std::vector<std::size_t> byStart(notes_.size());
        std::iota(byStart.begin(), byStart.end(), std::size_t{0});
        std::ranges::stable_sort(byStart, [&](std::size_t a, std::size_t b) {
            const PlayedNote& x = notes_[a];
            const PlayedNote& y = notes_[b];
            return std::tie(x.start, x.track, x.staff, x.voice, x.key) <
                   std::tie(y.start, y.track, y.staff, y.voice, y.key);
        });
        const auto inOrder = [&byStart](auto& list) {
            if (list.empty()) {
                return;
            }
            std::remove_reference_t<decltype(list)> sorted;
            sorted.reserve(byStart.size());
            for (const std::size_t p : byStart) {
                sorted.push_back(list[p]);
            }
            list = std::move(sorted);
        };
        inOrder(notes_);
        inOrder(writtenAs);
        inOrder(spans);
        inOrder(due_);
    }
    if (!faded.empty()) {
        swells_ = swellsOf(faded, *this, song.trackCount());
    }
    // Each note's written end, before let ring: the span of its pitch line.
    std::vector<double> writtenEnds;
    if (moves) {
        writtenEnds.reserve(notes_.size());
        for (const PlayedNote& note : notes_) {
            writtenEnds.push_back(note.end);
        }
    }

    // Let ring: a note rings on until its string (without a fret position,
    // its key) is struck again on its staff, or to the end; never shorter.
    if (letRing) {
        std::unordered_map<std::uint64_t, std::size_t> ringing;
        for (std::size_t p = 0; p < notes_.size(); ++p) {
            const PlayedNote& note = notes_[p];
            const Articulation& articulation = articulations[writtenAs[p]];
            const auto place = static_cast<std::uint64_t>(
                articulation.string > 0 ? articulation.string : kKeys + note.key);
            const std::uint64_t slot = (static_cast<std::uint64_t>(note.track) << 40U) |
                                       (static_cast<std::uint64_t>(note.staff) << 16U) | place;
            const auto found = ringing.find(slot);
            if (found != ringing.end()) {
                PlayedNote& rung = notes_[found->second];
                rung.end = std::max(rung.end, note.start);
                ringing.erase(found);
            }
            if (articulation.letRing) {
                ringing.emplace(slot, p);
            }
        }
        for (const auto& entry : ringing) {
            PlayedNote& rung = notes_[entry.second];
            rung.end = std::max(rung.end, duration_);
        }
    }

    sustain(song, tempo, measures_, notes_);

    // Hammer-ons, pull-offs and legato slides join a note to the previous
    // note on its string, which keeps sounding; shift and legato slides go
    // to the next note on the string (ADR-0023).
    // Without moving notes none is joined, slides go nowhere and every note
    // ends at its own end, so these stay empty.
    std::vector<std::size_t> head; // the struck note each note sounds on
    std::vector<int> slideTo;      // the key a slide out goes to
    std::vector<double> ends;      // a struck note's end, or its last joined note's
    if (moves) {
        head.resize(notes_.size());
        std::iota(head.begin(), head.end(), std::size_t{0});
        slideTo.assign(notes_.size(), -1);
        // The attack before each later attack of a tremolo-picked note.
        constexpr std::size_t kFirst = std::numeric_limits<std::size_t>::max();
        std::vector<std::size_t> attackBefore(tremolo ? notes_.size() : 0, kFirst);
        std::unordered_map<std::uint64_t, std::size_t> previous;
        for (std::size_t p = 0; p < notes_.size(); ++p) {
            const Articulation& articulation = articulations[writtenAs[p]];
            if (articulation.string == 0 || articulation.effects == nullptr) {
                continue;
            }
            const PlayedNote& note = notes_[p];
            const std::uint64_t slot = (static_cast<std::uint64_t>(note.track) << 40U) |
                                       (static_cast<std::uint64_t>(note.staff) << 16U) |
                                       static_cast<std::uint64_t>(articulation.string);
            const auto [found, added] = previous.try_emplace(slot, p);
            if (added) {
                continue;
            }
            const std::size_t q = found->second;
            found->second = p;
            notes_[q].hushed =
                articulation.effects->ghost && note.start - notes_[q].end < kUnderGhost;
            if (tremolo && writtenAs[q] == writtenAs[p] && notes_[q].pass == notes_[p].pass) {
                attackBefore[p] = q; // the same note struck again: not joined, not slid to
                continue;
            }
            const core::SlideOut slide = articulations[writtenAs[q]].end.slideOut;
            if (slide == core::SlideOut::Shift || slide == core::SlideOut::Legato) {
                slideTo[q] = note.key;
            }
            const bool joined =
                articulation.effects->legatoFromPrevious || slide == core::SlideOut::Legato;
            if (joined && notes_[q].end >= note.start) {
                head[p] = head[q];
                notes_[p].struck = false;
                notes_[p].slideJoin = slide == core::SlideOut::Legato;
            }
        }
        // A tremolo-picked note slides to the note after its last attack;
        // every attack follows that one line.
        for (std::size_t p = attackBefore.size(); p-- > 0;) {
            if (attackBefore[p] != kFirst) {
                slideTo[attackBefore[p]] = slideTo[p];
            }
        }
        ends.resize(notes_.size());
        for (std::size_t p = 0; p < notes_.size(); ++p) {
            ends[p] = notes_[p].end;
            if (notes_[p].end > ends[head[p]]) { // the hand leaves the last note joined to it
                ends[head[p]] = notes_[p].end;
                notes_[head[p]].leaves = notes_[p].leaves;
                notes_[head[p]].hushed = notes_[p].hushed;
            }
        }
    }

    // Which hand stops each string.
    std::map<std::pair<std::uint32_t, std::uint32_t>, std::map<int, std::vector<Ringing>>> necks;
    for (std::size_t p = 0; p < notes_.size(); ++p) {
        const Articulation& articulation = articulations[writtenAs[p]];
        if (articulation.string == 0) {
            continue;
        }
        const PlayedNote& note = notes_[p];
        std::vector<Ringing>& rung = necks[{note.track, note.staff}][articulation.string];
        const Ringing now{.start = note.start,
                          .end = note.end,
                          .note = p,
                          .last = p,
                          .beat = (static_cast<std::uint64_t>(note.pass) << 40U) |
                                  (static_cast<std::uint64_t>(note.voice) << 32U) | note.beat,
                          .open = articulation.open,
                          .palm = articulation.touch == Touch::PalmMute};
        if (moves && head[p] != p && !rung.empty() && rung.back().note == head[p]) {
            rung.back().end = std::max(rung.back().end, now.end); // joined: one stroke goes on
            rung.back().open = now.open;
            rung.back().last = p;
        } else {
            rung.push_back(now);
        }
    }
    for (const auto& [place, strings] : necks) {
        for (const auto& [string, rung] : strings) {
            for (const Ringing& it : rung) {
                const std::optional<double> palm = palmComes(strings, string, it);
                if (!palm) {
                    continue;
                }
                notes_[it.note].palmed = true;
                notes_[it.last].end = *palm;
                if (moves) {
                    ends[it.note] = *palm;
                }
            }
        }
    }

    // The notes of each track, in order (a counting sort by track).
    const std::size_t trackCount = song.trackCount();
    std::vector<std::size_t> trackStart(trackCount + 1);
    for (const PlayedNote& note : notes_) {
        ++trackStart[note.track + 1];
    }
    for (std::size_t t = 0; t < trackCount; ++t) {
        trackStart[t + 1] += trackStart[t];
    }
    std::vector<std::size_t> byTrack(notes_.size());
    {
        std::vector<std::size_t> cursor(trackStart.begin(), trackStart.end() - 1);
        for (std::size_t i = 0; i < notes_.size(); ++i) {
            byTrack[cursor[notes_[i].track]++] = i;
        }
    }

    // Note events, track by track on all cores, then merged in time; the
    // whammy bar lanes of the tracks whose rigs read them (ADR-0410, section
    // 7) on the way.
    std::vector<std::vector<NoteEvent>> tracks(trackCount);
    std::vector<char> readsBar(trackCount);
    // Where the rig in force on a track has a whammy pedal that follows the
    // bar: from each time on, whether it does. The bar moves that pedal's
    // layer there, not the notes (ADR-0410, section 7).
    std::vector<std::vector<std::pair<double, bool>>> barMovesPedal(trackCount);
    for (std::size_t t = 0; t < trackCount; ++t) {
        const core::Track& track = song.track(t);
        readsBar[t] = static_cast<char>(readsLane(track, core::LaneSource::WhammyBar));
        if (readsBar[t] == 0) {
            continue;
        }
        const auto followsBar = [&track](core::RigId id) {
            return detail::whammyFollows(core::findRig(track.rigs(), id)) ==
                   core::LaneSource::WhammyBar;
        };
        std::vector<std::pair<double, bool>>& changes = barMovesPedal[t];
        if (t < rigLanes_.size() && !rigLanes_[t].empty()) {
            for (const RigLane& lane : rigLanes_[t]) {
                for (const MixPoint& point : lane.points) {
                    if (point.value > 0.5) {
                        changes.emplace_back(point.time, followsBar(lane.rig));
                    }
                }
            }
            std::ranges::sort(changes, {}, &std::pair<double, bool>::first);
        } else {
            changes.emplace_back(0.0, followsBar(track.rigs().front().id));
        }
    }
    // Whether the bar moves a pedal rather than the notes on `track` at
    // `noteTime`: the rig in force then decides, the one a change there
    // brings.
    const auto pedalMoves = [&barMovesPedal](std::size_t track, double noteTime) {
        const std::vector<std::pair<double, bool>>& changes = barMovesPedal[track];
        // A note at the change, timed as it is, takes the new rig.
        constexpr double kSame = 1e-9;
        const auto after = std::ranges::upper_bound(changes, noteTime + kSame, {},
                                                    &std::pair<double, bool>::first);
        return after != changes.begin() && std::prev(after)->second;
    };
    const core::BendCurve still;
    std::vector<std::vector<MixPoint>> barLanes(trackCount);
    std::vector<std::uint16_t> ids(notes_.size()); // by note struck: which strike it is
    std::vector<std::vector<core::PerformedPitch>> pitchedBy(options.keepPitch ? trackCount : 0);
    core::forEachIndex(
        0, trackCount, core::threadsFor(0, notes_.size(), kParallelNotes, trackCount),
        [&](std::size_t t) {
            const auto mine =
                std::span(byTrack).subspan(trackStart[t], trackStart[t + 1] - trackStart[t]);
            std::vector<NoteEvent> events = noteEventsOf(notes_, ends, mine, t, ids);
            if (!moves) {
                tracks[t] = std::move(events);
                return;
            }
            // Pitch events on the key each note sounds on: a joined note
            // jumps to its own pitch, then every note follows its line.
            const std::size_t noteEvents = events.size();
            std::vector<double> times;
            std::vector<PitchPoint> line;
            std::vector<PitchPoint> part;
            std::vector<BarSpan> bars;
            std::vector<core::PerformedPitch>* kept = pitchedBy.empty() ? nullptr : &pitchedBy[t];
            // What the export a channel a string writes (ADR-0443) takes from
            // each pitch event: the note whose voice it moves, and the note
            // it joins to it, if any.
            const auto remember = [kept](const NoteEvent& event, std::size_t voice,
                                         std::size_t joined) {
                if (kept != nullptr) {
                    kept->push_back({.time = event.time,
                                     .glide = event.glide,
                                     .note = static_cast<std::uint32_t>(voice),
                                     .joined = joined == kNoNote
                                                   ? core::PerformedPitch::kNone
                                                   : static_cast<std::uint32_t>(joined),
                                     .cents = event.cents});
                }
            };
            for (const std::size_t p : mine) {
                const PlayedNote& note = notes_[p];
                const int key = notes_[head[p]].key;
                const Articulation& articulation = articulations[writtenAs[p]];
                core::PitchTouch touch = pitchTouchOf(song, note);
                if (!note.struck && touch.cents != 0.0) { // the hand is where it was
                    touch.cents = pitchTouchOf(song, notes_[head[p]]).cents;
                }
                if (key < 0 || key >= kKeys || articulation.effects == nullptr ||
                    (!articulation.moves && note.struck && slideTo[p] < 0 && !touch.vibrates &&
                     !touch.barShakes && touch.cents == 0.0)) {
                    continue;
                }
                const double slideOut =
                    core::slideOutCents(articulation.end.slideOut, note.key, slideTo[p]);
                const Span span =
                    tremolo ? spans[p] : Span{.start = note.start, .end = writtenEnds[p]};
                if (readsBar[t] != 0 && !articulation.beat->whammyBar.isEmpty() &&
                    (bars.empty() || bars.back().curve != &articulation.beat->whammyBar ||
                     bars.back().start != span.start)) {
                    bars.push_back({.start = span.start,
                                    .end = span.end,
                                    .curve = &articulation.beat->whammyBar});
                }
                const core::BendCurve& bar = readsBar[t] != 0 && pedalMoves(t, span.start)
                                                 ? still
                                                 : articulation.beat->whammyBar;
                core::pitchLine(*articulation.effects, bar, articulation.beat->barVibrato,
                                song.track(t).staff(note.staff).isFretted(), span.end - span.start,
                                slideOut, times, line, touch);
                clipLine(line, note.start - span.start, writtenEnds[p] - span.start, part);
                const double base = 100.0 * (note.key - key);
                const NoteStrike voice(key, 0, Touch::Normal, note.string, Attack::Auto,
                                       static_cast<int>(note.staff), ids[head[p]]);
                const std::size_t before = events.size();
                if (!note.struck) {
                    events.push_back(legatoEvent(note.start, t, voice,
                                                 base + (line.empty() ? 0.0 : line.front().cents),
                                                 note.velocity));
                    events.back().note.slideJoin = note.slideJoin;
                    events.back().note.slideOut = note.slideOut;
                    events.back().note.written = note.written;
                    remember(events.back(), head[p], p);
                } else if (!line.empty() && line.front().cents != 0.0) {
                    events.push_back(pitchEvent(note.start, t, voice, line.front().cents, 0.0));
                    remember(events.back(), head[p], kNoNote);
                }
                for (std::size_t i = 1; i < line.size(); ++i) {
                    if (line[i].cents != line[i - 1].cents) {
                        events.push_back(pitchEvent(note.start + line[i - 1].time, t, voice,
                                                    base + line[i].cents,
                                                    line[i].time - line[i - 1].time));
                        remember(events.back(), head[p], kNoNote);
                    }
                }
                for (NoteEvent& event : std::span(events).subspan(before)) {
                    event.note.barred = !bar.isEmpty() && event.kind == EventKind::Pitch;
                }
            }
            if (kept != nullptr) {
                std::ranges::stable_sort(*kept, {}, &core::PerformedPitch::time);
            }
            if (events.size() > noteEvents) {
                std::ranges::stable_sort(events, earlier);
            }
            tracks[t] = std::move(events);
            if (!bars.empty()) {
                barLanes[t] = whammyBarLane(std::move(bars));
            }
        });
    // Every kind of event, as one joined after a seek may be the first heard.
    for (std::size_t t = 0; t < trackCount; ++t) {
        if (!song.track(t).variedTakes()) {
            for (NoteEvent& event : tracks[t]) {
                event.note.varied = false;
            }
        }
    }
    for (std::vector<core::PerformedPitch>& track : pitchedBy) {
        pitched_.insert(pitched_.end(), track.begin(), track.end());
    }
    if (metronome_) {
        tracks.push_back(metronomeEvents(song, measures_, tempo, metronomeTrack_));
    }
    // Kept by track, as playback reads them: no single list is made unless
    // asked for (events()).
    for (const std::vector<NoteEvent>& track : tracks) {
        eventCount_ += track.size();
    }
    // The existing rig lanes already include repeats, jumps and tempo.
    // Mark only those tracks which switch between named local instruments.
    for (std::size_t t = 0; t < rigLanes_.size(); ++t) {
        const auto& track = song.track(t);
        const auto& refs = track.instrument().gpSounds;
        if (!refs || refs->size() < 2 || rigLanes_[t].empty()) {
            continue;
        }
        std::vector<std::pair<double, std::uint8_t>> choices;
        for (const auto& lane : rigLanes_[t]) {
            const auto* rig = core::findRig(track.rigs(), lane.rig);
            if (!rig) {
                continue;
            }
            const auto ref = std::ranges::find(*refs, rig->name, &core::GpSound::name);
            const auto preset = ref == refs->end() ? 0 : 1 + std::distance(refs->begin(), ref);
            for (const auto& point : lane.points) {
                if (point.value > 0.5) {
                    choices.emplace_back(point.time, static_cast<std::uint8_t>(preset));
                }
            }
        }
        std::ranges::sort(choices);
        std::size_t next = 0;
        for (auto& event : tracks[t]) {
            if (event.kind != EventKind::NoteOn) {
                continue;
            }
            while (next < choices.size() && choices[next].first <= event.time) {
                ++next;
            }
            static_assert(core::kMaxRigs < 16);
            if (next) {
                event.note.attack.setPreset(choices[next - 1].second);
            }
        }
    }
    trackEvents_ = std::move(tracks);

    // The lanes of each track whose rigs read the score, each one a rig reads
    // (ADR-0427).
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        const auto reads = [&](core::LaneSource source) {
            return readsLane(song.track(t), source);
        };
        if (reads(core::LaneSource::Notes)) {
            auto& lanes = scoreLanes_[std::to_underlying(core::LaneSource::Notes)];
            lanes.resize(song.trackCount());
            lanes[t] = notesLane(trackEvents_[t]);
        }
        if (reads(core::LaneSource::Wah)) {
            auto& lanes = scoreLanes_[std::to_underlying(core::LaneSource::Wah)];
            lanes.resize(song.trackCount());
            lanes[t] = wahLane(song, t, measures_, secondsInto);
        }
        if (readsBar[t] != 0) {
            auto& lanes = scoreLanes_[std::to_underlying(core::LaneSource::WhammyBar)];
            lanes.resize(song.trackCount());
            lanes[t] = std::move(barLanes[t]);
        }
    }
}

core::PitchTouch pitchTouchOf(const core::Song& song, const PlayedNote& note) {
    const core::Track& track = song.track(note.track);
    core::PitchTouch touch;
    if (track.humanTouch()) {
        const core::Beat& beat =
            track.staff(note.staff).measure(note.measure).voices[note.voice].beats[note.beat];
        const std::vector<core::Note>& notes =
            note.grace == 0 ? beat.notes : beat.graces[note.grace - 1U].notes;
        std::uint64_t place = note.track;
        for (const std::uint32_t part : {note.pass, note.staff, std::uint32_t{note.voice},
                                         note.beat, std::uint32_t{note.grace}}) {
            place = core::mixed(place, part);
        }
        touch = core::pitchTouchOf(track, notes[note.note], notes.size() == 1, place);
    }
    touch.vibrates = note.vibrates;
    touch.barShakes = note.barShakes;
    touch.bar = 1.0;
    if (track.smartArticulations() && note.grace == 0 && note.string > 0) {
        std::vector<int> strings;
        for (const core::Note& each : track.staff(note.staff)
                                          .measure(note.measure)
                                          .voices[note.voice]
                                          .beats[note.beat]
                                          .notes) {
            if (each.position) {
                strings.push_back(each.position->string);
            }
        }
        touch.bar = core::barShare(note.string, strings);
    }
    return touch;
}

std::span<const NoteEvent> Sequence::trackEvents(std::size_t track) const noexcept {
    return track < trackEvents_.size() ? std::span<const NoteEvent>(trackEvents_[track])
                                       : std::span<const NoteEvent>();
}

std::optional<std::span<const MixPoint>>
Sequence::scoreLane(std::size_t track, core::LaneSource source) const noexcept {
    const auto& lanes = scoreLanes_[std::to_underlying(source)];
    if (track < lanes.size() && lanes[track]) {
        return std::span<const MixPoint>(*lanes[track]);
    }
    return std::nullopt;
}

std::span<const RigLane> Sequence::rigLanes(std::size_t track) const noexcept {
    return track < rigLanes_.size() ? std::span<const RigLane>(rigLanes_[track])
                                    : std::span<const RigLane>();
}

std::span<const RigMotionLane> Sequence::rigMotion(std::size_t track,
                                                   core::RigId rig) const noexcept {
    if (track >= rigMotion_.size()) {
        return {};
    }
    const auto found = std::ranges::find(rigMotion_[track], rig, &RigMotion::rig);
    return found == rigMotion_[track].end() ? std::span<const RigMotionLane>()
                                            : std::span<const RigMotionLane>(found->lanes);
}

std::span<const RigMotionLane> Sequence::sourceMotion(std::size_t track,
                                                      core::RigId rig) const noexcept {
    if (track >= rigMotion_.size()) {
        return {};
    }
    const auto found = std::ranges::find(rigMotion_[track], rig, &RigMotion::rig);
    return found == rigMotion_[track].end() ? std::span<const RigMotionLane>()
                                            : std::span<const RigMotionLane>(found->source);
}

std::span<const MixPoint> Sequence::mixPoints(std::size_t track,
                                              core::MixParameter parameter) const noexcept {
    return track < mixPoints_.size()
               ? std::span<const MixPoint>(mixPoints_[track][std::to_underlying(parameter)])
               : std::span<const MixPoint>();
}

std::span<const MixPoint> Sequence::swell(std::size_t track) const noexcept {
    return track < swells_.size() ? std::span<const MixPoint>(swells_[track])
                                  : std::span<const MixPoint>();
}

std::span<const EffectLane> Sequence::effectLanes(core::ChainPlace place) const noexcept {
    if (place.track) {
        return *place.track < trackLanes_.size()
                   ? std::span<const EffectLane>(trackLanes_[*place.track])
                   : std::span<const EffectLane>();
    }
    const auto bus = static_cast<std::size_t>(place.bus);
    return bus < busLanes_.size() ? std::span<const EffectLane>(busLanes_[bus])
                                  : std::span<const EffectLane>();
}

double mixValueAt(std::span<const MixPoint> points, double seconds, double start) noexcept {
    // The last point at or before `seconds`.
    const auto after = std::ranges::upper_bound(points, seconds, {}, &MixPoint::time);
    if (after == points.begin()) {
        return start;
    }
    const MixPoint& at = *std::prev(after);
    if (!at.gradual || after == points.end() || !(after->time > at.time)) {
        return at.value;
    }
    const double share = (seconds - at.time) / (after->time - at.time);
    return at.value + ((after->value - at.value) * share);
}

std::vector<NoteEvent> Sequence::events() const {
    // Each list is ordered and holds one track: a stable sort of them laid
    // end to end in track order is the merge, ties going to the lower track.
    std::vector<NoteEvent> all;
    all.reserve(eventCount_);
    for (const std::vector<NoteEvent>& track : trackEvents_) {
        all.insert(all.end(), track.begin(), track.end());
    }
    std::ranges::stable_sort(all, earlier);
    return all;
}

std::vector<core::PerformedNote> Sequence::performance() const {
    // Its key, the open hat's, does not tell it apart: it always says its pedal.
    constexpr int kHalfOpenHat = 92;
    std::vector<core::PerformedNote> performed;
    performed.reserve(notes_.size());
    for (const PlayedNote& note : notes_) {
        if (note.key < 0 || note.key >= kKeys) {
            continue;
        }
        performed.push_back(
            {.start = note.start,
             .end = note.end,
             .track = note.track & 0xFFFFFFU,
             .palm = note.palm,
             .key = static_cast<std::uint8_t>(note.key),
             .velocity = static_cast<std::uint8_t>(note.velocity),
             .string =
                 note.hatPedal >= 0 || note.drumArticulation == kHalfOpenHat
                     ? core::PerformedNote::stringOfPedal(
                           note.hatPedal >= 0 ? note.hatPedal : core::hatPedalOf(kHalfOpenHat))
                     : note.string,
             .how = core::PerformedNote::howOf(note.struck, techniqueOf(strikeOf(note)))});
        if (core::PerformedNote& hat = performed.back(); hat.string < 0) {
            hat.how = static_cast<std::uint8_t>(note.hatPedalTo() >= 0 ? note.hatPedalTo()
                                                                       : hat.hatPedal());
        }
    }
    return performed;
}

std::vector<core::PerformedPitch> Sequence::performedPitch() const {
    // performance() leaves out the notes whose key is outside MIDI's range:
    // the ones after them move up. None, nearly always.
    std::vector<std::uint32_t> place;
    for (std::size_t p = 0, kept = 0; p < notes_.size(); ++p) {
        if (notes_[p].key < 0 || notes_[p].key >= kKeys) {
            if (place.empty()) {
                place.resize(notes_.size());
                std::iota(place.begin(), place.begin() + static_cast<std::ptrdiff_t>(p),
                          std::uint32_t{0});
            }
            place[p] = core::PerformedPitch::kNone;
        } else {
            if (!place.empty()) {
                place[p] = static_cast<std::uint32_t>(kept);
            }
            ++kept;
        }
    }
    std::vector<core::PerformedPitch> pitch;
    pitch.reserve(pitched_.size());
    for (core::PerformedPitch event : pitched_) {
        if (!place.empty()) {
            event.note = place[event.note];
            if (event.joined != core::PerformedPitch::kNone) {
                event.joined = place[event.joined];
            }
            if (event.note == core::PerformedPitch::kNone) {
                continue;
            }
        }
        pitch.push_back(event);
    }
    return pitch;
}

CountIn Sequence::countInAt(double seconds, int measures) const noexcept {
    if (measures_.empty()) {
        return {};
    }
    // The measure played at `seconds` (the last one that starts by then), and
    // the tempo that holds from there.
    const auto measure = std::ranges::upper_bound(measures_, seconds, {}, &PlayedMeasure::start);
    const std::size_t k = measure == measures_.begin()
                              ? 0
                              : static_cast<std::size_t>(measure - measures_.begin()) - 1;
    return {.clicks = pulses_[k].count * measures,
            .interval = pulses_[k].length * perWholeAt(tempi_, seconds, 0.0),
            .perMeasure = pulses_[k].count};
}

double perWholeAt(std::span<const TempoPoint> tempi, double seconds, double none) noexcept {
    if (tempi.empty()) {
        return none;
    }
    const auto tempo = std::ranges::upper_bound(tempi, seconds, {}, &TempoPoint::time);
    return (tempo == tempi.begin() ? tempi.front() : *(tempo - 1)).perWhole;
}

namespace {

// Where the place `at` of one side of `places` is on the other: straight lines
// between them, and the later of two that stand at one place there. Without
// places, and past the last, where it is.
template <double core::PlayedPlace::* From, double core::PlayedPlace::* To>
double acrossPlaces(std::span<const core::PlayedPlace> places, double at) noexcept {
    const auto after = std::ranges::upper_bound(places, at, {}, From);
    if (after == places.begin() || after == places.end()) {
        return at;
    }
    const core::PlayedPlace& before = *std::prev(after);
    const double share = (at - before.*From) / ((*after).*From - before.*From);
    return before.*To + share * ((*after).*To - before.*To);
}

} // namespace

double Sequence::secondsIn(std::size_t played, double share) const noexcept {
    if (played >= measures_.size()) {
        return duration_;
    }
    const PlayedMeasure& measure = measures_[played];
    if (!(share > 0.0)) {
        return measure.start;
    }
    if (share >= 1.0) {
        return measure.end;
    }
    const Written& written = written_[measure.measure];
    const double offset = acrossPlaces<&core::PlayedPlace::written, &core::PlayedPlace::played>(
        written.places, share * written.length);
    return std::min(measure.start + tempo_.secondsInto(measure.measure, offset), measure.end);
}

double Sequence::shareAt(std::size_t played, double seconds) const noexcept {
    if (played >= measures_.size()) {
        return 1.0;
    }
    const PlayedMeasure& measure = measures_[played];
    if (!(seconds > measure.start)) {
        return 0.0;
    }
    if (seconds >= measure.end) {
        return 1.0;
    }
    const Written& written = written_[measure.measure];
    const double offset = acrossPlaces<&core::PlayedPlace::played, &core::PlayedPlace::written>(
        written.places, tempo_.wholesInto(measure.measure, seconds - measure.start));
    return written.length > 0.0 ? std::clamp(offset / written.length, 0.0, 1.0) : 0.0;
}

std::optional<double> Sequence::secondsAt(std::size_t measure, double fraction) const noexcept {
    const auto played = std::ranges::find(measures_, measure, &PlayedMeasure::measure);
    if (played == measures_.end()) {
        return std::nullopt;
    }
    return secondsIn(static_cast<std::size_t>(played - measures_.begin()), fraction);
}

std::optional<std::pair<double, double>> Sequence::passage(std::size_t first, std::size_t last,
                                                           double from, double to) const noexcept {
    const auto head = std::ranges::find(measures_, first, &PlayedMeasure::measure);
    const auto tail = std::find_if(head, measures_.end(), [last](const PlayedMeasure& played) {
        return played.measure == last;
    });
    if (tail == measures_.end()) {
        return std::nullopt;
    }
    return std::pair{secondsIn(static_cast<std::size_t>(head - measures_.begin()), from),
                     secondsIn(static_cast<std::size_t>(tail - measures_.begin()), to)};
}

std::size_t Sequence::playedMeasureAt(double seconds) const noexcept {
    if (measures_.empty() || seconds > measures_.back().end) {
        return measures_.size();
    }
    // The first measure that ends after `seconds`, or the last one.
    const auto after = std::ranges::upper_bound(measures_, seconds, {}, &PlayedMeasure::end);
    return std::min(static_cast<std::size_t>(after - measures_.begin()), measures_.size() - 1);
}

std::optional<std::size_t> Sequence::jumpAfter(std::size_t played) const noexcept {
    if (played + 1 >= measures_.size()) {
        return std::nullopt;
    }
    const std::size_t next = measures_[played + 1].measure;
    if (next == measures_[played].measure + 1) {
        return std::nullopt;
    }
    return next;
}

double carriedPosition(const Sequence& from, double seconds, const Sequence& to) noexcept {
    const std::vector<PlayedMeasure>& before = from.measures();
    const std::vector<PlayedMeasure>& after = to.measures();
    if (before.empty() || after.empty() || before.size() != after.size() ||
        !std::ranges::equal(before, after, {}, &PlayedMeasure::measure, &PlayedMeasure::measure)) {
        return std::clamp(seconds, 0.0, to.duration());
    }
    if (seconds >= from.duration()) {
        return to.duration();
    }
    // A note's played length can extend the sequence past its last measure.
    if (seconds > before.back().end) {
        const double tail = from.duration() - before.back().end;
        const double share = (seconds - before.back().end) / tail;
        return std::lerp(after.back().end, to.duration(), share);
    }
    const std::size_t played = from.playedMeasureAt(std::max(seconds, 0.0));
    const PlayedMeasure& was = before[played];
    const PlayedMeasure& is = after[played];
    if (is.start == was.start && is.end == was.end) {
        return seconds; // the same timing: exactly the same time
    }
    return to.secondsIn(played, from.shareAt(played, seconds));
}

} // namespace ghostnote::audio
