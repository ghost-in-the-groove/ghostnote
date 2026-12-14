// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/chord_identify.hpp>
#include <ghostnote/core/midi.hpp>
#include <ghostnote/core/tie_chain.hpp>

#include <algorithm>
#include <array>
#include <compare>
#include <optional>
#include <set>
#include <stdexcept>
#include <tuple>
#include <utility>

namespace ghostnote::core {

namespace {

constexpr int positiveMod(int value, int modulus) noexcept {
    const int rem = value % modulus;
    return rem < 0 ? rem + modulus : rem;
}

struct TemplateTone {
    int semitone = 0;
    ChordInterval interval{};
    bool essential = true;
};

struct ChordTemplate {
    ChordQuality quality = ChordQuality::Major;
    ChordSeventh seventh = ChordSeventh::None;
    bool hasSixth = false;
    std::array<int, 3> extensions{};
    std::size_t extensionCount = 0;
    std::array<ChordInterval, 2> alterations{};
    std::size_t alterationCount = 0;
    std::array<ChordInterval, 1> addedTones{};
    std::size_t addedToneCount = 0;
    std::array<TemplateTone, 7> tones{};
    std::size_t toneCount = 0;
    int simplicityPenalty = 0;
    bool requireExact = false;

    [[nodiscard]] ChordDescription description(ChordPitch root,
                                               std::optional<ChordPitch> bass) const {
        ChordDescription desc;
        desc.root = root;
        desc.quality = quality;
        desc.seventh = seventh;
        desc.hasSixth = hasSixth;
        desc.extensions.assign(extensions.begin(),
                               extensions.begin() + static_cast<std::ptrdiff_t>(extensionCount));
        desc.alterations.assign(alterations.begin(),
                                alterations.begin() + static_cast<std::ptrdiff_t>(alterationCount));
        desc.addedTones.assign(addedTones.begin(),
                               addedTones.begin() + static_cast<std::ptrdiff_t>(addedToneCount));
        desc.bass = bass;
        return desc;
    }
};

constexpr auto kTemplates = std::to_array<ChordTemplate>({
    // Triads and dyads
    {.quality = ChordQuality::Major,
     .tones = {{{0, {1, 0}, true}, {4, {3, 0}, true}, {7, {5, 0}, false}}},
     .toneCount = 3,
     .simplicityPenalty = 0},
    {.quality = ChordQuality::Minor,
     .tones = {{{0, {1, 0}, true}, {3, {3, -1}, true}, {7, {5, 0}, false}}},
     .toneCount = 3,
     .simplicityPenalty = 0},
    {.quality = ChordQuality::Power,
     .tones = {{{0, {1, 0}, true}, {7, {5, 0}, true}}},
     .toneCount = 2,
     .simplicityPenalty = 2,
     .requireExact = true},
    {.quality = ChordQuality::Diminished,
     .tones = {{{0, {1, 0}, true}, {3, {3, -1}, true}, {6, {5, -1}, true}}},
     .toneCount = 3,
     .simplicityPenalty = 4},
    {.quality = ChordQuality::Augmented,
     .tones = {{{0, {1, 0}, true}, {4, {3, 0}, true}, {8, {5, 1}, true}}},
     .toneCount = 3,
     .simplicityPenalty = 5},
    {.quality = ChordQuality::Suspended4,
     .tones = {{{0, {1, 0}, true}, {5, {4, 0}, true}, {7, {5, 0}, false}}},
     .toneCount = 3,
     .simplicityPenalty = 4},
    {.quality = ChordQuality::Suspended2,
     .tones = {{{0, {1, 0}, true}, {2, {2, 0}, true}, {7, {5, 0}, false}}},
     .toneCount = 3,
     .simplicityPenalty = 5},

    // Sixths
    {.quality = ChordQuality::Major,
     .hasSixth = true,
     .tones = {{{0, {1, 0}, true}, {4, {3, 0}, true}, {7, {5, 0}, false}, {9, {6, 0}, true}}},
     .toneCount = 4,
     .simplicityPenalty = 5},
    {.quality = ChordQuality::Minor,
     .hasSixth = true,
     .tones = {{{0, {1, 0}, true}, {3, {3, -1}, true}, {7, {5, 0}, false}, {9, {6, 0}, true}}},
     .toneCount = 4,
     .simplicityPenalty = 6},
    {.quality = ChordQuality::Major,
     .hasSixth = true,
     .extensions = {9},
     .extensionCount = 1,
     .tones = {{{0, {1, 0}, true},
                {4, {3, 0}, true},
                {7, {5, 0}, false},
                {9, {6, 0}, true},
                {2, {9, 0}, true}}},
     .toneCount = 5,
     .simplicityPenalty = 9},

    // Sevenths
    {.quality = ChordQuality::Major,
     .seventh = ChordSeventh::Minor7,
     .tones = {{{0, {1, 0}, true}, {4, {3, 0}, true}, {7, {5, 0}, false}, {10, {7, -1}, true}}},
     .toneCount = 4,
     .simplicityPenalty = 3},
    {.quality = ChordQuality::Major,
     .seventh = ChordSeventh::Major7,
     .tones = {{{0, {1, 0}, true}, {4, {3, 0}, true}, {7, {5, 0}, false}, {11, {7, 0}, true}}},
     .toneCount = 4,
     .simplicityPenalty = 3},
    {.quality = ChordQuality::Minor,
     .seventh = ChordSeventh::Minor7,
     .tones = {{{0, {1, 0}, true}, {3, {3, -1}, true}, {7, {5, 0}, false}, {10, {7, -1}, true}}},
     .toneCount = 4,
     .simplicityPenalty = 3},
    {.quality = ChordQuality::Minor,
     .seventh = ChordSeventh::Major7,
     .tones = {{{0, {1, 0}, true}, {3, {3, -1}, true}, {7, {5, 0}, false}, {11, {7, 0}, true}}},
     .toneCount = 4,
     .simplicityPenalty = 8},
    {.quality = ChordQuality::Minor,
     .seventh = ChordSeventh::Minor7,
     .alterations = {{{5, -1}}},
     .alterationCount = 1,
     .tones = {{{0, {1, 0}, true}, {3, {3, -1}, true}, {6, {5, -1}, true}, {10, {7, -1}, true}}},
     .toneCount = 4,
     .simplicityPenalty = 6},
    {.quality = ChordQuality::Diminished,
     .seventh = ChordSeventh::Diminished7,
     .tones = {{{0, {1, 0}, true}, {3, {3, -1}, true}, {6, {5, -1}, true}, {9, {7, -2}, true}}},
     .toneCount = 4,
     .simplicityPenalty = 6},
    {.quality = ChordQuality::Suspended4,
     .seventh = ChordSeventh::Minor7,
     .tones = {{{0, {1, 0}, true}, {5, {4, 0}, true}, {7, {5, 0}, false}, {10, {7, -1}, true}}},
     .toneCount = 4,
     .simplicityPenalty = 7},
    {.quality = ChordQuality::Major,
     .seventh = ChordSeventh::Minor7,
     .alterations = {{{5, 1}}},
     .alterationCount = 1,
     .tones = {{{0, {1, 0}, true}, {4, {3, 0}, true}, {8, {5, 1}, true}, {10, {7, -1}, true}}},
     .toneCount = 4,
     .simplicityPenalty = 9},

    // Added tones and extensions
    {.quality = ChordQuality::Major,
     .addedTones = {{{9, 0}}},
     .addedToneCount = 1,
     .tones = {{{0, {1, 0}, true}, {4, {3, 0}, true}, {7, {5, 0}, false}, {2, {9, 0}, true}}},
     .toneCount = 4,
     .simplicityPenalty = 6},
    {.quality = ChordQuality::Minor,
     .addedTones = {{{9, 0}}},
     .addedToneCount = 1,
     .tones = {{{0, {1, 0}, true}, {3, {3, -1}, true}, {7, {5, 0}, false}, {2, {9, 0}, true}}},
     .toneCount = 4,
     .simplicityPenalty = 7},
    {.quality = ChordQuality::Major,
     .seventh = ChordSeventh::Minor7,
     .extensions = {9},
     .extensionCount = 1,
     .tones = {{{0, {1, 0}, true},
                {4, {3, 0}, true},
                {7, {5, 0}, false},
                {10, {7, -1}, true},
                {2, {9, 0}, true}}},
     .toneCount = 5,
     .simplicityPenalty = 7},
    {.quality = ChordQuality::Major,
     .seventh = ChordSeventh::Major7,
     .extensions = {9},
     .extensionCount = 1,
     .tones = {{{0, {1, 0}, true},
                {4, {3, 0}, true},
                {7, {5, 0}, false},
                {11, {7, 0}, true},
                {2, {9, 0}, true}}},
     .toneCount = 5,
     .simplicityPenalty = 7},
    {.quality = ChordQuality::Minor,
     .seventh = ChordSeventh::Minor7,
     .extensions = {9},
     .extensionCount = 1,
     .tones = {{{0, {1, 0}, true},
                {3, {3, -1}, true},
                {7, {5, 0}, false},
                {10, {7, -1}, true},
                {2, {9, 0}, true}}},
     .toneCount = 5,
     .simplicityPenalty = 7},
    {.quality = ChordQuality::Major,
     .seventh = ChordSeventh::Minor7,
     .extensions = {9, 11},
     .extensionCount = 2,
     .tones = {{{0, {1, 0}, true},
                {4, {3, 0}, false},
                {7, {5, 0}, false},
                {10, {7, -1}, true},
                {2, {9, 0}, false},
                {5, {11, 0}, true}}},
     .toneCount = 6,
     .simplicityPenalty = 10},
    {.quality = ChordQuality::Minor,
     .seventh = ChordSeventh::Minor7,
     .extensions = {9, 11},
     .extensionCount = 2,
     .tones = {{{0, {1, 0}, true},
                {3, {3, -1}, true},
                {7, {5, 0}, false},
                {10, {7, -1}, true},
                {2, {9, 0}, false},
                {5, {11, 0}, true}}},
     .toneCount = 6,
     .simplicityPenalty = 10},
    {.quality = ChordQuality::Major,
     .seventh = ChordSeventh::Minor7,
     .extensions = {9, 11, 13},
     .extensionCount = 3,
     .tones = {{{0, {1, 0}, true},
                {4, {3, 0}, true},
                {7, {5, 0}, false},
                {10, {7, -1}, true},
                {2, {9, 0}, false},
                {5, {11, 0}, false},
                {9, {13, 0}, true}}},
     .toneCount = 7,
     .simplicityPenalty = 10},
    {.quality = ChordQuality::Major,
     .seventh = ChordSeventh::Minor7,
     .alterations = {{{9, -1}}},
     .alterationCount = 1,
     .tones = {{{0, {1, 0}, true},
                {4, {3, 0}, true},
                {7, {5, 0}, false},
                {10, {7, -1}, true},
                {1, {9, -1}, true}}},
     .toneCount = 5,
     .simplicityPenalty = 10},
    {.quality = ChordQuality::Major,
     .seventh = ChordSeventh::Minor7,
     .alterations = {{{9, 1}}},
     .alterationCount = 1,
     .tones = {{{0, {1, 0}, true},
                {4, {3, 0}, true},
                {7, {5, 0}, false},
                {10, {7, -1}, true},
                {3, {9, 1}, true}}},
     .toneCount = 5,
     .simplicityPenalty = 10},
});

struct NormalizedNoteData {
    std::vector<IdentifiedNote> sortedNotes;
    std::array<std::optional<ChordPitch>, kSemitonesPerOctave> pcSpelling{};
    std::array<int, kSemitonesPerOctave> pcCount{};
    std::vector<int> presentPcs;
    std::vector<ChordPitch> doubledTones;
    int bassPc = 0;
    ChordPitch bassPitch{};
};

NormalizedNoteData normalizeNotes(std::span<const IdentifiedNote> input) {
    NormalizedNoteData data;
    data.sortedNotes.assign(input.begin(), input.end());
    for (IdentifiedNote& note : data.sortedNotes) {
        note.midi = note.pitch.midiNumber();
        note.pitchClass = positiveMod(note.midi, kSemitonesPerOctave);
    }
    std::ranges::sort(data.sortedNotes, [](const IdentifiedNote& a, const IdentifiedNote& b) {
        return std::tie(a.midi, a.voice, a.measure, a.beat) <
               std::tie(b.midi, b.voice, b.measure, b.beat);
    });
    if (data.sortedNotes.empty()) {
        return data;
    }

    data.bassPc = data.sortedNotes.front().pitchClass;
    data.bassPitch =
        ChordPitch{data.sortedNotes.front().pitch.step(), data.sortedNotes.front().pitch.alter()};

    for (const IdentifiedNote& note : data.sortedNotes) {
        const auto pc = static_cast<std::size_t>(note.pitchClass);
        ++data.pcCount[pc];
        if (!data.pcSpelling[pc].has_value()) {
            data.pcSpelling[pc] = ChordPitch{note.pitch.step(), note.pitch.alter()};
            data.presentPcs.push_back(note.pitchClass);
        }
    }
    for (const int pc : data.presentPcs) {
        const auto idx = static_cast<std::size_t>(pc);
        if (data.pcCount[idx] >= 2 && data.pcSpelling[idx].has_value()) {
            data.doubledTones.push_back(*data.pcSpelling[idx]);
        }
    }
    return data;
}

std::optional<IdentifiedChordCandidate> evaluateTemplate(const NormalizedNoteData& data, int rootPc,
                                                         const ChordTemplate& tmpl,
                                                         const ChordIdentifyOptions& options) {
    const auto rootSpelling = data.pcSpelling[static_cast<std::size_t>(rootPc)];
    if (!rootSpelling.has_value()) {
        return std::nullopt;
    }

    std::array<bool, kSemitonesPerOctave> templatePcs{};
    int matchedTemplatePcs = 0;
    int missingEssential = 0;
    int missingOptional = 0;
    std::vector<ChordInterval> missingTones;

    for (std::size_t i = 0; i < tmpl.toneCount; ++i) {
        const TemplateTone& tone = tmpl.tones[i];
        const int targetPc = positiveMod(rootPc + tone.semitone, kSemitonesPerOctave);
        templatePcs[static_cast<std::size_t>(targetPc)] = true;
        if (data.pcSpelling[static_cast<std::size_t>(targetPc)].has_value()) {
            ++matchedTemplatePcs;
        } else {
            missingTones.push_back(tone.interval);
            if (tone.essential) {
                ++missingEssential;
            } else {
                ++missingOptional;
            }
        }
    }

    if (matchedTemplatePcs < 2 || missingEssential > 1) {
        return std::nullopt;
    }
    if (!missingTones.empty() && (!options.allowIncomplete || tmpl.requireExact)) {
        return std::nullopt;
    }

    std::vector<ChordPitch> extraTones;
    for (const int pc : data.presentPcs) {
        const auto idx = static_cast<std::size_t>(pc);
        if (!templatePcs[idx] && data.pcSpelling[idx].has_value()) {
            extraTones.push_back(*data.pcSpelling[idx]);
        }
    }
    if (extraTones.size() > 2) {
        return std::nullopt;
    }
    if (!extraTones.empty() && (!options.allowExtraTones || tmpl.requireExact)) {
        return std::nullopt;
    }

    const std::optional<ChordPitch> slashBass =
        data.bassPc != rootPc ? std::optional<ChordPitch>(data.bassPitch) : std::nullopt;
    const ChordDescription desc = tmpl.description(*rootSpelling, slashBass);
    const ChordAnalysis analysis = describeChord(desc);

    const int bassScore = data.bassPc == rootPc ? 14 : (!analysis.bassOutsideChord ? 4 : -4);
    const int extraCount = static_cast<int>(extraTones.size());
    const int score = 100 - tmpl.simplicityPenalty - 12 * missingOptional - 30 * missingEssential -
                      28 * extraCount + bassScore;

    return IdentifiedChordCandidate{
        .description = desc,
        .name = analysis.canonicalName,
        .bass = analysis.bassPitch,
        .inversion = analysis.inversion,
        .bassOutsideChord = analysis.bassOutsideChord,
        .exact = missingTones.empty() && extraTones.empty(),
        .missingTones = std::move(missingTones),
        .extraTones = std::move(extraTones),
        .doubledTones = data.doubledTones,
        .score = score,
    };
}

void validateLocation(const Song& song, std::size_t trackIndex, std::size_t staffIndex,
                      std::size_t voice) {
    if (trackIndex >= song.trackCount()) {
        throw std::out_of_range("chord identification: track out of range");
    }
    const Track& track = song.track(trackIndex);
    if (staffIndex >= track.staffCount()) {
        throw std::out_of_range("chord identification: staff out of range");
    }
    if (voice >= Measure::kMaxVoices) {
        throw std::out_of_range("chord identification: voice out of range");
    }
}

struct BeatSpan {
    Fraction start{};
    Fraction end{};
    std::size_t voice = 0;
    std::size_t beatIndex = 0;
    const Beat* beat = nullptr;
};

std::vector<BeatSpan> collectMeasureSpans(const Measure& measure, bool combineVoices,
                                          std::size_t targetVoice) {
    std::vector<BeatSpan> spans;
    const std::size_t firstVoice = combineVoices ? 0 : targetVoice;
    const std::size_t lastVoice = combineVoices ? Measure::kMaxVoices : targetVoice + 1;
    for (std::size_t v = firstVoice; v < lastVoice; ++v) {
        const Voice& voice = measure.voices[v];
        Fraction cursor;
        for (std::size_t b = 0; b < voice.beats.size(); ++b) {
            const Beat& beat = voice.beats[b];
            const Fraction len = beat.duration.length();
            if (!beat.isRest()) {
                spans.push_back(BeatSpan{
                    .start = cursor,
                    .end = cursor + len,
                    .voice = v,
                    .beatIndex = b,
                    .beat = &beat,
                });
            }
            cursor += len;
        }
    }
    return spans;
}

bool sameNoteSignature(const std::vector<IdentifiedNote>& a,
                       const std::vector<IdentifiedNote>& b) noexcept {
    if (a.size() != b.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (a[i].midi != b[i].midi || a[i].voice != b[i].voice) {
            return false;
        }
    }
    return true;
}

} // namespace

ChordMomentIdentification identifyChordFromNotes(std::span<const IdentifiedNote> notes,
                                                 const ChordIdentifyOptions& options) {
    ChordMomentIdentification result;
    const NormalizedNoteData data = normalizeNotes(notes);
    result.notes = data.sortedNotes;
    if (!result.notes.empty()) {
        result.bassNote = result.notes.front();
    }
    if (data.presentPcs.size() < 2 || options.maxCandidates == 0) {
        return result;
    }

    std::vector<IdentifiedChordCandidate> candidates;
    for (const int rootPc : data.presentPcs) {
        for (const ChordTemplate& tmpl : kTemplates) {
            if (std::optional<IdentifiedChordCandidate> candidate =
                    evaluateTemplate(data, rootPc, tmpl, options)) {
                candidates.push_back(std::move(*candidate));
            }
        }
    }

    std::ranges::sort(
        candidates, [](const IdentifiedChordCandidate& a, const IdentifiedChordCandidate& b) {
            return std::tuple(-a.score, a.missingTones.size(), a.extraTones.size(), a.name) <
                   std::tuple(-b.score, b.missingTones.size(), b.extraTones.size(), b.name);
        });

    std::vector<IdentifiedChordCandidate> unique;
    for (IdentifiedChordCandidate& candidate : candidates) {
        const auto existing =
            std::ranges::find(unique, candidate.name, &IdentifiedChordCandidate::name);
        if (existing == unique.end()) {
            unique.push_back(std::move(candidate));
        }
    }
    if (unique.size() > options.maxCandidates) {
        unique.resize(options.maxCandidates);
    }

    if (unique.size() >= 2) {
        const int gap = unique[0].score - unique[1].score;
        const bool bothExact = unique[0].exact && unique[1].exact;
        result.ambiguous = (bothExact && gap <= 10) || gap <= 6;
    }
    result.candidates = std::move(unique);
    return result;
}

ChordMomentIdentification identifyChordFromPitches(std::span<const Pitch> pitches,
                                                   const ChordIdentifyOptions& options) {
    std::vector<IdentifiedNote> notes;
    notes.reserve(pitches.size());
    for (const Pitch& pitch : pitches) {
        notes.push_back(IdentifiedNote{.pitch = pitch});
    }
    return identifyChordFromNotes(notes, options);
}

ChordMomentIdentification identifyChordAtBeat(const Song& song, std::size_t trackIndex,
                                              std::size_t staffIndex, std::size_t measureIndex,
                                              std::size_t beatIndex,
                                              const ChordIdentifyOptions& options) {
    validateLocation(song, trackIndex, staffIndex, options.voice);
    const Staff& staff = song.track(trackIndex).staff(staffIndex);
    if (measureIndex >= staff.measureCount()) {
        throw std::out_of_range("chord identification: measure out of range");
    }
    const Measure& measure = staff.measure(measureIndex);
    const Voice& primary = measure.voices[options.voice];
    if (beatIndex >= primary.beats.size()) {
        throw std::out_of_range("chord identification: beat out of range");
    }

    Fraction beatOffset;
    for (std::size_t b = 0; b < beatIndex; ++b) {
        beatOffset += primary.beats[b].duration.length();
    }
    const Fraction beatDuration = primary.beats[beatIndex].duration.length();

    std::array<std::optional<TieChains>, Measure::kMaxVoices> chains;
    chains[options.voice].emplace(song, staff, options.voice);

    std::vector<IdentifiedNote> notes;
    const Beat& targetBeat = primary.beats[beatIndex];
    for (std::size_t n = 0; n < targetBeat.notes.size(); ++n) {
        const Note& note = targetBeat.notes[n];
        const bool tied = note.effects.tiedFromPrevious &&
                          chains[options.voice]->previous({measureIndex, beatIndex, n}).has_value();
        notes.push_back(IdentifiedNote{
            .pitch = note.pitch,
            .voice = options.voice,
            .measure = measureIndex,
            .beat = beatIndex,
            .tied = tied,
        });
    }

    if (options.combineVoices) {
        for (std::size_t v = 0; v < Measure::kMaxVoices; ++v) {
            if (v == options.voice) {
                continue;
            }
            chains[v].emplace(song, staff, v);
            const Voice& other = measure.voices[v];
            Fraction cursor;
            for (std::size_t b = 0; b < other.beats.size(); ++b) {
                const Beat& beat = other.beats[b];
                const Fraction end = cursor + beat.duration.length();
                if (cursor <= beatOffset && beatOffset < end) {
                    const bool sustained = cursor < beatOffset;
                    for (std::size_t n = 0; n < beat.notes.size(); ++n) {
                        const Note& note = beat.notes[n];
                        const bool tied =
                            sustained || (note.effects.tiedFromPrevious &&
                                          chains[v]->previous({measureIndex, b, n}).has_value());
                        notes.push_back(IdentifiedNote{
                            .pitch = note.pitch,
                            .voice = v,
                            .measure = measureIndex,
                            .beat = b,
                            .tied = tied,
                        });
                    }
                }
                cursor = end;
            }
        }
    }

    ChordMomentIdentification moment = identifyChordFromNotes(notes, options);
    moment.measure = measureIndex;
    moment.offset = beatOffset;
    moment.duration = beatDuration;
    return moment;
}

std::vector<ChordMomentIdentification>
identifyChordsInPassage(const Song& song, std::size_t trackIndex, std::size_t staffIndex,
                        std::size_t firstMeasure, std::size_t lastMeasure,
                        const ChordIdentifyOptions& options) {
    validateLocation(song, trackIndex, staffIndex, options.voice);
    const Staff& staff = song.track(trackIndex).staff(staffIndex);
    if (firstMeasure > lastMeasure || lastMeasure >= staff.measureCount()) {
        throw std::out_of_range("chord identification: measure range out of range");
    }

    std::array<std::optional<TieChains>, Measure::kMaxVoices> chains;
    if (options.combineVoices) {
        for (std::size_t v = 0; v < Measure::kMaxVoices; ++v) {
            chains[v].emplace(song, staff, v);
        }
    } else {
        chains[options.voice].emplace(song, staff, options.voice);
    }

    std::vector<ChordMomentIdentification> moments;
    for (std::size_t m = firstMeasure; m <= lastMeasure; ++m) {
        const std::vector<BeatSpan> spans =
            collectMeasureSpans(staff.measure(m), options.combineVoices, options.voice);
        if (spans.empty()) {
            continue;
        }

        std::set<Fraction> boundaries;
        for (const BeatSpan& span : spans) {
            boundaries.insert(span.start);
            boundaries.insert(span.end);
        }

        const std::vector<Fraction> points(boundaries.begin(), boundaries.end());
        for (std::size_t i = 0; i + 1 < points.size(); ++i) {
            const Fraction t0 = points[i];
            const Fraction t1 = points[i + 1];
            std::vector<IdentifiedNote> sliceNotes;
            for (const BeatSpan& span : spans) {
                if (span.start <= t0 && t1 <= span.end) {
                    const bool continuedSlice = span.start < t0;
                    for (std::size_t n = 0; n < span.beat->notes.size(); ++n) {
                        const Note& note = span.beat->notes[n];
                        const bool tied =
                            continuedSlice ||
                            (note.effects.tiedFromPrevious &&
                             chains[span.voice]->previous({m, span.beatIndex, n}).has_value());
                        sliceNotes.push_back(IdentifiedNote{
                            .pitch = note.pitch,
                            .voice = span.voice,
                            .measure = m,
                            .beat = span.beatIndex,
                            .tied = tied,
                        });
                    }
                }
            }
            if (sliceNotes.empty()) {
                continue;
            }

            ChordMomentIdentification moment = identifyChordFromNotes(sliceNotes, options);
            moment.measure = m;
            moment.offset = t0;
            moment.duration = t1 - t0;

            const bool allTied =
                !moment.notes.empty() && std::ranges::all_of(moment.notes, &IdentifiedNote::tied);
            if (allTied && !moments.empty() && moments.back().measure == m &&
                moments.back().offset + moments.back().duration == t0 &&
                sameNoteSignature(moments.back().notes, moment.notes)) {
                moments.back().duration += moment.duration;
            } else {
                moments.push_back(std::move(moment));
            }
        }
    }
    return moments;
}

} // namespace ghostnote::core
