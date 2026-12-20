// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/chord_browser.hpp>
#include <ghostnote/core/measure.hpp>
#include <ghostnote/core/tuning.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace ghostnote::core {

namespace {

struct SoundingEntry {
    int midi = 0;
    std::string name{};
};

void populateSortedSounding(std::vector<SoundingEntry>& entries, std::vector<int>& outMidi,
                            std::vector<std::string>& outNames) {
    std::ranges::sort(entries, {}, &SoundingEntry::midi);
    outMidi.clear();
    outNames.clear();
    for (const SoundingEntry& entry : entries) {
        if (!outMidi.empty() && outMidi.back() == entry.midi) {
            continue;
        }
        outMidi.push_back(entry.midi);
        outNames.push_back(entry.name);
    }
}

[[nodiscard]] constexpr int pitchClassOf(const ChordPitch& pitch) noexcept {
    constexpr std::array<int, 7> kSemitones{0, 2, 4, 5, 7, 9, 11};
    return (((kSemitones[static_cast<std::size_t>(pitch.step)] + pitch.alter) %
             kSemitonesPerOctave) +
            kSemitonesPerOctave) %
           kSemitonesPerOctave;
}

[[nodiscard]] std::string spellMidiForChord(int midi, const ChordAnalysis& chord,
                                            SpellingPreference fallback) {
    const int pc = ((midi % kSemitonesPerOctave) + kSemitonesPerOctave) % kSemitonesPerOctave;
    const int octave = midi / kSemitonesPerOctave - 1;
    constexpr std::array<int, 7> kSemitones{0, 2, 4, 5, 7, 9, 11};
    for (const ChordTone& tone : chord.tones) {
        if (tone.pitchClass == pc) {
            const int baseMidi = (octave + 1) * kSemitonesPerOctave +
                                 kSemitones[static_cast<std::size_t>(tone.pitch.step)] +
                                 tone.pitch.alter;
            int spelledOctave = octave;
            if (baseMidi < midi) {
                ++spelledOctave;
            } else if (baseMidi > midi) {
                --spelledOctave;
            }
            const int adjustedMidi = (spelledOctave + 1) * kSemitonesPerOctave +
                                     kSemitones[static_cast<std::size_t>(tone.pitch.step)] +
                                     tone.pitch.alter;
            if (adjustedMidi == midi && adjustedMidi >= 0 && adjustedMidi <= 127) {
                return Pitch(tone.pitch.step, tone.pitch.alter, spelledOctave).toString();
            }
        }
    }
    return Pitch::fromMidi(midi, fallback).toString();
}

} // namespace

ChordDifficultyLabel classifyChordDifficulty(const ChordRankScore& score) noexcept {
    const ChordShapeMetrics& m = score.metrics;
    if (m.barreCount == 0 && m.stoppedSpan <= 3 && m.fingersUsed <= 3 && m.skippedStrings == 0 &&
        m.lowestStoppedFret <= 5) {
        return ChordDifficultyLabel::Easy;
    }
    if (m.stoppedSpan >= 5 || (m.fingersUsed >= 4 && m.barreCount >= 1) || m.barreCount >= 2 ||
        m.skippedStrings >= 2 || m.lowestStoppedFret >= 10) {
        return ChordDifficultyLabel::Advanced;
    }
    return ChordDifficultyLabel::Intermediate;
}

int computeDiagramBaseFret(int lowestStoppedFret, int highestFret) noexcept {
    if (lowestStoppedFret <= 0 || highestFret <= 5) {
        return 1;
    }
    return lowestStoppedFret;
}

ChordPositionCard buildFrettedPositionCard(const RankedChordCandidate& ranked, int capo) {
    const ChordSearchCandidate& candidate = ranked.candidate;
    ChordPositionCard card;
    card.rank = ranked.rank;
    card.shapeText = candidate.shapeText;
    card.fretted = true;
    card.lowestFret = candidate.lowestFret;
    card.highestFret = candidate.highestFret;
    card.capo = capo;
    card.baseFret = computeDiagramBaseFret(candidate.lowestFret, candidate.highestFret);
    card.barres = candidate.fingering.barres;
    card.difficulty = classifyChordDifficulty(ranked.score);
    card.totalPenalty = ranked.score.totalPenalty;
    card.explanation = ranked.score.summary;
    if (card.explanation.empty() && !ranked.score.reasons.empty()) {
        card.explanation = ranked.score.reasons.front();
    }

    std::vector<SoundingEntry> sounding;
    card.strings.reserve(candidate.fingering.strings.size());
    for (const StringFingering& s : candidate.fingering.strings) {
        ChordDiagramString diagram;
        diagram.string = s.string;
        diagram.fret = s.fret;
        diagram.muted = s.fret < 0;
        diagram.open = s.fret == 0;
        diagram.physicalFret = diagram.muted ? -1 : capo + s.fret;
        diagram.finger = s.finger;
        diagram.midi = s.midi;
        diagram.pitch = s.pitch;
        if (s.pitch) {
            diagram.pitchName = s.pitch->toString();
        }
        if (s.midi && !diagram.muted) {
            sounding.push_back(SoundingEntry{
                .midi = *s.midi,
                .name = diagram.pitchName.empty() ? std::to_string(*s.midi) : diagram.pitchName,
            });
        }
        card.strings.push_back(std::move(diagram));
    }
    populateSortedSounding(sounding, card.soundingMidi, card.soundingNoteNames);
    return card;
}

std::vector<ChordPositionCard> buildKeyboardPositionCards(const ChordAnalysis& chord,
                                                          const ResolvedInstrument& /*instrument*/,
                                                          int minMidi, int maxMidi,
                                                          SpellingPreference spelling) {
    std::vector<int> pitchClasses;
    for (const ChordTone& tone : chord.tones) {
        if (!tone.outsideChord &&
            std::ranges::find(pitchClasses, tone.pitchClass) == pitchClasses.end()) {
            pitchClasses.push_back(tone.pitchClass);
        }
    }
    if (chord.description.bass) {
        const int slashPc = pitchClassOf(*chord.description.bass);
        if (std::ranges::find(pitchClasses, slashPc) == pitchClasses.end()) {
            pitchClasses.push_back(slashPc);
        }
    }
    if (pitchClasses.empty()) {
        for (const ChordTone& tone : chord.tones) {
            if (std::ranges::find(pitchClasses, tone.pitchClass) == pitchClasses.end()) {
                pitchClasses.push_back(tone.pitchClass);
            }
        }
    }
    if (pitchClasses.empty() || minMidi >= maxMidi) {
        return {};
    }

    const int bassPc = pitchClassOf(chord.bassPitch);
    const int rootPc = pitchClassOf(chord.description.root);
    const bool explicitBass = chord.description.bass.has_value();

    struct VoicingCandidate {
        std::vector<int> midi{};
        int span = 0;
        int bassMismatch = 0;
        int centerDistance = 0;
        bool rootPosition = false;
    };

    std::vector<VoicingCandidate> generated;
    std::set<std::vector<int>> seen;

    const int maxStart = std::min(maxMidi, minMidi + 18);
    for (int bassMidi = minMidi; bassMidi <= maxStart; ++bassMidi) {
        const int startPc = bassMidi % kSemitonesPerOctave;
        if (explicitBass && startPc != bassPc) {
            continue;
        }
        if (std::ranges::find(pitchClasses, startPc) == pitchClasses.end()) {
            continue;
        }

        // Order remaining pitch classes by their next appearance above `bassMidi` for close
        // voicing.
        std::vector<int> voicing{bassMidi};
        std::vector<int> remaining;
        for (const int pc : pitchClasses) {
            if (pc != startPc) {
                remaining.push_back(pc);
            }
        }
        std::ranges::sort(remaining, [startPc](int a, int b) {
            const int da = (a - startPc + kSemitonesPerOctave) % kSemitonesPerOctave;
            const int db = (b - startPc + kSemitonesPerOctave) % kSemitonesPerOctave;
            return da < db;
        });

        int cursor = bassMidi;
        bool fits = true;
        for (const int pc : remaining) {
            const int curPc = cursor % kSemitonesPerOctave;
            int step = (pc - curPc + kSemitonesPerOctave) % kSemitonesPerOctave;
            if (step == 0) {
                step = kSemitonesPerOctave;
            }
            cursor += step;
            if (cursor > maxMidi) {
                fits = false;
                break;
            }
            voicing.push_back(cursor);
        }
        if (!fits) {
            continue;
        }
        const int span = voicing.back() - voicing.front();
        if (span > 19 || !seen.insert(voicing).second) {
            continue;
        }
        generated.push_back(VoicingCandidate{
            .midi = std::move(voicing),
            .span = span,
            .bassMismatch = (startPc == bassPc) ? 0 : 1,
            .centerDistance = std::abs(bassMidi - 60),
            .rootPosition = (startPc == rootPc),
        });
    }

    std::ranges::sort(generated, [](const VoicingCandidate& a, const VoicingCandidate& b) {
        if (a.bassMismatch != b.bassMismatch) {
            return a.bassMismatch < b.bassMismatch;
        }
        if (a.span != b.span) {
            return a.span < b.span;
        }
        if (a.centerDistance != b.centerDistance) {
            return a.centerDistance < b.centerDistance;
        }
        return a.midi < b.midi;
    });

    std::vector<ChordPositionCard> cards;
    cards.reserve(generated.size());
    for (std::size_t i = 0; i < generated.size(); ++i) {
        const VoicingCandidate& item = generated[i];
        ChordPositionCard card;
        card.rank = i + 1;
        card.fretted = false;
        card.soundingMidi = item.midi;
        card.soundingNoteNames.reserve(item.midi.size());
        for (const int m : item.midi) {
            const std::string spelled = spellMidiForChord(m, chord, spelling);
            if (!card.shapeText.empty()) {
                card.shapeText += ' ';
            }
            card.shapeText += spelled;
            card.soundingNoteNames.push_back(spelled);
        }
        if (item.span <= 9 && item.midi.size() <= 4) {
            card.difficulty = ChordDifficultyLabel::Easy;
        } else if (item.span <= 12) {
            card.difficulty = ChordDifficultyLabel::Intermediate;
        } else {
            card.difficulty = ChordDifficultyLabel::Advanced;
        }
        card.totalPenalty =
            static_cast<std::int64_t>(item.bassMismatch) * 100 + item.span + item.centerDistance;
        if (explicitBass) {
            card.explanation = "Slash-bass keyboard voicing";
        } else if (item.rootPosition) {
            card.explanation = "Root-position close voicing";
        } else {
            card.explanation = "Compact inversion voicing";
        }
        cards.push_back(std::move(card));
    }
    return cards;
}

ChordSearchPlace chordSearchPlaceAt(const Song& song, const Caret& place, int maxPhysicalFret) {
    if (place.track >= song.trackCount() || place.measure >= song.measureCount() ||
        place.staff >= song.track(place.track).staffCount() || place.voice >= Measure::kMaxVoices) {
        throw std::out_of_range("chordSearchPlaceAt: place out of range");
    }
    ChordSearchPlace result;
    result.instrument =
        resolveChordInstrument(song, place.track, place.measure, place.staff, maxPhysicalFret);

    // Offset of the beat in its measure; past the voice's last beat, or beyond
    // the measure, the search stays at the start of the measure.
    const Measure& measure = song.track(place.track).staff(place.staff).measure(place.measure);
    const auto& beats = measure.voices[place.voice].beats;
    Fraction offset{};
    const std::size_t limit = std::min(place.beat, beats.size());
    for (std::size_t i = 0; i < limit; ++i) {
        offset = offset + beats[i].duration.length();
    }
    const Fraction measureLength = song.measureHeader(place.measure).timeSignature.measureLength();
    if (offset >= measureLength && measureLength > Fraction{}) {
        offset = Fraction{};
    }
    result.reservedStrings =
        reservedStringsAt(song, place.track, place.staff, place.measure, offset, place.voice);
    result.spelling = song.measureHeader(place.measure).keySignature.fifths() < 0
                          ? SpellingPreference::Flats
                          : SpellingPreference::Sharps;
    return result;
}

ChordBrowsePage browseChordPositions(const ResolvedInstrument& instrument,
                                     const ChordAnalysis& chord, const ChordShapeFilters& filters,
                                     const ChordRankContext& context,
                                     std::span<const int> reservedStrings,
                                     SpellingPreference spelling, const ChordSearchBounds& bounds,
                                     std::size_t pageOffset, ChordSearchCache* cache) {
    const std::size_t pageSize = bounds.pageSize > 0 ? bounds.pageSize : 12;
    if (!instrument.supportsHarmony) {
        return ChordBrowsePage{
            .status = ChordSearchStatus::UnsupportedInstrument,
            .pageOffset = pageOffset,
            .pageSize = pageSize,
            .limitation = instrument.limitation.empty()
                              ? "This instrument does not support harmony diagrams."
                              : instrument.limitation,
        };
    }

    if (instrument.showFrettingControls && instrument.tuning) {
        ChordSearchBounds effBounds = bounds;
        effBounds.pageSize = pageSize;
        const RankedChordSearchPage ranked =
            searchAndRankChordShapes(instrument, chord, filters, context, reservedStrings, spelling,
                                     effBounds, pageOffset, cache);
        ChordBrowsePage page;
        page.status = ranked.status;
        page.pageOffset = ranked.pageOffset;
        page.pageSize = ranked.pageSize;
        page.totalRetained = ranked.totalRetained;
        page.nextPageOffset = ranked.nextPageOffset;
        page.hasMore = ranked.hasMore;
        page.limitation = ranked.limitation;
        page.suggestionReason = ranked.suggestionReason;
        page.filterIssues = ranked.filterIssues;
        page.stats = ranked.stats;
        page.cards.reserve(ranked.candidates.size());
        for (const RankedChordCandidate& rc : ranked.candidates) {
            page.cards.push_back(buildFrettedPositionCard(rc, instrument.capo));
        }
        return page;
    }

    std::vector<ChordPositionCard> allCards =
        buildKeyboardPositionCards(chord, instrument, 48, 84, spelling);
    if (allCards.empty()) {
        return ChordBrowsePage{
            .status = ChordSearchStatus::NoValidShape,
            .pageOffset = pageOffset,
            .pageSize = pageSize,
            .limitation = "No playable voicing matches the requested chord tones.",
        };
    }

    const std::size_t total = allCards.size();
    const std::size_t clampedOffset = std::min(pageOffset, total);
    const std::size_t end = std::min(clampedOffset + pageSize, total);
    ChordBrowsePage page;
    page.status = ChordSearchStatus::Complete;
    page.pageOffset = clampedOffset;
    page.pageSize = pageSize;
    page.totalRetained = total;
    page.nextPageOffset = end;
    page.hasMore = end < total;
    page.stats.totalRetained = total;
    for (std::size_t i = clampedOffset; i < end; ++i) {
        page.cards.push_back(std::move(allCards[i]));
    }
    return page;
}

ChordPreviewSnapshot buildChordPreview(const ChordPositionCard* selectedCard,
                                       const ResolvedInstrument& instrument,
                                       std::string_view chordSymbol) {
    ChordPreviewSnapshot preview;
    preview.fretted = instrument.showFrettingControls;
    preview.keyboard = !instrument.showFrettingControls && instrument.supportsHarmony;
    preview.capo = instrument.capo;
    preview.chordSymbol = std::string(chordSymbol);
    preview.trackName = instrument.trackName;
    if (selectedCard == nullptr) {
        return preview;
    }
    preview.hasSelection = true;
    preview.baseFret = selectedCard->baseFret;
    preview.staffMidi = selectedCard->soundingMidi;
    preview.staffNoteNames = selectedCard->soundingNoteNames;
    preview.tablatureStrings = selectedCard->strings;
    preview.fretboardBarres = selectedCard->barres;
    preview.keyboardMidi = selectedCard->soundingMidi;
    preview.auditionMidi = selectedCard->soundingMidi;
    return preview;
}

Song buildChordAuditionSong(const Song& sourceSong, std::size_t track, std::size_t staff,
                            std::size_t measure, const ChordPositionCard& card) {
    if (track >= sourceSong.trackCount() || staff >= sourceSong.track(track).staffCount() ||
        measure >= sourceSong.measureCount()) {
        throw std::out_of_range("Chord audition target position is out of range");
    }

    const Track& srcTrack = sourceSong.track(track);
    const Staff& srcStaff = srcTrack.staff(staff);

    Song audition;
    audition.setStartTempo(sourceSong.tempoAt(measure));

    std::optional<Tuning> effectiveTuning;
    if (const Tuning* t = srcStaff.tuningAt(measure)) {
        effectiveTuning = *t;
    }
    Staff auditionStaff(srcStaff.clefAt(measure), std::move(effectiveTuning), srcStaff.capo());
    Track auditionTrack(srcTrack.name(), srcTrack.instrument(), {std::move(auditionStaff)});
    auditionTrack.setMix(srcTrack.mix());
    audition.addTrack(std::move(auditionTrack));
    audition.appendMeasures(1);

    Beat beat{.duration = Duration(NoteValue::Whole)};
    if (card.fretted) {
        for (const ChordDiagramString& s : card.strings) {
            if (s.muted || !s.midi) {
                continue;
            }
            const Pitch pitch = s.pitch.value_or(Pitch::fromMidi(*s.midi));
            beat.notes.push_back(Note{
                .pitch = pitch,
                .position = FretPosition{.string = static_cast<std::int8_t>(s.string),
                                         .fret = static_cast<std::int8_t>(s.fret)},
            });
        }
    } else {
        for (const int midi : card.soundingMidi) {
            beat.notes.push_back(Note{.pitch = Pitch::fromMidi(midi)});
        }
    }
    if (!beat.notes.empty()) {
        audition.track(0).staff(0).measure(0).voices[0].beats.push_back(std::move(beat));
    }
    return audition;
}

} // namespace ghostnote::core
