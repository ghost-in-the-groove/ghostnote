// SPDX-License-Identifier: AGPL-3.0-or-later
// Where the figures come from, and how sure each one is: docs/human-playing-study.md.
#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/percussion.hpp>
#include <ghostnote/core/performer.hpp>
#include <ghostnote/core/playing_style.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/stray.hpp>
#include <ghostnote/core/tempo_map.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <map>
#include <span>
#include <tuple>
#include <utility>
#include <vector>

namespace ghostnote::core {

namespace {

// How the player of an instrument strays: standard deviations, in seconds and velocity.
struct Habits {
    float chord = 0.0f;  // the notes played together, one from another
    float roll = 0.0f;   // seconds from a note of a chord to the next one up
    float hands = 0.0f;  // each hand from the other
    float force = 0.0f;  // 0 where force does not sound
    float metre = 0.0f;  // the share of the metre's weights it leans with
    float gap = 0.0f;    // seconds from the end of a note to the next on its key, or in its line
    bool line = false;   // a mouth or a bow: the gap is before any note
    bool voiced = false; // the top note of a chord is brought out, and comes first
    float cents = 0.0f;  // off the pitch, where the player makes it
};
constexpr Habits kDrums{.chord = 0.0015f, .force = 3.0f};
constexpr Habits kPlucked{.chord = 0.0045f, .force = 3.0f, .metre = 1.0f, .gap = 0.025f};
constexpr Habits kPiano{
    .chord = 0.0015f, .hands = 0.003f, .force = 3.0f, .metre = 1.0f, .gap = 0.035f, .voiced = true};
constexpr Habits kHarpsichord{.roll = 0.005f, .hands = 0.003f, .gap = 0.035f};
constexpr Habits kOrgan{.chord = 0.0015f, .hands = 0.003f, .gap = 0.03f};
constexpr Habits kMallets{.chord = 0.003f, .force = 3.0f, .metre = 1.0f};
constexpr Habits kHarp{.roll = 0.008f, .hands = 0.003f, .force = 3.0f, .metre = 1.0f};
constexpr Habits kBowed{
    .chord = 0.005f, .force = 2.0f, .metre = 0.5f, .gap = 0.008f, .line = true, .cents = 3.0f};
constexpr Habits kBlown{
    .chord = 0.005f, .force = 2.0f, .metre = 0.75f, .gap = 0.03f, .line = true, .cents = 3.0f};
constexpr Habits kSynth{.chord = 0.0015f, .force = 2.0f, .metre = 0.5f, .gap = 0.01f};

// The instruments by General MIDI program, from 0. The orchestra hit and the sound effects
// have no player.
struct Programs {
    int first;
    int last;
    const Habits* habits;
};
constexpr auto kPrograms = std::to_array<Programs>({
    {.first = 0, .last = 5, .habits = &kPiano},
    {.first = 6, .last = 6, .habits = &kHarpsichord},
    {.first = 7, .last = 8, .habits = &kPiano},
    {.first = 9, .last = 15, .habits = &kMallets},
    {.first = 16, .last = 21, .habits = &kOrgan},
    {.first = 22, .last = 22, .habits = &kBlown}, // harmonica
    {.first = 23, .last = 23, .habits = &kOrgan},
    {.first = 24, .last = 39, .habits = &kPlucked},
    {.first = 40, .last = 44, .habits = &kBowed},
    {.first = 45, .last = 45, .habits = &kMallets}, // pizzicato: plucked by many
    {.first = 46, .last = 46, .habits = &kHarp},
    {.first = 47, .last = 47, .habits = &kMallets},
    {.first = 48, .last = 49, .habits = &kBowed},
    {.first = 50, .last = 51, .habits = &kSynth},
    {.first = 52, .last = 54, .habits = &kBlown}, // voices
    {.first = 56, .last = 61, .habits = &kBlown},
    {.first = 62, .last = 63, .habits = &kSynth},
    {.first = 64, .last = 79, .habits = &kBlown},
    {.first = 80, .last = 103, .habits = &kSynth},
    {.first = 104, .last = 107, .habits = &kPlucked},
    {.first = 108, .last = 108, .habits = &kMallets},
    {.first = 109, .last = 109, .habits = &kOrgan}, // bagpipe: a bag has no force
    {.first = 110, .last = 110, .habits = &kBowed},
    {.first = 111, .last = 111, .habits = &kBlown},
    {.first = 112, .last = 119, .habits = &kMallets},
});
constexpr int kNylonGuitar = 24;
constexpr int kLastGuitar = 30;
constexpr int kFretlessBass = 35;
constexpr int kSitar = 104;

const Habits* habitsOf(const Instrument& instrument) noexcept {
    if (instrument.kind == InstrumentKind::Percussion) {
        return &kDrums;
    }
    if (instrument.kind == InstrumentKind::Fretted) {
        return &kPlucked;
    }
    const auto found = std::ranges::find_if(kPrograms, [&](const Programs& programs) {
        return instrument.midiProgram >= programs.first && instrument.midiProgram <= programs.last;
    });
    return found == kPrograms.end() ? nullptr : found->habits;
}

// The pulse wanders, one for the whole band, and each hand strays from it by itself, as a
// professional's does (Räsänen et al. 2015) and by less. All that strays in time but the pulse
// is multiplied by looseness().
constexpr std::uint64_t kPulse = 0x70756C7365ULL;
constexpr double kMeasure = 2.0; // seconds of its curve in a measure, at any tempo
constexpr double kDrift = 0.004;
constexpr double kLoose = 0.003;
constexpr double kBackbeat = 0.8; // the share of it on the beats of the snare
constexpr double kTires = 0.5;    // how far the force wanders, of what it strays

// A pick over a chord with no strum written: six strings take 26 to 62 ms.
constexpr double kPickStep = 0.009;    // seconds from a string to the next
constexpr double kPickAcross = 0.033;  // ...and over all of them at most
constexpr double kMutedStep = 0.003;   // ...with the hand on the bridge, and at its quickest
constexpr double kRollAcross = 0.04;   // the same of a chord a harpist rolls
constexpr double kSpreadOfGap = 0.2;   // of the time to the next chord at most
constexpr double kSpreadStrays = 0.13; // from one chord to the next
constexpr double kStringStrays = 0.2;  // of the step, each string
constexpr float kPickLetsGo = 0.01f;   // seconds of silence as the pick lands on the string

// Velocity by the metre: the downbeat, the middle of the measure, a beat, between beats and
// quicker.
constexpr std::array kMetre{4, 2, 0, -3, -4};
constexpr double kContour = 0.35; // for each semitone above the rest of the measure
constexpr double kContourMost = 4.0;
constexpr int kUpStroke = -3;
// A string hammered and pulled goes on losing what the pick gave it: from the second note joined
// on, each is softer by this, and none by more than that.
constexpr int kSlurred = -2;
constexpr int kMostSlurred = -10;
constexpr int kUpStrum = -5;
constexpr int kUpStrumLow = -4; // more on each of the two low strings it ends on
constexpr int kTopNote = 3;     // of a piano's chord
constexpr int kInnerNote = -3;
constexpr double kLead = 0.0012; // seconds a key comes earlier for being struck harder by 1
constexpr double kMostLead = 0.01;

// A flam, and each stroke of a drag, before the beat.
constexpr double kFlam = 0.03;
constexpr double kDrag = 0.035;
constexpr float kFlamStrays = 0.004f;
constexpr int kFlamLight = -25; // its stick falls from lower

// What a stroke does in a drum part, which says how it is weighed.
enum class Role : std::uint8_t { Kick, Pedal, Time, Snare, Toms, Crash, Other };
// Where in its beat a note falls.
enum class Place : std::uint8_t { Beat, Between, Quick };

// Velocity added by role and place. The hand that keeps time leans on the beat; the rest
// follow the metre by less.
constexpr std::array<std::array<int, 3>, 7> kWeights{{
    {2, -2, -8},  // kick
    {0, -6, -6},  // hi-hat by the pedal
    {3, -9, -17}, // time: hi-hat and ride
    {0, -4, -8},  // snare
    {0, -4, -8},  // toms
    {0, 0, 0},    // crashes
    {0, -4, -8},  // anything else
}};
constexpr std::array kTwoHands{3, -6, -10}; // time so quick that the hands share it
constexpr int kWithBackbeat = 4;       // more on time struck with the snare, less on other beats
constexpr int kDownbeat = 2;           // more on the kick that opens a measure
constexpr int kBetweenBackbeats = -10; // more on a quick snare beside its own beats
constexpr int kLeftHand = -4;
constexpr int kFillOnBeat = 4;
constexpr int kFillStarts = -6;  // a fill grows from here...
constexpr int kFillGrows = 8;    // ...by this
constexpr float kSteady = 2.0f;  // how the force of the kick and the backbeat strays
constexpr float kRunning = 1.0f; // ...and that of two feet that run, heard for being even

constexpr double kQuickHand = 0.13; // seconds between strokes one hand does not keep up
constexpr double kQuickFoot = 0.16; // ...and between those of two feet
constexpr double kRunGap = 0.2;     // ...and those of a run on the snare and the toms
constexpr std::size_t kRun = 3;     // strokes of the shortest run
constexpr std::size_t kFill = 4;    // ...and of one that grows, or of the feet

// Where a drummer strikes each drum, by velocity.
constexpr int kAllTip = 65;     // a hi-hat softer than this is all tip...
constexpr int kAllEdge = 105;   // ...and one this loud all edge
constexpr int kRimshot = 112;   // a backbeat from here on takes the rim
constexpr int kLightSnare = 50; // a snare under this leaves the middle

constexpr double kShakes = 0.7;      // seconds of a note a guitarist shakes unasked
constexpr double kFar = 1e9;         // seconds to a stroke there is not
constexpr std::uint8_t kApart = 255; // the order of a grace note: none of the gesture's

Role roleOf(const DrumSound& sound) noexcept {
    switch (sound.group) {
    case DrumGroup::Kick:
        return Role::Kick;
    case DrumGroup::Snare:
        return Role::Snare;
    case DrumGroup::Toms:
        return Role::Toms;
    case DrumGroup::Hats:
        return sound.foot ? Role::Pedal : Role::Time;
    case DrumGroup::Ride:
        return Role::Time;
    case DrumGroup::Crashes:
    case DrumGroup::Splash:
    case DrumGroup::China:
        return Role::Crash;
    default:
        return Role::Other;
    }
}

// The part of its beat `into` a measure of `time`: on it, on its half or its thirds, or
// quicker. Three eighths alone are one beat, and an odd count of them is felt in pairs.
Place placeOf(const Fraction& into, const TimeSignature& time) {
    const Fraction pulse = time.pulseLength();
    const Fraction beat = time.isCompound() ? pulse
                          : time.measureLength() == Fraction(3, 8)
                              ? time.measureLength()
                              : std::max(pulse, Fraction(1, 4));
    const Fraction beats = into / beat;
    const Fraction in = beats - Fraction(beats.numerator() / beats.denominator());
    return in.isZero() ? Place::Beat : in.denominator() <= 3 ? Place::Between : Place::Quick;
}

int metreOf(const Fraction& into, const TimeSignature& time) {
    if (into.isZero()) {
        return kMetre[0];
    }
    switch (placeOf(into, time)) {
    case Place::Beat:
        return into * Fraction(2) == time.measureLength() ? kMetre[1] : kMetre[2];
    case Place::Between:
        return kMetre[3];
    case Place::Quick:
        break;
    }
    return kMetre[4];
}

// Whether the score weighs the note itself.
bool isWeighed(const BeatEffects& beat, const NoteEffects& effects) noexcept {
    return effects.accent != Accent::None || effects.ghost || beat.stress != Stress::None;
}

// A stroke of the measure being read.
struct Hit {
    std::size_t note = 0; // in `sounding`
    int id = 0;
    int velocity = 0; // as written
    Fraction into{};
    double seconds = 0.0; // at the written tempo, as everything a drummer decides by
    Role role = Role::Other;
    Place place = Place::Beat;
    Sticking hand = Sticking::None;
    bool open = false;    // a hi-hat that rings
    bool written = false; // an accent or a ghost: the score weighs it
    bool ghost = false;
    bool chosen = false; // where on the drum it lands is written
    DrumPlace lands = DrumPlace::Own;
    int weight = 0;
    float force = kDrums.force;
};

bool keepsTime(const Hit& hit) noexcept {
    return hit.role == Role::Time;
}
bool isBackbeat(const Hit& hit) noexcept {
    return hit.role == Role::Snare && hit.place == Place::Beat;
}
bool isClosedHat(const Hit& hit) noexcept {
    return hit.id == 42;
}

// Whether strokes `gap` seconds apart come quicker than `limit`. The times are sums: a tempo
// that falls on the limit must not be taken now one way, now the other.
constexpr bool quicker(double gap, double limit) noexcept {
    return gap < limit - 1e-6;
}

// Calls `each` with the strokes `belongs` takes, in runs: each stroke quicker than `gap`
// seconds after the one before. Of two at once, the first.
template <class Belongs, class Each>
void forEachRun(std::vector<Hit>& hits, double gap, Belongs belongs, Each each) {
    std::vector<Hit*> run;
    for (Hit& hit : hits) {
        if (!belongs(hit)) {
            continue;
        }
        if (!run.empty()) {
            const double since = hit.seconds - run.back()->seconds;
            if (since < 1e-6) {
                continue;
            }
            if (!quicker(since, gap)) {
                each(run);
                run.clear();
            }
        }
        run.push_back(&hit);
    }
    if (!run.empty()) {
        each(run);
    }
}

// The time between the strokes `belongs` takes: the middle one, so that two quick strokes do
// not change how the rest are played.
template <class Belongs>
double usualGap(const std::vector<Hit>& hits, Belongs belongs) {
    std::vector<double> gaps;
    const Hit* last = nullptr;
    for (const Hit& hit : hits) {
        if (belongs(hit)) {
            if (last != nullptr && hit.seconds > last->seconds) {
                gaps.push_back(hit.seconds - last->seconds);
            }
            last = &hit;
        }
    }
    if (gaps.empty()) {
        return kFar;
    }
    const auto middle = gaps.begin() + static_cast<std::ptrdiff_t>(gaps.size() / 2);
    std::ranges::nth_element(gaps, middle);
    return *middle;
}

// Weighs the strokes of a measure that lasts `measure` seconds.
void weigh(std::vector<Hit>& hits, double measure) {
    const bool twoHands = quicker(usualGap(hits, keepsTime), kQuickHand);
    const bool backbeats =
        std::ranges::any_of(hits, keepsTime) && std::ranges::any_of(hits, isBackbeat);
    for (Hit& hit : hits) {
        const auto place = static_cast<std::size_t>(hit.place);
        hit.weight = keepsTime(hit) && twoHands
                         ? kTwoHands[place]
                         : kWeights[static_cast<std::size_t>(hit.role)][place];
        if (keepsTime(hit) && hit.place == Place::Beat && backbeats) {
            const bool with = std::ranges::any_of(hits, [&hit](const Hit& other) {
                return isBackbeat(other) && other.into == hit.into;
            });
            if (with || !hit.into.isZero()) {
                hit.weight += with ? kWithBackbeat : -kWithBackbeat;
            }
        }
        if (hit.role == Role::Kick && hit.into.isZero()) {
            hit.weight += kDownbeat;
        }
        if (hit.role == Role::Snare && hit.place == Place::Quick && backbeats) {
            hit.weight += kBetweenBackbeats;
        }
        // A hat opened between the beats is there to be heard.
        if (hit.open && hit.place == Place::Between) {
            hit.weight = 0;
        }
        if (hit.role == Role::Kick || isBackbeat(hit)) {
            hit.force = kSteady;
        }
    }
    // Runs of the two hands on the snare and the toms, and the fills among them.
    forEachRun(
        hits, kRunGap,
        [](const Hit& hit) { return hit.role == Role::Snare || hit.role == Role::Toms; },
        [measure](std::vector<Hit*>& run) {
            const std::size_t count = run.size();
            if (count < kRun) {
                return;
            }
            const bool grows =
                count >= kFill && quicker(run.back()->seconds - run.front()->seconds, measure / 2);
            for (std::size_t j = 0; j < count; ++j) {
                Hit& hit = *run[j];
                const bool left =
                    hit.hand == Sticking::None ? j % 2 == 1 : hit.hand == Sticking::Left;
                hit.weight = (left ? kLeftHand : 0) + (hit.place == Place::Beat ? kFillOnBeat : 0);
                if (grows) {
                    hit.weight += kFillStarts + static_cast<int>(kFillGrows * j / (count - 1));
                }
            }
        });
    forEachRun(
        hits, kQuickFoot, [](const Hit& hit) { return hit.role == Role::Kick; },
        [](std::vector<Hit*>& run) {
            if (run.size() >= kFill) {
                for (Hit* hit : run) {
                    hit->weight = 0;
                    hit->force = kRunning;
                }
            }
        });
}

// Where on each drum the strokes land (ADR-0514). The hand that keeps time on a closed hi-hat
// strikes its edge on the beat and its top with the tip between; all of it with the tip when
// it plays soft or in quick sixteenths. A loud backbeat takes the rim.
void land(std::vector<Hit>& hits) {
    int sum = 0;
    int count = 0;
    for (const Hit& hit : hits) {
        if (isClosedHat(hit)) {
            sum += hit.velocity;
            ++count;
        }
    }
    const int force = count > 0 ? sum / count : 0; // the measure's: one stroke does not change it
    const bool alternates = force >= kAllTip && !quicker(usualGap(hits, isClosedHat), kQuickHand);
    const bool allEdge = force >= kAllEdge;
    const bool time = std::ranges::any_of(hits, keepsTime);
    for (Hit& hit : hits) {
        if (hit.chosen) {
            continue;
        }
        if (isClosedHat(hit)) {
            const bool onEdge =
                hit.written ? !hit.ghost : alternates && (allEdge || hit.place == Place::Beat);
            if (onEdge) {
                hit.lands = DrumPlace::Edge;
            }
        } else if (hit.id == 38) {
            if (hit.ghost || hit.velocity < kLightSnare) {
                hit.lands = DrumPlace::OffCentre;
            } else if (time && isBackbeat(hit) && hit.velocity >= kRimshot) {
                hit.lands = DrumPlace::Rim;
            }
        }
    }
}

// What a player does at one time.
struct Moment {
    std::span<const std::size_t> notes{}; // of `sounding`
    Fraction into{};
    double seconds = 0.0; // at the written tempo
    int top = 0;          // its highest key
};

std::int8_t small(int velocity) noexcept {
    return static_cast<std::int8_t>(velocity);
}

} // namespace

bool choosesArticulations(const Instrument& instrument) noexcept {
    const int program = instrument.midiProgram;
    return instrument.kind == InstrumentKind::Percussion ||
           (instrument.kind == InstrumentKind::Fretted &&
            ((program >= kNylonGuitar && program <= kLastGuitar) || program == kFretlessBass ||
             program == kSitar));
}

bool hasPlayer(const Instrument& instrument) noexcept {
    return habitsOf(instrument) != nullptr;
}

bool isFlam(const Beat& beat) noexcept {
    return !beat.graces.empty() && std::ranges::none_of(beat.graces, &Grace::onBeat);
}

// Reads the part of a track, one measure at a time.
class Performer::Reader {
public:
    Reader(Performer& made, const Song& song, const TempoMap& tempo, const PlayedStrokes& picked,
           std::span<const SoundingNote> sounding)
        : made_(made), song_(song), tempo_(tempo), picked_(picked), sounding_(sounding),
          sources_(song.trackCount()), usesBar_(song.trackCount()) {}

    // The notes `mine` of track `t` in measure `m`, which starts `from` whole notes into the song.
    void read(std::size_t t, std::size_t m, const Fraction& from,
              std::span<const std::size_t> mine) {
        const Track& track = song_.track(t);
        habits_ = habitsOf(track.instrument());
        human_ = made_.touches(t);
        smart_ = track.smartArticulations() && choosesArticulations(track.instrument());
        track_ = t;
        measure_ = m;
        from_ = from;
        lasts_ = seconds(signature().measureLength());
        since_ = sinceLast(mine.front());
        std::vector<std::vector<std::size_t>>& sources = sources_.at(t);
        for (std::size_t s = sources.size(); s < track.staffCount(); ++s) {
            sources.push_back(repeatSources(song_, track.staff(s)));
        }
        if (habits_ == &kDrums) {
            drums(mine);
        } else if (habits_ == &kPlucked && track.staffCount() > 1) {
            for (std::size_t s = 0; s < track.staffCount(); ++s) { // each has strings of its own
                part_.clear();
                std::ranges::copy_if(mine, std::back_inserter(part_),
                                     [&](std::size_t i) { return sounding_[i].staff == s; });
                pitched(s, part_);
            }
        } else {
            pitched(0, mine);
        }
    }

private:
    [[nodiscard]] const TimeSignature& signature() const {
        return song_.measureHeader(measure_).timeSignature;
    }
    // Seconds into the measure at the written tempo, whatever the speed it is heard at.
    [[nodiscard]] double seconds(const Fraction& into) const {
        return tempo_.secondsInto(measure_, into.toDouble()) * tempo_.speed();
    }
    // Seconds from the last stroke of this part to the start of the measure, with `first` its
    // first note there: a run that ends on a downbeat is even to the end.
    [[nodiscard]] double sinceLast(std::size_t first) const {
        for (std::size_t i = first; i > 0 && sounding_[i - 1].measure + 1 >= measure_; --i) {
            const SoundingNote& note = sounding_[i - 1];
            if (note.track == track_ && note.measure + 1 == measure_) {
                const Fraction end =
                    song_.measureHeader(note.measure).timeSignature.measureLength();
                const Fraction into = end - (from_ - note.start);
                return (tempo_.secondsInto(note.measure, end.toDouble()) -
                        tempo_.secondsInto(note.measure, into.toDouble())) *
                       tempo_.speed();
            }
        }
        return kFar;
    }
    // ...and as it is played, for a place in the voice of `note`.
    [[nodiscard]] double played(const SoundingNote& note, const Fraction& into) const {
        return tempo_.secondsInto(measure_, playedOffset(song_, note, measure_, into).toDouble());
    }
    // The written measure `note` is read from.
    [[nodiscard]] std::size_t source(const SoundingNote& note) const {
        return sources_[note.track][note.staff][note.measure];
    }
    [[nodiscard]] const auto& voicesAt(const SoundingNote& note) const {
        return song_.track(note.track).staff(note.staff).measure(source(note)).voices;
    }
    // beatOf() and noteOf(), which look for that measure each time.
    [[nodiscard]] const Beat& beatAt(const SoundingNote& note) const {
        return voicesAt(note)[note.voice].beats[note.beat];
    }
    [[nodiscard]] const Note& noteAt(const SoundingNote& note) const {
        const Beat& beat = beatAt(note);
        return (note.grace == 0 ? beat.notes : beat.graces[note.grace - 1U].notes)[note.note];
    }
    [[nodiscard]] bool weighed(const SoundingNote& note) const {
        return isWeighed(beatAt(note).effects, noteAt(note).effects);
    }
    // Where in the measure the beat of `note` is: a grace on it leaves the stroke for later.
    [[nodiscard]] Fraction beatInto(const SoundingNote& note) const {
        if (beatAt(note).graces.empty()) {
            return note.start - from_;
        }
        const std::vector<Beat>& beats = voicesAt(note)[note.voice].beats;
        Fraction into;
        for (std::size_t b = 0; b < note.beat; ++b) {
            into += beats[b].duration.length();
        }
        return into;
    }

    // A new gesture at `into`, `gap` seconds from the nearest one.
    std::uint32_t gesture(std::uint64_t player, const Fraction& into, double gap) {
        const std::uint64_t place =
            mixed(mixed(player, static_cast<std::uint64_t>(into.numerator())),
                  static_cast<std::uint64_t>(into.denominator()));
        const double loose = looseness(gap / tempo_.speed());
        loose_ = static_cast<float>(loose);
        made_.gestures_.push_back(
            {.seed = place,
             .track = static_cast<std::uint32_t>(track_),
             .place = static_cast<float>((into / signature().measureLength()).toDouble()),
             .loose = static_cast<float>(kLoose * loose)});
        return static_cast<std::uint32_t>(made_.gestures_.size() - 1);
    }

    // Note `i` as part of `gesture`, with what the score says of it that its player keeps.
    Stroke& begin(std::size_t i, std::uint32_t gesture, std::size_t order) {
        const SoundingNote& note = sounding_[i];
        const NoteEffects& effects = noteAt(note).effects;
        Stroke& stroke = made_.strokes_[i];
        stroke.gesture = gesture;
        stroke.force = habits_->force;
        stroke.order = static_cast<std::uint8_t>(std::min<std::size_t>(order, kApart));
        stroke.staff = static_cast<std::uint8_t>(note.staff);
        stroke.ownForce = effects.velocity.mode != VelocityMode::Dynamic;
        stroke.ownTime = effects.timing.hasStartOffset();
        stroke.release = {.gap = habits_->gap, .line = habits_->line};
        return stroke;
    }

    // Makes one stroke of the notes of `notes` on one key, as two voices write them, but for
    // what the score says of each.
    void unite(std::span<const std::size_t> notes) {
        const auto same = [this](std::size_t a, std::size_t b) {
            const Note& x = noteAt(sounding_[a]);
            const Note& y = noteAt(sounding_[b]);
            return sounding_[a].key == sounding_[b].key && x.position == y.position &&
                   x.drumArticulation == y.drumArticulation;
        };
        for (std::size_t j = 1; j < notes.size(); ++j) {
            const auto before = notes.first(j);
            const auto twin =
                std::ranges::find_if(before, [&](std::size_t i) { return same(i, notes[j]); });
            if (twin != before.end()) {
                const bool apart = made_.strokes_[*twin].order == kApart; // a strum goes first
                const std::size_t follows = apart ? *twin : notes[j];
                Stroke& stroke = made_.strokes_[follows];
                const Stroke& struck = made_.strokes_[apart ? notes[j] : *twin];
                stroke.order = struck.order;
                stroke.staff = struck.staff;
                stroke.offset = struck.offset;
                stroke.stray = struck.stray;
                stroke.force = struck.force;
                stroke.weight = weighed(sounding_[follows]) ? std::int8_t{0} : struck.weight;
            }
        }
    }

    // How early the first of `notes` may sound for all it strays by.
    [[nodiscard]] float reach(std::uint32_t gesture, std::span<const std::size_t> notes) const {
        const Gesture& made = made_.gestures_[gesture];
        float most = 0.0f;
        for (const std::size_t i : notes) {
            const Stroke& stroke = made_.strokes_[i];
            most = std::max(most, (2.0f * (stroke.stray + made.hands)) - stroke.offset);
        }
        return most + (made.spread * made.early * static_cast<float>(1.0 + (2.0 * kSpreadStrays)));
    }

    void drums(std::span<const std::size_t> mine) {
        hits_.clear();
        std::vector<std::pair<std::size_t, Fraction>> graces; // and the beat each leads to
        for (const std::size_t i : mine) {
            const SoundingNote& note = sounding_[i];
            const Beat& beat = beatAt(note);
            const Note& struck = noteAt(note);
            const int id = drumId(struck);
            const DrumSound sound = drumSound(id);
            if (sound.silent) {
                continue; // a hand on a cymbal stops it when it is written
            }
            const Fraction into = beatInto(note);
            if (human_ && isFlam(beat)) {
                flam(i, beat, into);
            }
            if (note.grace != 0) {
                graces.emplace_back(i, into);
                continue;
            }
            const NoteEffects& effects = struck.effects;
            const Role role = roleOf(sound);
            hits_.push_back({.note = i,
                             .id = id,
                             .velocity = writtenNoteVelocity(note.velocity, effects),
                             .into = into,
                             .seconds = seconds(into),
                             .role = role,
                             .place = placeOf(into, signature()),
                             .hand = effects.sticking,
                             .open = role == Role::Time && id != 42 && drumOnPedal(id),
                             .written = isWeighed(beat.effects, effects),
                             .ghost = effects.ghost,
                             .chosen = effects.hatPedal.isSet() || drumKitKey(note.key)});
        }
        std::ranges::stable_sort(hits_, {}, &Hit::into);
        weigh(hits_, lasts_);
        if (smart_) {
            land(hits_);
            for (const Hit& hit : hits_) {
                made_.strokes_[hit.note].place = hit.lands;
            }
        }
        if (human_) {
            strike(graces);
        }
    }

    // Puts note `i` of `beat`, which is `into` the measure, in its flam or its drag: the grace
    // notes just before the beat and the stroke on it, wherever the score found room for them.
    void flam(std::size_t i, const Beat& beat, const Fraction& into) {
        const SoundingNote& note = sounding_[i];
        const Fraction start = note.start - from_;
        Stroke& stroke = made_.strokes_[i];
        stroke.late = static_cast<float>(played(note, start) - played(note, into));
        if (note.grace != 0) {
            const auto left = std::span(beat.graces).subspan(note.grace - 1U); // until the beat
            Fraction written;
            for (const Grace& grace : left) {
                written += grace.duration.length();
            }
            const Fraction lasts = note.length * written / left.front().duration.length();
            const double room = played(note, start + lasts) - played(note, start);
            const double before =
                beat.graces.size() == 1 ? kFlam : kDrag * static_cast<double>(left.size());
            stroke.offset = -static_cast<float>(std::min(before, room));
        }
    }

    // The gestures of the drummer, a body at each time, from `hits_`.
    void strike(std::span<const std::pair<std::size_t, Fraction>> graces) {
        const std::uint64_t player = mixed(0, track_);
        std::vector<std::size_t> notes;
        double before = -since_;
        for (std::size_t first = 0; first < hits_.size();) {
            const Fraction into = hits_[first].into;
            std::size_t last = first;
            while (last < hits_.size() && hits_[last].into == into) {
                ++last;
            }
            const double at = hits_[first].seconds;
            const double next = last < hits_.size() ? hits_[last].seconds : lasts_;
            const std::uint32_t body =
                gesture(player, into, std::min(at - before, next > at ? next - at : kFar));
            before = at;
            const std::span<const Hit> together = std::span(hits_).subspan(first, last - first);
            if (std::ranges::any_of(together, isBackbeat)) {
                made_.gestures_[body].loose *= static_cast<float>(kBackbeat);
            }
            notes.clear();
            for (const Hit& hit : together) {
                Stroke& stroke = begin(hit.note, body, notes.size());
                stroke.stray = together.size() > 1 ? habits_->chord * loose_ : 0.0f;
                stroke.force = hit.force;
                stroke.weight = small(hit.written ? 0 : hit.weight);
                notes.push_back(hit.note);
            }
            unite(notes);
            made_.gestures_[body].reach = reach(body, notes);
            for (const auto& [i, beat] : graces) {
                if (beat == into) {
                    light(i, body, notes.size()).stray = kFlamStrays * loose_;
                    notes.push_back(i);
                }
            }
            made_.gestures_[body].graced = reach(body, notes);
            first = last;
        }
        for (const auto& [i, beat] : graces) { // on the beat, or before a rest
            if (made_.strokes_[i].gesture == kNone) {
                light(i, gesture(player, beat, kFar), 0);
            }
        }
    }

    // Grace note `i` as part of `gesture`.
    Stroke& light(std::size_t i, std::uint32_t gesture, std::size_t order) {
        Stroke& stroke = begin(i, gesture, order);
        stroke.weight = small(isWeighed({}, noteAt(sounding_[i]).effects) ? 0 : kFlamLight);
        return stroke;
    }

    // The part of one player, on `staff` or on them all: the notes `mine`, by start.
    void pitched(std::size_t staff, std::span<const std::size_t> mine) {
        own_.clear(); // without the grace notes, which go with the note they lead to
        std::ranges::copy_if(mine, std::back_inserter(own_),
                             [&](std::size_t i) { return sounding_[i].grace == 0; });
        moments_.clear();
        for (std::size_t first = 0; first < own_.size();) {
            const Fraction start = sounding_[own_[first]].start;
            Moment& moment = moments_.emplace_back();
            std::size_t last = first;
            for (; last < own_.size() && sounding_[own_[last]].start == start; ++last) {
                moment.top = std::max(moment.top, sounding_[own_[last]].key);
            }
            moment.notes = std::span<const std::size_t>(own_).subspan(first, last - first);
            moment.into = start - from_;
            moment.seconds = seconds(moment.into);
            first = last;
        }
        if (smart_) {
            shake();
        }
        if (!human_) {
            return;
        }
        hands_.assign(song_.track(track_).staffCount(), {});
        for (const Moment& moment : moments_) {
            follow(moment);
            for (Hand& hand : hands_) {
                if (hand.top) {
                    hand.sum += *hand.top;
                    ++hand.times;
                }
            }
        }
        const std::uint64_t player = mixed(mixed(0, track_), staff + 1);
        double before = -since_;
        for (std::size_t at = 0; at < moments_.size(); ++at) {
            const Moment& moment = moments_[at];
            const double next = at + 1 < moments_.size() ? moments_[at + 1].seconds : lasts_;
            const double after = next > moment.seconds ? next - moment.seconds : kFar;
            const double gap = moment.seconds - before;
            const std::uint32_t hand = gesture(player, moment.into, std::min(gap, after));
            before = moment.seconds;
            for (std::size_t j = 0; j < moment.notes.size(); ++j) {
                begin(moment.notes[j], hand, j);
            }
            if (habits_ == &kPlucked || strumOf(moment) != Strum::None) {
                pluck(moment, hand, after);
                ease(moment, gap, after);
            } else if (moment.notes.size() > 1) {
                chord(moment, hand, after);
            }
            follow(moment);
            for (const std::size_t i : moment.notes) {
                const SoundingNote& note = sounding_[i];
                const Hand& own = hands_[note.staff];
                const double metre =
                    static_cast<double>(habits_->metre) * metreOf(beatInto(note), signature());
                const double contour =
                    std::clamp(kContour * (*own.top - (static_cast<double>(own.sum) / own.times)),
                               -kContourMost, kContourMost);
                Stroke& stroke = made_.strokes_[i];
                stroke.weight =
                    small(weighed(note) ? 0
                                        : stroke.weight + static_cast<int>(std::lround(metre)) +
                                              static_cast<int>(std::lround(contour)) + slurred(i));
            }
            unite(moment.notes);
            made_.gestures_[hand].reach = reach(hand, moment.notes);
        }
        for (const std::size_t i : mine) {
            const SoundingNote& grace = sounding_[i];
            if (grace.grace == 0) {
                continue;
            }
            const auto main = std::ranges::find_if(own_, [&](std::size_t other) {
                const SoundingNote& note = sounding_[other];
                return note.staff == grace.staff && note.voice == grace.voice &&
                       note.beat == grace.beat;
            });
            if (main == own_.end()) {
                begin(i, gesture(player, grace.start - from_, kFar), kApart);
                continue;
            }
            // The hand of that note, but for the time it takes over its strings.
            Gesture hand = made_.gestures_[made_.strokes_[*main].gesture];
            hand.reach = 0.0f;
            made_.gestures_.push_back(hand);
            begin(i, static_cast<std::uint32_t>(made_.gestures_.size() - 1), kApart);
        }
    }

    // The highest key of each hand at `moment`: none for one that rests.
    void follow(const Moment& moment) {
        for (Hand& hand : hands_) {
            hand.top.reset();
        }
        for (const std::size_t i : moment.notes) {
            std::optional<int>& top = hands_[sounding_[i].staff].top;
            top = std::max(top.value_or(sounding_[i].key), sounding_[i].key);
        }
    }

    // The strum written over `moment`, or over one of its voices.
    [[nodiscard]] Strum strumOf(const Moment& moment) const {
        for (const std::size_t i : moment.notes) {
            if (const Strum strum = beatAt(sounding_[i]).effects.strum; strum != Strum::None) {
                return strum;
            }
        }
        return Strum::None;
    }

    // The strings of `moment`, `after` seconds before the next. A pick goes over them, or the
    // hand of a written strum over its own; fingers pluck them together.
    void pluck(const Moment& moment, std::uint32_t gesture, double after) {
        struct String {
            std::size_t note;
            int height; // among the strings, or the keys where there are none
        };
        std::vector<String> strings;
        const Strum written = strumOf(moment);
        bool timed = false;
        bool over = true;
        bool up = false;
        bool muted = true;
        for (const std::size_t i : moment.notes) {
            const SoundingNote& note = sounding_[i];
            const BeatEffects& beat = beatAt(note).effects;
            const Note& pressed = noteAt(note);
            if (beat.strum != written) { // of the voice that is not strummed
                made_.strokes_[i].order = kApart;
                continue;
            }
            const int string = pressed.position ? pressed.position->string : 0;
            const HandStroke by =
                strokeOf(beat, pressed.effects, picked_.of(note, source(note), string));
            const bool picked = by == HandStroke::Down || by == HandStroke::Up;
            over = over && picked;
            up = up || by == HandStroke::Up;
            muted = muted && pressed.effects.palmMute;
            if (picked && habits_ == &kPlucked) {
                made_.strokes_[i].release.gap = kPickLetsGo;
            }
            timed =
                timed || (written != Strum::None && beat.strumTiming.ticksOf(beat.strumStyle) > 0);
            strings.push_back({.note = i, .height = string > 0 ? -string : note.key});
        }
        if (written != Strum::None) {
            over = true;
            up = written == Strum::Up;
        }
        const std::size_t count = strings.size();
        const bool lighter = over && up && habits_ == &kPlucked;
        if (lighter) {
            for (const String& string : strings) {
                made_.strokes_[string.note].weight = small(count > 1 ? kUpStrum : kUpStroke);
            }
        }
        if (count < 2 || timed) {
            return; // a written spread says when each string sounds
        }
        if (!over) {
            for (const String& string : strings) {
                made_.strokes_[string.note].stray = habits_->chord * loose_;
            }
            return;
        }
        std::ranges::stable_sort(strings, {}, [up](const String& string) {
            return up ? -string.height : string.height;
        });
        for (std::size_t j = 0; j < count; ++j) {
            Stroke& stroke = made_.strokes_[strings[j].note];
            stroke.order = static_cast<std::uint8_t>(j);
            if (lighter && count >= 5 && j + 2 >= count) {
                stroke.weight =
                    small(stroke.weight + (kUpStrumLow * static_cast<int>(j + 3 - count)));
            }
        }
        const auto gaps = static_cast<double>(count - 1);
        const double step =
            muted ? kMutedStep : std::lerp(kMutedStep, kPickStep, static_cast<double>(loose_));
        spread(gesture,
               written != Strum::None ? StrumTiming::kBrushStep * gaps
                                      : std::min(step * gaps, kPickAcross),
               after, count);
    }

    // A single note picked inside a quick run, `before` seconds after the last and `after` before
    // the next, is only brushed: its first and its last are not, nor one the hand mutes.
    void ease(const Moment& moment, double before, double after) {
        if (moment.notes.size() != 1 || !quicker(before, kQuickHand) ||
            !quicker(after, kQuickHand)) {
            return;
        }
        const std::size_t i = moment.notes.front();
        const SoundingNote& note = sounding_[i];
        const NoteEffects& effects = noteAt(note).effects;
        const int string = noteAt(note).position ? noteAt(note).position->string : 0;
        const HandStroke by =
            strokeOf(beatAt(note).effects, effects, picked_.of(note, source(note), string));
        made_.strokes_[i].eased = (by == HandStroke::Down || by == HandStroke::Up) &&
                                  !weighed(note) && !effects.palmMute && !effects.deadNote &&
                                  !effects.legatoFromPrevious;
    }

    // What note `i` loses for the notes joined before it since its string was last picked.
    int slurred(std::size_t i) {
        const SoundingNote& note = sounding_[i];
        const Note& written = noteAt(note);
        if (habits_ != &kPlucked) {
            return 0;
        }
        const int string = written.position ? written.position->string : 0;
        int& joined = joined_[{track_, note.staff, string}];
        joined = written.effects.legatoFromPrevious ? joined + 1 : 0;
        return std::max(kSlurred * std::max(joined - 1, 0), kMostSlurred);
    }

    // The beat is in the middle of a chord struck one by one, and on its first string where the
    // hand is quick: that is the one heard in time with the notes around it.
    void spread(std::uint32_t gesture, double seconds, double after, std::size_t strings) {
        Gesture& made = made_.gestures_[gesture];
        made.spread = static_cast<float>(std::min(seconds, kSpreadOfGap * after / tempo_.speed()));
        made.early = 0.5f * loose_;
        made.strings = static_cast<std::uint8_t>(std::min<std::size_t>(strings, kApart));
    }

    // The keys, the pipes or the players of `moment` together.
    void chord(const Moment& moment, std::uint32_t gesture, double after) {
        const std::size_t count = moment.notes.size();
        made_.gestures_[gesture].hands = habits_->hands * loose_;
        if (habits_->roll > 0.0f) {
            std::vector<std::size_t> up(moment.notes.begin(), moment.notes.end());
            std::ranges::stable_sort(up, {}, [&](std::size_t i) { return sounding_[i].key; });
            for (std::size_t j = 0; j < count; ++j) {
                made_.strokes_[up[j]].order =
                    static_cast<std::uint8_t>(std::min<std::size_t>(j, kApart));
            }
            const double across =
                static_cast<double>(habits_->roll) * static_cast<double>(count - 1);
            spread(gesture, std::min(across, kRollAcross), after, count);
            return;
        }
        int bottom = moment.top;
        for (const std::size_t i : moment.notes) {
            made_.strokes_[i].stray = habits_->chord * loose_;
            bottom = std::min(bottom, sounding_[i].key);
        }
        if (!habits_->voiced) {
            return;
        }
        // The top note sings, and a key struck harder gets to its string sooner (Goebl 2001).
        const auto struck = [&](std::size_t i) {
            return writtenNoteVelocity(sounding_[i].velocity, noteAt(sounding_[i]).effects) +
                   made_.strokes_[i].weight;
        };
        double mean = 0.0;
        for (const std::size_t i : moment.notes) {
            const int key = sounding_[i].key;
            made_.strokes_[i].weight =
                small(key == moment.top ? kTopNote : (key == bottom ? 0 : kInnerNote));
            mean += static_cast<double>(struck(i)) / static_cast<double>(count);
        }
        for (const std::size_t i : moment.notes) {
            const double lead = std::clamp(-kLead * (struck(i) - mean), -kMostLead, kMostLead);
            made_.strokes_[i].offset = static_cast<float>(lead) * loose_;
        }
    }

    // A guitarist shakes the last of the longest notes of a measure, when it lasts, nothing
    // else is written in the measure while it does and nothing on it (ADR-0514). A chord or a
    // harmonic, which no finger can, is shaken with the whammy bar where the track uses it.
    void shake() {
        const Moment* longest = nullptr;
        double most = kShakes;
        for (const Moment& moment : moments_) {
            const Fraction& length = sounding_[moment.notes.front()].length;
            const double held = seconds(moment.into + length) - moment.seconds;
            if (held >= most - 1e-6) {
                longest = &moment;
                most = std::max(held, most);
            }
        }
        if (longest == nullptr) {
            return;
        }
        bool plain = true;
        bool byBar = longest->notes.size() > 1;
        for (const std::size_t i : longest->notes) {
            plain = plain && shakes(i, *longest);
            byBar = byBar || noteAt(sounding_[i]).effects.harmonic.kind != HarmonicKind::None;
        }
        if (!plain || (byBar && !usesBar())) {
            return;
        }
        for (const std::size_t i : longest->notes) {
            // Not a choice of the two to set: Apple's Clang makes none of bit-fields.
            if (byBar) {
                made_.strokes_[i].barVibrato = true;
            } else {
                made_.strokes_[i].vibrato = true;
            }
        }
    }

    // Whether note `i` of `moment` rings on its own for long enough, with nothing on it.
    [[nodiscard]] bool shakes(std::size_t i, const Moment& moment) const {
        const SoundingNote& held = sounding_[i];
        const Note& note = noteAt(held);
        const NoteEffects& effects = note.effects;
        const BeatEffects& beat = beatAt(held).effects;
        const NoteTiming& timing = effects.timing; // a length set by hand may cut it short
        if (timing.hasPlayedLength() &&
            seconds(moment.into + timing.playedLengthWholes()) - moment.seconds < kShakes - 1e-6) {
            return false;
        }
        const bool chord = moment.notes.size() > 1;
        const bool plain =
            note.position &&
            (note.position->fret > 0 || chord || effects.harmonic.kind != HarmonicKind::None) &&
            effects.bend.isEmpty() && !effects.trill.isTrill() &&
            effects.slideIn == SlideIn::None && effects.vibrato == Vibrato::None &&
            effects.ornament == Ornament::None && !effects.palmMute && !effects.deadNote &&
            !effects.ghost && !effects.staccato && !effects.staccatissimo &&
            beat.whammyBar.isEmpty() && !beat.tremoloPicking && beat.barVibrato == Vibrato::None &&
            beat.pickScrape == PickScrape::None;
        return plain && alone(held, chord) && endMarksOf(song_, held).slideOut == SlideOut::None;
    }

    // Whether the whammy bar is written anywhere on the track: its guitar has one.
    [[nodiscard]] bool usesBar() {
        std::optional<bool>& uses = usesBar_.at(track_);
        if (!uses) {
            uses = false;
            const Track& track = song_.track(track_);
            for (std::size_t s = 0; s < track.staffCount(); ++s) {
                for (std::size_t m = 0; m < track.staff(s).measureCount(); ++m) {
                    for (const Voice& voice : track.staff(s).measure(m).voices) {
                        uses = *uses || std::ranges::any_of(voice.beats, [](const Beat& beat) {
                            return !beat.effects.whammyBar.isEmpty() ||
                                   beat.effects.barVibrato != Vibrato::None;
                        });
                    }
                }
            }
        }
        return *uses;
    }

    // Whether nothing else is written in the measure while `held` sounds, but the rest of its
    // `chord`. A note tied over from the measure before is written here too.
    [[nodiscard]] bool alone(const SoundingNote& held, bool chord) const {
        const Note& note = noteAt(held);
        const Fraction start = held.start - from_;
        const Fraction end = start + held.length;
        const auto& voices = voicesAt(held);
        for (std::size_t v = 0; v < voices.size(); ++v) {
            Fraction at;
            for (const Beat& beat : voices[v].beats) {
                const Fraction until = at + beat.duration.length();
                for (const Note& other : beat.notes) {
                    const bool own = &other == &note || (chord && v == held.voice && at == start) ||
                                     (v == held.voice && at > start &&
                                      other.effects.tiedFromPrevious && other.position &&
                                      (chord || other.position->string == note.position->string));
                    if (other.effects.letRing || (!own && at < end && until > start)) {
                        return false;
                    }
                }
                at = until;
            }
        }
        return true;
    }

    Performer& made_;
    const Song& song_;
    const TempoMap& tempo_;
    const PlayedStrokes& picked_;
    std::span<const SoundingNote> sounding_;
    // What is being read.
    const Habits* habits_ = nullptr;
    bool human_ = false;
    bool smart_ = false;
    float loose_ = 1.0f; // looseness() of the last gesture()
    std::size_t track_ = 0;
    std::size_t measure_ = 0;
    Fraction from_{};
    double lasts_ = 0.0; // seconds of the measure at the written tempo
    double since_ = 0.0; // sinceLast()
    // repeatSources() of each staff, by track, once it is read.
    std::vector<std::vector<std::vector<std::size_t>>> sources_;
    std::vector<std::optional<bool>> usesBar_; // by track, once it is asked
    // The line of a hand: its highest key now, and those of the measure.
    struct Hand {
        std::optional<int> top{};
        int sum = 0;
        int times = 0;
    };
    // Kept between measures.
    std::vector<Hand> hands_; // by staff
    std::vector<Hit> hits_;
    std::vector<Moment> moments_;
    std::vector<std::size_t> part_;
    std::vector<std::size_t> own_;
    // Notes joined since each string was picked, by track and staff.
    std::map<std::tuple<std::size_t, std::size_t, int>, int> joined_;
};

Performer::Performer(const Song& song, const TempoMap& tempo, const PlayedStrokes& picked,
                     std::span<const SoundingNote> sounding, std::span<const Fraction> written) {
    std::vector<std::uint8_t> touched(song.trackCount());
    std::vector<std::uint8_t> plays(song.trackCount());
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        const Track& track = song.track(t);
        const bool human = track.humanTouch() && hasPlayer(track.instrument());
        touched[t] = static_cast<std::uint8_t>(human);
        plays[t] = static_cast<std::uint8_t>(
            human || (track.smartArticulations() && choosesArticulations(track.instrument())));
    }
    if (!std::ranges::contains(plays, std::uint8_t{1})) {
        return;
    }
    wanders_ = std::ranges::none_of(
        sounding, [&touched](const SoundingNote& note) { return touched[note.track] == 0; });
    if (std::ranges::contains(touched, std::uint8_t{1})) {
        touched_ = std::move(touched);
    }
    strokes_.resize(sounding.size());
    Reader reader(*this, song, tempo, picked, sounding);
    std::vector<std::vector<std::size_t>> mine(song.trackCount());
    for (std::size_t i = 0; i < sounding.size();) {
        const std::size_t m = sounding[i].measure;
        for (; i < sounding.size() && sounding[i].measure == m; ++i) {
            if (plays[sounding[i].track] != 0) {
                mine[sounding[i].track].push_back(i);
            }
        }
        for (std::size_t t = 0; t < mine.size(); ++t) {
            if (!mine[t].empty()) {
                reader.read(t, m, written[m], mine[t]);
                mine[t].clear();
            }
        }
    }
}

Rendition Performer::of(std::size_t i, std::size_t pass, double time, double from) const noexcept {
    if (i >= strokes_.size()) {
        return {};
    }
    const Stroke& stroke = strokes_[i];
    Rendition made{.place = stroke.place,
                   .vibrato = stroke.vibrato,
                   .barVibrato = stroke.barVibrato,
                   .eased = stroke.eased};
    if (stroke.gesture == kNone) {
        return made;
    }
    const Gesture& gesture = gestures_[stroke.gesture];
    const double curve =
        kMeasure * (static_cast<double>(pass) + static_cast<double>(gesture.place));
    // Half of what strays is a habit, the same whenever the player comes to this place of a
    // measure, and half is new each time: of the hand, and of each note in it.
    const std::uint64_t hand = mixed(gesture.seed, pass + 1);
    const std::uint64_t own = mixed(hand, stroke.order + 1U);
    const std::uint64_t habit = mixed(gesture.seed, ~std::uint64_t{stroke.order});
    const auto both = [](std::uint64_t each, std::uint64_t always, double most) {
        constexpr double kShare = 0.7;
        return std::clamp((kShare * strayed(each)) + (kShare * strayed(always)), -most, most);
    };
    made.seed = own;
    made.together = hand;
    made.strummed = stroke.order < gesture.strings && gesture.spread > 0.0f;
    if (!stroke.ownTime) {
        const double drift = wanders_ ? kDrift : 0.0;
        made.hand = (drift * std::clamp(wandered(kPulse, curve), -2.5, 2.5)) +
                    (static_cast<double>(gesture.loose) * both(hand, gesture.seed, 2.5));
        // A gesture that would sound before the song, or before `from`, comes late and whole:
        // a flam with the beat it is written on, not with what another voice strikes there.
        const double late = static_cast<double>(stroke.late);
        const double beat = time - late;
        made.hand = std::max(made.hand, static_cast<double>(gesture.reach) + from - beat);
        if (late > 0.0 || stroke.offset < 0.0f) {
            made.hand = std::max(made.hand, static_cast<double>(gesture.graced) - beat);
        }
        double after = static_cast<double>(stroke.offset) +
                       (static_cast<double>(stroke.stray) * both(own, habit, 2.0));
        after +=
            static_cast<double>(gesture.hands) * strayed(mixed(hand, 0x100U + stroke.staff), 2.0);
        if (made.strummed) {
            const int last = gesture.strings - 1;
            double at = stroke.order;
            if (at > 0 && at < last) {
                at += kStringStrays * strayed(own, 2.0);
            }
            after += static_cast<double>(gesture.spread) *
                     (1.0 + (kSpreadStrays * strayed(mixed(hand, 0x200U), 2.0))) *
                     ((at / last) - static_cast<double>(gesture.early));
        }
        made.seconds = made.hand + after - late;
    }
    if (!stroke.ownForce && stroke.force > 0.0f) {
        const double strays = (0.5 * strayed(mixed(hand, 0x300U))) +
                              (0.5 * strayed(mixed(habit, 1))) + (0.6 * strayed(mixed(own, 1))) +
                              (kTires * wandered(mixed(kPulse, gesture.track + 1U), curve));
        made.force = stroke.force;
        made.velocity =
            stroke.weight + static_cast<int>(std::lround(static_cast<double>(stroke.force) *
                                                         std::clamp(strays, -2.3, 2.3)));
    }
    return made;
}

PitchTouch pitchTouchOf(const Track& track, const Note& note, bool alone,
                        std::uint64_t place) noexcept {
    const Instrument& instrument = track.instrument();
    const Habits* const habits = habitsOf(instrument);
    if (!track.humanTouch() || habits == nullptr || habits == &kDrums) {
        return {};
    }
    const bool fretless = habits == &kPlucked && instrument.midiProgram == kFretlessBass;
    const bool open = note.position && note.position->fret == 0;
    const double cents = open ? 0.0 : static_cast<double>(fretless ? kBowed.cents : habits->cents);
    // A steel string is pushed across the neck; a nylon one is rolled along it, but near the
    // nut, where it does not give.
    const bool pushed =
        habits == &kPlucked && !fretless &&
        (instrument.midiProgram != kNylonGuitar || (note.position && note.position->fret <= 3));
    return {.seed = place | 1U,
            .cents = alone ? cents * strayed(mixed(place, 1), 2.0) : 0.0,
            .pushed = pushed};
}

} // namespace ghostnote::core
