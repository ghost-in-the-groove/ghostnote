// SPDX-License-Identifier: AGPL-3.0-or-later
#include "notes_lane.hpp"

#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/audio/synth.hpp>
#include <ghostnote/core/duration.hpp>
#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/midi.hpp>
#include <ghostnote/core/performance.hpp>
#include <ghostnote/core/pitch.hpp>
#include <ghostnote/core/pitch_line.hpp>

#include <QCoreApplication>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <limits>
#include <optional>
#include <ranges>
#include <span>
#include <string_view>
#include <vector>

namespace ghostnote::app {

namespace {

constexpr int kUnfoldedMinMidi = 21;  // A0
constexpr int kUnfoldedMaxMidi = 108; // C8
constexpr int kFoldedEmptyLow = 60;   // C4
constexpr int kFoldedEmptyHigh = 72;  // C5
constexpr int kMiddleC = 60;
constexpr double kWindowMarginSeconds = 1e-6;
constexpr double kSnapStepMinPixels = 24.0;
constexpr int kMinSnapDenominator = 16;

bool isBlackKey(int midiKey) noexcept {
    switch (midiKey % core::kSemitonesPerOctave) {
    case 1:
    case 3:
    case 6:
    case 8:
    case 10:
        return true;
    default:
        return false;
    }
}

QString pitchLabel(const core::Pitch& pitch) {
    constexpr std::string_view kLetters = "CDEFGAB";
    QString text(QChar::fromLatin1(kLetters[static_cast<std::size_t>(pitch.step())]));
    for (int i = 0; i < pitch.alter(); ++i) {
        text += QChar(0x266F);
    }
    for (int i = 0; i > pitch.alter(); --i) {
        text += QChar(0x266D);
    }
    return text + QString::number(pitch.octave());
}

PitchRow pitchedRow(int midiKey, const core::KeySignature& key) {
    const core::Pitch spelled = key.spell(midiKey);
    return {.key = midiKey,
            .label = pitchLabel(spelled),
            .inKey = spelled.alter() == key.alterFor(spelled.step()),
            .blackKey = isBlackKey(midiKey),
            .drum = false};
}

QString drumPieceLabel(const core::DrumPiece& piece) {
    // Reuses CaretEditor's translated kit piece strings so English and Spanish
    // stay consistent without duplicating translation entries.
    return QCoreApplication::translate("ghostnote::app::CaretEditor", piece.name.data());
}

QString fallbackDrumLabel(int key) {
    return QCoreApplication::translate("ghostnote::app::NotesLaneView", "Drum %1").arg(key);
}

std::array<int, 128> buildKeyToRow(std::span<const PitchRow> rows) noexcept {
    std::array<int, 128> lookup{};
    lookup.fill(-1);
    for (std::size_t r = 0; r < rows.size(); ++r) {
        const int key = rows[r].key;
        if (core::isMidi(key) && lookup[static_cast<std::size_t>(key)] < 0) {
            lookup[static_cast<std::size_t>(key)] = static_cast<int>(r);
        }
    }
    return lookup;
}

struct WrittenNoteContext {
    const core::Staff* staff = nullptr;
    const core::Voice* voice = nullptr;
    const core::Beat* beat = nullptr;
    const core::Note* note = nullptr;
    const core::BeatEffects* beatEffects = nullptr;
};

WrittenNoteContext resolveWrittenNote(const core::Song& song,
                                      const audio::PlayedNote& played) noexcept {
    static const core::BeatEffects kGraceBeatEffects{};
    const core::Track& trackObj = song.track(played.track);
    if (played.staff >= trackObj.staffCount() || played.voice >= core::Measure::kMaxVoices) {
        return {};
    }
    const core::Staff& staffObj = trackObj.staff(played.staff);
    if (played.measure >= staffObj.measureCount()) {
        return {};
    }
    const core::Voice& voiceObj = staffObj.measure(played.measure).voices[played.voice];
    if (played.beat >= voiceObj.beats.size()) {
        return {};
    }
    const core::Beat& beatObj = voiceObj.beats[played.beat];
    if (played.grace == 0) {
        if (played.note >= beatObj.notes.size()) {
            return {};
        }
        return {.staff = &staffObj,
                .voice = &voiceObj,
                .beat = &beatObj,
                .note = &beatObj.notes[played.note],
                .beatEffects = &beatObj.effects};
    }
    const std::size_t graceIdx = static_cast<std::size_t>(played.grace - 1U);
    if (graceIdx >= beatObj.graces.size() || played.note >= beatObj.graces[graceIdx].notes.size()) {
        return {};
    }
    return {.staff = &staffObj,
            .voice = &voiceObj,
            .beat = &beatObj,
            .note = &beatObj.graces[graceIdx].notes[played.note],
            .beatEffects = &kGraceBeatEffects};
}

std::optional<double> computeTiedWrittenEndSeconds(const audio::Sequence& sequence,
                                                   const core::Song& song, const core::Staff& staff,
                                                   const audio::PlayedNote& played,
                                                   const core::Voice& startVoice,
                                                   const core::Beat& startBeat,
                                                   const core::Note& startNote) {
    const std::span<const audio::PlayedMeasure> measures = sequence.measures();
    if (played.pass >= measures.size()) {
        return std::nullopt;
    }
    const std::size_t startPlayedMeasure = measures[played.pass].measure;
    if (startPlayedMeasure >= song.measureCount()) {
        return std::nullopt;
    }

    core::Fraction curBeatEnd = startVoice.startOf(played.beat) + startBeat.duration.length();
    std::size_t curWrittenMeasure = startPlayedMeasure;
    core::Fraction curMeasureOrigin{};
    core::Fraction curMeasureLen =
        song.measureHeader(curWrittenMeasure).timeSignature.measureLength();
    std::size_t curBeatIdx = played.beat;
    const core::Voice* curVoice = &startVoice;
    const int matchKey = startNote.pitch.midiNumber();
    int matchString = startNote.position ? startNote.position->string : 0;

    while (true) {
        if (curBeatIdx + 1 < curVoice->beats.size()) {
            ++curBeatIdx;
            const core::Beat& nextBeat = curVoice->beats[curBeatIdx];
            const auto tiedIt =
                std::ranges::find_if(nextBeat.notes, [&](const core::Note& candidate) {
                    if (!candidate.effects.tiedFromPrevious ||
                        candidate.pitch.midiNumber() != matchKey) {
                        return false;
                    }
                    const int candidateString = candidate.position ? candidate.position->string : 0;
                    return matchString == 0 || candidateString == 0 ||
                           candidateString == matchString;
                });
            if (tiedIt == nextBeat.notes.end()) {
                break;
            }
            curBeatEnd += nextBeat.duration.length();
            if (matchString == 0 && tiedIt->position) {
                matchString = tiedIt->position->string;
            }
            continue;
        }
        if (curBeatEnd != curMeasureLen || curWrittenMeasure + 1 >= staff.measureCount() ||
            curWrittenMeasure + 1 >= song.measureCount()) {
            break;
        }
        const std::size_t nextMeasure = curWrittenMeasure + 1;
        const std::size_t nextSource = core::repeatSource(song, staff, nextMeasure);
        if (nextSource >= staff.measureCount()) {
            break;
        }
        const core::Voice& nextVoice = staff.measure(nextSource).voices[played.voice];
        if (nextVoice.beats.empty()) {
            break;
        }
        const core::Beat& nextBeat = nextVoice.beats.front();
        const auto tiedIt = std::ranges::find_if(nextBeat.notes, [&](const core::Note& candidate) {
            if (!candidate.effects.tiedFromPrevious || candidate.pitch.midiNumber() != matchKey) {
                return false;
            }
            const int candidateString = candidate.position ? candidate.position->string : 0;
            return matchString == 0 || candidateString == 0 || candidateString == matchString;
        });
        if (tiedIt == nextBeat.notes.end()) {
            break;
        }
        curMeasureOrigin += curMeasureLen;
        curWrittenMeasure = nextMeasure;
        curMeasureLen = song.measureHeader(curWrittenMeasure).timeSignature.measureLength();
        curVoice = &nextVoice;
        curBeatIdx = 0;
        curBeatEnd = nextBeat.duration.length();
        if (matchString == 0 && tiedIt->position) {
            matchString = tiedIt->position->string;
        }
    }

    const core::Fraction totalWrittenEnd = curMeasureOrigin + curBeatEnd;
    std::size_t endPass = played.pass;
    core::Fraction into = totalWrittenEnd;
    while (endPass + 1 < measures.size()) {
        const std::size_t pmMeasure = measures[endPass].measure;
        if (pmMeasure >= song.measureCount()) {
            return std::nullopt;
        }
        const core::Fraction len = song.measureHeader(pmMeasure).timeSignature.measureLength();
        if (!(into > len)) {
            break;
        }
        into -= len;
        ++endPass;
    }
    const audio::PlayedMeasure& endPm = measures[endPass];
    if (endPm.measure >= song.measureCount()) {
        return std::nullopt;
    }
    const core::Fraction endLen = song.measureHeader(endPm.measure).timeSignature.measureLength();
    const core::Fraction swungInto = into >= core::Fraction{} && into <= endLen
                                         ? core::playedOffset(song, endPm.measure, into)
                                         : into;
    const double share = endLen > core::Fraction{} ? (swungInto / endLen).toDouble() : 0.0;
    return endPm.start + share * (endPm.end - endPm.start);
}

bool sameWrittenStroke(const audio::PlayedNote& a, const audio::PlayedNote& b) noexcept {
    return a.track == b.track && a.staff == b.staff && a.voice == b.voice && a.pass == b.pass &&
           a.measure == b.measure && a.beat == b.beat && a.grace == b.grace && a.note == b.note;
}

std::pair<std::size_t, std::size_t> findStrokeRun(std::span<const audio::PlayedNote> notes,
                                                  std::span<const audio::PlayedMeasure> measures,
                                                  std::size_t noteIdx, double maxSpanEnd) noexcept {
    const audio::PlayedNote& note = notes[noteIdx];
    const double passStart =
        note.pass < measures.size() ? measures[note.pass].start - kWindowMarginSeconds : 0.0;
    std::size_t firstIdx = noteIdx;
    for (std::size_t j = noteIdx; j > 0;) {
        --j;
        if (notes[j].start < passStart) {
            break;
        }
        if (sameWrittenStroke(notes[j], note)) {
            firstIdx = j;
        }
    }
    std::size_t lastIdx = noteIdx;
    for (std::size_t j = noteIdx + 1; j < notes.size(); ++j) {
        if (notes[j].start >= maxSpanEnd) {
            break;
        }
        if (sameWrittenStroke(notes[j], note)) {
            lastIdx = j;
        }
    }
    return {firstIdx, lastIdx};
}

std::optional<std::size_t> findPreviousOnString(std::span<const audio::PlayedNote> notes,
                                                std::size_t noteIdx) noexcept {
    const audio::PlayedNote& note = notes[noteIdx];
    for (std::size_t j = noteIdx; j > 0;) {
        --j;
        const audio::PlayedNote& candidate = notes[j];
        if (candidate.track == note.track && candidate.staff == note.staff &&
            candidate.string == note.string && !sameWrittenStroke(candidate, note)) {
            return j;
        }
    }
    return std::nullopt;
}

int findNextKeyOnString(std::span<const audio::PlayedNote> notes, std::size_t afterIdx,
                        const audio::PlayedNote& note) noexcept {
    for (std::size_t j = afterIdx + 1; j < notes.size(); ++j) {
        const audio::PlayedNote& candidate = notes[j];
        if (candidate.track == note.track && candidate.staff == note.staff &&
            candidate.string == note.string && !sameWrittenStroke(candidate, note)) {
            return candidate.key;
        }
    }
    return -1;
}

bool clipPitchLine(std::span<const core::PitchPoint> line, double from, double to,
                   std::vector<core::PitchPoint>& out) {
    if (line.empty() || (from <= 0.0 && to >= line.back().time)) {
        return false;
    }
    const auto at = [&](double t) {
        const auto next = std::ranges::upper_bound(line, t, {}, &core::PitchPoint::time);
        if (next == line.begin()) {
            return line.front().cents;
        }
        if (next == line.end()) {
            return line.back().cents;
        }
        const core::PitchPoint& before = *(next - 1);
        const double span = next->time - before.time;
        return span > 0.0 ? before.cents + ((next->cents - before.cents) * (t - before.time) / span)
                          : before.cents;
    };
    out.clear();
    out.push_back({.time = 0.0, .cents = at(from)});
    for (const core::PitchPoint& pt : line) {
        if (pt.time > from && pt.time < to) {
            out.push_back({.time = pt.time - from, .cents = pt.cents});
        }
    }
    if (to > from) {
        out.push_back({.time = to - from, .cents = at(to)});
    }
    return true;
}

bool hasPitchMovement(const core::NoteEffects& effects,
                      const core::BeatEffects& beatEffects) noexcept {
    return !effects.bend.isEmpty() || !beatEffects.whammyBar.isEmpty() ||
           effects.vibrato != core::Vibrato::None || effects.slideIn != core::SlideIn::None ||
           effects.slideOut != core::SlideOut::None;
}

bool hitsBar(const NoteBar& bar, double x, int targetRow) noexcept {
    if (bar.row != targetRow || !(bar.width > 0.0f)) {
        return false;
    }
    const double left = static_cast<double>(bar.x);
    const double right = left + static_cast<double>(std::max(bar.width, kMinNoteBarWidth));
    return x >= left && x <= right;
}

bool dragTargetsBar(const NotesLaneDrag& drag, const core::RollNoteRef& ref) noexcept {
    if (ref == drag.anchor) {
        return true;
    }
    return std::ranges::find(drag.targets, ref) != drag.targets.end();
}

void applyDragPreview(NoteBar& bar, const NotesLaneDrag& drag, std::size_t rowCount,
                      double rowHeight, std::vector<QPointF>& pitchPoints) noexcept {
    if (bar.ghost || bar.grace || rowCount == 0) {
        return;
    }
    const core::RollNoteRef barRef = bar.ref();
    if (!dragTargetsBar(drag, barRef)) {
        return;
    }
    const int origRow = bar.row;
    const float origX = bar.x;
    switch (drag.kind) {
    case NotesLaneDragKind::Move: {
        if (drag.deltaX != 0.0 || !drag.targets.empty() || drag.row < 0) {
            bar.x += static_cast<float>(drag.deltaX);
        } else {
            bar.x = static_cast<float>(drag.x);
        }
        bar.writtenX += bar.x - origX;
        int targetRow = origRow;
        if (drag.deltaRow != 0 || !drag.targets.empty() || drag.row < 0) {
            targetRow = origRow + drag.deltaRow;
        } else {
            targetRow = drag.row;
        }
        bar.row = std::clamp(targetRow, 0, static_cast<int>(rowCount) - 1);
        break;
    }
    case NotesLaneDragKind::Resize: {
        if (drag.deltaWidth != 0.0) {
            bar.width = std::max(kMinNoteBarWidth, bar.width + static_cast<float>(drag.deltaWidth));
        } else if (barRef == drag.anchor && drag.width > 0.0) {
            bar.width = std::max(kMinNoteBarWidth, static_cast<float>(drag.width));
        } else if (drag.deltaX != 0.0) {
            bar.width = std::max(kMinNoteBarWidth, bar.width + static_cast<float>(drag.deltaX));
        }
        bar.writtenWidth = bar.width;
        break;
    }
    case NotesLaneDragKind::PlayedStart: {
        if (drag.deltaX != 0.0 || !drag.targets.empty() || drag.row < 0) {
            bar.x += static_cast<float>(drag.deltaX);
        } else {
            bar.x = static_cast<float>(drag.x);
        }
        break;
    }
    case NotesLaneDragKind::PlayedLength: {
        if (drag.deltaWidth != 0.0) {
            bar.width = std::max(kMinNoteBarWidth, bar.width + static_cast<float>(drag.deltaWidth));
        } else if (barRef == drag.anchor && drag.width > 0.0) {
            bar.width = std::max(kMinNoteBarWidth, static_cast<float>(drag.width));
        }
        break;
    }
    }
    if (bar.pitchCount > 0) {
        const double dx = static_cast<double>(bar.x - origX);
        const double dy = static_cast<double>(bar.row - origRow) * rowHeight;
        if (dx != 0.0 || dy != 0.0) {
            const std::size_t start = bar.pitchStart;
            const std::size_t end =
                std::min<std::size_t>(pitchPoints.size(), start + bar.pitchCount);
            for (std::size_t i = start; i < end; ++i) {
                pitchPoints[i].rx() += dx;
                pitchPoints[i].ry() += dy;
            }
        }
    }
}

struct OrderedBeatNote {
    core::RollNoteRef ref{};
    int key = 60;
};

[[nodiscard]] std::optional<int> rollNoteMidiKey(const core::Song& song,
                                                 const core::RollNoteRef& ref) noexcept {
    if (ref.track >= song.trackCount()) {
        return std::nullopt;
    }
    const core::Track& track = song.track(ref.track);
    if (ref.staff >= track.staffCount() || ref.voice >= core::Measure::kMaxVoices) {
        return std::nullopt;
    }
    const core::Staff& staff = track.staff(ref.staff);
    if (ref.measure >= staff.measureCount()) {
        return std::nullopt;
    }
    const core::Voice& voice = staff.measure(ref.measure).voices[ref.voice];
    if (ref.beat >= voice.beats.size()) {
        return std::nullopt;
    }
    const core::Beat& beat = voice.beats[ref.beat];
    if (ref.note >= beat.notes.size()) {
        return std::nullopt;
    }
    return beat.notes[ref.note].pitch.midiNumber();
}

core::Fraction snapStepForPlayedMeasure(double measureSeconds, double speed, double pixelsPerSecond,
                                        const core::TimeSignature& sig) noexcept {
    const core::Fraction measureLength = sig.measureLength();
    if (!(measureLength > core::Fraction{})) {
        return {};
    }
    core::Fraction step = sig.pulseLength();
    const core::Fraction minStep(1, kMinSnapDenominator);
    if (!(speed > 0.0) || !(pixelsPerSecond > 0.0) || !(measureSeconds > 0.0)) {
        return step;
    }
    const double measurePixels = measureSeconds * speed * pixelsPerSecond;
    double stepPixels = measurePixels * (step / measureLength).toDouble();
    while (step / core::Fraction(2) >= minStep && stepPixels * 0.5 >= kSnapStepMinPixels) {
        step /= core::Fraction(2);
        stepPixels *= 0.5;
    }
    return step;
}

} // namespace

std::vector<PitchRow> notesLaneRows(const audio::Sequence& sequence, const core::Song& song,
                                    std::size_t track, const core::KeySignature& key, bool folded) {
    std::vector<PitchRow> rows;
    if (track >= song.trackCount()) {
        return rows;
    }
    const bool percussion = song.track(track).instrument().kind == core::InstrumentKind::Percussion;
    if (percussion) {
        std::array<bool, 128> used{};
        bool anyPlayed = false;
        for (const audio::PlayedNote& note : sequence.notes()) {
            if (note.track == track && core::isMidi(note.key)) {
                used[static_cast<std::size_t>(note.key)] = true;
                anyPlayed = true;
            }
        }
        for (const core::DrumPiece& piece : core::drumPieces()) {
            const bool inUse = core::isMidi(piece.key) && used[static_cast<std::size_t>(piece.key)];
            if (!anyPlayed || inUse) {
                rows.push_back({.key = piece.key,
                                .label = drumPieceLabel(piece),
                                .inKey = true,
                                .blackKey = false,
                                .drum = true});
                if (core::isMidi(piece.key)) {
                    used[static_cast<std::size_t>(piece.key)] = false;
                }
            }
        }
        if (anyPlayed) {
            for (int k = core::kMidiMax; k >= 0; --k) {
                if (used[static_cast<std::size_t>(k)]) {
                    rows.push_back({.key = k,
                                    .label = fallbackDrumLabel(k),
                                    .inKey = true,
                                    .blackKey = false,
                                    .drum = true});
                }
            }
        }
        return rows;
    }

    if (folded) {
        std::array<bool, 128> used{};
        bool anyPlayed = false;
        for (const audio::PlayedNote& note : sequence.notes()) {
            if (note.track == track && core::isMidi(note.key)) {
                used[static_cast<std::size_t>(note.key)] = true;
                anyPlayed = true;
            }
        }
        if (!anyPlayed) {
            rows.reserve(static_cast<std::size_t>(kFoldedEmptyHigh - kFoldedEmptyLow + 1));
            for (int k = kFoldedEmptyHigh; k >= kFoldedEmptyLow; --k) {
                rows.push_back(pitchedRow(k, key));
            }
            return rows;
        }
        for (int k = core::kMidiMax; k >= 0; --k) {
            if (used[static_cast<std::size_t>(k)]) {
                rows.push_back(pitchedRow(k, key));
            }
        }
        return rows;
    }

    int minKey = kUnfoldedMinMidi;
    int maxKey = kUnfoldedMaxMidi;
    for (const audio::PlayedNote& note : sequence.notes()) {
        if (note.track < song.trackCount() &&
            song.track(note.track).instrument().kind != core::InstrumentKind::Percussion &&
            core::isMidi(note.key)) {
            minKey = std::min(minKey, note.key);
            maxKey = std::max(maxKey, note.key);
        }
    }
    rows.reserve(static_cast<std::size_t>(maxKey - minKey + 1));
    for (int k = maxKey; k >= minKey; --k) {
        rows.push_back(pitchedRow(k, key));
    }
    return rows;
}

double notesLaneInitialScrollY(std::span<const PitchRow> rows, double rowHeight, double viewHeight,
                               std::optional<int> focusKey, const audio::Sequence& sequence,
                               std::size_t track) {
    if (rows.empty() || !(rowHeight > 0.0) || !(viewHeight > 0.0)) {
        return 0.0;
    }
    const double contentHeight = static_cast<double>(rows.size()) * rowHeight;
    const double maxScroll = std::max(0.0, contentHeight - viewHeight);
    if (!(maxScroll > 0.0)) {
        return 0.0;
    }

    const std::array<int, 128> keyToRow = buildKeyToRow(rows);
    double targetRow = -1.0;

    if (focusKey && core::isMidi(*focusKey) && keyToRow[static_cast<std::size_t>(*focusKey)] >= 0) {
        targetRow = static_cast<double>(keyToRow[static_cast<std::size_t>(*focusKey)]);
    } else {
        std::vector<std::size_t> rowCounts(rows.size(), 0);
        std::size_t total = 0;
        for (const audio::PlayedNote& note : sequence.notes()) {
            if (note.track == track && core::isMidi(note.key)) {
                const int r = keyToRow[static_cast<std::size_t>(note.key)];
                if (r >= 0) {
                    ++rowCounts[static_cast<std::size_t>(r)];
                    ++total;
                }
            }
        }
        if (total > 0) {
            const std::size_t lowTarget = (total - 1) / 2;
            const std::size_t highTarget = total / 2;
            std::size_t seen = 0;
            std::size_t lowRow = 0;
            std::size_t highRow = 0;
            bool foundLow = false;
            for (std::size_t r = 0; r < rowCounts.size(); ++r) {
                seen += rowCounts[r];
                if (!foundLow && seen > lowTarget) {
                    lowRow = r;
                    foundLow = true;
                }
                if (seen > highTarget) {
                    highRow = r;
                    break;
                }
            }
            targetRow = 0.5 * static_cast<double>(lowRow + highRow);
        } else if (keyToRow[kMiddleC] >= 0) {
            targetRow = static_cast<double>(keyToRow[kMiddleC]);
        } else if (!rows.front().drum) {
            std::size_t best = 0;
            int bestDist = std::abs(rows.front().key - kMiddleC);
            for (std::size_t r = 1; r < rows.size(); ++r) {
                const int dist = std::abs(rows[r].key - kMiddleC);
                if (dist < bestDist) {
                    bestDist = dist;
                    best = r;
                }
            }
            targetRow = static_cast<double>(best);
        } else {
            targetRow = 0.5 * static_cast<double>(rows.size() - 1);
        }
    }

    const double centerY = (targetRow + 0.5) * rowHeight;
    return std::clamp(centerY - viewHeight * 0.5, 0.0, maxScroll);
}

double maxNoteDuration(const audio::Sequence& sequence) noexcept {
    double maxDur = 0.0;
    for (const audio::PlayedNote& note : sequence.notes()) {
        maxDur = std::max(maxDur, note.end - note.start);
    }
    return maxDur;
}

NotesLaneGeometry notesLaneGeometry(const audio::Sequence& sequence, const core::Song& song,
                                    std::size_t caretTrack, const core::Caret& caret,
                                    std::optional<std::pair<std::size_t, std::size_t>> selection,
                                    std::span<const PitchRow> rows, const TimeWindow& window,
                                    double rowHeight, double scrollY, double viewHeight,
                                    double maxNoteDur,
                                    std::span<const core::RollNoteRef> selectedNotes,
                                    const NotesLaneDrag* drag) {
    NotesLaneGeometry geometry;
    const std::vector<audio::PlayedNote>& notes = sequence.notes();
    if (notes.empty() || caretTrack >= song.trackCount() || rows.empty() || !(window.width > 0.0) ||
        !(window.pixelsPerSecond > 0.0) || !(rowHeight > 0.0) || !(viewHeight > 0.0)) {
        return geometry;
    }

    const double speed = sequence.speed();
    if (!(speed > 0.0)) {
        return geometry;
    }
    const double fromSeq = window.start / speed;
    const double toSeq = window.end() / speed;
    if (!(toSeq > fromSeq)) {
        return geometry;
    }

    const double searchFrom =
        std::max(0.0, fromSeq - std::max(0.0, maxNoteDur) - kWindowMarginSeconds);
    const auto beginIt = std::ranges::lower_bound(notes, searchFrom, {}, &audio::PlayedNote::start);
    const auto endIt =
        std::ranges::lower_bound(beginIt, notes.end(), toSeq, {}, &audio::PlayedNote::start);
    if (beginIt == endIt) {
        return geometry;
    }

    const std::array<int, 128> keyToRow = buildKeyToRow(rows);
    const bool caretPercussion =
        song.track(caretTrack).instrument().kind == core::InstrumentKind::Percussion;
    const double scale = speed * window.pixelsPerSecond;
    const double viewBottom = scrollY + viewHeight;
    const std::span<const audio::PlayedMeasure> measures = sequence.measures();

    std::vector<NoteBar> primary;
    std::vector<double> scratchTimes;
    std::vector<core::PitchPoint> scratchPoints;
    std::vector<core::PitchPoint> scratchClip;

    for (auto it = beginIt; it != endIt; ++it) {
        const audio::PlayedNote& note = *it;
        if (note.end <= fromSeq || note.start >= toSeq) {
            continue;
        }
        if (note.track >= song.trackCount() || !core::isMidi(note.key)) {
            continue;
        }
        const bool notePercussion =
            song.track(note.track).instrument().kind == core::InstrumentKind::Percussion;
        if (notePercussion != caretPercussion) {
            continue;
        }
        const int row = keyToRow[static_cast<std::size_t>(note.key)];
        if (row < 0) {
            continue;
        }
        const double rowTop = static_cast<double>(row) * rowHeight;
        if (rowTop + rowHeight <= scrollY || rowTop >= viewBottom) {
            continue;
        }

        const bool isGhost = static_cast<std::size_t>(note.track) != caretTrack;
        NoteBar bar{};
        bar.x = static_cast<float>(window.x(note.start * speed));
        bar.width = static_cast<float>(std::max(0.0, note.end - note.start) * scale);
        bar.row = row;
        bar.track = note.track;
        bar.staff = note.staff;
        bar.voice = note.voice;
        bar.measure = note.measure;
        bar.sourceMeasure = note.measure;
        bar.beat = note.beat;
        bar.grace = note.grace > 0;
        bar.noteIndex = note.grace == 0 ? note.note : 0U;
        bar.string = note.string;
        bar.key = note.key;
        bar.ghost = isGhost;

        if (isGhost) {
            geometry.bars.push_back(bar);
            continue;
        }

        const auto noteIdx = static_cast<std::size_t>(std::distance(notes.begin(), it));
        const WrittenNoteContext written = resolveWrittenNote(song, note);
        if (written.staff != nullptr) {
            bar.sourceMeasure =
                static_cast<std::uint32_t>(core::repeatSource(song, *written.staff, note.measure));
        }
        if (note.grace == 0 && written.beat != nullptr && written.note != nullptr) {
            bar.noteIndex = static_cast<std::uint32_t>(written.note - written.beat->notes.data());
        }
        bar.atCaret = note.track == caret.track && note.staff == caret.staff &&
                      note.measure == caret.measure && note.voice == caret.voice &&
                      note.beat == caret.beat;
        const bool measureSelected =
            selection && note.measure >= selection->first && note.measure <= selection->second;
        const bool rollSelected =
            !bar.grace && !selectedNotes.empty() &&
            std::ranges::find(selectedNotes, bar.ref()) != selectedNotes.end();
        bar.selected = measureSelected || rollSelected;
        bar.legato = !note.struck;
        bar.timingOverride = note.timingOverride;
        bar.writtenX = bar.x;
        bar.writtenWidth = bar.width;
        std::optional<double> tiedWrittenEndSeq;
        if (written.note != nullptr) {
            if (note.string > 0 && written.note->position) {
                bar.fret = written.note->position->fret;
            }
            if (note.grace == 0) {
                double writtenStartSeq = note.start;
                if (note.pass < measures.size() && written.voice != nullptr) {
                    const audio::PlayedMeasure& startPm = measures[note.pass];
                    if (startPm.measure < song.measureCount()) {
                        const core::Fraction startLen =
                            song.measureHeader(startPm.measure).timeSignature.measureLength();
                        const core::Fraction beatOffset = written.voice->startOf(note.beat);
                        const core::Fraction swungStart =
                            beatOffset >= core::Fraction{} && beatOffset <= startLen
                                ? core::playedOffset(song, startPm.measure, beatOffset)
                                : beatOffset;
                        const double startShare =
                            startLen > core::Fraction{} ? (swungStart / startLen).toDouble() : 0.0;
                        writtenStartSeq =
                            startPm.start + startShare * (startPm.end - startPm.start);
                        bar.writtenX = static_cast<float>(window.x(writtenStartSeq * speed));
                    }
                }
                tiedWrittenEndSeq =
                    computeTiedWrittenEndSeconds(sequence, song, *written.staff, note,
                                                 *written.voice, *written.beat, *written.note);
                if (tiedWrittenEndSeq && *tiedWrittenEndSeq > writtenStartSeq) {
                    bar.writtenWidth =
                        static_cast<float>((*tiedWrittenEndSeq - writtenStartSeq) * scale);
                }
            }
            bar.tremolo = written.beatEffects->tremoloPicking.has_value();
            if (!caretPercussion) {
                bar.trill = written.note->effects.trill.isTrill();
                bar.palmMute =
                    note.touch == audio::Touch::PalmMute || written.note->effects.palmMute;
                bar.deadNote = note.touch == audio::Touch::Dead || written.note->effects.deadNote;
                bar.harmonic = note.touch == audio::Touch::Harmonic ||
                               written.note->effects.harmonic.kind != core::HarmonicKind::None;
            }
        } else if (!caretPercussion) {
            bar.palmMute = note.touch == audio::Touch::PalmMute;
            bar.deadNote = note.touch == audio::Touch::Dead;
            bar.harmonic = note.touch == audio::Touch::Harmonic;
        }

        std::pair<std::size_t, std::size_t> strokeRun{noteIdx, noteIdx};
        if (bar.tremolo || bar.trill) {
            const double maxSpanEnd =
                std::max(note.end, tiedWrittenEndSeq.value_or(note.end)) + kWindowMarginSeconds;
            strokeRun = findStrokeRun(notes, measures, noteIdx, maxSpanEnd);
            bar.firstStroke = (noteIdx == strokeRun.first);
        }

        const double rowCenterY = (static_cast<double>(row) + 0.5) * rowHeight;
        if (bar.legato && note.string > 0) {
            if (const std::optional<std::size_t> prevIdx = findPreviousOnString(notes, noteIdx)) {
                const audio::PlayedNote& prev = notes[*prevIdx];
                if (core::isMidi(prev.key)) {
                    const int prevRow = keyToRow[static_cast<std::size_t>(prev.key)];
                    if (prevRow >= 0) {
                        geometry.joins.push_back({
                            .fromX = static_cast<float>(window.x(prev.end * speed)),
                            .fromY = static_cast<float>((static_cast<double>(prevRow) + 0.5) *
                                                        rowHeight),
                            .toX = bar.x,
                            .toY = static_cast<float>(rowCenterY),
                            .track = note.track,
                            .voice = note.voice,
                            .atCaret = bar.atCaret,
                            .selected = bar.selected,
                        });
                    }
                }
            }
        }

        if (!caretPercussion && written.note != nullptr &&
            hasPitchMovement(written.note->effects, *written.beatEffects)) {
            const core::NoteEffects& effects = written.note->effects;
            int nextKey = -1;
            if (note.string > 0 && (effects.slideOut == core::SlideOut::Shift ||
                                    effects.slideOut == core::SlideOut::Legato)) {
                nextKey = findNextKeyOnString(notes, strokeRun.second, note);
            }
            const double slideOut = core::slideOutCents(effects.slideOut, note.key, nextKey);
            const double spanStart = notes[strokeRun.first].start;
            const double lastEnd = notes[strokeRun.second].end;
            const double spanEnd =
                tiedWrittenEndSeq && *tiedWrittenEndSeq > spanStart && *tiedWrittenEndSeq < lastEnd
                    ? *tiedWrittenEndSeq
                    : lastEnd;
            const double spanSec = spanEnd - spanStart;
            if (spanSec > 0.0) {
                core::pitchLine(effects, written.beatEffects->whammyBar, spanSec, slideOut,
                                scratchTimes, scratchPoints);
                bool clipped = false;
                if (strokeRun.first < strokeRun.second) {
                    const double clipFrom = std::max(0.0, note.start - spanStart);
                    const double clipTo =
                        std::max(clipFrom, std::min(note.end, spanEnd) - spanStart);
                    clipped = clipPitchLine(scratchPoints, clipFrom, clipTo, scratchClip);
                }
                const std::vector<core::PitchPoint>& finalPts =
                    clipped ? scratchClip : scratchPoints;
                if (finalPts.size() >= 2) {
                    bar.pitchStart = static_cast<std::uint32_t>(geometry.pitchPoints.size());
                    bar.pitchCount = static_cast<std::uint32_t>(finalPts.size());
                    const double barX = static_cast<double>(bar.x);
                    for (const core::PitchPoint& pt : finalPts) {
                        const double px = barX + pt.time * scale;
                        const double py = rowCenterY - (pt.cents / 100.0) * rowHeight;
                        geometry.pitchPoints.emplace_back(px, py);
                    }
                }
            }
        }

        if (drag != nullptr) {
            applyDragPreview(bar, *drag, rows.size(), rowHeight, geometry.pitchPoints);
        }

        primary.push_back(bar);
    }

    geometry.bars.insert(geometry.bars.end(), primary.begin(), primary.end());
    return geometry;
}

std::optional<std::pair<std::size_t, NoteBarHitZone>>
hitNoteBarZone(std::span<const NoteBar> bars, double x, double y, double rowHeight, double scrollY,
               double edgeWidth) noexcept {
    const std::optional<std::size_t> hit = hitNoteBar(bars, x, y, rowHeight, scrollY);
    if (!hit) {
        return std::nullopt;
    }
    const NoteBar& bar = bars[*hit];
    if (!bar.ghost && !bar.grace && edgeWidth > 0.0) {
        const double visualWidth = static_cast<double>(std::max(bar.width, kMinNoteBarWidth));
        const double right = static_cast<double>(bar.x) + visualWidth;
        const double zone = std::min(edgeWidth, visualWidth * 0.35);
        if (x >= right - zone) {
            return std::pair{*hit, NoteBarHitZone::RightEdge};
        }
    }
    return std::pair{*hit, NoteBarHitZone::Body};
}

core::Fraction notesLaneSnapStep(const audio::Sequence& sequence, const core::Song& song,
                                 std::size_t sourceMeasure, const TimeWindow& window) noexcept {
    if (sourceMeasure >= song.measureCount()) {
        return {};
    }
    const core::TimeSignature& sig = song.measureHeader(sourceMeasure).timeSignature;
    const std::span<const audio::PlayedMeasure> played = sequence.measures();
    for (const audio::PlayedMeasure& pm : played) {
        if (pm.measure == sourceMeasure) {
            return snapStepForPlayedMeasure(pm.end - pm.start, sequence.speed(),
                                            window.pixelsPerSecond, sig);
        }
    }
    if (!played.empty()) {
        return snapStepForPlayedMeasure(played.front().end - played.front().start, sequence.speed(),
                                        window.pixelsPerSecond, sig);
    }
    return sig.pulseLength();
}

std::optional<NotesLanePlace>
notesLaneCellAt(const audio::Sequence& sequence, const core::Song& song,
                std::span<const PitchRow> rows, const TimeWindow& window, double rowHeight,
                double scrollY, double x, double y, std::size_t track, std::size_t staff) {
    const std::span<const audio::PlayedMeasure> played = sequence.measures();
    if (played.empty() || song.measureCount() == 0 || rows.empty() || !(window.width > 0.0) ||
        !(window.pixelsPerSecond > 0.0) || !(rowHeight > 0.0) || !std::isfinite(x) ||
        !std::isfinite(y) || !std::isfinite(scrollY) || x < 0.0 || x >= window.width || y < 0.0) {
        return std::nullopt;
    }
    const double worldY = y + scrollY;
    if (worldY < 0.0) {
        return std::nullopt;
    }
    const int row = static_cast<int>(std::floor(worldY / rowHeight));
    if (row < 0 || static_cast<std::size_t>(row) >= rows.size()) {
        return std::nullopt;
    }
    const double speed = sequence.speed();
    if (!(speed > 0.0)) {
        return std::nullopt;
    }
    const double seqSeconds = window.seconds(x) / speed;
    if (!std::isfinite(seqSeconds) || seqSeconds < played.front().start ||
        seqSeconds >= played.back().end) {
        return std::nullopt;
    }
    const std::size_t idx = sequence.playedMeasureAt(seqSeconds);
    if (idx >= played.size()) {
        return std::nullopt;
    }
    const audio::PlayedMeasure& playedMeasure = played[idx];
    if (playedMeasure.measure >= song.measureCount()) {
        return std::nullopt;
    }
    std::size_t sourceMeasure = playedMeasure.measure;
    if (track < song.trackCount()) {
        const core::Track& trackObj = song.track(track);
        if (staff < trackObj.staffCount() && sourceMeasure < trackObj.staff(staff).measureCount()) {
            sourceMeasure = core::repeatSource(song, trackObj.staff(staff), sourceMeasure);
        }
    }
    if (sourceMeasure >= song.measureCount()) {
        return std::nullopt;
    }
    const core::TimeSignature& sig = song.measureHeader(sourceMeasure).timeSignature;
    const core::Fraction measureLength = sig.measureLength();
    if (!(measureLength > core::Fraction{})) {
        return std::nullopt;
    }
    const core::Fraction step = snapStepForPlayedMeasure(playedMeasure.end - playedMeasure.start,
                                                         speed, window.pixelsPerSecond, sig);
    const double length = playedMeasure.end - playedMeasure.start;
    const double share =
        length > 0.0 ? std::clamp((seqSeconds - playedMeasure.start) / length, 0.0, 1.0) : 0.0;
    const core::Fraction ratio = measureLength / step;
    std::int64_t maxIndex = ratio.numerator() / ratio.denominator();
    if (core::Fraction(maxIndex) * step >= measureLength && maxIndex > 0) {
        --maxIndex;
    }
    const auto snapped = std::clamp<std::int64_t>(
        static_cast<std::int64_t>(std::floor(share * ratio.toDouble() + 1e-9)), 0, maxIndex);
    return NotesLanePlace{.measure = sourceMeasure,
                          .offset = core::Fraction(snapped) * step,
                          .step = step,
                          .key = rows[static_cast<std::size_t>(row)].key};
}

std::vector<core::RollNoteRef> notesLaneOrderedNotes(const core::Song& song, std::size_t track,
                                                     std::size_t staff, std::size_t voice) {
    std::vector<core::RollNoteRef> ordered;
    if (track >= song.trackCount() || voice >= core::Measure::kMaxVoices) {
        return ordered;
    }
    const core::Track& trackObj = song.track(track);
    if (staff >= trackObj.staffCount()) {
        return ordered;
    }
    const core::Staff& staffObj = trackObj.staff(staff);
    std::vector<OrderedBeatNote> beatNotes;
    for (std::size_t m = 0; m < staffObj.measureCount(); ++m) {
        const core::Measure& measureObj = staffObj.measure(m);
        if (measureObj.repeat != core::MeasureRepeat::None) {
            continue;
        }
        const core::Voice& voiceObj = measureObj.voices[voice];
        for (std::size_t b = 0; b < voiceObj.beats.size(); ++b) {
            const core::Beat& beatObj = voiceObj.beats[b];
            if (beatObj.isRest() || beatObj.notes.empty()) {
                continue;
            }
            beatNotes.clear();
            for (std::size_t n = 0; n < beatObj.notes.size(); ++n) {
                const core::Note& noteObj = beatObj.notes[n];
                if (noteObj.effects.tiedFromPrevious) {
                    continue;
                }
                beatNotes.push_back({.ref = {.track = track,
                                             .staff = staff,
                                             .measure = m,
                                             .voice = voice,
                                             .beat = b,
                                             .note = n},
                                     .key = noteObj.pitch.midiNumber()});
            }
            std::ranges::stable_sort(beatNotes,
                                     [](const OrderedBeatNote& lhs, const OrderedBeatNote& rhs) {
                                         return lhs.key < rhs.key;
                                     });
            for (const OrderedBeatNote& entry : beatNotes) {
                ordered.push_back(entry.ref);
            }
        }
    }
    return ordered;
}

std::optional<core::RollNoteRef> notesLaneNavigate(const core::Song& song,
                                                   const core::RollNoteRef& current, int deltaTime,
                                                   int deltaPitch) {
    if (deltaTime == 0 && deltaPitch == 0) {
        return std::nullopt;
    }
    const std::vector<core::RollNoteRef> ordered =
        notesLaneOrderedNotes(song, current.track, current.staff, current.voice);
    if (ordered.empty()) {
        return std::nullopt;
    }

    const auto curIt = std::ranges::find(ordered, current);
    const std::optional<std::size_t> curIdx =
        curIt != ordered.end() ? std::optional<std::size_t>(curIt - ordered.begin()) : std::nullopt;

    if (deltaPitch != 0) {
        const std::optional<int> curKeyOpt = rollNoteMidiKey(song, current);
        if (!curKeyOpt) {
            return deltaPitch > 0 ? ordered.front() : ordered.back();
        }
        const int curKey = *curKeyOpt;

        // First look within the same chord/beat, sorted ascending by pitch.
        std::vector<std::size_t> sameBeat;
        for (std::size_t i = 0; i < ordered.size(); ++i) {
            if (ordered[i].measure == current.measure && ordered[i].beat == current.beat) {
                sameBeat.push_back(i);
            }
        }
        if (sameBeat.size() > 1) {
            if (curIdx) {
                const auto pos = std::ranges::find(sameBeat, *curIdx);
                if (pos != sameBeat.end()) {
                    if (deltaPitch > 0 && pos + 1 != sameBeat.end()) {
                        return ordered[*(pos + 1)];
                    }
                    if (deltaPitch < 0 && pos != sameBeat.begin()) {
                        return ordered[*(pos - 1)];
                    }
                }
            } else {
                if (deltaPitch > 0) {
                    for (const std::size_t idx : sameBeat) {
                        const auto key = rollNoteMidiKey(song, ordered[idx]);
                        if (key && *key > curKey) {
                            return ordered[idx];
                        }
                    }
                } else {
                    for (auto it = sameBeat.rbegin(); it != sameBeat.rend(); ++it) {
                        const auto key = rollNoteMidiKey(song, ordered[*it]);
                        if (key && *key < curKey) {
                            return ordered[*it];
                        }
                    }
                }
            }
        }

        // Otherwise pick the nearest attack note strictly higher or lower in pitch.
        std::optional<std::size_t> bestIdx;
        int bestPitchDiff = std::numeric_limits<int>::max();
        std::size_t bestChronDist = std::numeric_limits<std::size_t>::max();
        for (std::size_t i = 0; i < ordered.size(); ++i) {
            const auto key = rollNoteMidiKey(song, ordered[i]);
            if (!key) {
                continue;
            }
            if ((deltaPitch > 0 && *key <= curKey) || (deltaPitch < 0 && *key >= curKey)) {
                continue;
            }
            const int pitchDiff = std::abs(*key - curKey);
            const std::size_t chronDist = curIdx ? (i > *curIdx ? i - *curIdx : *curIdx - i) : i;
            if (pitchDiff < bestPitchDiff ||
                (pitchDiff == bestPitchDiff && chronDist < bestChronDist)) {
                bestPitchDiff = pitchDiff;
                bestChronDist = chronDist;
                bestIdx = i;
            }
        }
        return bestIdx ? std::optional<core::RollNoteRef>(ordered[*bestIdx]) : std::nullopt;
    }

    // Chronological navigation (deltaTime != 0).
    if (curIdx) {
        if (deltaTime > 0) {
            if (*curIdx + 1 >= ordered.size()) {
                return std::nullopt;
            }
            const std::size_t target =
                std::min(ordered.size() - 1, *curIdx + static_cast<std::size_t>(deltaTime));
            return ordered[target];
        }
        if (*curIdx == 0) {
            return std::nullopt;
        }
        const std::size_t stepBack = static_cast<std::size_t>(-deltaTime);
        const std::size_t target = *curIdx > stepBack ? *curIdx - stepBack : 0;
        return ordered[target];
    }

    // Current ref not in ordered (e.g. rest or continuation): jump relative to (measure, beat).
    const auto keyOf = [](const core::RollNoteRef& r) {
        return std::pair{r.measure, r.beat};
    };
    const auto curPos = keyOf(current);
    if (deltaTime > 0) {
        for (const core::RollNoteRef& ref : ordered) {
            if (keyOf(ref) >= curPos) {
                return ref;
            }
        }
        return std::nullopt;
    }
    for (auto it = ordered.rbegin(); it != ordered.rend(); ++it) {
        if (keyOf(*it) < curPos) {
            return *it;
        }
    }
    return std::nullopt;
}

std::optional<std::size_t> hitNoteBar(std::span<const NoteBar> bars, double x, double y,
                                      double rowHeight, double scrollY) noexcept {
    if (bars.empty() || !(rowHeight > 0.0) || !std::isfinite(x) || !std::isfinite(y)) {
        return std::nullopt;
    }
    const double worldY = y + scrollY;
    if (worldY < 0.0) {
        return std::nullopt;
    }
    const int targetRow = static_cast<int>(std::floor(worldY / rowHeight));
    for (std::size_t i = bars.size(); i > 0; --i) {
        const std::size_t idx = i - 1;
        if (!bars[idx].ghost && hitsBar(bars[idx], x, targetRow)) {
            return idx;
        }
    }
    for (std::size_t i = bars.size(); i > 0; --i) {
        const std::size_t idx = i - 1;
        if (bars[idx].ghost && hitsBar(bars[idx], x, targetRow)) {
            return idx;
        }
    }
    return std::nullopt;
}

} // namespace ghostnote::app
