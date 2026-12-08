// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/midi.hpp>
#include <ghostnote/core/piano_roll.hpp>
#include <ghostnote/core/signature.hpp>
#include <ghostnote/core/transpose.hpp>
#include <ghostnote/core/tuning.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <format>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <numeric>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace ghostnote::core {

namespace {

constexpr std::array kNoteValues{
    NoteValue::DoubleWhole,  NoteValue::Whole,       NoteValue::Half,
    NoteValue::Quarter,      NoteValue::Eighth,      NoteValue::Sixteenth,
    NoteValue::ThirtySecond, NoteValue::SixtyFourth, NoteValue::HundredTwentyEighth,
};

// All non-tuplet durations (36 entries), ordered strictly descending by length.
const std::vector<Duration>& binaryCandidates() {
    static const std::vector<Duration> kCandidates = [] {
        std::vector<Duration> out;
        out.reserve(kNoteValues.size() * (Duration::kMaxDots + 1));
        for (const NoteValue value : kNoteValues) {
            for (int dots = Duration::kMaxDots; dots >= 0; --dots) {
                out.emplace_back(value, dots);
            }
        }
        std::ranges::sort(
            out, [](const Duration& a, const Duration& b) { return a.length() > b.length(); });
        return out;
    }();
    return kCandidates;
}

bool isPowerOfTwo(std::int64_t value) noexcept {
    return value > 0 && (value & (value - 1)) == 0;
}

std::int64_t oddPart(std::int64_t value) noexcept {
    while (value > 0 && (value & 1) == 0) {
        value >>= 1;
    }
    return value;
}

int largestPowerOfTwoBelow(int value) noexcept {
    int p = 1;
    while (p * 2 < value) {
        p *= 2;
    }
    return p;
}

// Solves binary fractions whose denominator is in {256, 512, 1024} by clearing
// denominators above 128 one layer at a time (1024 -> 512 -> 256 -> <=128), then
// finishing greedily on the 1/128 grid.
bool solveBinaryLayer(Fraction rem, std::vector<Duration>& out) {
    if (rem.isZero()) {
        return true;
    }
    const std::int64_t den = rem.denominator();
    if (!isPowerOfTwo(den) || den > 1024) {
        return false;
    }
    if (den <= 128) {
        for (const Duration& cand : binaryCandidates()) {
            const Fraction len = cand.length();
            if (len.denominator() > 128) {
                continue;
            }
            while (len <= rem) {
                out.push_back(cand);
                rem -= len;
            }
            if (rem.isZero()) {
                return true;
            }
        }
        return rem.isZero();
    }
    for (const Duration& cand : binaryCandidates()) {
        const Fraction len = cand.length();
        if (len.denominator() != den || len > rem) {
            continue;
        }
        std::vector<Duration> branch;
        if (solveBinaryLayer(rem - len, branch)) {
            out.push_back(cand);
            out.insert(out.end(), branch.begin(), branch.end());
            return true;
        }
    }
    return false;
}

std::vector<Duration> splitBinary(Fraction length) {
    if (length <= Fraction(0)) {
        return {};
    }
    if (!isPowerOfTwo(length.denominator())) {
        return {};
    }
    std::vector<Duration> prefix;
    const Duration doubleWhole(NoteValue::DoubleWhole);
    while (length > Fraction(15, 4)) {
        prefix.push_back(doubleWhole);
        length -= doubleWhole.length();
    }
    std::vector<Duration> tail;
    if (!solveBinaryLayer(length, tail)) {
        return {};
    }
    prefix.insert(prefix.end(), tail.begin(), tail.end());
    std::ranges::sort(prefix,
                      [](const Duration& a, const Duration& b) { return a.length() > b.length(); });
    return prefix;
}

std::vector<Duration> applyTuplet(const std::vector<Duration>& base, Tuplet tuplet) {
    std::vector<Duration> out;
    out.reserve(base.size());
    for (const Duration& d : base) {
        out.emplace_back(d.value(), d.dots(), tuplet);
    }
    return out;
}

struct DurationHint {
    bool has = false;
    Duration value{};
};

std::vector<Tuplet> candidateTupletsFor(std::int64_t odd, DurationHint preferred) {
    std::vector<Tuplet> tuplets;
    const auto add = [&](int actual, int normal) {
        if (actual >= 1 && normal >= 1 && actual <= Tuplet::kMaxCount &&
            normal <= Tuplet::kMaxCount) {
            const Tuplet t(actual, normal);
            if (!t.isNone() && !std::ranges::contains(tuplets, t)) {
                tuplets.push_back(t);
            }
        }
    };
    if (preferred.has && !preferred.value.tuplet().isNone()) {
        add(preferred.value.tuplet().actual(), preferred.value.tuplet().normal());
    }
    if (odd >= 3 && odd <= Tuplet::kMaxCount) {
        add(static_cast<int>(odd), largestPowerOfTwoBelow(static_cast<int>(odd)));
    }
    for (const auto& [actual, normal] :
         std::array<std::pair<int, int>, 5>{{{3, 2}, {5, 4}, {7, 4}, {9, 8}, {6, 4}}}) {
        add(actual, normal);
    }
    return tuplets;
}

// Single tuplet duration matching `length` (up to `maxDots` dots).
std::optional<Duration> singleTupletDuration(const Fraction& length,
                                             const std::vector<Tuplet>& tuplets, int maxDots) {
    for (const Tuplet& tuplet : tuplets) {
        const Fraction scaled = length / tuplet.ratio();
        if (!isPowerOfTwo(scaled.denominator()) || scaled.denominator() > 1024) {
            continue;
        }
        const std::vector<Duration> parts = splitBinary(scaled);
        if (parts.size() == 1 && parts.front().dots() <= maxDots) {
            return Duration(parts.front().value(), parts.front().dots(), tuplet);
        }
    }
    return std::nullopt;
}

// Decomposes an arbitrary fraction whose odd denominator factor may exceed 64
// by stripping one prime-power factor <= 64 at a time.
bool decomposeMixedTuplets(Fraction rem, DurationHint preferred, std::vector<Duration>& out,
                           int depth) {
    if (rem.isZero()) {
        return true;
    }
    if (depth <= 0) {
        return false;
    }
    if (const std::vector<Duration> binary = splitBinary(rem); !binary.empty()) {
        out.insert(out.end(), binary.begin(), binary.end());
        return true;
    }
    const std::int64_t odd = oddPart(rem.denominator());
    const std::vector<Tuplet> tuplets = candidateTupletsFor(odd, preferred);
    if (const std::optional<Duration> one =
            singleTupletDuration(rem, tuplets, Duration::kMaxDots)) {
        out.push_back(*one);
        return true;
    }
    // Extract a plain power-of-2 duration when that leaves a clean tuplet.
    for (const NoteValue value : kNoteValues) {
        const Duration plain(value);
        const Fraction plainLen = plain.length();
        if (plainLen >= rem) {
            continue;
        }
        const Fraction rest = rem - plainLen;
        const std::vector<Tuplet> restTuplets =
            candidateTupletsFor(oddPart(rest.denominator()), preferred);
        if (const std::optional<Duration> single = singleTupletDuration(rest, restTuplets, 1)) {
            out.push_back(plain);
            out.push_back(*single);
            return true;
        }
    }
    // Fall back to peeling a single tuplet unit that reduces `odd` or fits inside
    // a single candidate tuplet family.
    for (const Tuplet& tuplet : tuplets) {
        const Fraction scaled = rem / tuplet.ratio();
        if (const std::vector<Duration> base = splitBinary(scaled); !base.empty()) {
            const std::vector<Duration> mapped = applyTuplet(base, tuplet);
            out.insert(out.end(), mapped.begin(), mapped.end());
            return true;
        }
    }
    // Mixed tuplet sum (e.g. 1/12 + 1/20 + 1/28): find a factor p <= 64 of `odd`
    // and subtract a valid Duration whose odd denominator is p, cancelling p.
    for (int p = 3; p <= Tuplet::kMaxCount; ++p) {
        if (odd % p != 0) {
            continue;
        }
        const Tuplet tuplet(p, largestPowerOfTwoBelow(p));
        for (const NoteValue value : kNoteValues) {
            const Duration cand(value, 0, tuplet);
            const Fraction candLen = cand.length();
            if (candLen >= rem) {
                continue;
            }
            const Fraction next = rem - candLen;
            if (oddPart(next.denominator()) < odd) {
                std::vector<Duration> sub;
                if (decomposeMixedTuplets(next, preferred, sub, depth - 1)) {
                    out.push_back(cand);
                    out.insert(out.end(), sub.begin(), sub.end());
                    return true;
                }
            }
        }
    }
    // Last resort: peel largest plain durations down until tuplet remainder solves.
    for (const NoteValue value : kNoteValues) {
        const Duration plain(value);
        const Fraction plainLen = plain.length();
        if (plainLen < rem) {
            std::vector<Duration> sub;
            if (decomposeMixedTuplets(rem - plainLen, preferred, sub, depth - 1)) {
                out.push_back(plain);
                out.insert(out.end(), sub.begin(), sub.end());
                return true;
            }
        }
    }
    return false;
}

bool sumEquals(const std::vector<Duration>& durations, const Fraction& expected) {
    Fraction total;
    for (const Duration& d : durations) {
        total += d.length();
    }
    return total == expected;
}

std::vector<Duration> splitDurationsWithHint(const Fraction& length, DurationHint preferred) {
    if (length <= Fraction(0)) {
        return {};
    }
    if (preferred.has && preferred.value.length() == length) {
        return {preferred.value};
    }
    if (std::vector<Duration> binary = splitBinary(length); !binary.empty()) {
        return binary;
    }
    std::vector<Duration> out;
    if (!decomposeMixedTuplets(length, preferred, out, 8) || !sumEquals(out, length)) {
        return {};
    }
    return out;
}

// ---- Song & measure workspace -----------------------------------------------

void checkTrackStaffMeasureVoice(const Song& song, std::size_t track, std::size_t staff,
                                 std::size_t measure, std::size_t voice) {
    const Track& tr = song.track(track);
    const Staff& st = tr.staff(staff);
    (void)st.measure(measure);
    if (voice >= Measure::kMaxVoices) {
        throw std::out_of_range("piano_roll: no such voice");
    }
}

[[nodiscard]] std::unique_ptr<Command>
finalizeMeasureCommands(std::vector<std::unique_ptr<Command>> commands,
                        std::string_view commandName) {
    if (commands.empty()) {
        return nullptr;
    }
    if (commands.size() == 1) {
        return std::move(commands.front());
    }
    return std::make_unique<CommandGroup>(std::string(commandName), std::move(commands));
}

class MeasureWorkspace {
public:
    MeasureWorkspace(const Song& song, std::size_t track, std::size_t staff)
        : track_(track), staffIndex_(staff), staff_(song.track(track).staff(staff)) {}

    [[nodiscard]] const Measure& read(std::size_t m) const {
        if (const auto it = edited_.find(m); it != edited_.end()) {
            return it->second;
        }
        return staff_.measure(m);
    }

    [[nodiscard]] Measure& edit(std::size_t m) {
        auto [it, inserted] = edited_.try_emplace(m);
        if (inserted) {
            it->second = staff_.measure(m);
        }
        return it->second;
    }

    [[nodiscard]] std::unique_ptr<Command> buildCommand(std::string_view commandName) {
        std::vector<std::unique_ptr<Command>> commands;
        for (auto& [m, content] : edited_) {
            if (content != staff_.measure(m)) {
                commands.push_back(std::make_unique<ReplaceMeasure>(
                    track_, staffIndex_, m, std::move(content), std::string(commandName)));
            }
        }
        return finalizeMeasureCommands(std::move(commands), commandName);
    }

private:
    std::size_t track_ = 0;
    std::size_t staffIndex_ = 0;
    const Staff& staff_;
    std::map<std::size_t, Measure> edited_{};
};

struct MeasureKey {
    std::size_t track = 0;
    std::size_t staff = 0;
    std::size_t measure = 0;

    friend auto operator<=>(const MeasureKey&, const MeasureKey&) = default;
};

class SongMeasureWorkspace {
public:
    explicit SongMeasureWorkspace(const Song& song) : song_(song) {}

    [[nodiscard]] Measure& edit(std::size_t track, std::size_t staff, std::size_t measure) {
        const MeasureKey key{.track = track, .staff = staff, .measure = measure};
        auto [it, inserted] = edited_.try_emplace(key);
        if (inserted) {
            it->second = song_.track(track).staff(staff).measure(measure);
        }
        return it->second;
    }

    [[nodiscard]] std::unique_ptr<Command> buildCommand(std::string_view commandName) {
        std::vector<std::unique_ptr<Command>> commands;
        for (auto& [key, content] : edited_) {
            if (content != song_.track(key.track).staff(key.staff).measure(key.measure)) {
                commands.push_back(std::make_unique<ReplaceMeasure>(key.track, key.staff,
                                                                    key.measure, std::move(content),
                                                                    std::string(commandName)));
            }
        }
        return finalizeMeasureCommands(std::move(commands), commandName);
    }

private:
    const Song& song_;
    std::map<MeasureKey, Measure> edited_{};
};

bool isDrumStaff(const Track& track, const Staff& staff) {
    return staff.clef() == Clef::Percussion ||
           track.instrument().kind == InstrumentKind::Percussion;
}

int drumLaneFor(int midiKey) {
    const auto pieces = drumPieces();
    const auto found = std::ranges::find(pieces, midiKey, &DrumPiece::key);
    return found == pieces.end() ? 1 : static_cast<int>(found - pieces.begin()) + 1;
}

int floorDiv(int value, int divisor) {
    const int quotient = value / divisor;
    return quotient * divisor > value ? quotient - 1 : quotient;
}

Interval writtenInterval(int offset) {
    const int octaves = floorDiv(offset, kSemitonesPerOctave);
    const int chromatic = offset - kSemitonesPerOctave * octaves;
    return Interval{.steps = static_cast<int>(std::lround(chromatic * 7.0 / 12.0)) + 7 * octaves,
                    .semitones = offset};
}

Interval inverse(Interval interval) {
    return Interval{.steps = -interval.steps, .semitones = -interval.semitones};
}

Pitch spellPitch(const Song& song, std::size_t trackIdx, std::size_t staffIdx, std::size_t measure,
                 int midiKey) {
    const Track& track = song.track(trackIdx);
    const Staff& staff = track.staff(staffIdx);
    if (isDrumStaff(track, staff)) {
        return Pitch::fromMidi(midiKey);
    }
    const KeySignature& concertKey = song.measureHeader(measure).keySignature;
    const int offset = track.instrument().writtenOffset;
    if (offset == 0) {
        return concertKey.spell(midiKey);
    }
    const int writtenMidi = midiKey + offset;
    if (isMidi(writtenMidi)) {
        const Interval toWritten = writtenInterval(offset);
        const KeySignature writtenKey = transposed(concertKey, toWritten);
        if (const std::optional<Pitch> concert =
                transposed(writtenKey.spell(writtenMidi), inverse(toWritten))) {
            return *concert;
        }
    }
    return concertKey.spell(midiKey);
}

std::optional<Dynamic> struckDynamic(const std::vector<Note>& notes) {
    std::optional<Dynamic> loudest;
    for (const Note& note : notes) {
        if (!note.effects.tiedFromPrevious && (!loudest || note.effects.dynamic > *loudest)) {
            loudest = note.effects.dynamic;
        }
    }
    return loudest;
}

Dynamic dynamicAtOffset(const Staff& staff, std::size_t measure, const Fraction& until) {
    for (std::size_t m = measure + 1; m-- > 0;) {
        std::optional<Fraction> latest;
        std::optional<Dynamic> loudest;
        for (const Voice& voice : staff.measure(m).voices) {
            Fraction start;
            for (const Beat& beat : voice.beats) {
                if (m == measure && until < start) {
                    break;
                }
                if (const std::optional<Dynamic> struck = struckDynamic(beat.notes)) {
                    if (!latest || *latest < start) {
                        latest = start;
                        loudest = struck;
                    } else if (*latest == start && *struck > *loudest) {
                        loudest = struck;
                    }
                }
                start += beat.duration.length();
            }
        }
        if (loudest) {
            return *loudest;
        }
    }
    return Dynamic::MF;
}

// Note effects carried onto tied continuations (same split semantics as
// validation.cpp: attack-only articulations stay on the attack).
NoteEffects continuationNoteEffects(const NoteEffects& from) {
    NoteEffects tied;
    tied.harmonic = from.harmonic;
    tied.trill = from.trill;
    tied.tiedFromPrevious = true;
    tied.vibrato = from.vibrato;
    tied.palmMute = from.palmMute;
    tied.deadNote = from.deadNote;
    tied.ghost = from.ghost;
    tied.letRing = from.letRing;
    tied.dynamic = from.dynamic;
    tied.velocity = from.velocity;
    return tied;
}

BeatEffects restEffects(const BeatEffects& effects) {
    return BeatEffects{.hairpin = effects.hairpin,
                       .fermata = effects.fermata,
                       .slur = effects.slur,
                       .ottava = effects.ottava,
                       .pedal = effects.pedal};
}

BeatEffects continuationBeatEffects(const BeatEffects& from) {
    BeatEffects tied;
    tied.tremoloPicking = from.tremoloPicking;
    tied.hairpin = from.hairpin;
    tied.slur = from.slur;
    tied.ottava = from.ottava;
    tied.pedal = from.pedal == Pedal::None ? Pedal::None : Pedal::Down;
    return tied;
}

void insertNoteInCanonicalOrder(Beat& beat, Note note, const Track& track, const Staff& staff) {
    if (staff.isFretted() && note.position) {
        const int string = note.position->string;
        const auto lower = std::ranges::find_if(beat.notes, [string](const Note& existing) {
            return existing.position && existing.position->string > string;
        });
        beat.notes.insert(lower, std::move(note));
        return;
    }
    if (isDrumStaff(track, staff)) {
        const auto pieces = drumPieces();
        const auto laneOf = [&pieces](const Note& n) {
            const auto found = std::ranges::find(pieces, n.pitch.midiNumber(), &DrumPiece::key);
            return static_cast<std::size_t>(found - pieces.begin());
        };
        const std::size_t lane = laneOf(note);
        const auto lower = std::ranges::find_if(
            beat.notes, [&](const Note& existing) { return laneOf(existing) > lane; });
        beat.notes.insert(lower, std::move(note));
        return;
    }
    const int pitch = note.pitch.midiNumber();
    const auto lower = std::ranges::find_if(
        beat.notes, [pitch](const Note& existing) { return existing.pitch.midiNumber() < pitch; });
    beat.notes.insert(lower, std::move(note));
}

// ---- Forward/backward tie chain helpers -------------------------------------

struct StringChoice {
    bool present = false;
    int value = 0;
};

struct ChainNote {
    std::size_t measure = 0;
    std::size_t beat = 0;
    std::size_t note = 0;
    Duration duration{};
    Fraction length{};
    bool otherNotes = false;
};

bool matchesNoteIdentity(const Note& cand, int midi, StringChoice string) {
    if (cand.pitch.midiNumber() != midi) {
        return false;
    }
    if (string.present) {
        return cand.position && cand.position->string == string.value;
    }
    return !cand.position;
}

std::vector<ChainNote> collectForwardChain(const Song& song, const RollNoteRef& ref) {
    const Staff& staff = song.track(ref.track).staff(ref.staff);
    const Voice& startVoice = staff.measure(ref.measure).voices[ref.voice];
    if (ref.beat >= startVoice.beats.size() ||
        ref.note >= startVoice.beats[ref.beat].notes.size()) {
        return {};
    }
    const Beat& headBeat = startVoice.beats[ref.beat];
    const Note& headNote = headBeat.notes[ref.note];
    const int midi = headNote.pitch.midiNumber();
    StringChoice string;
    if (headNote.position) {
        string = {.present = true, .value = headNote.position->string};
    }

    std::vector<ChainNote> chain;
    chain.push_back(ChainNote{.measure = ref.measure,
                              .beat = ref.beat,
                              .note = ref.note,
                              .duration = headBeat.duration,
                              .length = headBeat.duration.length(),
                              .otherNotes = headBeat.notes.size() > 1});

    std::size_t m = ref.measure;
    std::size_t b = ref.beat;
    for (;;) {
        const Voice& v = staff.measure(m).voices[ref.voice];
        if (b + 1 < v.beats.size()) {
            ++b;
        } else {
            if (m + 1 >= staff.measureCount()) {
                break;
            }
            if (v.isEmpty() || v.length() != song.measureHeader(m).timeSignature.measureLength()) {
                break;
            }
            ++m;
            b = 0;
            if (staff.measure(m).voices[ref.voice].beats.empty()) {
                break;
            }
        }
        const Beat& nextBeat = staff.measure(m).voices[ref.voice].beats[b];
        std::optional<std::size_t> matchedNote;
        for (std::size_t ni = 0; ni < nextBeat.notes.size(); ++ni) {
            const Note& cand = nextBeat.notes[ni];
            if (cand.effects.tiedFromPrevious && matchesNoteIdentity(cand, midi, string)) {
                matchedNote = ni;
                break;
            }
        }
        if (!matchedNote) {
            break;
        }
        chain.push_back(ChainNote{.measure = m,
                                  .beat = b,
                                  .note = *matchedNote,
                                  .duration = nextBeat.duration,
                                  .length = nextBeat.duration.length(),
                                  .otherNotes = nextBeat.notes.size() > 1});
    }
    return chain;
}

void removeChainFromWorkspace(MeasureWorkspace& ws, std::size_t voiceIdx,
                              const std::vector<ChainNote>& chain) {
    // Process in reverse so erasing/modifying doesn't shift indices of earlier entries.
    for (std::size_t i = chain.size(); i-- > 0;) {
        const ChainNote& item = chain[i];
        Beat& beat = ws.edit(item.measure).voices[voiceIdx].beats[item.beat];
        beat.notes.erase(beat.notes.begin() + static_cast<std::ptrdiff_t>(item.note));
        if (beat.notes.empty()) {
            beat.effects = restEffects(beat.effects);
            beat.graces.clear();
        }
    }
}

// ---- Fretted string placement (ADR-0196) ------------------------------------

struct TargetSlice {
    std::size_t measure = 0;
    Fraction offset{};
    std::vector<int> occupiedStrings{};
    std::vector<FretPosition> chordPositions{};
};

struct HandEstimate {
    int fret = 1;
    bool lowNeck = true;
};

int medianOf(std::vector<int> values) {
    const std::size_t mid = values.size() / 2;
    std::nth_element(values.begin(), values.begin() + static_cast<std::ptrdiff_t>(mid),
                     values.end());
    return values[mid];
}

HandEstimate estimateHandFret(const Song& song, const MeasureWorkspace& ws, std::size_t staffIdx,
                              std::size_t trackIdx, std::size_t anchorMeasure,
                              const Fraction& anchorOffset,
                              const std::vector<FretPosition>& chordPositions) {
    std::vector<int> chordFrets;
    for (const FretPosition& pos : chordPositions) {
        if (pos.fret > 0) {
            chordFrets.push_back(pos.fret);
        }
    }
    if (!chordFrets.empty()) {
        return {.fret = medianOf(std::move(chordFrets)), .lowNeck = false};
    }

    struct FretDist {
        Fraction distance{};
        int fret = 0;
    };
    const auto collectMeasure = [&](std::size_t m, const Fraction& baseOffset,
                                    std::vector<FretDist>& out) {
        const Measure& content = ws.read(m);
        for (const Voice& voice : content.voices) {
            Fraction start;
            for (const Beat& beat : voice.beats) {
                const Fraction dist = start >= baseOffset ? start - baseOffset : baseOffset - start;
                for (const Note& note : beat.notes) {
                    if (note.position && note.position->fret > 0) {
                        out.push_back({.distance = dist, .fret = note.position->fret});
                    }
                }
                start += beat.duration.length();
            }
        }
    };

    std::vector<FretDist> nearby;
    collectMeasure(anchorMeasure, anchorOffset, nearby);
    if (!nearby.empty()) {
        std::ranges::sort(nearby, [](const FretDist& a, const FretDist& b) {
            if (a.distance != b.distance) {
                return a.distance < b.distance;
            }
            return a.fret < b.fret;
        });
        constexpr std::size_t kWindow = 4;
        std::vector<int> frets;
        const std::size_t take = std::min(kWindow, nearby.size());
        for (std::size_t i = 0; i < take; ++i) {
            frets.push_back(nearby[i].fret);
        }
        return {.fret = medianOf(std::move(frets)), .lowNeck = false};
    }

    const Staff& staff = song.track(trackIdx).staff(staffIdx);
    const std::size_t count = staff.measureCount();
    for (std::size_t delta = 1; delta < count; ++delta) {
        std::vector<FretDist> adj;
        if (anchorMeasure >= delta) {
            const std::size_t leftM = anchorMeasure - delta;
            const Fraction leftLen = song.measureHeader(leftM).timeSignature.measureLength();
            collectMeasure(leftM, leftLen, adj);
        }
        if (anchorMeasure + delta < count) {
            collectMeasure(anchorMeasure + delta, Fraction(0), adj);
        }
        if (!adj.empty()) {
            std::ranges::sort(adj, [](const FretDist& a, const FretDist& b) {
                if (a.distance != b.distance) {
                    return a.distance < b.distance;
                }
                return a.fret < b.fret;
            });
            std::vector<int> frets;
            const std::size_t take = std::min<std::size_t>(4, adj.size());
            for (std::size_t i = 0; i < take; ++i) {
                frets.push_back(adj[i].fret);
            }
            return {.fret = medianOf(std::move(frets)), .lowNeck = false};
        }
    }
    return {.fret = 1, .lowNeck = true};
}

struct PlacedStringResult {
    int string = 0;
    std::optional<Refusal> refused{};
};

struct FretLookup {
    bool ok = false;
    int fret = 0;
};

PlacedStringResult chooseFrettedString(const Song& song, const MeasureWorkspace& ws,
                                       std::size_t trackIdx, std::size_t staffIdx,
                                       const std::vector<TargetSlice>& targets, int midiKey,
                                       const NoteEffects& effects, StringChoice preferredString,
                                       bool fingerLocked) {
    const Staff& staff = song.track(trackIdx).staff(staffIdx);
    const int capo = staff.capo();
    const auto fretOn = [&](std::size_t measure, int string) -> FretLookup {
        const Tuning* tuning = staff.tuningAt(measure);
        if (tuning == nullptr || string < 1 || string > tuning->stringCount()) {
            return {};
        }
        return {.ok = true, .fret = midiKey - tuning->openString(string).midiNumber() - capo};
    };
    const auto occupiedOn = [&](const TargetSlice& slice, int string) {
        return std::ranges::contains(slice.occupiedStrings, string);
    };

    if (fingerLocked && preferredString.present) {
        for (const TargetSlice& slice : targets) {
            const FretLookup lookup = fretOn(slice.measure, preferredString.value);
            if (!lookup.ok) {
                return {.refused = Refusal::NoString};
            }
            if (lookup.fret < 0 || capo + lookup.fret > Tuning::kMaxFret) {
                return {.refused = Refusal::OffTheNeck};
            }
            if (occupiedOn(slice, preferredString.value)) {
                return {.refused = Refusal::NoString};
            }
        }
        return {.string = preferredString.value};
    }

    const auto fitsAll = [&](int string) {
        for (const TargetSlice& slice : targets) {
            const FretLookup lookup = fretOn(slice.measure, string);
            if (!lookup.ok || lookup.fret < 0 || capo + lookup.fret > Tuning::kMaxFret ||
                occupiedOn(slice, string)) {
                return false;
            }
        }
        return true;
    };

    if (preferredString.present && fitsAll(preferredString.value)) {
        return {.string = preferredString.value};
    }

    const Tuning* firstTuning = staff.tuningAt(targets.front().measure);
    if (firstTuning == nullptr) {
        return {.refused = Refusal::NoString};
    }
    const HandEstimate hand =
        estimateHandFret(song, ws, staffIdx, trackIdx, targets.front().measure,
                         targets.front().offset, targets.front().chordPositions);
    const bool preferFretted = !effects.bend.isEmpty() || effects.vibrato != Vibrato::None;

    struct CandidateScore {
        bool openPenalty = false;
        int fretDist = 0;
        int prefDist = 0;
        int fret = 0;
        int string = 0;

        bool operator<(const CandidateScore& other) const noexcept {
            if (openPenalty != other.openPenalty) {
                return !openPenalty;
            }
            if (fretDist != other.fretDist) {
                return fretDist < other.fretDist;
            }
            if (prefDist != other.prefDist) {
                return prefDist < other.prefDist;
            }
            if (fret != other.fret) {
                return fret < other.fret;
            }
            return string < other.string;
        }
    };

    std::optional<CandidateScore> best;
    for (int s = 1; s <= firstTuning->stringCount(); ++s) {
        if (!fitsAll(s)) {
            continue;
        }
        const int fret0 = fretOn(targets.front().measure, s).fret;
        const int fretDist =
            hand.lowNeck ? (fret0 <= 3 ? 0 : fret0 - 3) : std::abs(fret0 - hand.fret);
        const CandidateScore score{
            .openPenalty = preferFretted && fret0 == 0,
            .fretDist = fretDist,
            .prefDist = preferredString.present ? std::abs(s - preferredString.value) : 0,
            .fret = fret0,
            .string = s,
        };
        if (!best || score < *best) {
            best = score;
        }
    }
    if (!best) {
        return {.refused = Refusal::NoString};
    }
    return {.string = best->string};
}

// ---- Insertion planner & executor ------------------------------------------

struct PlannedMeasure {
    std::size_t measure = 0;
    Fraction offset{};
    std::vector<Duration> sliceDurations{};
    std::vector<Duration> leadingRests{};
    std::vector<Duration> trailingRests{};
    bool joinExisting = false;
    bool alreadyHasMidi = false;
    std::size_t firstOverlap = 0;
    std::size_t lastOverlap = 0;
    bool overlapValid = false;
};

struct InsertOutcome {
    Caret caret{};
    std::optional<Refusal> refused{};
    bool alreadyPresent = false;
};

InsertOutcome
insertNoteIntoWorkspace(const Song& song, MeasureWorkspace& ws, std::size_t trackIdx,
                        std::size_t staffIdx, std::size_t voiceIdx, std::size_t startMeasure,
                        const Fraction& startOffset, int midiKey, const Fraction& totalLength,
                        DurationHint preferredDuration, const NoteEffects& attackEffects,
                        StringChoice preferredString, bool fingerLocked, bool allowDuplicateMerge) {
    const Track& track = song.track(trackIdx);
    const Staff& staff = track.staff(staffIdx);
    Caret outCaret{.track = trackIdx,
                   .staff = staffIdx,
                   .measure = startMeasure,
                   .voice = voiceIdx,
                   .beat = 0,
                   .string = preferredString.present ? preferredString.value : 1};

    if (!isMidi(midiKey)) {
        return {.caret = outCaret, .refused = Refusal::OutOfRange};
    }

    std::vector<PlannedMeasure> plans;
    std::vector<TargetSlice> targets;
    Fraction remaining = totalLength;
    for (std::size_t m = startMeasure; remaining > Fraction(0) && m < song.measureCount(); ++m) {
        const Fraction offsetInM = m == startMeasure ? startOffset : Fraction(0);
        const Fraction mLen = song.measureHeader(m).timeSignature.measureLength();
        if (offsetInM >= mLen) {
            break;
        }
        const Fraction sliceLen = std::min(remaining, mLen - offsetInM);
        const Fraction sliceEnd = offsetInM + sliceLen;
        DurationHint pref;
        if (m == startMeasure && preferredDuration.has &&
            preferredDuration.value.length() == sliceLen) {
            pref = preferredDuration;
        }
        std::vector<Duration> sliceDurations = splitDurationsWithHint(sliceLen, pref);
        if (sliceDurations.empty()) {
            return {.caret = outCaret, .refused = Refusal::NothingAtCaret};
        }

        const Voice& voice = ws.read(m).voices[voiceIdx];
        std::vector<Fraction> starts;
        std::vector<Fraction> ends;
        starts.reserve(voice.beats.size());
        ends.reserve(voice.beats.size());
        Fraction cursor;
        for (const Beat& beat : voice.beats) {
            starts.push_back(cursor);
            cursor += beat.duration.length();
            ends.push_back(cursor);
        }
        const Fraction voiceLen = cursor;

        PlannedMeasure plan{
            .measure = m, .offset = offsetInM, .sliceDurations = std::move(sliceDurations)};
        TargetSlice slice{.measure = m, .offset = offsetInM};

        if (offsetInM >= voiceLen) {
            std::size_t tailRestStart = voice.beats.size();
            while (tailRestStart > 0 && voice.beats[tailRestStart - 1].isRest() &&
                   voice.beats[tailRestStart - 1].effects == BeatEffects{}) {
                --tailRestStart;
            }
            if (offsetInM > voiceLen && tailRestStart < voice.beats.size()) {
                plan.firstOverlap = tailRestStart;
                plan.lastOverlap = voice.beats.size() - 1;
                plan.overlapValid = true;
                plan.leadingRests =
                    splitDurationsWithHint(offsetInM - starts[tailRestStart], DurationHint{});
                if (plan.leadingRests.empty()) {
                    return {.caret = outCaret, .refused = Refusal::NothingAtCaret};
                }
            } else {
                const Fraction gap = offsetInM - voiceLen;
                if (gap > Fraction(0)) {
                    plan.leadingRests = splitDurationsWithHint(gap, DurationHint{});
                    if (plan.leadingRests.empty()) {
                        return {.caret = outCaret, .refused = Refusal::NothingAtCaret};
                    }
                }
            }
        } else {
            bool hasOverlap = false;
            std::size_t firstOverlap = 0;
            std::size_t lastOverlap = 0;
            for (std::size_t b = 0; b < voice.beats.size(); ++b) {
                if (ends[b] > offsetInM && starts[b] < sliceEnd) {
                    if (!hasOverlap) {
                        firstOverlap = b;
                        hasOverlap = true;
                    }
                    lastOverlap = b;
                }
            }
            if (!hasOverlap) {
                return {.caret = outCaret, .refused = Refusal::NothingAtCaret};
            }
            plan.firstOverlap = firstOverlap;
            plan.lastOverlap = lastOverlap;
            plan.overlapValid = true;

            if (firstOverlap == lastOverlap && !voice.beats[firstOverlap].isRest()) {
                const Beat& existing = voice.beats[firstOverlap];
                if (starts[firstOverlap] != offsetInM || ends[firstOverlap] != sliceEnd ||
                    plan.sliceDurations.size() != 1) {
                    return {.caret = outCaret, .refused = Refusal::NothingAtCaret};
                }
                plan.joinExisting = true;
                for (const Note& existingNote : existing.notes) {
                    if (existingNote.position) {
                        slice.occupiedStrings.push_back(existingNote.position->string);
                        slice.chordPositions.push_back(*existingNote.position);
                    }
                    if (existingNote.pitch.midiNumber() == midiKey) {
                        if (!staff.isFretted() || !preferredString.present ||
                            (existingNote.position &&
                             existingNote.position->string == preferredString.value)) {
                            plan.alreadyHasMidi = true;
                        }
                    }
                }
            } else {
                for (std::size_t b = firstOverlap; b <= lastOverlap; ++b) {
                    if (!voice.beats[b].isRest()) {
                        return {.caret = outCaret, .refused = Refusal::NothingAtCaret};
                    }
                }
                const Fraction regionStart = starts[firstOverlap];
                const Fraction regionEnd = ends[lastOverlap];
                const Fraction leadLen = offsetInM - regionStart;
                if (leadLen > Fraction(0)) {
                    plan.leadingRests = splitDurationsWithHint(leadLen, DurationHint{});
                    if (plan.leadingRests.empty()) {
                        return {.caret = outCaret, .refused = Refusal::NothingAtCaret};
                    }
                }
                if (regionEnd > sliceEnd) {
                    plan.trailingRests =
                        splitDurationsWithHint(regionEnd - sliceEnd, DurationHint{});
                    if (plan.trailingRests.empty()) {
                        return {.caret = outCaret, .refused = Refusal::NothingAtCaret};
                    }
                }
            }
        }
        plans.push_back(std::move(plan));
        targets.push_back(std::move(slice));
        remaining -= sliceLen;
    }

    if (plans.empty()) {
        return {.caret = outCaret, .refused = Refusal::NothingAtCaret};
    }

    // If every slice joins an existing beat that already holds this exact pitch
    // (and string if specified), and duplicate merge isn't needed (addRollNote),
    // report alreadyPresent so caller returns no-op.
    const bool allDuplicate = std::ranges::all_of(
        plans, [](const PlannedMeasure& p) { return p.joinExisting && p.alreadyHasMidi; });
    if (allDuplicate) {
        const auto& p0 = plans.front();
        const Beat& beat = ws.read(p0.measure).voices[voiceIdx].beats[p0.firstOverlap];
        for (const Note& n : beat.notes) {
            if (n.pitch.midiNumber() == midiKey) {
                outCaret.beat = p0.firstOverlap;
                if (staff.isFretted() && n.position) {
                    outCaret.string = n.position->string;
                } else if (isDrumStaff(track, staff)) {
                    outCaret.string = drumLaneFor(midiKey);
                } else {
                    outCaret.string = 1;
                }
                break;
            }
        }
        if (!allowDuplicateMerge) {
            return {.caret = outCaret, .alreadyPresent = true};
        }
        return {.caret = outCaret};
    }

    int chosenString = 1;
    if (staff.isFretted()) {
        const PlacedStringResult placed =
            chooseFrettedString(song, ws, trackIdx, staffIdx, targets, midiKey, attackEffects,
                                preferredString, fingerLocked);
        if (placed.refused) {
            return {.caret = outCaret, .refused = placed.refused};
        }
        chosenString = placed.string;
        outCaret.string = chosenString;
    } else if (isDrumStaff(track, staff)) {
        outCaret.string = drumLaneFor(midiKey);
    } else {
        outCaret.string = 1;
    }

    bool attackWritten = false;
    for (const PlannedMeasure& plan : plans) {
        Measure& measure = ws.edit(plan.measure);
        std::vector<Beat>& beats = measure.voices[voiceIdx].beats;
        const Pitch spelled = spellPitch(song, trackIdx, staffIdx, plan.measure, midiKey);
        std::optional<FretPosition> pos;
        if (staff.isFretted()) {
            const Tuning& tuning = *staff.tuningAt(plan.measure);
            const int fret = midiKey - tuning.openString(chosenString).midiNumber() - staff.capo();
            pos = FretPosition{.string = static_cast<std::int8_t>(chosenString),
                               .fret = static_cast<std::int8_t>(fret)};
        }
        const auto makeNote = [&](bool isAttack) {
            return Note{.pitch = spelled,
                        .position = pos,
                        .effects =
                            isAttack ? attackEffects : continuationNoteEffects(attackEffects)};
        };

        if (plan.joinExisting) {
            if (plan.measure == startMeasure) {
                outCaret.beat = plan.firstOverlap;
            }
            if (!plan.alreadyHasMidi) {
                insertNoteInCanonicalOrder(beats[plan.firstOverlap], makeNote(!attackWritten),
                                           track, staff);
            }
            attackWritten = true;
            continue;
        }

        BeatEffects carriedRest{};
        bool preserveFirstRestMetadata = false;
        if (plan.overlapValid && plan.firstOverlap == plan.lastOverlap) {
            carriedRest = restEffects(beats[plan.firstOverlap].effects);
            preserveFirstRestMetadata = true;
        }

        std::vector<Beat> inserted;
        inserted.reserve(plan.leadingRests.size() + plan.sliceDurations.size() +
                         plan.trailingRests.size());
        for (const Duration& d : plan.leadingRests) {
            Beat rest{.duration = d};
            if (preserveFirstRestMetadata && inserted.empty()) {
                rest.effects = carriedRest;
            }
            inserted.push_back(std::move(rest));
        }
        const std::size_t attackOffsetInInserted = inserted.size();
        for (const Duration& d : plan.sliceDurations) {
            Beat noteBeat{.duration = d, .notes = {makeNote(!attackWritten)}};
            if (preserveFirstRestMetadata && inserted.empty()) {
                noteBeat.effects = carriedRest;
            }
            inserted.push_back(std::move(noteBeat));
            attackWritten = true;
        }
        for (const Duration& d : plan.trailingRests) {
            inserted.push_back(Beat{.duration = d});
        }

        if (!plan.overlapValid) {
            if (plan.measure == startMeasure) {
                outCaret.beat = beats.size() + attackOffsetInInserted;
            }
            beats.insert(beats.end(), std::make_move_iterator(inserted.begin()),
                         std::make_move_iterator(inserted.end()));
        } else {
            if (plan.measure == startMeasure) {
                outCaret.beat = plan.firstOverlap + attackOffsetInInserted;
            }
            const auto eraseBegin = beats.begin() + static_cast<std::ptrdiff_t>(plan.firstOverlap);
            const auto eraseEnd = beats.begin() + static_cast<std::ptrdiff_t>(plan.lastOverlap) + 1;
            const auto insertPos = beats.erase(eraseBegin, eraseEnd);
            beats.insert(insertPos, std::make_move_iterator(inserted.begin()),
                         std::make_move_iterator(inserted.end()));
        }
    }

    return {.caret = outCaret};
}

int noteCaretString(const Track& track, const Staff& staff, const Note& note) {
    if (staff.isFretted() && note.position) {
        return note.position->string;
    }
    if (isDrumStaff(track, staff)) {
        return drumLaneFor(note.pitch.midiNumber());
    }
    return 1;
}

Entry refuseEntry(const Caret& caret, Refusal why) {
    return Entry{.command = nullptr, .caret = caret, .refused = why};
}

Entry unchangedEntry(const Caret& caret) {
    return Entry{.command = nullptr, .caret = caret};
}

Entry makeResultEntry(MeasureWorkspace& ws, const Caret& caret, std::string_view name) {
    return Entry{.command = ws.buildCommand(name), .caret = caret};
}

Entry resizeImpl(const Song& song, const RollNoteRef& ref, DurationHint newDuration,
                 const Fraction& targetLength) {
    checkTrackStaffMeasureVoice(song, ref.track, ref.staff, ref.measure, ref.voice);
    if (targetLength <= Fraction(0)) {
        throw std::invalid_argument("resizeRollNote: length must be positive");
    }

    const Track& track = song.track(ref.track);
    const Staff& staff = track.staff(ref.staff);
    const Voice& startVoice = staff.measure(ref.measure).voices[ref.voice];
    Caret baseCaret{.track = ref.track,
                    .staff = ref.staff,
                    .measure = ref.measure,
                    .voice = ref.voice,
                    .beat = ref.beat,
                    .string = 1};
    if (ref.beat >= startVoice.beats.size() ||
        ref.note >= startVoice.beats[ref.beat].notes.size()) {
        return refuseEntry(baseCaret, Refusal::NothingAtCaret);
    }

    const Note headNote = startVoice.beats[ref.beat].notes[ref.note];
    baseCaret.string = noteCaretString(track, staff, headNote);

    const std::vector<ChainNote> chain = collectForwardChain(song, ref);
    if (chain.empty()) {
        return refuseEntry(baseCaret, Refusal::NothingAtCaret);
    }

    Fraction oldLen;
    bool hasOtherNotes = false;
    for (const ChainNote& cb : chain) {
        oldLen += cb.length;
        hasOtherNotes = hasOtherNotes || cb.otherNotes;
    }

    if (newDuration.has && chain.size() == 1 && chain.front().duration == newDuration.value) {
        return unchangedEntry(baseCaret);
    }
    if (!newDuration.has && targetLength == oldLen) {
        return unchangedEntry(baseCaret);
    }

    MeasureWorkspace ws(song, ref.track, ref.staff);

    // Same total sounding length: update single beat's written Duration or merge
    // an untied single-measure chain into `newDuration`.
    if (targetLength == oldLen) {
        if (chain.size() == 1) {
            ws.edit(ref.measure).voices[ref.voice].beats[ref.beat].duration = newDuration.value;
            return makeResultEntry(ws, baseCaret, "Resize note");
        }
        if (!hasOtherNotes && chain.back().measure == ref.measure) {
            Measure& m = ws.edit(ref.measure);
            std::vector<Beat>& beats = m.voices[ref.voice].beats;
            Beat merged = beats[ref.beat];
            merged.duration = newDuration.value;
            beats.erase(beats.begin() + static_cast<std::ptrdiff_t>(ref.beat) + 1,
                        beats.begin() + static_cast<std::ptrdiff_t>(ref.beat + chain.size()));
            beats[ref.beat] = std::move(merged);
            return makeResultEntry(ws, baseCaret, "Resize note");
        }
        return unchangedEntry(baseCaret);
    }

    // Shortening.
    if (targetLength < oldLen) {
        if (!hasOtherNotes) {
            Fraction remainingKeep = targetLength;
            bool attackWritten = false;
            for (std::size_t idx = 0; idx < chain.size();) {
                const std::size_t m = chain[idx].measure;
                const std::size_t firstB = chain[idx].beat;
                Fraction spanLen;
                std::size_t endIdx = idx;
                while (endIdx < chain.size() && chain[endIdx].measure == m) {
                    spanLen += chain[endIdx].length;
                    ++endIdx;
                }
                const std::size_t lastB = chain[endIdx - 1].beat;
                const Fraction keepInM = std::min(remainingKeep, spanLen);
                const Fraction freedInM = spanLen - keepInM;
                remainingKeep -= keepInM;

                std::vector<Duration> noteDurs;
                if (keepInM > Fraction(0)) {
                    DurationHint pref;
                    if (m == ref.measure && newDuration.has &&
                        keepInM == newDuration.value.length()) {
                        pref = newDuration;
                    }
                    noteDurs = splitDurationsWithHint(keepInM, pref);
                    if (noteDurs.empty()) {
                        return refuseEntry(baseCaret, Refusal::NothingAtCaret);
                    }
                }
                std::vector<Duration> restDurs;
                if (freedInM > Fraction(0)) {
                    restDurs = splitDurationsWithHint(freedInM, DurationHint{});
                    if (restDurs.empty()) {
                        return refuseEntry(baseCaret, Refusal::NothingAtCaret);
                    }
                }

                Measure& edited = ws.edit(m);
                std::vector<Beat>& beats = edited.voices[ref.voice].beats;
                const Beat preservedFirst = beats[firstB];
                std::vector<Beat> replacement;
                replacement.reserve(noteDurs.size() + restDurs.size());
                for (std::size_t k = 0; k < noteDurs.size(); ++k) {
                    Note note = headNote;
                    if (attackWritten) {
                        note.effects = continuationNoteEffects(headNote.effects);
                    }
                    Beat part;
                    if (k == 0 && !attackWritten) {
                        part = preservedFirst;
                        part.duration = noteDurs[k];
                        part.notes = {std::move(note)};
                    } else {
                        part.duration = noteDurs[k];
                        part.notes = {std::move(note)};
                        part.effects = continuationBeatEffects(preservedFirst.effects);
                    }
                    replacement.push_back(std::move(part));
                    attackWritten = true;
                }
                for (const Duration& d : restDurs) {
                    replacement.push_back(Beat{.duration = d});
                }
                const auto eraseBegin = beats.begin() + static_cast<std::ptrdiff_t>(firstB);
                const auto eraseEnd = beats.begin() + static_cast<std::ptrdiff_t>(lastB) + 1;
                const auto insertPos = beats.erase(eraseBegin, eraseEnd);
                beats.insert(insertPos, std::make_move_iterator(replacement.begin()),
                             std::make_move_iterator(replacement.end()));
                idx = endIdx;
            }
            return makeResultEntry(ws, baseCaret, "Resize note");
        }

        // Chord shortening: keep other chord notes intact via split ties where needed.
        Fraction kept;
        std::map<std::size_t, std::ptrdiff_t> beatShiftByMeasure;
        for (const ChainNote& cb : chain) {
            const std::size_t adjustedBeat = static_cast<std::size_t>(
                static_cast<std::ptrdiff_t>(cb.beat) + beatShiftByMeasure[cb.measure]);
            if (kept + cb.length <= targetLength) {
                kept += cb.length;
                continue;
            }
            if (kept < targetLength) {
                const Fraction keepPart = targetLength - kept;
                const Fraction tailPart = cb.length - keepPart;
                DurationHint pref;
                if (cb.measure == ref.measure && cb.beat == ref.beat && newDuration.has &&
                    keepPart == newDuration.value.length()) {
                    pref = newDuration;
                }
                const std::vector<Duration> keepDurs = splitDurationsWithHint(keepPart, pref);
                const std::vector<Duration> tailDurs =
                    splitDurationsWithHint(tailPart, DurationHint{});
                if (keepDurs.empty() || tailDurs.empty()) {
                    return refuseEntry(baseCaret, Refusal::NothingAtCaret);
                }

                std::vector<Beat>& beats = ws.edit(cb.measure).voices[ref.voice].beats;
                const Beat orig = beats[adjustedBeat];
                std::vector<Note> tailNotes;
                for (std::size_t ni = 0; ni < orig.notes.size(); ++ni) {
                    if (ni != cb.note) {
                        Note cont = orig.notes[ni];
                        cont.effects = continuationNoteEffects(orig.notes[ni].effects);
                        tailNotes.push_back(std::move(cont));
                    }
                }

                std::vector<Beat> parts;
                parts.reserve(keepDurs.size() + tailDurs.size());
                for (std::size_t k = 0; k < keepDurs.size(); ++k) {
                    Beat p = k == 0 ? orig : Beat{.effects = continuationBeatEffects(orig.effects)};
                    p.duration = keepDurs[k];
                    if (k > 0) {
                        for (const Note& n : orig.notes) {
                            Note cont = n;
                            cont.effects = continuationNoteEffects(n.effects);
                            p.notes.push_back(std::move(cont));
                        }
                    }
                    parts.push_back(std::move(p));
                }
                for (const Duration& d : tailDurs) {
                    Beat t;
                    t.duration = d;
                    t.notes = tailNotes;
                    t.effects = tailNotes.empty() ? restEffects(orig.effects)
                                                  : continuationBeatEffects(orig.effects);
                    parts.push_back(std::move(t));
                }
                beatShiftByMeasure[cb.measure] += static_cast<std::ptrdiff_t>(parts.size()) - 1;
                const auto at = beats.begin() + static_cast<std::ptrdiff_t>(adjustedBeat);
                const auto pos = beats.erase(at);
                beats.insert(pos, std::make_move_iterator(parts.begin()),
                             std::make_move_iterator(parts.end()));
                kept = targetLength;
                continue;
            }
            std::vector<Beat>& beats = ws.edit(cb.measure).voices[ref.voice].beats;
            Beat& b = beats[adjustedBeat];
            b.notes.erase(b.notes.begin() + static_cast<std::ptrdiff_t>(cb.note));
            if (b.notes.empty()) {
                b.effects = restEffects(b.effects);
                b.graces.clear();
            }
        }
        return makeResultEntry(ws, baseCaret, "Resize note");
    }

    // Lengthening (targetLength > oldLen).
    const Fraction extraWanted = targetLength - oldLen;
    const ChainNote& last = chain.back();

    struct RestSpan {
        std::size_t measure = 0;
        std::size_t firstRestBeat = 0;
        std::size_t restBeatCount = 0;
        Fraction restLength{};  // sum of existing rest beats in range
        Fraction availLength{}; // including implicit empty tail up to measureLength
    };
    std::vector<RestSpan> forwardSpans;
    Fraction totalAvail;
    bool blocked = false;

    // 1. Remainder of `last.measure` after `last.beat`.
    {
        const Voice& v = staff.measure(last.measure).voices[ref.voice];
        const Fraction mLen = song.measureHeader(last.measure).timeSignature.measureLength();
        RestSpan span{.measure = last.measure, .firstRestBeat = last.beat + 1};
        Fraction voiceLen;
        for (std::size_t b = 0; b <= last.beat; ++b) {
            voiceLen += v.beats[b].duration.length();
        }
        for (std::size_t b = last.beat + 1; b < v.beats.size(); ++b) {
            const Fraction blen = v.beats[b].duration.length();
            voiceLen += blen;
            if (!blocked) {
                if (v.beats[b].isRest()) {
                    ++span.restBeatCount;
                    span.restLength += blen;
                } else {
                    blocked = true;
                }
            }
        }
        span.availLength = span.restLength;
        if (!blocked) {
            const Fraction totalVoiceLen = v.length();
            if (totalVoiceLen < mLen) {
                span.availLength += (mLen - totalVoiceLen);
            } else if (totalVoiceLen > mLen) {
                blocked = true;
            }
        }
        if (span.availLength > Fraction(0)) {
            totalAvail += span.availLength;
            forwardSpans.push_back(span);
        }
    }

    // 2. Subsequent measures while not blocked and needing more time.
    for (std::size_t m = last.measure + 1;
         !blocked && totalAvail < extraWanted && m < staff.measureCount(); ++m) {
        const Voice& v = staff.measure(m).voices[ref.voice];
        const Fraction mLen = song.measureHeader(m).timeSignature.measureLength();
        RestSpan span{.measure = m, .firstRestBeat = 0};
        if (v.isEmpty()) {
            span.availLength = mLen;
        } else {
            for (std::size_t b = 0; b < v.beats.size(); ++b) {
                if (!v.beats[b].isRest()) {
                    blocked = true;
                    break;
                }
                ++span.restBeatCount;
                span.restLength += v.beats[b].duration.length();
            }
            span.availLength = span.restLength;
            if (!blocked) {
                const Fraction vLen = v.length();
                if (vLen < mLen) {
                    span.availLength += (mLen - vLen);
                } else if (vLen > mLen) {
                    blocked = true;
                }
            }
        }
        if (span.availLength > Fraction(0)) {
            totalAvail += span.availLength;
            forwardSpans.push_back(span);
        }
    }

    const Fraction actualExtra = std::min(extraWanted, totalAvail);
    if (actualExtra <= Fraction(0)) {
        return unchangedEntry(baseCaret);
    }

    // Fast clean path: single untied note or single-measure untied chain that stays
    // cleanly within `last.measure` (or replaces `last.measure`'s part of `chain`
    // + consumed rests).
    bool lastMeasureChainHasOtherNotes = false;
    std::size_t firstChainBeatInLastM = last.beat;
    Fraction lastMeasureChainLen;
    for (const ChainNote& cb : chain) {
        if (cb.measure == last.measure) {
            firstChainBeatInLastM = std::min(firstChainBeatInLastM, cb.beat);
            lastMeasureChainLen += cb.length;
            lastMeasureChainHasOtherNotes = lastMeasureChainHasOtherNotes || cb.otherNotes;
        }
    }

    Fraction remExtra = actualExtra;
    for (const RestSpan& span : forwardSpans) {
        if (remExtra <= Fraction(0)) {
            break;
        }
        const Fraction take = std::min(remExtra, span.availLength);
        remExtra -= take;

        const bool mergeIntoLastChain =
            span.measure == last.measure && !lastMeasureChainHasOtherNotes;
        const std::size_t replaceStart =
            mergeIntoLastChain ? firstChainBeatInLastM : span.firstRestBeat;
        const std::size_t replaceCount =
            (mergeIntoLastChain ? (last.beat - firstChainBeatInLastM + 1) : 0) + span.restBeatCount;
        const Fraction noteSpanLen =
            (mergeIntoLastChain ? lastMeasureChainLen : Fraction(0)) + take;
        const Fraction trailRestLen = span.restLength > take ? span.restLength - take : Fraction(0);

        DurationHint pref;
        if (mergeIntoLastChain && span.measure == ref.measure &&
            chain.front().measure == ref.measure && newDuration.has &&
            noteSpanLen == newDuration.value.length()) {
            pref = newDuration;
        }
        const std::vector<Duration> noteDurs = splitDurationsWithHint(noteSpanLen, pref);
        if (noteDurs.empty()) {
            return refuseEntry(baseCaret, Refusal::NothingAtCaret);
        }
        std::vector<Duration> trailDurs;
        if (trailRestLen > Fraction(0)) {
            trailDurs = splitDurationsWithHint(trailRestLen, DurationHint{});
            if (trailDurs.empty()) {
                return refuseEntry(baseCaret, Refusal::NothingAtCaret);
            }
        }

        std::vector<Beat>& beats = ws.edit(span.measure).voices[ref.voice].beats;
        Beat preservedAttack;
        bool hasPreservedAttack = false;
        if (mergeIntoLastChain && span.measure == ref.measure) {
            preservedAttack = beats[replaceStart];
            hasPreservedAttack = true;
        }
        const BeatEffects spanEffects =
            hasPreservedAttack
                ? continuationBeatEffects(preservedAttack.effects)
                : (mergeIntoLastChain ? continuationBeatEffects(beats[replaceStart].effects)
                                      : continuationBeatEffects(staff.measure(last.measure)
                                                                    .voices[ref.voice]
                                                                    .beats[last.beat]
                                                                    .effects));
        const bool startAsAttack = mergeIntoLastChain && span.measure == ref.measure;

        const Note lastChainNote =
            staff.measure(last.measure).voices[ref.voice].beats[last.beat].notes[last.note];
        struct FretPosChoice {
            bool has = false;
            FretPosition value{};
        };
        const FretPosChoice posInM = [&]() -> FretPosChoice {
            if (!staff.isFretted() || !lastChainNote.position) {
                return {};
            }
            const Tuning* tuning = staff.tuningAt(span.measure);
            if (tuning == nullptr || lastChainNote.position->string < 1 ||
                lastChainNote.position->string > tuning->stringCount()) {
                return {};
            }
            const int fret = lastChainNote.pitch.midiNumber() -
                             tuning->openString(lastChainNote.position->string).midiNumber() -
                             staff.capo();
            if (fret < 0 || staff.capo() + fret > Tuning::kMaxFret) {
                return {};
            }
            return {.has = true,
                    .value = FretPosition{.string = lastChainNote.position->string,
                                          .fret = static_cast<std::int8_t>(fret)}};
        }();
        if (staff.isFretted() && !posInM.has) {
            return refuseEntry(baseCaret, Refusal::NoString);
        }

        std::vector<Beat> inserted;
        inserted.reserve(noteDurs.size() + trailDurs.size());
        for (std::size_t k = 0; k < noteDurs.size(); ++k) {
            const bool isHead = startAsAttack && k == 0;
            Note note;
            note.pitch =
                spellPitch(song, ref.track, ref.staff, span.measure, headNote.pitch.midiNumber());
            if (posInM.has) {
                note.position = posInM.value;
            }
            note.effects = isHead ? headNote.effects : continuationNoteEffects(headNote.effects);
            Beat part;
            if (k == 0 && hasPreservedAttack) {
                part = preservedAttack;
                part.duration = noteDurs[k];
                part.notes = {std::move(note)};
            } else {
                part.duration = noteDurs[k];
                part.notes = {std::move(note)};
                part.effects = spanEffects;
            }
            inserted.push_back(std::move(part));
        }
        for (const Duration& d : trailDurs) {
            inserted.push_back(Beat{.duration = d});
        }

        const auto eraseBegin = beats.begin() + static_cast<std::ptrdiff_t>(replaceStart);
        const auto eraseEnd = eraseBegin + static_cast<std::ptrdiff_t>(replaceCount);
        const auto insertPos = beats.erase(eraseBegin, eraseEnd);
        beats.insert(insertPos, std::make_move_iterator(inserted.begin()),
                     std::make_move_iterator(inserted.end()));
    }

    // Handle any extra length past `last` when `forwardSpans` started on `last.measure`
    // without covering `last.measure` because `last.measure` had no room at all,
    // which already fell into `last.measure + 1` in `forwardSpans` above.
    return makeResultEntry(ws, baseCaret, "Resize note");
}

// ---- Tied beats for shiftNoteString (both backward and forward) -------------

struct BeatRef {
    std::size_t measure = 0;
    std::size_t beat = 0;
};

const Note* noteOnString(const Beat& beat, int string) {
    const auto found = std::ranges::find_if(beat.notes, [string](const Note& note) {
        return note.position && note.position->string == string;
    });
    return found == beat.notes.end() ? nullptr : &*found;
}

std::vector<BeatRef> tiedBeatsForString(const Staff& staff, std::size_t voice, BeatRef from,
                                        int string) {
    const auto beats = [&staff, voice](std::size_t m) -> const std::vector<Beat>& {
        return staff.measure(m).voices[voice].beats;
    };
    const auto noteAt = [&](BeatRef at) {
        return noteOnString(beats(at.measure)[at.beat], string);
    };
    const Note* origin = noteAt(from);
    if (origin == nullptr) {
        return {};
    }
    const int midi = origin->pitch.midiNumber();
    const auto joins = [midi](const Note* note) {
        return note != nullptr && note->pitch.midiNumber() == midi;
    };

    std::vector<BeatRef> out;
    for (BeatRef at = from;;) {
        const Note* cur = noteAt(at);
        if (cur == nullptr || !cur->effects.tiedFromPrevious) {
            break;
        }
        if (at.beat > 0) {
            --at.beat;
        } else if (at.measure > 0 && !beats(at.measure - 1).empty()) {
            --at.measure;
            at.beat = beats(at.measure).size() - 1;
        } else {
            break;
        }
        if (!joins(noteAt(at))) {
            break;
        }
        out.push_back(at);
    }
    std::ranges::reverse(out);
    out.push_back(from);
    for (BeatRef at = from;;) {
        if (at.beat + 1 < beats(at.measure).size()) {
            ++at.beat;
        } else if (at.measure + 1 < staff.measureCount() && !beats(at.measure + 1).empty()) {
            ++at.measure;
            at.beat = 0;
        } else {
            break;
        }
        const Note* next = noteAt(at);
        if (!joins(next) || !next->effects.tiedFromPrevious) {
            break;
        }
        out.push_back(at);
    }
    return out;
}

} // namespace

std::vector<Duration> splitIntoDurations(const Fraction& length,
                                         std::optional<Duration> preferred) {
    DurationHint hint;
    if (preferred) {
        hint = {.has = true, .value = *preferred};
    }
    return splitDurationsWithHint(length, hint);
}

Entry addRollNote(const Song& song, const RollPlace& place, int midiKey, Duration duration,
                  std::optional<int> preferredString) {
    checkTrackStaffMeasureVoice(song, place.track, place.staff, place.measure, place.voice);
    const Fraction measureLen = song.measureHeader(place.measure).timeSignature.measureLength();
    if (place.offset < Fraction(0) || place.offset >= measureLen) {
        throw std::out_of_range("addRollNote: offset outside the measure");
    }

    const Track& track = song.track(place.track);
    const Staff& staff = track.staff(place.staff);
    StringChoice prefString;
    if (preferredString) {
        prefString = {.present = true, .value = *preferredString};
    }
    Caret baseCaret{.track = place.track,
                    .staff = place.staff,
                    .measure = place.measure,
                    .voice = place.voice,
                    .beat = 0,
                    .string = prefString.present ? prefString.value : 1};
    if (!isMidi(midiKey)) {
        return refuseEntry(baseCaret, Refusal::OutOfRange);
    }

    NoteEffects effects;
    effects.dynamic = dynamicAtOffset(staff, place.measure, place.offset);

    MeasureWorkspace ws(song, place.track, place.staff);
    const DurationHint durationHint{.has = true, .value = duration};
    const InsertOutcome outcome = insertNoteIntoWorkspace(
        song, ws, place.track, place.staff, place.voice, place.measure, place.offset, midiKey,
        duration.length(), durationHint, effects, prefString, false, false);
    if (outcome.refused) {
        return refuseEntry(outcome.caret, *outcome.refused);
    }
    if (outcome.alreadyPresent) {
        return unchangedEntry(outcome.caret);
    }
    return makeResultEntry(ws, outcome.caret, "Add note");
}

Entry removeRollNote(const Song& song, const RollNoteRef& ref) {
    checkTrackStaffMeasureVoice(song, ref.track, ref.staff, ref.measure, ref.voice);
    const Track& track = song.track(ref.track);
    const Staff& staff = track.staff(ref.staff);
    const Voice& voice = staff.measure(ref.measure).voices[ref.voice];
    Caret baseCaret{.track = ref.track,
                    .staff = ref.staff,
                    .measure = ref.measure,
                    .voice = ref.voice,
                    .beat = ref.beat,
                    .string = 1};
    if (ref.beat >= voice.beats.size() || ref.note >= voice.beats[ref.beat].notes.size()) {
        return refuseEntry(baseCaret, Refusal::NothingAtCaret);
    }
    baseCaret.string = noteCaretString(track, staff, voice.beats[ref.beat].notes[ref.note]);

    const std::vector<ChainNote> chain = collectForwardChain(song, ref);
    if (chain.empty()) {
        return refuseEntry(baseCaret, Refusal::NothingAtCaret);
    }

    MeasureWorkspace ws(song, ref.track, ref.staff);
    removeChainFromWorkspace(ws, ref.voice, chain);
    return makeResultEntry(ws, baseCaret, "Delete note");
}

Entry moveRollNote(const Song& song, const RollNoteRef& ref, std::size_t toMeasure,
                   const Fraction& toOffset, int toMidiKey) {
    checkTrackStaffMeasureVoice(song, ref.track, ref.staff, ref.measure, ref.voice);
    if (toMeasure >= song.measureCount()) {
        throw std::out_of_range("moveRollNote: target measure outside the song");
    }
    const Fraction destMeasureLen = song.measureHeader(toMeasure).timeSignature.measureLength();
    if (toOffset < Fraction(0) || toOffset >= destMeasureLen) {
        throw std::out_of_range("moveRollNote: target offset outside the measure");
    }

    const Track& track = song.track(ref.track);
    const Staff& staff = track.staff(ref.staff);
    const Voice& srcVoice = staff.measure(ref.measure).voices[ref.voice];
    Caret baseCaret{.track = ref.track,
                    .staff = ref.staff,
                    .measure = ref.measure,
                    .voice = ref.voice,
                    .beat = ref.beat,
                    .string = 1};
    if (ref.beat >= srcVoice.beats.size() || ref.note >= srcVoice.beats[ref.beat].notes.size()) {
        return refuseEntry(baseCaret, Refusal::NothingAtCaret);
    }

    const Note& oldNote = srcVoice.beats[ref.beat].notes[ref.note];
    baseCaret.string = noteCaretString(track, staff, oldNote);
    if (!isMidi(toMidiKey)) {
        return refuseEntry(baseCaret, Refusal::OutOfRange);
    }

    const Fraction currentOffset = srcVoice.startOf(ref.beat);
    const int currentMidiKey = oldNote.pitch.midiNumber();
    if (toMeasure == ref.measure && toOffset == currentOffset && toMidiKey == currentMidiKey) {
        return unchangedEntry(baseCaret);
    }

    const std::vector<ChainNote> chain = collectForwardChain(song, ref);
    if (chain.empty()) {
        return refuseEntry(baseCaret, Refusal::NothingAtCaret);
    }
    Fraction totalLen;
    for (const ChainNote& cb : chain) {
        totalLen += cb.length;
    }
    DurationHint singleDuration;
    if (chain.size() == 1) {
        singleDuration = {.has = true, .value = chain.front().duration};
    }
    NoteEffects movedEffects = oldNote.effects;
    movedEffects.tiedFromPrevious = false;
    StringChoice preferredString;
    if (oldNote.position) {
        preferredString = {.present = true, .value = oldNote.position->string};
    }
    const bool fingerLocked = oldNote.effects.fingering != Finger::None;

    MeasureWorkspace ws(song, ref.track, ref.staff);
    removeChainFromWorkspace(ws, ref.voice, chain);

    const InsertOutcome outcome = insertNoteIntoWorkspace(
        song, ws, ref.track, ref.staff, ref.voice, toMeasure, toOffset, toMidiKey, totalLen,
        singleDuration, movedEffects, preferredString, fingerLocked, true);
    if (outcome.refused) {
        return refuseEntry(baseCaret, *outcome.refused);
    }
    return makeResultEntry(ws, outcome.caret, "Move note");
}

Entry resizeRollNote(const Song& song, const RollNoteRef& ref, Duration newDuration) {
    return resizeImpl(song, ref, DurationHint{.has = true, .value = newDuration},
                      newDuration.length());
}

Entry resizeRollNote(const Song& song, const RollNoteRef& ref, const Fraction& newLength) {
    return resizeImpl(song, ref, DurationHint{}, newLength);
}

Entry shiftNoteString(const Song& song, const Caret& at, int deltaString) {
    if (!hasCaret(song)) {
        throw std::invalid_argument(
            "shiftNoteString: a song without tracks or measures has no caret");
    }
    const Caret caret = clampCaret(song, at);
    if (deltaString == 0) {
        return unchangedEntry(caret);
    }
    const Staff& staff = song.track(caret.track).staff(caret.staff);
    if (!staff.isFretted()) {
        return refuseEntry(caret, Refusal::NeedsStrings);
    }
    const Voice& origVoice = staff.measure(caret.measure).voices[caret.voice];
    if (at.beat >= origVoice.beats.size() || onFreeSlot(song, caret)) {
        return refuseEntry(caret, Refusal::NothingAtCaret);
    }
    const Note* note = noteOnString(origVoice.beats[caret.beat], caret.string);
    if (note == nullptr) {
        return refuseEntry(caret, Refusal::NothingAtCaret);
    }

    const std::vector<BeatRef> beats =
        tiedBeatsForString(staff, caret.voice, BeatRef{caret.measure, caret.beat}, caret.string);
    if (beats.empty()) {
        return refuseEntry(caret, Refusal::NothingAtCaret);
    }
    const Tuning* baseTuning = staff.tuningAt(caret.measure);
    if (baseTuning == nullptr || std::ranges::any_of(beats, [&](const BeatRef& b) {
            const Tuning* tuning = staff.tuningAt(b.measure);
            return tuning == nullptr || *tuning != *baseTuning;
        })) {
        return refuseEntry(caret, Refusal::NoString);
    }

    const int midi = note->pitch.midiNumber();
    const int step = deltaString < 0 ? -1 : 1;
    int remaining = std::abs(deltaString);
    int targetString = 0;
    int targetFret = 0;
    for (int s = caret.string + step; s >= 1 && s <= baseTuning->stringCount(); s += step) {
        const int f = midi - baseTuning->openString(s).midiNumber() - staff.capo();
        const bool free = std::ranges::none_of(beats, [&](const BeatRef& b) {
            return noteOnString(staff.measure(b.measure).voices[caret.voice].beats[b.beat], s) !=
                   nullptr;
        });
        if (f >= 0 && staff.capo() + f <= Tuning::kMaxFret && free) {
            --remaining;
            if (remaining == 0) {
                targetString = s;
                targetFret = f;
                break;
            }
        }
    }
    if (targetString == 0) {
        return refuseEntry(caret, Refusal::NoString);
    }

    constexpr int kTenths = 10;
    const int deltaFret = targetFret - note->position->fret;
    Harmonic harmonic = note->effects.harmonic;
    if (harmonic.kind == HarmonicKind::Natural) {
        harmonic.fretTenths = static_cast<std::int16_t>(harmonic.fretTenths + deltaFret * kTenths);
        if (!naturalHarmonicSemitones(static_cast<double>(harmonic.fretTenths) /
                                      static_cast<double>(kTenths))) {
            return refuseEntry(caret, Refusal::NoNaturalHarmonic);
        }
    }

    const FretPosition newPos{.string = static_cast<std::int8_t>(targetString),
                              .fret = static_cast<std::int8_t>(targetFret)};
    MeasureWorkspace ws(song, caret.track, caret.staff);
    for (const BeatRef& b : beats) {
        Beat& beat = ws.edit(b.measure).voices[caret.voice].beats[b.beat];
        for (Note& moved : beat.notes) {
            if (moved.position && moved.position->string == caret.string) {
                moved.position = newPos;
                if (moved.effects.harmonic.kind == HarmonicKind::Natural) {
                    moved.effects.harmonic.fretTenths = harmonic.fretTenths;
                }
            }
        }
        std::ranges::stable_sort(beat.notes, [](const Note& a, const Note& bNote) {
            const int sa = a.position ? a.position->string : Tuning::kMaxStrings + 1;
            const int sb = bNote.position ? bNote.position->string : Tuning::kMaxStrings + 1;
            return sa < sb;
        });
    }

    Caret movedCaret = caret;
    movedCaret.string = targetString;
    return makeResultEntry(ws, movedCaret, "Move note to another string");
}

namespace {

RollNoteRef findRollChainHead(const Song& song, const RollNoteRef& ref) {
    const Staff& staff = song.track(ref.track).staff(ref.staff);
    const Voice& startVoice = staff.measure(ref.measure).voices[ref.voice];
    const Note& targetNote = startVoice.beats[ref.beat].notes[ref.note];
    const int midi = targetNote.pitch.midiNumber();
    StringChoice string;
    if (targetNote.position) {
        string = {.present = true, .value = targetNote.position->string};
    }

    // Walk backward if `ref` points into a tied continuation so the whole tied
    // chain (including the attack that controls playback) updates consistently.
    RollNoteRef headRef = ref;
    for (;;) {
        const Note& cur = staff.measure(headRef.measure)
                              .voices[ref.voice]
                              .beats[headRef.beat]
                              .notes[headRef.note];
        if (!cur.effects.tiedFromPrevious) {
            break;
        }
        std::size_t pm = headRef.measure;
        std::size_t pb = 0;
        if (headRef.beat > 0) {
            pb = headRef.beat - 1;
        } else if (pm > 0) {
            const Voice& prevVoice = staff.measure(pm - 1).voices[ref.voice];
            if (prevVoice.isEmpty() ||
                prevVoice.length() != song.measureHeader(pm - 1).timeSignature.measureLength()) {
                break;
            }
            --pm;
            pb = prevVoice.beats.size() - 1;
        } else {
            break;
        }
        const Beat& prevBeat = staff.measure(pm).voices[ref.voice].beats[pb];
        std::optional<std::size_t> matched;
        for (std::size_t ni = 0; ni < prevBeat.notes.size(); ++ni) {
            if (matchesNoteIdentity(prevBeat.notes[ni], midi, string)) {
                matched = ni;
                break;
            }
        }
        if (!matched) {
            break;
        }
        headRef.measure = pm;
        headRef.beat = pb;
        headRef.note = *matched;
    }
    return headRef;
}

template <typename Differs, typename Apply>
Entry editRollChain(const Song& song, const RollNoteRef& ref, std::string_view commandName,
                    Differs differs, Apply apply) {
    const Track& track = song.track(ref.track);
    const Staff& staff = track.staff(ref.staff);
    const Voice& startVoice = staff.measure(ref.measure).voices[ref.voice];
    Caret baseCaret{.track = ref.track,
                    .staff = ref.staff,
                    .measure = ref.measure,
                    .voice = ref.voice,
                    .beat = ref.beat,
                    .string = 1};
    if (ref.beat >= startVoice.beats.size() ||
        ref.note >= startVoice.beats[ref.beat].notes.size()) {
        return refuseEntry(baseCaret, Refusal::NothingAtCaret);
    }

    const Note& targetNote = startVoice.beats[ref.beat].notes[ref.note];
    baseCaret.string = noteCaretString(track, staff, targetNote);

    const RollNoteRef headRef = findRollChainHead(song, ref);
    const std::vector<ChainNote> chain = collectForwardChain(song, headRef);
    if (chain.empty()) {
        return refuseEntry(baseCaret, Refusal::NothingAtCaret);
    }

    bool anyChanged = false;
    for (std::size_t idx = 0; idx < chain.size(); ++idx) {
        const ChainNote& item = chain[idx];
        const Note& note =
            staff.measure(item.measure).voices[ref.voice].beats[item.beat].notes[item.note];
        if (differs(note, idx == 0)) {
            anyChanged = true;
            break;
        }
    }
    if (!anyChanged) {
        return unchangedEntry(baseCaret);
    }

    MeasureWorkspace ws(song, ref.track, ref.staff);
    for (std::size_t idx = 0; idx < chain.size(); ++idx) {
        const ChainNote& item = chain[idx];
        const Note& orig =
            staff.measure(item.measure).voices[ref.voice].beats[item.beat].notes[item.note];
        if (differs(orig, idx == 0)) {
            apply(ws.edit(item.measure).voices[ref.voice].beats[item.beat].notes[item.note],
                  idx == 0);
        }
    }
    return makeResultEntry(ws, baseCaret, commandName);
}

const Note* rollNoteAt(const Song& song, const RollNoteRef& ref) noexcept {
    if (ref.track >= song.trackCount() || ref.voice >= Measure::kMaxVoices) {
        return nullptr;
    }
    const Track& track = song.track(ref.track);
    if (ref.staff >= track.staffCount()) {
        return nullptr;
    }
    const Staff& staff = track.staff(ref.staff);
    if (ref.measure >= staff.measureCount()) {
        return nullptr;
    }
    const Voice& voice = staff.measure(ref.measure).voices[ref.voice];
    if (ref.beat >= voice.beats.size()) {
        return nullptr;
    }
    const Beat& beat = voice.beats[ref.beat];
    if (ref.note >= beat.notes.size()) {
        return nullptr;
    }
    return &beat.notes[ref.note];
}

std::vector<RollNoteRef> resolveUniqueAttackRefs(const Song& song,
                                                 std::span<const RollNoteRef> refs) {
    std::vector<RollNoteRef> attacks;
    attacks.reserve(refs.size());
    for (const RollNoteRef& ref : refs) {
        if (rollNoteAt(song, ref) != nullptr) {
            attacks.push_back(findRollChainHead(song, ref));
        }
    }
    std::ranges::sort(attacks, [](const RollNoteRef& a, const RollNoteRef& b) noexcept {
        return std::tie(a.track, a.staff, a.measure, a.voice, a.beat, a.note) <
               std::tie(b.track, b.staff, b.measure, b.voice, b.beat, b.note);
    });
    const auto dup = std::ranges::unique(attacks);
    attacks.erase(dup.begin(), dup.end());
    return attacks;
}

Caret fallbackRefusalCaret(const Song& song, const RollNoteRef& ref) {
    if (ref.track < song.trackCount() && ref.voice < Measure::kMaxVoices) {
        const Track& track = song.track(ref.track);
        if (ref.staff < track.staffCount() && ref.measure < track.staff(ref.staff).measureCount()) {
            return Caret{.track = ref.track,
                         .staff = ref.staff,
                         .measure = ref.measure,
                         .voice = ref.voice,
                         .beat = ref.beat,
                         .string = 1};
        }
    }
    if (hasCaret(song)) {
        return clampCaret(song, Caret{.track = ref.track,
                                      .staff = ref.staff,
                                      .measure = ref.measure,
                                      .voice = ref.voice,
                                      .beat = ref.beat,
                                      .string = 1});
    }
    return Caret{};
}

Caret caretForAttack(const Song& song, const RollNoteRef& attack) {
    const Track& track = song.track(attack.track);
    const Staff& staff = track.staff(attack.staff);
    const Note& note =
        staff.measure(attack.measure).voices[attack.voice].beats[attack.beat].notes[attack.note];
    return Caret{.track = attack.track,
                 .staff = attack.staff,
                 .measure = attack.measure,
                 .voice = attack.voice,
                 .beat = attack.beat,
                 .string = noteCaretString(track, staff, note)};
}

constexpr std::uint64_t splitMix64Next(std::uint64_t& state) noexcept {
    state += 0x9E3779B97F4A7C15ULL;
    std::uint64_t z = state;
    z = (z ^ (z >> 30U)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27U)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31U);
}

std::uint64_t mixAttackSeed(std::uint64_t seed, const RollNoteRef& attack) noexcept {
    std::uint64_t state = seed ^ 0xD1B54A32D192ED03ULL;
    const auto absorb = [&state](std::uint64_t value) noexcept {
        state ^= value;
        state = splitMix64Next(state);
    };
    absorb(static_cast<std::uint64_t>(attack.track));
    absorb(static_cast<std::uint64_t>(attack.staff));
    absorb(static_cast<std::uint64_t>(attack.measure));
    absorb(static_cast<std::uint64_t>(attack.voice));
    absorb(static_cast<std::uint64_t>(attack.beat));
    absorb(static_cast<std::uint64_t>(attack.note));
    return state;
}

constexpr double sampleUnit(std::uint64_t& rng) noexcept {
    constexpr double kInvTwoPow53 = 1.0 / static_cast<double>(std::uint64_t{1} << 53U);
    return static_cast<double>(splitMix64Next(rng) >> 11U) * kInvTwoPow53;
}

constexpr double sampleTriangular(std::uint64_t& rng) noexcept {
    return sampleUnit(rng) + sampleUnit(rng) - 1.0;
}

NoteVelocity shiftedVelocity(NoteVelocity current, int deltaVel) noexcept {
    if (deltaVel == 0) {
        return current;
    }
    switch (current.mode) {
    case VelocityMode::Dynamic: {
        const int clamped = std::clamp(deltaVel, -127, 127);
        return clamped == 0 ? NoteVelocity{}
                            : NoteVelocity{.mode = VelocityMode::Offset,
                                           .value = static_cast<std::int8_t>(clamped)};
    }
    case VelocityMode::Offset: {
        const int next = std::clamp(static_cast<int>(current.value) + deltaVel, -127, 127);
        return next == 0 ? NoteVelocity{}
                         : NoteVelocity{.mode = VelocityMode::Offset,
                                        .value = static_cast<std::int8_t>(next)};
    }
    case VelocityMode::Value: {
        const int next = std::clamp(static_cast<int>(current.value) + deltaVel, 1, 127);
        return NoteVelocity{.mode = VelocityMode::Value, .value = static_cast<std::int8_t>(next)};
    }
    }
    return current;
}

} // namespace

Entry setRollNoteVelocity(const Song& song, const RollNoteRef& ref, NoteVelocity velocity) {
    checkTrackStaffMeasureVoice(song, ref.track, ref.staff, ref.measure, ref.voice);
    if (!velocity.isValid()) {
        throw std::invalid_argument("setRollNoteVelocity: velocity out of range");
    }
    return editRollChain(
        song, ref, "Change note velocity",
        [velocity](const Note& note, bool) { return note.effects.velocity != velocity; },
        [velocity](Note& note, bool) { note.effects.velocity = velocity; });
}

Entry setRollNoteTiming(const Song& song, const RollNoteRef& ref, NoteTiming timing) {
    checkTrackStaffMeasureVoice(song, ref.track, ref.staff, ref.measure, ref.voice);
    if (!timing.isValid()) {
        throw std::invalid_argument("setRollNoteTiming: timing out of range");
    }
    return editRollChain(
        song, ref, "Change note timing",
        [timing](const Note& note, bool isAttack) {
            return note.effects.timing != (isAttack ? timing : NoteTiming{});
        },
        [timing](Note& note, bool isAttack) {
            note.effects.timing = isAttack ? timing : NoteTiming{};
        });
}

Entry quantizePlayedStarts(const Song& song, std::span<const RollNoteRef> refs,
                           QuantizeOptions options) {
    if (!(options.grid > Fraction{})) {
        throw std::invalid_argument("quantizePlayedStarts: grid must be positive");
    }
    if (!std::isfinite(options.strength) || options.strength < 0.0 || options.strength > 1.0) {
        throw std::invalid_argument("quantizePlayedStarts: strength must be within [0, 1]");
    }
    if (!std::isfinite(options.swing) || options.swing < 0.0 || options.swing > 1.0) {
        throw std::invalid_argument("quantizePlayedStarts: swing must be within [0, 1]");
    }
    if (refs.empty()) {
        return unchangedEntry(Caret{});
    }

    const std::vector<RollNoteRef> attacks = resolveUniqueAttackRefs(song, refs);
    if (attacks.empty()) {
        return refuseEntry(fallbackRefusalCaret(song, refs.front()), Refusal::NothingAtCaret);
    }

    const Caret baseCaret = caretForAttack(song, attacks.front());
    if (options.strength == 0.0) {
        return unchangedEntry(baseCaret);
    }

    constexpr double kTicksPerWhole = static_cast<double>(NoteTiming::kTicksPerWhole);
    constexpr double kMeasureEpsilon = 1e-6;
    const double gridTicks = options.grid.toDouble() * kTicksPerWhole;
    const double thirdGrid = gridTicks / 3.0;

    SongMeasureWorkspace ws(song);
    std::size_t cursorTrack = std::numeric_limits<std::size_t>::max();
    std::size_t cursorStaff = 0;
    std::size_t cursorMeasure = 0;
    std::size_t cursorVoice = 0;
    std::size_t cursorBeat = 0;
    Fraction writtenOffset{};

    for (const RollNoteRef& attack : attacks) {
        const Voice& voice = song.track(attack.track)
                                 .staff(attack.staff)
                                 .measure(attack.measure)
                                 .voices[attack.voice];
        if (attack.track != cursorTrack || attack.staff != cursorStaff ||
            attack.measure != cursorMeasure || attack.voice != cursorVoice) {
            cursorTrack = attack.track;
            cursorStaff = attack.staff;
            cursorMeasure = attack.measure;
            cursorVoice = attack.voice;
            cursorBeat = 0;
            writtenOffset = Fraction{};
        }
        while (cursorBeat < attack.beat) {
            writtenOffset += voice.beats[cursorBeat].duration.length();
            ++cursorBeat;
        }

        const TimeSignature& sig = song.measureHeader(attack.measure).timeSignature;
        const double writtenTick = writtenOffset.toDouble() * kTicksPerWhole;
        const double measureTicks = sig.measureLength().toDouble() * kTicksPerWhole;
        const Note& attackNote = voice.beats[attack.beat].notes[attack.note];
        const double currentTick =
            writtenTick + static_cast<double>(attackNote.effects.timing.startOffset);

        const long long k = std::max<long long>(0LL, std::llround(currentTick / gridTicks));
        double targetTick = static_cast<double>(k) * gridTicks;
        if (options.swing > 0.0 && (k % 2) != 0 &&
            (static_cast<double>(k) + 1.0) * gridTicks <= measureTicks + kMeasureEpsilon) {
            targetTick += options.swing * thirdGrid;
        }

        const double newTick = currentTick + options.strength * (targetTick - currentTick);
        const long long newOffset =
            std::clamp<long long>(std::llround(newTick - writtenTick),
                                  -static_cast<long long>(NoteTiming::kMaxStartOffset),
                                  static_cast<long long>(NoteTiming::kMaxStartOffset));
        const auto clampedOffset = static_cast<std::int16_t>(newOffset);

        if (clampedOffset != attackNote.effects.timing.startOffset) {
            ws.edit(attack.track, attack.staff, attack.measure)
                .voices[attack.voice]
                .beats[attack.beat]
                .notes[attack.note]
                .effects.timing.startOffset = clampedOffset;
        }
    }

    return Entry{.command = ws.buildCommand("Quantize played starts"), .caret = baseCaret};
}

Entry humanizeRollNotes(const Song& song, std::span<const RollNoteRef> refs,
                        HumanizeOptions options) {
    if (!std::isfinite(options.amount) || options.amount < 0.0 || options.amount > 1.0) {
        throw std::invalid_argument("humanizeRollNotes: amount must be within [0, 1]");
    }
    if (options.maxTimingTicks < 0 || options.maxTimingTicks > NoteTiming::kMaxStartOffset) {
        throw std::invalid_argument("humanizeRollNotes: maxTimingTicks out of range");
    }
    if (options.maxVelocityDelta < 0 || options.maxVelocityDelta > 127) {
        throw std::invalid_argument("humanizeRollNotes: maxVelocityDelta out of range");
    }
    if (refs.empty()) {
        return unchangedEntry(Caret{});
    }

    const std::vector<RollNoteRef> attacks = resolveUniqueAttackRefs(song, refs);
    if (attacks.empty()) {
        return refuseEntry(fallbackRefusalCaret(song, refs.front()), Refusal::NothingAtCaret);
    }

    const Caret baseCaret = caretForAttack(song, attacks.front());
    if (options.amount == 0.0 || (options.maxTimingTicks == 0 && options.maxVelocityDelta == 0)) {
        return unchangedEntry(baseCaret);
    }

    const double maxTiming = options.amount * static_cast<double>(options.maxTimingTicks);
    const double maxVel = options.amount * static_cast<double>(options.maxVelocityDelta);

    SongMeasureWorkspace ws(song);
    for (const RollNoteRef& attack : attacks) {
        std::uint64_t rng = mixAttackSeed(options.seed, attack);
        const double triTiming = sampleTriangular(rng);
        const double triVel = sampleTriangular(rng);
        const int deltaTicks = static_cast<int>(std::llround(triTiming * maxTiming));
        const int deltaVel = static_cast<int>(std::llround(triVel * maxVel));

        const Note& attackNote = song.track(attack.track)
                                     .staff(attack.staff)
                                     .measure(attack.measure)
                                     .voices[attack.voice]
                                     .beats[attack.beat]
                                     .notes[attack.note];

        if (options.maxTimingTicks > 0 && deltaTicks != 0) {
            const int nextOffset =
                std::clamp(static_cast<int>(attackNote.effects.timing.startOffset) + deltaTicks,
                           -NoteTiming::kMaxStartOffset, NoteTiming::kMaxStartOffset);
            const auto clampedOffset = static_cast<std::int16_t>(nextOffset);
            if (clampedOffset != attackNote.effects.timing.startOffset) {
                ws.edit(attack.track, attack.staff, attack.measure)
                    .voices[attack.voice]
                    .beats[attack.beat]
                    .notes[attack.note]
                    .effects.timing.startOffset = clampedOffset;
            }
        }

        if (options.maxVelocityDelta > 0 && deltaVel != 0) {
            const NoteVelocity nextVel = shiftedVelocity(attackNote.effects.velocity, deltaVel);
            const std::vector<ChainNote> chain = collectForwardChain(song, attack);
            for (const ChainNote& item : chain) {
                const Note& orig = song.track(attack.track)
                                       .staff(attack.staff)
                                       .measure(item.measure)
                                       .voices[attack.voice]
                                       .beats[item.beat]
                                       .notes[item.note];
                if (orig.effects.velocity != nextVel) {
                    ws.edit(attack.track, attack.staff, item.measure)
                        .voices[attack.voice]
                        .beats[item.beat]
                        .notes[item.note]
                        .effects.velocity = nextVel;
                }
            }
        }
    }

    return Entry{.command = ws.buildCommand("Humanize notes"), .caret = baseCaret};
}

} // namespace ghostnote::core
