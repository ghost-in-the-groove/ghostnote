// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/edit_names.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/midi.hpp>
#include <ghostnote/core/piano_roll.hpp>
#include <ghostnote/core/signature.hpp>
#include <ghostnote/core/tie_chain.hpp>
#include <ghostnote/core/transpose.hpp>
#include <ghostnote/core/tuning.hpp>

#include "note_edits.hpp"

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

// The duration spelling lives in duration_split.cpp; this wraps its optional hint.
struct DurationHint {
    bool has = false;
    Duration value{};
};

std::vector<Duration> splitDurationsWithHint(const Fraction& length, DurationHint preferred) {
    return splitIntoDurations(length, preferred.has ? std::optional<Duration>(preferred.value)
                                                    : std::nullopt);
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

    /// Calls `change(m, before, now)` for each measure edited.
    template <typename Change>
    void eachEdited(Change&& change) {
        for (auto& [m, content] : edited_) {
            change(m, staff_.measure(m), content);
        }
    }

    /// Adds to `commands` one that puts in each measure that changed. The
    /// measures go with them: nothing is read from here after it.
    void takeCommands(std::vector<std::unique_ptr<Command>>& commands, std::string_view commandName,
                      ReplaceMeasure::SoundChange sound = ReplaceMeasure::SoundChange::Unknown,
                      ReplaceMeasure::LayoutChange layout = ReplaceMeasure::LayoutChange::Unknown) {
        for (auto& [m, content] : edited_) {
            if (content != staff_.measure(m)) {
                commands.push_back(
                    std::make_unique<ReplaceMeasure>(track_, staffIndex_, m, std::move(content),
                                                     std::string(commandName), sound, layout));
            }
        }
    }

    [[nodiscard]] std::unique_ptr<Command> buildCommand(std::string_view commandName) {
        std::vector<std::unique_ptr<Command>> commands;
        takeCommands(commands, commandName);
        return finalizeMeasureCommands(std::move(commands), commandName);
    }

private:
    std::size_t track_ = 0;
    std::size_t staffIndex_ = 0;
    const Staff& staff_;
    std::map<std::size_t, Measure> edited_{};
};

// The staves an edit of several notes reaches, each with the measures it
// changes.
class StaffWorkspaces {
public:
    explicit StaffWorkspaces(const Song& song) : song_(song) {}

    /// The workspace of the staff the note at `ref` is on.
    [[nodiscard]] MeasureWorkspace& of(const RollNoteRef& ref) {
        return staves_.try_emplace(std::pair{ref.track, ref.staff}, song_, ref.track, ref.staff)
            .first->second;
    }

    /// The beat of the note at `ref`, to change.
    [[nodiscard]] Beat& beat(const RollNoteRef& ref) {
        return of(ref).edit(ref.measure).voices[ref.voice].beats[ref.beat];
    }

    /// The note at `ref`, to change.
    [[nodiscard]] Note& note(const RollNoteRef& ref) { return beat(ref).notes[ref.note]; }

    [[nodiscard]] std::unique_ptr<Command>
    buildCommand(std::string_view commandName,
                 ReplaceMeasure::SoundChange sound = ReplaceMeasure::SoundChange::Unknown,
                 ReplaceMeasure::LayoutChange layout = ReplaceMeasure::LayoutChange::Unknown) {
        std::vector<std::unique_ptr<Command>> commands;
        for (auto& [staff, workspace] : staves_) {
            workspace.takeCommands(commands, commandName, sound, layout);
        }
        return finalizeMeasureCommands(std::move(commands), commandName);
    }

private:
    const Song& song_;
    std::map<std::pair<std::size_t, std::size_t>, MeasureWorkspace> staves_{};
};

using detail::inverse;
using detail::refuse;
using detail::restEffects;
using detail::unchanged;
using detail::writtenInterval;

bool isDrumStaff(const Track& track, const Staff& staff) {
    return staff.clef() == Clef::Percussion ||
           track.instrument().kind == InstrumentKind::Percussion;
}

int drumLaneFor(int midiKey) {
    const auto pieces = drumPieces();
    const auto found = std::ranges::find(pieces, midiKey, &DrumPiece::key);
    return found == pieces.end() ? 1 : static_cast<int>(found - pieces.begin()) + 1;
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
            const auto found = std::ranges::find(pieces, drumLaneKey(n), &DrumPiece::key);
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

// The note at `ref` and the notes tied on to it (ADR-0394), in the order
// played, with their beats' lengths; empty when there is no note at `ref`.
std::vector<ChainNote> collectForwardChain(const Song& song, const RollNoteRef& ref) {
    const Staff& staff = song.track(ref.track).staff(ref.staff);
    const TieChains chains(song, staff, ref.voice);
    std::vector<ChainNote> chain;
    for (const TiePlace& at :
         chains.from({.measure = ref.measure, .beat = ref.beat, .note = ref.note})) {
        const Beat& beat = staff.measure(at.measure).voices[ref.voice].beats[at.beat];
        chain.push_back(ChainNote{.measure = at.measure,
                                  .beat = at.beat,
                                  .note = at.note,
                                  .duration = beat.duration,
                                  .length = beat.duration.length(),
                                  .otherNotes = beat.notes.size() > 1});
    }
    return chain;
}

// The note `item` of the chain that starts at `head`.
RollNoteRef tiedAt(const RollNoteRef& head, const ChainNote& item) {
    RollNoteRef at = head;
    at.measure = item.measure;
    at.beat = item.beat;
    at.note = item.note;
    return at;
}

// Takes `notes`, in order and each once, out of their beats, the last first:
// erasing one moves none of those left. A beat left without notes is a rest,
// with its marks.
void takeOut(StaffWorkspaces& staves, std::span<const RollNoteRef> notes) {
    for (std::size_t i = notes.size(); i-- > 0;) {
        Beat& beat = staves.beat(notes[i]);
        beat.notes.erase(beat.notes.begin() + static_cast<std::ptrdiff_t>(notes[i].note));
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
                                       bool fingerLocked, std::optional<int> sourceFret) {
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
        bool harmonicPenalty = false;
        bool openPenalty = false;
        int fretDist = 0;
        int prefDist = 0;
        int fret = 0;
        int string = 0;

        bool operator<(const CandidateScore& other) const noexcept {
            if (harmonicPenalty != other.harmonicPenalty) {
                return !harmonicPenalty;
            }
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

    const auto hasNonHarmonicFret = [&](int string) {
        if (effects.harmonic.kind != HarmonicKind::Natural) {
            return false;
        }
        for (const TargetSlice& slice : targets) {
            const int fret = fretOn(slice.measure, string).fret;
            if (!detail::movedHarmonic(effects.harmonic, sourceFret.value_or(fret), fret)) {
                return true;
            }
        }
        return false;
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
            .harmonicPenalty = hasNonHarmonicFret(s),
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

void applyMovedBeatToNewBeat(Beat& dst, const Beat& src, const BeatEffects& carriedRest,
                             bool hasCarriedRest) {
    dst.effects = src.effects;
    if (hasCarriedRest) {
        if (dst.effects.hairpin == Hairpin::None) {
            dst.effects.hairpin = carriedRest.hairpin;
        }
        if (dst.effects.fermata == Fermata::None) {
            dst.effects.fermata = carriedRest.fermata;
        }
        dst.effects.slur = dst.effects.slur || carriedRest.slur;
        if (dst.effects.ottava == Ottava::None) {
            dst.effects.ottava = carriedRest.ottava;
        }
        if (dst.effects.pedal == Pedal::None) {
            dst.effects.pedal = carriedRest.pedal;
        }
        if (dst.effects.wah == Wah::None) {
            dst.effects.wah = carriedRest.wah;
        }
        if (dst.effects.pizzicato == Pizzicato::None) {
            dst.effects.pizzicato = carriedRest.pizzicato;
        }
    }
    dst.graces = src.graces;
    dst.chord = src.chord;
    dst.text = src.text;
    dst.lyrics = src.lyrics;
    dst.room = src.room;
}

void mergeMovedBeatOntoExisting(Beat& dst, const Beat& src) {
    if (dst.effects.whammyBar.isEmpty()) {
        dst.effects.whammyBar = src.effects.whammyBar;
    }
    if (dst.effects.pickStroke == PickStroke::None) {
        dst.effects.pickStroke = src.effects.pickStroke;
    }
    if (dst.effects.strum == Strum::None) {
        dst.effects.strum = src.effects.strum;
        dst.effects.strumTiming = src.effects.strumTiming;
        dst.effects.strumStyle = src.effects.strumStyle;
    }
    if (!dst.effects.tremoloPicking) {
        dst.effects.tremoloPicking = src.effects.tremoloPicking;
    }
    if (dst.effects.bassTechnique == BassTechnique::None) {
        dst.effects.bassTechnique = src.effects.bassTechnique;
    }
    if (dst.effects.hairpin == Hairpin::None) {
        dst.effects.hairpin = src.effects.hairpin;
    }
    if (dst.effects.fermata == Fermata::None) {
        dst.effects.fermata = src.effects.fermata;
    }
    dst.effects.slur = dst.effects.slur || src.effects.slur;
    if (dst.effects.ottava == Ottava::None) {
        dst.effects.ottava = src.effects.ottava;
    }
    if (dst.effects.pedal == Pedal::None) {
        dst.effects.pedal = src.effects.pedal;
    }
    if (dst.effects.breath == Breath::None) {
        dst.effects.breath = src.effects.breath;
    }
    if (dst.effects.wah == Wah::None) {
        dst.effects.wah = src.effects.wah;
    }
    if (dst.effects.fade == Fade::None) {
        dst.effects.fade = src.effects.fade;
    }
    if (dst.effects.stress == Stress::None) {
        dst.effects.stress = src.effects.stress;
    }
    if (dst.effects.pickScrape == PickScrape::None) {
        dst.effects.pickScrape = src.effects.pickScrape;
    }
    if (dst.effects.pizzicato == Pizzicato::None) {
        dst.effects.pizzicato = src.effects.pizzicato;
    }
    if (dst.effects.barVibrato == Vibrato::None) {
        dst.effects.barVibrato = src.effects.barVibrato;
    }
    dst.effects.golpe = dst.effects.golpe || src.effects.golpe;
    dst.effects.buzzRoll = dst.effects.buzzRoll || src.effects.buzzRoll;
    if (dst.graces.empty()) {
        dst.graces = src.graces;
    }
    if (!dst.chord) {
        dst.chord = src.chord;
    }
    if (!dst.text) {
        dst.text = src.text;
    }
    if (!dst.lyrics) {
        dst.lyrics = src.lyrics;
    }
    if (dst.room == 0) {
        dst.room = src.room;
    }
}

// Writes a note of `midiKey` at `startOffset` of `startMeasure`, over rests or
// into the chord that starts there and lasts as long, tied over the barlines.
// It stops at the song's last measure and before a measure repeat; `whole`
// refuses instead a note that does not fit there, or whose key is already on a
// beat it reaches. A note already there as written changes nothing.
InsertOutcome insertNoteIntoWorkspace(
    const Song& song, MeasureWorkspace& ws, std::size_t trackIdx, std::size_t staffIdx,
    std::size_t voiceIdx, std::size_t startMeasure, const Fraction& startOffset, int midiKey,
    const Fraction& totalLength, DurationHint preferredDuration, const NoteEffects& attackEffects,
    StringChoice preferredString, bool fingerLocked, bool whole, std::optional<int> sourceFret,
    const Note* samePitch = nullptr, const Beat* movedWholeBeat = nullptr) {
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
        if (offsetInM >= mLen || staff.measure(m).repeat != MeasureRepeat::None) {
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
                    return {.caret = outCaret, .refused = Refusal::Occupied};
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
                        return {.caret = outCaret, .refused = Refusal::Occupied};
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

    if (plans.empty() || (whole && remaining > Fraction(0))) {
        return {.caret = outCaret, .refused = Refusal::NoRoom};
    }

    // Every slice joins a beat that already holds this pitch (and string, if
    // one is asked for): there is nothing to write.
    const bool allDuplicate = std::ranges::all_of(
        plans, [](const PlannedMeasure& p) { return p.joinExisting && p.alreadyHasMidi; });
    if (allDuplicate) {
        if (staff.isFretted() && attackEffects.harmonic.kind == HarmonicKind::Natural) {
            for (const PlannedMeasure& p : plans) {
                const Beat& targetBeat = ws.read(p.measure).voices[voiceIdx].beats[p.firstOverlap];
                for (const Note& n : targetBeat.notes) {
                    if (n.pitch.midiNumber() == midiKey &&
                        (!preferredString.present ||
                         (n.position && n.position->string == preferredString.value))) {
                        if (n.position &&
                            !detail::movedHarmonic(attackEffects.harmonic,
                                                   sourceFret.value_or(n.position->fret),
                                                   n.position->fret)) {
                            return {.caret = outCaret, .refused = Refusal::NoNaturalHarmonic};
                        }
                        break;
                    }
                }
            }
        }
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
        return {.caret = outCaret, .alreadyPresent = true};
    }
    if (whole && std::ranges::any_of(plans, &PlannedMeasure::alreadyHasMidi)) {
        return {.caret = outCaret, .refused = Refusal::Occupied};
    }

    int chosenString = 1;
    if (staff.isFretted()) {
        const PlacedStringResult placed =
            chooseFrettedString(song, ws, trackIdx, staffIdx, targets, midiKey, attackEffects,
                                preferredString, fingerLocked, sourceFret);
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

    std::vector<std::optional<FretPosition>> planPositions(plans.size());
    std::vector<Harmonic> planHarmonics(plans.size(), attackEffects.harmonic);
    if (staff.isFretted()) {
        for (std::size_t i = 0; i < plans.size(); ++i) {
            const Tuning& tuning = *staff.tuningAt(plans[i].measure);
            const int fret = midiKey - tuning.openString(chosenString).midiNumber() - staff.capo();
            planPositions[i] = FretPosition{.string = static_cast<std::int8_t>(chosenString),
                                            .fret = static_cast<std::int8_t>(fret)};
            if (attackEffects.harmonic.kind == HarmonicKind::Natural) {
                const std::optional<Harmonic> shifted =
                    detail::movedHarmonic(attackEffects.harmonic, sourceFret.value_or(fret), fret);
                if (!shifted) {
                    return {.caret = outCaret, .refused = Refusal::NoNaturalHarmonic};
                }
                planHarmonics[i] = *shifted;
            }
        }
    }

    bool attackWritten = false;
    for (std::size_t i = 0; i < plans.size(); ++i) {
        const PlannedMeasure& plan = plans[i];
        Measure& measure = ws.edit(plan.measure);
        std::vector<Beat>& beats = measure.voices[voiceIdx].beats;
        const Pitch spelled = spellPitch(song, trackIdx, staffIdx, plan.measure, midiKey);
        NoteEffects sliceAttackEffects = attackEffects;
        sliceAttackEffects.harmonic = planHarmonics[i];
        const auto makeNote = [&](bool isAttack) {
            return Note{.pitch = spelled,
                        .position = planPositions[i],
                        .drumArticulation =
                            samePitch ? samePitch->drumArticulation : std::uint8_t{},
                        .drumSource = samePitch ? samePitch->drumSource : std::uint8_t{},
                        .effects = isAttack ? sliceAttackEffects
                                            : continuationNoteEffects(sliceAttackEffects)};
        };

        if (plan.joinExisting) {
            if (plan.measure == startMeasure) {
                outCaret.beat = plan.firstOverlap;
            }
            if (!plan.alreadyHasMidi) {
                insertNoteInCanonicalOrder(beats[plan.firstOverlap], makeNote(!attackWritten),
                                           track, staff);
            }
            if (!attackWritten && movedWholeBeat != nullptr) {
                mergeMovedBeatOntoExisting(beats[plan.firstOverlap], *movedWholeBeat);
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
            if (movedWholeBeat != nullptr) {
                if (!attackWritten) {
                    applyMovedBeatToNewBeat(noteBeat, *movedWholeBeat, carriedRest,
                                            preserveFirstRestMetadata && inserted.empty());
                } else {
                    noteBeat.effects = continuationBeatEffects(movedWholeBeat->effects);
                }
            } else if (preserveFirstRestMetadata && inserted.empty()) {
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
        return drumLaneFor(drumLaneKey(note));
    }
    return 1;
}

Entry makeResultEntry(MeasureWorkspace& ws, const Caret& caret, std::string_view name) {
    return Entry{.command = ws.buildCommand(name), .caret = caret};
}

struct WrittenPlace {
    std::size_t measure = 0;
    Fraction offset{};
};

// Where `by` whole notes from `at` falls; none before the song starts or past
// its end.
std::optional<WrittenPlace> placeFrom(const Song& song, WrittenPlace at, const Fraction& by) {
    if (by.isZero()) {
        return at;
    }
    at.offset += by;
    while (at.offset < Fraction{}) {
        if (at.measure == 0) {
            return std::nullopt;
        }
        --at.measure;
        at.offset += song.measureHeader(at.measure).timeSignature.measureLength();
    }
    for (; at.measure < song.measureCount(); ++at.measure) {
        const Fraction length = song.measureHeader(at.measure).timeSignature.measureLength();
        if (at.offset < length) {
            return at;
        }
        at.offset -= length;
    }
    return std::nullopt;
}

const Voice& voiceOf(const Song& song, const RollNoteRef& ref) {
    return song.track(ref.track).staff(ref.staff).measure(ref.measure).voices[ref.voice];
}

// ---- What an edit of the notes leaves as it was -----------------------------

// Whether `beat` has a chord's name, a text, lyrics or room of its own: the
// marks of its place in the song, not of its notes.
bool hasMarks(const Beat& beat) {
    return beat.chord || beat.text || beat.lyrics || beat.room != 0;
}

void addMarks(Beat& to, const Beat& from) {
    if (!to.chord) {
        to.chord = from.chord;
    }
    if (!to.text) {
        to.text = from.text;
    }
    if (!to.lyrics) {
        to.lyrics = from.lyrics;
    }
    if (to.room == 0) {
        to.room = from.room;
    }
}

void clearMarks(Beat& beat) {
    beat.chord.reset();
    beat.text.reset();
    beat.lyrics.reset();
    beat.room = 0;
}

// The beat of `voice` that starts at `offset`. One that sounds there since
// before is cut for it, its notes tied over the cut. None past the last beat,
// or where the two parts have no written length.
std::optional<std::size_t> beatFrom(Voice& voice, const Fraction& offset) {
    Fraction start;
    for (std::size_t b = 0; b < voice.beats.size(); ++b) {
        if (start == offset) {
            return b;
        }
        const Fraction end = start + voice.beats[b].duration.length();
        if (offset >= end) {
            start = end;
            continue;
        }
        const std::vector<Duration> before = splitIntoDurations(offset - start);
        std::vector<Duration> lengths = splitIntoDurations(end - offset);
        if (before.empty() || lengths.empty()) {
            return std::nullopt;
        }
        lengths.insert(lengths.begin(), before.begin(), before.end());
        const bool rest = voice.beats[b].isRest();
        Beat tied;
        tied.effects = continuationBeatEffects(voice.beats[b].effects);
        for (const Note& note : voice.beats[b].notes) {
            Note& after = tied.notes.emplace_back(note);
            after.effects = continuationNoteEffects(note.effects);
        }
        if (rest) {
            tied.effects = {};
        }
        voice.beats[b].duration = lengths.front();
        for (std::size_t part = 1; part < lengths.size(); ++part) {
            tied.duration = lengths[part];
            voice.beats.insert(voice.beats.begin() + static_cast<std::ptrdiff_t>(b + part), tied);
        }
        return b + before.size();
    }
    return std::nullopt;
}

// Keeps in place the marks the beats of `voice` had in the measures edited:
// writing notes over rests and joining tied ones makes beats anew. `gone` are
// the beats, in order, whose marks went elsewhere with their notes.
void keepMarks(MeasureWorkspace& ws, const RollNoteRef& lane,
               std::span<const RollNoteRef> gone = {}) {
    ws.eachEdited([&](std::size_t m, const Measure& before, Measure& now) {
        RollNoteRef at = lane;
        at.measure = m;
        at.note = 0;
        const std::vector<Beat>& beats = before.voices[lane.voice].beats;
        Fraction start;
        for (at.beat = 0; at.beat < beats.size(); ++at.beat) {
            const Beat& beat = beats[at.beat];
            if (hasMarks(beat) && !std::ranges::binary_search(gone, at)) {
                Voice& voice = now.voices[lane.voice];
                if (const std::optional<std::size_t> b = beatFrom(voice, start)) {
                    addMarks(voice.beats[*b], beat);
                }
            }
            start += beat.duration.length();
        }
    });
}

// `effects` without those a rest keeps, which are of the place.
BeatEffects ofTheNotes(BeatEffects effects) {
    effects.hairpin = Hairpin::None;
    effects.fermata = Fermata::None;
    effects.slur = false;
    effects.ottava = Ottava::None;
    effects.pedal = Pedal::None;
    effects.wah = Wah::None;
    effects.pizzicato = Pizzicato::None;
    return effects;
}

// Gives back what each note of `chain`, tied on to the first, had of its own
// (a bend, a stress...) to the one that sounds as long after the struck note,
// now of `key` at `place` and `length` long.
void keepTiedParts(const Song& song, MeasureWorkspace& ws, const RollNoteRef& head,
                   std::span<const ChainNote> chain, const WrittenPlace& place,
                   const Fraction& length, int key) {
    const Beat& struck = voiceOf(song, head).beats[head.beat];
    const NoteEffects plain = continuationNoteEffects(struck.notes[head.note].effects);
    const BeatEffects plainBeat = ofTheNotes(continuationBeatEffects(struck.effects));
    Fraction into = chain.front().length;
    for (const ChainNote& part : chain.subspan(1)) {
        const Fraction at = into;
        into += part.length;
        if (at >= length) {
            return;
        }
        RollNoteRef ref = head;
        ref.measure = part.measure;
        const Beat& was = voiceOf(song, ref).beats[part.beat];
        const NoteEffects& own = was.notes[part.note].effects;
        const BeatEffects ownBeat = part.otherNotes ? plainBeat : ofTheNotes(was.effects);
        if (own == plain && ownBeat == plainBeat) {
            continue;
        }
        const std::optional<WrittenPlace> to = placeFrom(song, place, at);
        if (!to) {
            return;
        }
        Voice& voice = ws.edit(to->measure).voices[head.voice];
        const std::optional<std::size_t> b = beatFrom(voice, to->offset);
        if (!b) {
            continue;
        }
        Beat& now = voice.beats[*b];
        const auto note = std::ranges::find_if(now.notes, [key](const Note& other) {
            return other.effects.tiedFromPrevious && other.pitch.midiNumber() == key;
        });
        if (note == now.notes.end()) {
            continue;
        }
        const Harmonic harmonic = note->effects.harmonic;
        note->effects = own;
        note->effects.harmonic = harmonic;
        note->effects.tiedFromPrevious = true;
        if (!part.otherNotes && now.notes.size() == 1) {
            const BeatEffects ofPlace = now.effects;
            now.effects = ownBeat;
            now.effects.hairpin = ofPlace.hairpin;
            now.effects.fermata = ofPlace.fermata;
            now.effects.slur = ofPlace.slur;
            now.effects.ottava = ofPlace.ottava;
            now.effects.pedal = ofPlace.pedal;
            now.effects.wah = ofPlace.wah;
            now.effects.pizzicato = ofPlace.pizzicato;
        }
    }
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
        return refuse(baseCaret, Refusal::NothingAtCaret);
    }

    const Note headNote = startVoice.beats[ref.beat].notes[ref.note];
    baseCaret.string = noteCaretString(track, staff, headNote);

    const std::vector<ChainNote> chain = collectForwardChain(song, ref);
    if (chain.empty()) {
        return refuse(baseCaret, Refusal::NothingAtCaret);
    }

    Fraction oldLen;
    bool hasOtherNotes = false;
    for (const ChainNote& cb : chain) {
        oldLen += cb.length;
        hasOtherNotes = hasOtherNotes || cb.otherNotes;
    }

    if (newDuration.has && chain.size() == 1 && chain.front().duration == newDuration.value) {
        return unchanged(baseCaret);
    }
    if (!newDuration.has && targetLength == oldLen) {
        return unchanged(baseCaret);
    }

    MeasureWorkspace ws(song, ref.track, ref.staff);
    const auto resized = [&] {
        keepTiedParts(song, ws, ref, chain,
                      {.measure = ref.measure, .offset = startVoice.startOf(ref.beat)},
                      targetLength, headNote.pitch.midiNumber());
        keepMarks(ws, ref);
        return makeResultEntry(ws, baseCaret, edit_names::kResizeNote);
    };

    // Same total sounding length: update single beat's written Duration or merge
    // an untied single-measure chain into `newDuration`.
    if (targetLength == oldLen) {
        if (chain.size() == 1) {
            ws.edit(ref.measure).voices[ref.voice].beats[ref.beat].duration = newDuration.value;
            return resized();
        }
        if (!hasOtherNotes && chain.back().measure == ref.measure) {
            Measure& m = ws.edit(ref.measure);
            std::vector<Beat>& beats = m.voices[ref.voice].beats;
            Beat merged = beats[ref.beat];
            merged.duration = newDuration.value;
            beats.erase(beats.begin() + static_cast<std::ptrdiff_t>(ref.beat) + 1,
                        beats.begin() + static_cast<std::ptrdiff_t>(ref.beat + chain.size()));
            beats[ref.beat] = std::move(merged);
            return resized();
        }
        return unchanged(baseCaret);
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
                        return refuse(baseCaret, Refusal::NothingAtCaret);
                    }
                }
                std::vector<Duration> restDurs;
                if (freedInM > Fraction(0)) {
                    restDurs = splitDurationsWithHint(freedInM, DurationHint{});
                    if (restDurs.empty()) {
                        return refuse(baseCaret, Refusal::NothingAtCaret);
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
            return resized();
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
                    return refuse(baseCaret, Refusal::NothingAtCaret);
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
        return resized();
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

    // 2. Subsequent measures while not blocked and needing more time: up to the
    // next note or the next measure repeat (ADR-0407).
    for (std::size_t m = last.measure + 1;
         !blocked && totalAvail < extraWanted && m < staff.measureCount() &&
         staff.measure(m).repeat == MeasureRepeat::None;
         ++m) {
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
        return unchanged(baseCaret);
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
            return refuse(baseCaret, Refusal::NothingAtCaret);
        }
        std::vector<Duration> trailDurs;
        if (trailRestLen > Fraction(0)) {
            trailDurs = splitDurationsWithHint(trailRestLen, DurationHint{});
            if (trailDurs.empty()) {
                return refuse(baseCaret, Refusal::NothingAtCaret);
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
            return refuse(baseCaret, Refusal::NoString);
        }

        Harmonic spanHarmonic = headNote.effects.harmonic;
        if (staff.isFretted() && posInM.has &&
            headNote.effects.harmonic.kind == HarmonicKind::Natural && lastChainNote.position) {
            const std::optional<Harmonic> shiftedHarmonic = detail::movedHarmonic(
                headNote.effects.harmonic, lastChainNote.position->fret, posInM.value.fret);
            if (!shiftedHarmonic) {
                return refuse(baseCaret, Refusal::NoNaturalHarmonic);
            }
            spanHarmonic = *shiftedHarmonic;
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
            note.drumArticulation = headNote.drumArticulation;
            note.drumSource = headNote.drumSource;
            note.effects = isHead ? headNote.effects : continuationNoteEffects(headNote.effects);
            if (!isHead) {
                note.effects.harmonic = spanHarmonic;
            }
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
    return resized();
}

} // namespace

const Note* noteAt(const Song& song, const RollNoteRef& ref) noexcept {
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

Caret caretOn(const Song& song, const RollNoteRef& ref) {
    const Track& track = song.track(ref.track);
    const Staff& staff = track.staff(ref.staff);
    const Note& note = staff.measure(ref.measure).voices[ref.voice].beats[ref.beat].notes[ref.note];
    return Caret{.track = ref.track,
                 .staff = ref.staff,
                 .measure = ref.measure,
                 .voice = ref.voice,
                 .beat = ref.beat,
                 .string = noteCaretString(track, staff, note)};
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
        return refuse(baseCaret, Refusal::OutOfRange);
    }

    NoteEffects effects;
    effects.dynamic = detail::dynamicInForce(staff, place.measure, place.offset);

    MeasureWorkspace ws(song, place.track, place.staff);
    const DurationHint durationHint{.has = true, .value = duration};
    const InsertOutcome outcome = insertNoteIntoWorkspace(
        song, ws, place.track, place.staff, place.voice, place.measure, place.offset, midiKey,
        duration.length(), durationHint, effects, prefString, false, false, std::nullopt);
    if (outcome.refused) {
        return refuse(outcome.caret, *outcome.refused);
    }
    if (outcome.alreadyPresent) {
        return unchanged(outcome.caret);
    }
    keepMarks(ws, RollNoteRef{.track = place.track,
                              .staff = place.staff,
                              .measure = place.measure,
                              .voice = place.voice});
    Caret caret = outcome.caret;
    caret.beat =
        beatFrom(ws.edit(place.measure).voices[place.voice], place.offset).value_or(caret.beat);
    return makeResultEntry(ws, caret, edit_names::kAddNote);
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
    const Staff& staff = song.track(caret.track).staff(caret.staff);
    // A beat past the voice's last is no note, not the last beat's.
    if (deltaString != 0 && staff.isFretted() &&
        at.beat >= staff.measure(caret.measure).voices[caret.voice].beats.size()) {
        return refuse(caret, Refusal::NothingAtCaret);
    }
    return detail::moveChainToString(song, caret, deltaString,
                                     edit_names::kMoveNoteToAnotherString);
}

namespace {

// The head of the tie chain the note at `ref` is in (ADR-0394): the note
// struck, whose effects the chain plays with.
RollNoteRef findRollChainHead(const Song& song, const RollNoteRef& ref) {
    const TiePlace head = TieChains(song, song.track(ref.track).staff(ref.staff), ref.voice)
                              .head({.measure = ref.measure, .beat = ref.beat, .note = ref.note});
    RollNoteRef headRef = ref;
    headRef.measure = head.measure;
    headRef.beat = head.beat;
    headRef.note = head.note;
    return headRef;
}

// In the order of the song, each once.
void sortNotes(std::vector<RollNoteRef>& notes) {
    std::ranges::sort(notes);
    const auto twice = std::ranges::unique(notes);
    notes.erase(twice.begin(), twice.end());
}

std::vector<RollNoteRef> resolveUniqueAttackRefs(const Song& song,
                                                 std::span<const RollNoteRef> refs) {
    std::vector<RollNoteRef> attacks;
    attacks.reserve(refs.size());
    for (const RollNoteRef& ref : refs) {
        if (noteAt(song, ref) != nullptr) {
            attacks.push_back(findRollChainHead(song, ref));
        }
    }
    sortNotes(attacks);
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

// ---- Groups of notes --------------------------------------------------------

namespace {

/// The shortest a note of a group is made.
constexpr Fraction kShortestLength{1, 64};

// A note struck, with those tied on to it, and where an edit puts it.
struct GroupNote {
    RollNoteRef head{};
    std::vector<ChainNote> chain{};
    Fraction length{};
    int key = 0;
    WrittenPlace place{};
    int string = 1; // as Caret::string counts
};

struct NoteGroup {
    std::vector<GroupNote> notes{};   // in the order of the song, each once
    std::vector<std::size_t> given{}; // the one of `notes` each note given is in
};

// The struck notes `refs` belong to; none when `refs` is empty or one of them
// names no note.
std::optional<NoteGroup> groupOf(const Song& song, std::span<const RollNoteRef> refs) {
    std::vector<RollNoteRef> heads;
    heads.reserve(refs.size());
    for (const RollNoteRef& ref : refs) {
        if (noteAt(song, ref) == nullptr) {
            return std::nullopt;
        }
        heads.push_back(findRollChainHead(song, ref));
    }
    if (heads.empty()) {
        return std::nullopt;
    }
    std::vector<RollNoteRef> struck = heads;
    sortNotes(struck);

    NoteGroup group;
    group.notes.reserve(struck.size());
    for (const RollNoteRef& head : struck) {
        GroupNote note{.head = head, .chain = collectForwardChain(song, head)};
        for (const ChainNote& item : note.chain) {
            note.length += item.length;
        }
        note.key = noteAt(song, head)->pitch.midiNumber();
        note.place = {.measure = head.measure, .offset = voiceOf(song, head).startOf(head.beat)};
        note.string = caretOn(song, head).string;
        group.notes.push_back(std::move(note));
    }
    group.given.reserve(heads.size());
    for (const RollNoteRef& head : heads) {
        group.given.push_back(
            static_cast<std::size_t>(std::ranges::lower_bound(struck, head) - struck.begin()));
    }
    return group;
}

// Where `note` is in `voice`, the voice an edit put it in.
RollNoteRef noteIn(const Voice& voice, const GroupNote& note) {
    RollNoteRef at = note.head;
    at.measure = note.place.measure;
    Fraction start;
    for (at.beat = 0; at.beat < voice.beats.size() && start < note.place.offset; ++at.beat) {
        start += voice.beats[at.beat].duration.length();
    }
    if (at.beat < voice.beats.size()) {
        const std::vector<Note>& chord = voice.beats[at.beat].notes;
        const auto found = std::ranges::find_if(chord, [&note](const Note& other) {
            return other.pitch.midiNumber() == note.key &&
                   (!other.position || other.position->string == note.string);
        });
        at.note = static_cast<std::size_t>(found - chord.begin());
    }
    return at;
}

// `at(note)` for the note each note given is in.
template <typename At>
std::vector<PlacedNote> placedNotes(const NoteGroup& group, At&& at) {
    std::vector<PlacedNote> placed;
    placed.reserve(group.given.size());
    for (const std::size_t i : group.given) {
        placed.push_back({.ref = at(group.notes[i]), .string = group.notes[i].string});
    }
    return placed;
}

// Writes the notes of `group` at their places and keys, as one edit named
// `name`. `lift` takes them all out of where they are first, so that none is
// in the way of another; else they stay and these are copies.
NoteGroupEdit placeGroup(const Song& song, NoteGroup group, bool falling, bool lift,
                         std::string_view name) {
    StaffWorkspaces staves(song);
    std::vector<RollNoteRef> lifted;
    if (lift) {
        for (const GroupNote& note : group.notes) {
            for (const ChainNote& item : note.chain) {
                lifted.push_back(tiedAt(note.head, item));
            }
        }
        sortNotes(lifted);
        takeOut(staves, lifted);
    }
    // A beat struck whose every note is lifted goes whole, with its marks and
    // effects; one only tied on to leaves its marks where they are.
    const auto goesWhole = [&lifted](const RollNoteRef& firstOfBeat, std::size_t notes) {
        const auto from = std::ranges::lower_bound(lifted, firstOfBeat);
        RollNoteRef last = firstOfBeat;
        last.note = notes - 1;
        return static_cast<std::size_t>(lifted.end() - from) >= notes &&
               from[static_cast<std::ptrdiff_t>(notes) - 1] == last;
    };

    std::vector<RollNoteRef> gone; // the beats that go whole
    if (lift) {
        for (const GroupNote& note : group.notes) {
            RollNoteRef beatRef = note.head;
            beatRef.note = 0;
            if ((gone.empty() || gone.back() != beatRef) &&
                goesWhole(beatRef, voiceOf(song, beatRef).beats[beatRef.beat].notes.size())) {
                clearMarks(staves.beat(beatRef));
                gone.push_back(beatRef);
            }
        }
    }

    for (std::size_t first = 0; first < group.notes.size();) {
        RollNoteRef beatRef = group.notes[first].head;
        beatRef.note = 0;
        std::size_t end = first;
        while (end < group.notes.size()) {
            RollNoteRef other = group.notes[end].head;
            other.note = 0;
            if (other != beatRef) {
                break;
            }
            ++end;
        }
        const Beat& beat = voiceOf(song, beatRef).beats[beatRef.beat];
        const Beat* carried = std::ranges::binary_search(gone, beatRef) ? &beat : nullptr;
        // A chord going down is written from its lowest note up, and one going
        // up from its highest down: a string is left before it is needed.
        for (std::size_t i = first; i < end; ++i) {
            GroupNote& note = group.notes[falling ? end - 1 - (i - first) : i];
            const Note& from = beat.notes[note.head.note];
            NoteEffects effects = from.effects;
            effects.tiedFromPrevious = false;
            StringChoice preferred;
            std::optional<int> fret;
            if (from.position) {
                preferred = {.present = true, .value = from.position->string};
                fret = from.position->fret;
            }
            DurationHint duration;
            if (note.chain.size() == 1) {
                duration = {.has = true, .value = beat.duration};
            }
            const InsertOutcome outcome = insertNoteIntoWorkspace(
                song, staves.of(note.head), note.head.track, note.head.staff, note.head.voice,
                note.place.measure, note.place.offset, note.key, note.length, duration, effects,
                preferred, from.effects.fingering != Finger::None, true, fret,
                from.pitch.midiNumber() == note.key ? &from : nullptr, carried);
            if (outcome.refused || outcome.alreadyPresent) {
                return {.refused = outcome.refused.value_or(Refusal::Occupied)};
            }
            note.string = outcome.caret.string;
            carried = nullptr;
        }
        first = end;
    }
    for (const GroupNote& note : group.notes) {
        if (note.chain.size() > 1) {
            keepTiedParts(song, staves.of(note.head), note.head, note.chain, note.place,
                          note.length, note.key);
        }
    }
    std::vector<RollNoteRef> lanes; // the voices the notes are in
    for (const GroupNote& note : group.notes) {
        lanes.push_back(
            {.track = note.head.track, .staff = note.head.staff, .voice = note.head.voice});
    }
    sortNotes(lanes);
    for (const RollNoteRef& lane : lanes) {
        keepMarks(staves.of(lane), lane, gone);
    }

    NoteGroupEdit edit;
    edit.notes = placedNotes(group, [&staves](const GroupNote& note) {
        return noteIn(staves.of(note.head).read(note.place.measure).voices[note.head.voice], note);
    });
    edit.command = staves.buildCommand(name);
    return edit;
}

// Gives the notes of `group` their keys where they are, as one edit named
// `name`: neither the rhythm nor what the beats and the notes tied on carry
// changes.
NoteGroupEdit rekeyGroup(const Song& song, NoteGroup group, bool falling, std::string_view name) {
    StaffWorkspaces staves(song);
    std::vector<RollNoteRef> lifted;
    for (const GroupNote& note : group.notes) {
        for (const ChainNote& item : note.chain) {
            lifted.push_back(tiedAt(note.head, item));
        }
    }
    // Each is in one chain only, but notes given twice are not.
    sortNotes(lifted);
    for (std::size_t i = lifted.size(); i-- > 0;) {
        std::vector<Note>& chord = staves.beat(lifted[i]).notes;
        chord.erase(chord.begin() + static_cast<std::ptrdiff_t>(lifted[i].note));
    }

    const auto sameBeat = [](RollNoteRef a, RollNoteRef b) {
        a.note = 0;
        b.note = 0;
        return a == b;
    };
    for (std::size_t first = 0; first < group.notes.size();) {
        std::size_t end = first + 1;
        while (end < group.notes.size() &&
               sameBeat(group.notes[first].head, group.notes[end].head)) {
            ++end;
        }
        // From the side the chord goes to: a string is left before it is needed.
        for (std::size_t i = first; i < end; ++i) {
            GroupNote& note = group.notes[falling ? end - 1 - (i - first) : i];
            const Track& track = song.track(note.head.track);
            const Staff& staff = track.staff(note.head.staff);
            const Note& struck = *noteAt(song, note.head);
            MeasureWorkspace& workspace = staves.of(note.head);
            StringChoice preferred;
            std::optional<int> fret;
            if (struck.position) {
                preferred = {.present = true, .value = struck.position->string};
                fret = struck.position->fret;
            }

            std::vector<TargetSlice> targets;
            for (const ChainNote& item : note.chain) {
                RollNoteRef at = tiedAt(note.head, item);
                TargetSlice& slice = targets.emplace_back(TargetSlice{
                    .measure = item.measure, .offset = voiceOf(song, at).startOf(item.beat)});
                for (const Note& other : staves.beat(at).notes) {
                    if (other.position) {
                        slice.occupiedStrings.push_back(other.position->string);
                        slice.chordPositions.push_back(*other.position);
                    }
                    if (other.pitch.midiNumber() == note.key &&
                        (!staff.isFretted() || !preferred.present ||
                         (other.position && other.position->string == preferred.value))) {
                        return {.refused = Refusal::Occupied};
                    }
                }
            }
            note.string = 1;
            if (staff.isFretted()) {
                const PlacedStringResult placed = chooseFrettedString(
                    song, workspace, note.head.track, note.head.staff, targets, note.key,
                    struck.effects, preferred, struck.effects.fingering != Finger::None, fret);
                if (placed.refused) {
                    return {.refused = placed.refused};
                }
                note.string = placed.string;
            } else if (isDrumStaff(track, staff)) {
                note.string = drumLaneFor(note.key);
            }

            for (const ChainNote& item : note.chain) {
                const RollNoteRef at = tiedAt(note.head, item);
                Note rekeyed = *noteAt(song, at);
                rekeyed.pitch = spellPitch(song, at.track, at.staff, item.measure, note.key);
                rekeyed.drumArticulation = {};
                rekeyed.drumSource = {};
                if (&item == &note.chain.front()) {
                    rekeyed.effects.tiedFromPrevious = false;
                }
                if (staff.isFretted()) {
                    const int now =
                        note.key - staff.capo() -
                        staff.tuningAt(item.measure)->openString(note.string).midiNumber();
                    if (rekeyed.effects.harmonic.kind == HarmonicKind::Natural) {
                        const std::optional<Harmonic> moved = detail::movedHarmonic(
                            rekeyed.effects.harmonic,
                            rekeyed.position ? rekeyed.position->fret : now, now);
                        if (!moved) {
                            return {.refused = Refusal::NoNaturalHarmonic};
                        }
                        rekeyed.effects.harmonic = *moved;
                    }
                    rekeyed.position = FretPosition{.string = static_cast<std::int8_t>(note.string),
                                                    .fret = static_cast<std::int8_t>(now)};
                }
                insertNoteInCanonicalOrder(staves.beat(at), std::move(rekeyed), track, staff);
            }
        }
        first = end;
    }

    NoteGroupEdit edit;
    edit.notes = placedNotes(group, [&staves](const GroupNote& note) {
        return noteIn(staves.of(note.head).read(note.place.measure).voices[note.head.voice], note);
    });
    edit.command = staves.buildCommand(name);
    return edit;
}

// The notes of `refs` moved or copied `by` whole notes and `semitones`.
NoteGroupEdit shiftGroup(const Song& song, std::span<const RollNoteRef> refs, const Fraction& by,
                         int semitones, bool lift, std::string_view name) {
    std::optional<NoteGroup> group = groupOf(song, refs);
    if (!group) {
        return {.refused = Refusal::NothingAtCaret};
    }
    if (lift && by.isZero() && semitones == 0) {
        return {.notes = placedNotes(*group, [](const GroupNote& note) { return note.head; })};
    }
    for (GroupNote& note : group->notes) {
        const std::optional<WrittenPlace> place = placeFrom(song, note.place, by);
        if (!place) {
            return {.refused = Refusal::NoRoom};
        }
        note.place = *place;
        note.key += semitones;
        if (!isMidi(note.key)) {
            return {.refused = Refusal::OutOfRange};
        }
    }
    if (lift && by.isZero()) {
        return rekeyGroup(song, std::move(*group), semitones < 0, name);
    }
    return placeGroup(song, std::move(*group), semitones < 0, lift, name);
}

Entry resizeTo(const Song& song, const RollNoteRef& ref, const Fraction& length) {
    const std::vector<Duration> parts = splitIntoDurations(length);
    return parts.size() == 1 ? resizeRollNote(song, ref, parts.front())
                             : resizeRollNote(song, ref, length);
}

// The edit of one note as an Entry, whose caret is on the note after it.
Entry entryOf(const Song& song, const RollNoteRef& ref, NoteGroupEdit edit) {
    PlacedNote at{.ref = ref};
    if (!edit.notes.empty()) {
        at = edit.notes.front();
    } else if (noteAt(song, ref) != nullptr) {
        at.string = caretOn(song, ref).string;
    }
    return Entry{.command = std::move(edit.command), .caret = at.caret(), .refused = edit.refused};
}

// `ref`, in the measure whose music a measure repeat sounds (ADR-0102) when it
// is in one.
RollNoteRef asWritten(const Song& song, RollNoteRef ref) {
    if (ref.track < song.trackCount() && ref.staff < song.track(ref.track).staffCount() &&
        ref.measure < song.measureCount()) {
        ref.measure = repeatSource(song, song.track(ref.track).staff(ref.staff), ref.measure);
    }
    return ref;
}

// Gives each note its value over its whole tie chain with `set`, the last
// value given to a chain being the one it takes, as one edit named `name`.
template <typename Value, typename Set>
Entry setOverChains(const Song& song, std::span<const std::pair<RollNoteRef, Value>> values,
                    std::string_view name, Set set) {
    StaffWorkspaces staves(song);
    std::optional<Caret> caret;
    for (const auto& [given, value] : values) {
        if (!value.isValid()) {
            throw std::invalid_argument("a note's velocity or timing is out of range");
        }
        const RollNoteRef ref = asWritten(song, given);
        if (noteAt(song, ref) == nullptr) {
            continue;
        }
        const RollNoteRef head = findRollChainHead(song, ref);
        if (!caret) {
            caret = caretOn(song, head);
        }
        bool struck = true;
        for (const ChainNote& item : collectForwardChain(song, head)) {
            set(staves.note(tiedAt(head, item)).effects, value, struck);
            struck = false;
        }
    }
    if (!caret) {
        return refuse(values.empty() ? Caret{} : fallbackRefusalCaret(song, values.front().first),
                      Refusal::NothingAtCaret);
    }
    return Entry{.command = staves.buildCommand(name, ReplaceMeasure::SoundChange::Changed,
                                                ReplaceMeasure::LayoutChange::Unchanged),
                 .caret = *caret};
}

} // namespace

Fraction writtenDistance(const Song& song, const RollNoteRef& from, std::size_t toMeasure,
                         const Fraction& toOffset) {
    Fraction distance = toOffset - voiceOf(song, from).startOf(from.beat);
    for (std::size_t m = from.measure; m < toMeasure; ++m) {
        distance += song.measureHeader(m).timeSignature.measureLength();
    }
    for (std::size_t m = toMeasure; m < from.measure; ++m) {
        distance -= song.measureHeader(m).timeSignature.measureLength();
    }
    return distance;
}

NoteGroupEdit moveNotes(const Song& song, std::span<const RollNoteRef> notes, const Fraction& by,
                        int semitones, std::string_view name) {
    return shiftGroup(song, notes, by, semitones, true, name);
}

NoteGroupEdit copyNotes(const Song& song, std::span<const RollNoteRef> notes, const Fraction& by) {
    return shiftGroup(song, notes, by, 0, false, edit_names::kCopyNotes);
}

NoteGroupEdit removeNotes(const Song& song, std::span<const RollNoteRef> notes) {
    std::vector<RollNoteRef> gone;
    for (const RollNoteRef& ref : notes) {
        if (noteAt(song, ref) == nullptr) {
            return {.refused = Refusal::NothingAtCaret};
        }
        for (const ChainNote& item : collectForwardChain(song, ref)) {
            gone.push_back(tiedAt(ref, item));
        }
    }
    if (gone.empty()) {
        return {.refused = Refusal::NothingAtCaret};
    }
    sortNotes(gone);
    StaffWorkspaces staves(song);
    takeOut(staves, gone);
    return {.command = staves.buildCommand(edit_names::kDeleteNote)};
}

NoteGroupEdit resizeNotes(const Song& song, std::span<const RollNoteRef> notes,
                          const Fraction& by) {
    return resizeNotesEach(song, notes, [&by](const Fraction& length) { return length + by; });
}

NoteGroupEdit resizeNotesEach(const Song& song, std::span<const RollNoteRef> notes,
                              const std::function<Fraction(const Fraction&)>& length) {
    const std::optional<NoteGroup> group = groupOf(song, notes);
    if (!group) {
        return {.refused = Refusal::NothingAtCaret};
    }
    // The last first, so that a note grows into what the next one leaves.
    std::optional<Song> working;
    std::unique_ptr<Command> only;
    for (std::size_t i = group->notes.size(); i-- > 0;) {
        const GroupNote& note = group->notes[i];
        const Song& now = working ? *working : song;
        const Fraction shortest = std::min(kShortestLength, note.length);
        Entry step = resizeTo(now, noteIn(voiceOf(now, note.head), note),
                              std::max(shortest, length(note.length)));
        if (step.refused) {
            return {.refused = step.refused};
        }
        if (group->notes.size() == 1) {
            only = std::move(step.command);
        } else if (step.command) {
            if (!working) {
                working.emplace(song);
            }
            step.command->apply(*working);
        }
    }
    if (!working) {
        return {.command = std::move(only),
                .notes = placedNotes(*group, [](const GroupNote& note) { return note.head; })};
    }
    return {.command = replaceMeasures(song, *working, edit_names::kResizeNote),
            .notes = placedNotes(*group, [&working](const GroupNote& note) {
                return noteIn(voiceOf(*working, note.head), note);
            })};
}

NoteGroupEdit shiftNotesToString(const Song& song, std::span<const RollNoteRef> notes,
                                 int strings) {
    std::optional<NoteGroup> group = groupOf(song, notes);
    if (!group) {
        return {.refused = Refusal::NothingAtCaret};
    }
    Song working = song;
    std::optional<Refusal> refused;
    bool changed = false;
    const std::size_t count = group->notes.size();
    for (std::size_t i = 0; i < count; ++i) {
        // Down the strings the lowest note goes first, up them the highest: it
        // leaves its string to the next.
        GroupNote& note = group->notes[strings > 0 ? count - 1 - i : i];
        const RollNoteRef at = noteIn(voiceOf(working, note.head), note);
        const PlacedNote now{.ref = at, .string = note.string};
        const Entry step = shiftNoteString(working, now.caret(), strings);
        if (step.refused) {
            refused = refused.value_or(*step.refused);
        } else if (step.command) {
            step.command->apply(working);
            note.string = step.caret.string;
            changed = true;
        }
    }
    if (refused && !changed) {
        return {.refused = refused};
    }
    return {.command = replaceMeasures(song, working, edit_names::kMoveNoteToAnotherString),
            .notes = placedNotes(*group, [&working](const GroupNote& note) {
                return noteIn(voiceOf(working, note.head), note);
            })};
}

Entry removeRollNote(const Song& song, const RollNoteRef& ref) {
    checkTrackStaffMeasureVoice(song, ref.track, ref.staff, ref.measure, ref.voice);
    return entryOf(song, ref, removeNotes(song, std::span(&ref, 1)));
}

Entry moveRollNote(const Song& song, const RollNoteRef& ref, std::size_t toMeasure,
                   const Fraction& toOffset, int toMidiKey) {
    checkTrackStaffMeasureVoice(song, ref.track, ref.staff, ref.measure, ref.voice);
    if (toMeasure >= song.measureCount()) {
        throw std::out_of_range("moveRollNote: target measure outside the song");
    }
    if (toOffset < Fraction(0) ||
        toOffset >= song.measureHeader(toMeasure).timeSignature.measureLength()) {
        throw std::out_of_range("moveRollNote: target offset outside the measure");
    }
    const Note* note = noteAt(song, ref);
    if (note == nullptr) {
        return entryOf(song, ref, {.refused = Refusal::NothingAtCaret});
    }
    return entryOf(song, ref,
                   moveNotes(song, std::span(&ref, 1),
                             writtenDistance(song, ref, toMeasure, toOffset),
                             toMidiKey - note->pitch.midiNumber()));
}

Entry setRollNoteVelocities(const Song& song,
                            std::span<const std::pair<RollNoteRef, NoteVelocity>> notes,
                            std::string_view name) {
    return setOverChains(song, notes, name,
                         [](NoteEffects& effects, const NoteVelocity& velocity, bool /*struck*/) {
                             effects.velocity = velocity;
                         });
}

Entry setRollNoteTimings(const Song& song,
                         std::span<const std::pair<RollNoteRef, NoteTiming>> notes,
                         std::string_view name) {
    return setOverChains(song, notes, name,
                         [](NoteEffects& effects, const NoteTiming& timing, bool struck) {
                             effects.timing = struck ? timing : NoteTiming{};
                         });
}

Entry setRollNoteVelocity(const Song& song, const RollNoteRef& ref, NoteVelocity velocity) {
    checkTrackStaffMeasureVoice(song, ref.track, ref.staff, ref.measure, ref.voice);
    const std::pair one{ref, velocity};
    return setRollNoteVelocities(song, std::span(&one, 1));
}

Entry setRollNoteTiming(const Song& song, const RollNoteRef& ref, NoteTiming timing) {
    checkTrackStaffMeasureVoice(song, ref.track, ref.staff, ref.measure, ref.voice);
    const std::pair one{ref, timing};
    return setRollNoteTimings(song, std::span(&one, 1));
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
        return unchanged(Caret{});
    }

    const std::vector<RollNoteRef> attacks = resolveUniqueAttackRefs(song, refs);
    if (attacks.empty()) {
        return refuse(fallbackRefusalCaret(song, refs.front()), Refusal::NothingAtCaret);
    }

    const Caret baseCaret = caretOn(song, attacks.front());
    if (options.strength == 0.0) {
        return unchanged(baseCaret);
    }

    constexpr double kTicksPerWhole = static_cast<double>(NoteTiming::kTicksPerWhole);
    constexpr double kMeasureEpsilon = 1e-6;
    const double gridTicks = options.grid.toDouble() * kTicksPerWhole;
    const double thirdGrid = gridTicks / 3.0;

    StaffWorkspaces ws(song);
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
            ws.note(attack).effects.timing.startOffset = clampedOffset;
        }
    }

    return Entry{.command = ws.buildCommand(std::string(edit_names::kQuantizePlayedStarts),
                                            ReplaceMeasure::SoundChange::Changed,
                                            ReplaceMeasure::LayoutChange::Unchanged),
                 .caret = baseCaret};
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
        return unchanged(Caret{});
    }

    const std::vector<RollNoteRef> attacks = resolveUniqueAttackRefs(song, refs);
    if (attacks.empty()) {
        return refuse(fallbackRefusalCaret(song, refs.front()), Refusal::NothingAtCaret);
    }

    const Caret baseCaret = caretOn(song, attacks.front());
    if (options.amount == 0.0 || (options.maxTimingTicks == 0 && options.maxVelocityDelta == 0)) {
        return unchanged(baseCaret);
    }

    const double maxTiming = options.amount * static_cast<double>(options.maxTimingTicks);
    const double maxVel = options.amount * static_cast<double>(options.maxVelocityDelta);

    StaffWorkspaces ws(song);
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
                ws.note(attack).effects.timing.startOffset = clampedOffset;
            }
        }

        if (options.maxVelocityDelta > 0 && deltaVel != 0) {
            const NoteVelocity nextVel = shiftedVelocity(attackNote.effects.velocity, deltaVel);
            for (const ChainNote& item : collectForwardChain(song, attack)) {
                const RollNoteRef at = tiedAt(attack, item);
                if (noteAt(song, at)->effects.velocity != nextVel) {
                    ws.note(at).effects.velocity = nextVel;
                }
            }
        }
    }

    return Entry{.command = ws.buildCommand(std::string(edit_names::kHumanizeNotes),
                                            ReplaceMeasure::SoundChange::Changed,
                                            ReplaceMeasure::LayoutChange::Unchanged),
                 .caret = baseCaret};
}

} // namespace ghostnote::core
