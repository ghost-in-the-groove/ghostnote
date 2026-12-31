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
#include <ghostnote/core/tie_chain.hpp>

#include "score_common.hpp"
#include <QCoreApplication>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <limits>
#include <numeric>
#include <optional>
#include <ranges>
#include <span>
#include <tuple>
#include <vector>

namespace ghostnote::app {

namespace {

constexpr int kUnfoldedMinMidi = 21;  // A0
constexpr int kUnfoldedMaxMidi = 108; // C8
constexpr int kFoldedEmptyLow = 60;   // C4
constexpr int kFoldedEmptyHigh = 72;  // C5
constexpr int kMiddleC = 60;
constexpr double kDefaultRowHeight = 14.0;
constexpr double kAutoMinRowHeight = 16.0; // a string and a fret still read
constexpr double kAutoMaxRowHeight = 24.0;
constexpr double kMinRowHeightFloor = 6.0;
constexpr double kWindowMarginSeconds = 1e-6;
constexpr double kSnapStepMinPixels = 24.0;
constexpr core::Fraction kShortestStraightStep(1, 64);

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

PitchRow pitchedRow(int midiKey, const core::KeySignature& key) {
    const core::Pitch spelled = key.spell(midiKey);
    return {.key = midiKey,
            .label = pitchText(spelled),
            .inKey = spelled.alter() == key.alterFor(spelled.step()),
            .blackKey = isBlackKey(midiKey),
            .drum = false};
}

QString drumLabel(int key) {
    return QCoreApplication::translate("ghostnote::app::NotesLaneView", "Drum %1").arg(key);
}

QString fallbackDrumLabel(int key) {
    const auto sound = core::drumSound(key);
    if (sound.name != "Unmapped") {
        return drumSoundName(sound.name);
    }
    return drumLabel(key);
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

/// The row of the key of `note`; that of its stroke, for one without a General
/// MIDI key, on a kit with a key of its own for it, and for a hi-hat that says
/// where its pedal is, on a kit the pedal does not open.
int rowOfKey(const audio::PlayedNote& note, std::span<const PitchRow> rows,
             const std::array<int, 128>& keyToRow) noexcept {
    const int own = keyToRow[static_cast<std::size_t>(note.key)];
    const bool closed = note.hatPedal >= 0 && !core::drumKitKey(note.key) &&
                        (own < 0 || !rows[static_cast<std::size_t>(own)].pedal);
    if (note.drumArticulation != 0 && (note.kitKey() == 0 || closed)) {
        const int row = keyToRow[note.drumArticulation];
        if (row >= 0 && rows[static_cast<std::size_t>(row)].stroke == note.drumArticulation) {
            return row;
        }
    }
    return closed ? keyToRow[static_cast<std::size_t>(core::drumExchangeKey(note.drumArticulation))]
                  : own;
}

/// The row of `note`: its string's in the view by strings, where only the notes
/// of the staff shown have one, and else its key's.
int rowOfNote(const audio::PlayedNote& note, std::span<const PitchRow> rows,
              const std::array<int, 128>& keyToRow, const core::Caret& caret) noexcept {
    if (rows.front().string == 0) {
        return rowOfKey(note, rows, keyToRow);
    }
    const bool shown = note.track == caret.track && note.staff == caret.staff && note.string > 0 &&
                       static_cast<std::size_t>(note.string) <= rows.size();
    return shown ? note.string - 1 : -1;
}

/// The ways between the notes of the caret's staff on each string, `first` on
/// among `bars`; marks the notes whose string is struck again too soon.
std::vector<StringPath> stringPaths(std::vector<NoteBar>& bars, std::size_t first,
                                    std::size_t staff, double pixelsPerSecond) {
    std::vector<StringPath> paths;
    std::array<std::optional<std::size_t>, 32> last{};
    for (std::size_t i = first; i < bars.size(); ++i) {
        const NoteBar& bar = bars[i];
        if (bar.staff != staff || bar.string <= 0 ||
            static_cast<std::size_t>(bar.string) >= last.size()) {
            continue;
        }
        std::optional<std::size_t>& before = last[static_cast<std::size_t>(bar.string)];
        if (before && !(bars[*before].ref() == bar.ref() && bars[*before].pass == bar.pass)) {
            NoteBar& from = bars[*before];
            const double gap = static_cast<double>(bar.x - from.x - from.width);
            const StringJoin join = from.slides          ? StringJoin::Slide
                                    : !bar.legato        ? StringJoin::None
                                    : bar.key > from.key ? StringJoin::HammerOn
                                                         : StringJoin::PullOff;
            from.cut = join == StringJoin::None && gap < 1.0 && !from.hasCustomTiming() &&
                       from.writtenWidth > from.width + 2.0F;
            paths.push_back({.from = static_cast<std::uint32_t>(*before),
                             .to = static_cast<std::uint32_t>(i),
                             .string = bar.string,
                             .join = join,
                             .rest = std::max(0.0, gap) / pixelsPerSecond});
        }
        before = i;
    }
    return paths;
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
                                                   const core::Voice& startVoice) {
    const std::span<const audio::PlayedMeasure> measures = sequence.measures();
    if (played.pass >= measures.size()) {
        return std::nullopt;
    }
    const std::size_t startPlayedMeasure = measures[played.pass].measure;
    if (startPlayedMeasure >= song.measureCount()) {
        return std::nullopt;
    }
    // The note's tie chain as it sounds (core::TieChains, ADR-0394): its notes
    // follow one another, so it ends its written length after the note starts.
    const core::Fraction chainLength =
        core::TieChains(song, staff, played.voice, core::TieReading::Sounding)
            .lengthFrom({.measure = startPlayedMeasure, .beat = played.beat, .note = played.note});
    if (!(chainLength > core::Fraction{})) {
        return std::nullopt;
    }
    const core::Fraction totalWrittenEnd = startVoice.startOf(played.beat) + chainLength;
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
    return sequence.secondsIn(endPass,
                              endLen > core::Fraction{} ? (into / endLen).toDouble() : 0.0);
}

bool sameWrittenStroke(const audio::PlayedNote& a, const audio::PlayedNote& b) noexcept {
    return a.track == b.track && a.staff == b.staff && a.voice == b.voice && a.pass == b.pass &&
           a.measure == b.measure && a.beat == b.beat && a.grace == b.grace && a.note == b.note;
}

std::pair<std::size_t, std::size_t> findStrokeRun(std::span<const audio::PlayedNote> notes,
                                                  std::span<const audio::PlayedMeasure> measures,
                                                  std::size_t noteIdx, double maxSpanEnd) noexcept {
    const audio::PlayedNote& note = notes[noteIdx];
    // A hand may strike the first before its bar line (ADR-0513).
    constexpr double kEarly = 0.1;
    const double passStart = note.pass < measures.size() ? measures[note.pass].start - kEarly : 0.0;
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

// The slide at the end of the note `played`, written `struck`: the last note
// tied on to it has it (core::endMarksOf()).
core::SlideOut slideOutOf(const core::Song& song, std::span<const audio::PlayedMeasure> measures,
                          const audio::PlayedNote& played, const core::Note& struck) {
    if (played.grace != 0 || played.pass >= measures.size()) {
        return struck.effects.slideOut;
    }
    return core::endMarksOf(song, {.track = played.track,
                                   .staff = played.staff,
                                   .voice = played.voice,
                                   .beat = played.beat,
                                   .note = played.note,
                                   .measure = measures[played.pass].measure})
        .slideOut;
}

bool hasPitchMovement(const core::NoteEffects& effects, const core::BeatEffects& beatEffects,
                      core::SlideOut slideOut) noexcept {
    return !effects.bend.isEmpty() || !beatEffects.whammyBar.isEmpty() ||
           effects.vibrato != core::Vibrato::None || effects.slideIn != core::SlideIn::None ||
           slideOut != core::SlideOut::None;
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
    return std::ranges::binary_search(drag.targets, ref);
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

constexpr std::size_t kMaxTupletSpans = 64;

struct TupletSpan {
    core::Fraction start{};
    core::Fraction end{};
    core::Tuplet tuplet{};
    core::Fraction baseStep{};
    core::Fraction groupStep{};
};

struct TupletSpanList {
    std::array<TupletSpan, kMaxTupletSpans> items{};
    std::size_t count = 0;

    [[nodiscard]] bool empty() const noexcept { return count == 0; }
    [[nodiscard]] std::span<const TupletSpan> span() const noexcept {
        return {items.data(), count};
    }
};

bool isPowerOfTwo(std::int64_t value) noexcept {
    return value > 0 && (value & (value - 1)) == 0;
}

core::Fraction fractionGcd(const core::Fraction& a, const core::Fraction& b) noexcept {
    if (a.isZero()) {
        return b;
    }
    if (b.isZero()) {
        return a;
    }
    const std::int64_t na = a.numerator() < 0 ? -a.numerator() : a.numerator();
    const std::int64_t nb = b.numerator() < 0 ? -b.numerator() : b.numerator();
    const std::int64_t gNum = std::gcd(na, nb);
    const std::int64_t gDen = std::gcd(a.denominator(), b.denominator());
    const std::int64_t lcmDen = (a.denominator() / gDen) * b.denominator();
    return core::Fraction(gNum, lcmDen);
}

bool isTupletGroupComplete(const core::Fraction& runLen, const core::Tuplet& tuplet,
                           const core::Fraction& baseStep) noexcept {
    if (!(runLen >= baseStep * core::Fraction(tuplet.actual(), 1))) {
        return false;
    }
    const core::Fraction scaled = runLen / core::Fraction(tuplet.normal(), 1);
    return isPowerOfTwo(scaled.denominator());
}

bool insertAtIndex(TupletSpanList& out, std::size_t index, const TupletSpan& piece) noexcept {
    if (out.count >= kMaxTupletSpans) {
        return false;
    }
    for (std::size_t j = out.count; j > index; --j) {
        out.items[j] = out.items[j - 1];
    }
    out.items[index] = piece;
    ++out.count;
    return true;
}

void insertTupletSpan(TupletSpanList& out, const TupletSpan& incoming) noexcept {
    if (!(incoming.end > incoming.start)) {
        return;
    }
    core::Fraction curStart = incoming.start;
    const core::Fraction curEnd = incoming.end;
    std::size_t i = 0;
    while (i < out.count && curStart < curEnd) {
        const TupletSpan& existing = out.items[i];
        if (existing.end <= curStart) {
            ++i;
            continue;
        }
        if (existing.start >= curEnd) {
            break;
        }
        if (existing.start > curStart) {
            if (!insertAtIndex(out, i,
                               TupletSpan{.start = curStart,
                                          .end = existing.start,
                                          .tuplet = incoming.tuplet,
                                          .baseStep = incoming.baseStep,
                                          .groupStep = incoming.groupStep})) {
                return;
            }
            ++i; // Skip newly inserted prefix; advance to existing[i] below.
        }
        if (out.items[i].end > curStart) {
            curStart = out.items[i].end;
        }
        ++i;
    }
    if (curStart < curEnd) {
        std::size_t pos = i;
        while (pos < out.count && out.items[pos].start < curStart) {
            ++pos;
        }
        (void)insertAtIndex(out, pos,
                            TupletSpan{.start = curStart,
                                       .end = curEnd,
                                       .tuplet = incoming.tuplet,
                                       .baseStep = incoming.baseStep,
                                       .groupStep = incoming.groupStep});
    }

    // Merge adjacent spans that share the same tuplet rhythm.
    std::size_t write = 0;
    for (std::size_t k = 0; k < out.count; ++k) {
        if (write > 0 && out.items[write - 1].end == out.items[k].start &&
            out.items[write - 1].tuplet == out.items[k].tuplet &&
            out.items[write - 1].baseStep == out.items[k].baseStep &&
            out.items[write - 1].groupStep == out.items[k].groupStep) {
            out.items[write - 1].end = out.items[k].end;
        } else {
            out.items[write++] = out.items[k];
        }
    }
    out.count = write;
}

void appendVoiceTupletSpans(const core::Voice& voice, const core::Fraction& measureLength,
                            TupletSpanList& out) noexcept {
    bool inRun = false;
    core::Fraction runStart{};
    core::Fraction runEnd{};
    core::Tuplet runTuplet{};
    core::Fraction runBaseStep{};
    core::Fraction runMaxGroupUnit{};

    const auto flushRun = [&](const core::Fraction& nextBeatStart) noexcept {
        if (!inRun) {
            return;
        }
        inRun = false;
        const core::Fraction runLen = runEnd - runStart;
        if (!(runLen > core::Fraction{}) || !(runBaseStep > core::Fraction{})) {
            return;
        }
        const bool complete = isTupletGroupComplete(runLen, runTuplet, runBaseStep);
        const core::Fraction groupStep =
            complete
                ? runLen
                : std::max(runBaseStep * core::Fraction(runTuplet.actual(), 1), runMaxGroupUnit);
        const core::Fraction spanEnd =
            complete ? runEnd : std::min({measureLength, runStart + groupStep, nextBeatStart});
        if (spanEnd > runStart) {
            insertTupletSpan(out, TupletSpan{.start = runStart,
                                             .end = spanEnd,
                                             .tuplet = runTuplet,
                                             .baseStep = runBaseStep,
                                             .groupStep = groupStep});
        }
    };

    core::Fraction pos{};
    for (const core::Beat& beat : voice.beats) {
        if (pos >= measureLength) {
            break;
        }
        const core::Fraction len = beat.duration.length();
        if (!(len > core::Fraction{})) {
            continue;
        }
        const core::Fraction end = std::min(measureLength, pos + len);
        const core::Tuplet tuplet = beat.duration.tuplet();
        if (tuplet.isNone()) {
            flushRun(pos);
            pos = end;
            continue;
        }
        if (inRun && tuplet != runTuplet) {
            flushRun(pos);
        }
        const core::Fraction unitGroup = core::Duration(beat.duration.value(), 0, tuplet).length() *
                                         core::Fraction(tuplet.actual(), 1);
        if (!inRun) {
            inRun = true;
            runStart = pos;
            runEnd = end;
            runTuplet = tuplet;
            runBaseStep = len;
            runMaxGroupUnit = unitGroup;
        } else {
            runEnd = end;
            runBaseStep = fractionGcd(runBaseStep, len);
            runMaxGroupUnit = std::max(runMaxGroupUnit, unitGroup);
        }
        if (isTupletGroupComplete(runEnd - runStart, runTuplet, runBaseStep)) {
            flushRun(end);
        }
        pos = end;
    }
    flushRun(measureLength);
}

bool measureHasStraightBeats(const core::Measure& measure,
                             const core::Fraction& measureLength) noexcept {
    for (const core::Voice& voice : measure.voices) {
        core::Fraction pos{};
        for (const core::Beat& beat : voice.beats) {
            if (pos >= measureLength) {
                break;
            }
            const core::Fraction len = beat.duration.length();
            if (!(len > core::Fraction{})) {
                continue;
            }
            if (beat.duration.tuplet().isNone()) {
                return true;
            }
            pos += len;
        }
    }
    return false;
}

void collectMeasureTupletSpans(const core::Song& song, std::size_t measureIndex,
                               const core::Fraction& measureLength,
                               std::optional<std::size_t> track, std::size_t staff,
                               TupletSpanList& out, bool& hasStraight) noexcept {
    out.count = 0;
    hasStraight = false;
    if (!(measureLength > core::Fraction{}) || measureIndex >= song.measureCount()) {
        return;
    }
    const auto scanMeasure = [&](const core::Measure& m) noexcept {
        for (const core::Voice& voice : m.voices) {
            appendVoiceTupletSpans(voice, measureLength, out);
        }
        if (!hasStraight && measureHasStraightBeats(m, measureLength)) {
            hasStraight = true;
        }
    };
    if (track) {
        if (*track >= song.trackCount()) {
            return;
        }
        const core::Track& tr = song.track(*track);
        if (staff >= tr.staffCount()) {
            return;
        }
        const core::Staff& st = tr.staff(staff);
        if (measureIndex >= st.measureCount()) {
            return;
        }
        const std::size_t srcM = core::repeatSource(song, st, measureIndex);
        if (srcM < st.measureCount()) {
            scanMeasure(st.measure(srcM));
        }
        return;
    }
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        const core::Track& tr = song.track(t);
        for (std::size_t s = 0; s < tr.staffCount(); ++s) {
            const core::Staff& st = tr.staff(s);
            if (measureIndex >= st.measureCount()) {
                continue;
            }
            const std::size_t srcM = core::repeatSource(song, st, measureIndex);
            if (srcM < st.measureCount()) {
                scanMeasure(st.measure(srcM));
            }
        }
    }
}

core::Fraction straightSnapStep(double measureSeconds, double pixelsPerSecond,
                                const core::TimeSignature& sig, core::Fraction minStep) noexcept {
    const core::Fraction measureLength = sig.measureLength();
    if (!(measureLength > core::Fraction{})) {
        return {};
    }
    core::Fraction step = sig.pulseLength();
    if (!(pixelsPerSecond > 0.0) || !(measureSeconds > 0.0)) {
        return step;
    }
    const double measurePixels = measureSeconds * pixelsPerSecond;
    const auto pxOf = [&](const core::Fraction& f) noexcept {
        return measurePixels * (f / measureLength).toDouble();
    };
    if (sig.isCompound()) {
        const core::Fraction beat = sig.beatLength();
        if (beat >= minStep && pxOf(beat) >= kSnapStepMinPixels) {
            step = beat;
            while (step / core::Fraction(2) >= minStep &&
                   pxOf(step / core::Fraction(2)) >= kSnapStepMinPixels) {
                step /= core::Fraction(2);
            }
        }
        return step;
    }
    while (step / core::Fraction(2) >= minStep &&
           pxOf(step / core::Fraction(2)) >= kSnapStepMinPixels) {
        step /= core::Fraction(2);
    }
    return step;
}

core::Fraction tupletSpanStep(double measureSeconds, double pixelsPerSecond,
                              const core::TimeSignature& sig, const TupletSpan& span) noexcept {
    const core::Fraction measureLength = sig.measureLength();
    if (!(measureLength > core::Fraction{})) {
        return {};
    }
    if (!(pixelsPerSecond > 0.0) || !(measureSeconds > 0.0)) {
        return sig.pulseLength();
    }
    const double measurePixels = measureSeconds * pixelsPerSecond;
    const auto pxOf = [&](const core::Fraction& f) noexcept {
        return measurePixels * (f / measureLength).toDouble();
    };
    const core::Fraction minStep =
        std::min(span.baseStep, core::Fraction(1, 16) * span.tuplet.ratio());
    core::Fraction step = sig.pulseLength();

    if (span.groupStep > step) {
        if (pxOf(span.baseStep) < kSnapStepMinPixels) {
            return step;
        }
        step = span.groupStep;
    } else {
        if (sig.isCompound() && span.groupStep <= sig.beatLength()) {
            const core::Fraction beat = sig.beatLength();
            if (pxOf(beat) >= kSnapStepMinPixels) {
                step = beat;
            }
        }
        while (step / core::Fraction(2) >= span.groupStep &&
               pxOf(step / core::Fraction(2)) >= kSnapStepMinPixels) {
            step /= core::Fraction(2);
        }
    }

    // Divide from `groupStep` down to `span.baseStep` using prime factors of `step / baseStep`,
    // preferring odd/larger prime factors first so composite tuplets (e.g. 6:4) land cleanly on
    // triplet subdivisions before binary ones when zoom permits.
    while (step > span.baseStep) {
        const core::Fraction ratio = step / span.baseStep;
        if (ratio.denominator() != 1 || ratio.numerator() <= 1) {
            break;
        }
        const std::int64_t rem = ratio.numerator();
        std::int64_t odd = rem;
        while ((odd & 1) == 0) {
            odd >>= 1;
        }
        std::int64_t chosen = 0;
        for (std::int64_t p = odd; p >= 3; --p) {
            if (odd % p != 0) {
                continue;
            }
            bool prime = true;
            for (std::int64_t d = 3; d * d <= p; d += 2) {
                if (p % d == 0) {
                    prime = false;
                    break;
                }
            }
            if (prime && pxOf(step / core::Fraction(p)) >= kSnapStepMinPixels) {
                chosen = p;
                break;
            }
        }
        if (chosen == 0 && (rem & 1) == 0 && pxOf(step / core::Fraction(2)) >= kSnapStepMinPixels) {
            chosen = 2;
        }
        if (chosen == 0) {
            break;
        }
        step /= core::Fraction(chosen);
    }

    if (step <= span.baseStep) {
        while (step / core::Fraction(2) >= minStep &&
               pxOf(step / core::Fraction(2)) >= kSnapStepMinPixels) {
            step /= core::Fraction(2);
        }
    }
    return step;
}

core::Fraction snapStepForMeasureSpans(double measureSeconds, double pixelsPerSecond,
                                       const core::TimeSignature& sig, const TupletSpanList& spans,
                                       bool hasStraight) noexcept {
    const core::Fraction straight =
        straightSnapStep(measureSeconds, pixelsPerSecond, sig, kShortestStraightStep);
    if (spans.empty()) {
        return straight;
    }
    if (!(pixelsPerSecond > 0.0) || !(measureSeconds > 0.0)) {
        return sig.pulseLength();
    }
    // Choose the tuplet span with the largest total coverage (tie-breaking to earliest),
    // falling back to `straight` only when the measure mixes straight beats and the zoom
    // is too coarse to resolve any tuplet subdivision below `pulseLength()`.
    core::Fraction bestStep = sig.pulseLength();
    core::Fraction bestSpanLen{};
    bool anySubdivided = false;
    for (const TupletSpan& span : spans.span()) {
        const core::Fraction s = tupletSpanStep(measureSeconds, pixelsPerSecond, sig, span);
        const core::Fraction len = span.end - span.start;
        if (s <= span.baseStep || s < sig.pulseLength()) {
            if (!anySubdivided || len > bestSpanLen) {
                bestStep = s;
                bestSpanLen = len;
                anySubdivided = true;
            }
        }
    }
    if (anySubdivided) {
        return bestStep;
    }
    return hasStraight ? straight : sig.pulseLength();
}

} // namespace

QString pitchLabel(int midiKey, const core::KeySignature& key) {
    return core::isMidi(midiKey) ? pitchedRow(midiKey, key).label : QString();
}

namespace {

/// The hi-hats and cymbals of General MIDI, written with a cross.
bool ofMetal(int key) {
    static constexpr std::array kMetal{42, 44, 46, 49, 51, 52, 53, 55, 57, 59};
    return std::ranges::contains(kMetal, key);
}

/// The rows of the pieces every kit has.
std::vector<PitchRow> pieceRows() {
    std::vector<PitchRow> rows;
    for (const core::DrumPiece& piece : core::drumPieces()) {
        rows.push_back({.key = piece.key,
                        .label = drumSoundName(piece.name),
                        .drum = true,
                        .cymbal = ofMetal(piece.key)});
    }
    return rows;
}

} // namespace

std::vector<PitchRow> kitRows(const QVariantList& keys) {
    // Drum by drum as the pieces go, those of a drum as they are written from the
    // top down, and the plain take of a stroke before its others.
    const auto place = [](const PitchRow& row) {
        const auto pieces = core::drumPieces();
        const core::DrumSound sound = core::drumSound(row.stroke);
        const auto group = std::ranges::find(pieces, sound.group,
                                             [](const core::DrumPiece& piece) {
                                                 return core::drumSound(piece.key).group;
                                             }) -
                           pieces.begin();
        const std::size_t lane = core::drumLaneOrder(core::drumNote(row.stroke));
        return std::tuple(row.stroke == 0, group, sound.step, lane, row.stroke,
                          row.key != row.stroke, row.key);
    };
    std::vector<PitchRow> rows;
    for (const QVariant& entry : keys) {
        const QVariantMap told = entry.toMap();
        const int key = told.value(QStringLiteral("key")).toInt();
        const int stroke = told.value(QStringLiteral("stroke")).toInt();
        const QString name = told.value(QStringLiteral("name")).toString();
        const bool pedal = told.value(QStringLiteral("pedal")).toBool();
        if (!core::isMidi(key) || !core::isMidi(stroke)) {
            continue;
        }
        // How far open it is, its pedal says: the row is the hi-hat's.
        const QString known = pedal         ? drumSoundName("Hi-hat")
                              : stroke != 0 ? drumSoundName(core::drumSound(stroke).name)
                                            : QString();
        rows.push_back({.key = key,
                        .label = known.isEmpty()  ? name.isEmpty() ? drumLabel(key) : name
                                 : name.isEmpty() ? known
                                                  : known + QStringLiteral(": ") + name,
                        .drum = true,
                        .cymbal = ofMetal(core::drumSound(stroke).piece),
                        .stroke = stroke,
                        .pedal = pedal});
    }
    std::ranges::sort(rows, {}, place);
    return rows;
}

std::vector<PitchRow> notesLaneRows(const audio::Sequence& sequence, const core::Song& song,
                                    std::size_t track, const core::KeySignature& key, bool folded,
                                    std::span<const PitchRow> kit) {
    std::vector<PitchRow> rows;
    if (track >= song.trackCount()) {
        return rows;
    }
    const bool percussion = song.track(track).instrument().kind == core::InstrumentKind::Percussion;
    if (percussion) {
        const std::vector<PitchRow> pieces =
            kit.empty() ? pieceRows() : std::vector<PitchRow>(kit.begin(), kit.end());
        const std::array<int, 128> keyToRow = buildKeyToRow(pieces);
        std::vector<bool> used(pieces.size());
        std::array<bool, 128> others{}; // keys played with no row among them
        bool anyPlayed = false;
        for (const audio::PlayedNote& note : sequence.notes()) {
            if (note.track == track && core::isMidi(note.key)) {
                const int row = rowOfKey(note, pieces, keyToRow);
                if (row >= 0) {
                    used[static_cast<std::size_t>(row)] = true;
                } else {
                    others[static_cast<std::size_t>(note.key)] = true;
                }
                anyPlayed = true;
            }
        }
        for (std::size_t row = 0; row < pieces.size(); ++row) {
            if (!folded || !anyPlayed || used[row]) {
                rows.push_back(pieces[row]);
            }
        }
        if (anyPlayed) {
            for (int k = core::kMidiMax; k >= 0; --k) {
                if (others[static_cast<std::size_t>(k)]) {
                    rows.push_back({.key = k,
                                    .label = fallbackDrumLabel(k),
                                    .inKey = true,
                                    .blackKey = false,
                                    .drum = true,
                                    .cymbal = ofMetal(k)});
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

std::vector<PitchRow> notesLaneStringRows(const core::Song& song, std::size_t track,
                                          std::size_t staff, std::size_t measure,
                                          const core::KeySignature& key) {
    std::vector<PitchRow> rows;
    if (track >= song.trackCount() || staff >= song.track(track).staffCount()) {
        return rows;
    }
    const core::Staff& strings = song.track(track).staff(staff);
    const core::Tuning* const tuning = strings.tuningAt(measure);
    if (tuning == nullptr) {
        return rows;
    }
    rows.reserve(static_cast<std::size_t>(tuning->stringCount()));
    for (int string = 1; string <= tuning->stringCount(); ++string) {
        PitchRow row = pitchedRow(tuning->openString(string).midiNumber() + strings.capo(), key);
        row.string = string;
        rows.push_back(std::move(row));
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

NotesLaneInitialView notesLaneInitialView(std::span<const PitchRow> rows, double viewHeight,
                                          std::optional<int> focusKey,
                                          const audio::Sequence& sequence, std::size_t track,
                                          std::optional<double> fixedRowHeight) {
    const double fallbackHeight =
        fixedRowHeight ? std::max(kMinRowHeightFloor, *fixedRowHeight) : kDefaultRowHeight;
    if (rows.empty() || !(viewHeight > 0.0)) {
        return {.rowHeight = fallbackHeight, .scrollY = 0.0};
    }

    if (rows.front().string > 0) {
        // The strings share the room they have.
        const double height =
            fixedRowHeight ? fallbackHeight
                           : std::clamp(viewHeight / static_cast<double>(rows.size()), 14.0, 60.0);
        return {.rowHeight = height, .scrollY = 0.0};
    }

    const std::array<int, 128> keyToRow = buildKeyToRow(rows);
    bool hasRange = false;
    std::size_t minRow = rows.size();
    std::size_t maxRow = 0;

    if (rows.front().drum) {
        hasRange = true;
        minRow = 0;
        maxRow = rows.size() - 1;
    } else {
        const auto includeKey = [&](int key) {
            if (!core::isMidi(key)) {
                return;
            }
            const int r = keyToRow[static_cast<std::size_t>(key)];
            if (r >= 0) {
                const auto rowIdx = static_cast<std::size_t>(r);
                minRow = std::min(minRow, rowIdx);
                maxRow = std::max(maxRow, rowIdx);
                hasRange = true;
            }
        };
        for (const audio::PlayedNote& note : sequence.notes()) {
            if (note.track == track) {
                includeKey(note.key);
            }
        }
        if (focusKey) {
            includeKey(*focusKey);
        }
    }

    double rowHeight = fallbackHeight;
    if (!fixedRowHeight && hasRange) {
        const std::size_t spanRows = maxRow - minRow + 1;
        const double padRows = rows.front().drum ? 0.5 : 2.0;
        const double targetRows = static_cast<double>(spanRows) + padRows;
        // A kit is short and has no strings nor frets to read: whole while it can be.
        rowHeight = std::clamp(viewHeight / targetRows,
                               rows.front().drum ? kDefaultRowHeight : kAutoMinRowHeight,
                               kAutoMaxRowHeight);
    }

    const double contentHeight = static_cast<double>(rows.size()) * rowHeight;
    const double maxScroll = std::max(0.0, contentHeight - viewHeight);
    double scrollY = 0.0;
    if (maxScroll > 0.0) {
        if (hasRange && static_cast<double>(maxRow - minRow + 1) * rowHeight <= viewHeight) {
            const double centerY = (0.5 * static_cast<double>(minRow + maxRow) + 0.5) * rowHeight;
            scrollY = std::clamp(centerY - viewHeight * 0.5, 0.0, maxScroll);
        } else {
            scrollY =
                notesLaneInitialScrollY(rows, rowHeight, viewHeight, focusKey, sequence, track);
        }
    }
    return {.rowHeight = rowHeight, .scrollY = scrollY};
}

double maxNoteDuration(const audio::Sequence& sequence) noexcept {
    double maxDur = 0.0;
    for (const audio::PlayedNote& note : sequence.notes()) {
        maxDur = std::max(maxDur, note.end - note.start);
    }
    return maxDur;
}

NotesLaneGeometry notesLaneGeometry(const PlayedTime& played, std::size_t caretTrack,
                                    const core::Caret& caret,
                                    std::optional<std::pair<std::size_t, std::size_t>> selection,
                                    std::span<const PitchRow> rows, double rowHeight,
                                    double scrollY, double viewHeight, double maxNoteDur,
                                    std::span<const core::RollNoteRef> selectedNotes,
                                    const NotesLaneDrag* drag) {
    NotesLaneGeometry geometry;
    const audio::Sequence& sequence = played.sequence();
    const core::Song& song = played.song();
    const std::vector<audio::PlayedNote>& notes = sequence.notes();
    if (notes.empty() || caretTrack >= song.trackCount() || rows.empty() || !played.shows() ||
        !(rowHeight > 0.0) || !(viewHeight > 0.0)) {
        return geometry;
    }

    const double fromSeq = played.from();
    const double toSeq = played.to();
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
    const double scale = played.pixelsPerSecond();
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
        const int row = rowOfNote(note, rows, keyToRow, caret);
        if (row < 0) {
            continue;
        }
        const double rowTop = static_cast<double>(row) * rowHeight;
        if (rowTop + rowHeight <= scrollY || rowTop >= viewBottom) {
            continue;
        }

        const bool isGhost = static_cast<std::size_t>(note.track) != caretTrack;
        NoteBar bar{};
        bar.x = static_cast<float>(played.x(note.start));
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
        bar.pass = note.pass;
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
            !bar.grace && std::ranges::binary_search(selectedNotes, bar.ref());
        bar.selected = measureSelected || rollSelected;
        bar.legato = !note.struck;
        bar.timingOverride = note.timingOverride;
        bar.writtenX = bar.x;
        bar.writtenWidth = bar.width;
        bar.dueX = static_cast<float>(played.x(sequence.writtenAt(noteIdx)));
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
                        // What a measure holds past its end is written where it sounds.
                        if (startLen > core::Fraction{} && beatOffset <= startLen) {
                            writtenStartSeq =
                                sequence.secondsIn(note.pass, (beatOffset / startLen).toDouble());
                        }
                        bar.writtenX = static_cast<float>(played.x(writtenStartSeq));
                    }
                }
                tiedWrittenEndSeq = computeTiedWrittenEndSeconds(sequence, song, *written.staff,
                                                                 note, *written.voice);
                if (tiedWrittenEndSeq && *tiedWrittenEndSeq > writtenStartSeq) {
                    bar.writtenWidth =
                        static_cast<float>((*tiedWrittenEndSeq - writtenStartSeq) * scale);
                }
            }
            bar.tremolo = written.beatEffects->tremoloPicking.has_value();
            bar.inVoices = std::ranges::count_if(
                               written.staff->measure(note.measure).voices,
                               [](const core::Voice& voice) { return !voice.isEmpty(); }) > 1;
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
                    const int prevRow = rowOfNote(prev, rows, keyToRow, caret);
                    if (prevRow >= 0) {
                        geometry.joins.push_back({
                            .fromX = static_cast<float>(played.x(prev.end)),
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

        const core::SlideOut slide = caretPercussion || written.note == nullptr
                                         ? core::SlideOut::None
                                         : slideOutOf(song, measures, note, *written.note);
        bar.slides = slide == core::SlideOut::Shift || slide == core::SlideOut::Legato;
        if (!caretPercussion && written.note != nullptr) {
            bar.vibrato = written.note->effects.vibrato != core::Vibrato::None ||
                          written.beatEffects->barVibrato != core::Vibrato::None;
            bar.bend = written.note->effects.bend.maxCents();
            bar.glides = !written.note->effects.bend.isEmpty() ||
                         !written.beatEffects->whammyBar.isEmpty() ||
                         written.note->effects.slideIn != core::SlideIn::None ||
                         slide == core::SlideOut::Downwards || slide == core::SlideOut::Upwards;
        }
        if (!caretPercussion && written.note != nullptr &&
            (note.vibrates || note.barShakes ||
             hasPitchMovement(written.note->effects, *written.beatEffects, slide))) {
            const core::NoteEffects& effects = written.note->effects;
            int nextKey = -1;
            if (note.string > 0 &&
                (slide == core::SlideOut::Shift || slide == core::SlideOut::Legato)) {
                nextKey = findNextKeyOnString(notes, strokeRun.second, note);
            }
            const double slideOut = core::slideOutCents(slide, note.key, nextKey);
            const double spanStart = notes[strokeRun.first].start;
            const double lastEnd = notes[strokeRun.second].end;
            const double spanEnd =
                tiedWrittenEndSeq && *tiedWrittenEndSeq > spanStart && *tiedWrittenEndSeq < lastEnd
                    ? *tiedWrittenEndSeq
                    : lastEnd;
            const double spanSec = spanEnd - spanStart;
            if (spanSec > 0.0) {
                core::pitchLine(
                    effects, written.beatEffects->whammyBar, written.beatEffects->barVibrato,
                    song.track(note.track).staff(note.staff).isFretted(), spanSec, slideOut,
                    scratchTimes, scratchPoints, audio::pitchTouchOf(song, note));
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

    const std::size_t ghosts = geometry.bars.size();
    geometry.bars.insert(geometry.bars.end(), primary.begin(), primary.end());
    if (caret.staff < song.track(caretTrack).staffCount() &&
        song.track(caretTrack).staff(caret.staff).isFretted()) {
        geometry.strings = stringPaths(geometry.bars, ghosts, caret.staff, scale);
    }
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

core::Fraction notesLaneSnapStep(const PlayedTime& played, std::size_t sourceMeasure,
                                 std::optional<std::size_t> track, std::size_t staff) noexcept {
    const core::Song& song = played.song();
    if (sourceMeasure >= song.measureCount()) {
        return {};
    }
    const core::TimeSignature& sig = song.measureHeader(sourceMeasure).timeSignature;
    const core::Fraction measureLength = sig.measureLength();
    if (!(measureLength > core::Fraction{})) {
        return {};
    }
    double measureSeconds = 0.0;
    const std::span<const audio::PlayedMeasure> measures = played.sequence().measures();
    for (const audio::PlayedMeasure& pm : measures) {
        if (pm.measure == sourceMeasure) {
            measureSeconds = pm.end - pm.start;
            break;
        }
    }
    if (!(measureSeconds > 0.0) && !measures.empty()) {
        measureSeconds = measures.front().end - measures.front().start;
    }
    TupletSpanList spans;
    bool hasStraight = false;
    collectMeasureTupletSpans(song, sourceMeasure, measureLength, track, staff, spans, hasStraight);
    return snapStepForMeasureSpans(measureSeconds, played.pixelsPerSecond(), sig, spans,
                                   hasStraight);
}

MeasureSnap snapOffsetInMeasure(const core::Song& song, std::size_t measureIndex,
                                double measureSeconds, double pixelsPerSecond, double share,
                                bool roundNearest, std::optional<std::size_t> track,
                                std::size_t staff, core::Fraction straightMinimum) noexcept {
    if (measureIndex >= song.measureCount()) {
        return {};
    }
    const core::TimeSignature& sig = song.measureHeader(measureIndex).timeSignature;
    const core::Fraction measureLength = sig.measureLength();
    if (!(measureLength > core::Fraction{})) {
        return {};
    }

    TupletSpanList spans;
    bool hasStraight = false;
    collectMeasureTupletSpans(song, measureIndex, measureLength, track, staff, spans, hasStraight);

    const double clampedShare = std::isfinite(share) ? std::clamp(share, 0.0, 1.0) : 0.0;
    const double measureD = measureLength.toDouble();
    const double rawPos = clampedShare * measureD;
    const double probePos = roundNearest ? rawPos : std::min(measureD, rawPos + 1e-9 * measureD);

    core::Fraction regionStart{};
    core::Fraction regionEnd = measureLength;
    core::Fraction step = straightSnapStep(measureSeconds, pixelsPerSecond, sig, straightMinimum);

    if (!spans.empty()) {
        core::Fraction cursor{};
        bool matched = false;
        for (const TupletSpan& span : spans.span()) {
            const double spanStartD = span.start.toDouble();
            const double spanEndD = span.end.toDouble();
            if (probePos < spanStartD) {
                regionStart = cursor;
                regionEnd = span.start;
                matched = true;
                break;
            }
            if (probePos < spanEndD) {
                regionStart = span.start;
                regionEnd = span.end;
                step = tupletSpanStep(measureSeconds, pixelsPerSecond, sig, span);
                matched = true;
                break;
            }
            cursor = span.end;
        }
        if (!matched) {
            regionStart = cursor;
            regionEnd = measureLength;
        }
    }

    const core::Fraction regionLen = regionEnd - regionStart;
    if (!(regionLen > core::Fraction{}) || !(step > core::Fraction{})) {
        return {.offset = std::min(regionStart, measureLength), .step = step};
    }

    const double localPos = std::clamp(rawPos - regionStart.toDouble(), 0.0, regionLen.toDouble());
    const double stepD = step.toDouble();

    if (!roundNearest) {
        const core::Fraction ratio = regionLen / step;
        std::int64_t maxIndex = ratio.numerator() / ratio.denominator();
        if (regionStart + core::Fraction(maxIndex) * step >= regionEnd && maxIndex > 0) {
            --maxIndex;
        }
        const auto snapped = std::clamp<std::int64_t>(
            static_cast<std::int64_t>(std::floor(localPos / stepD + 1e-9)), 0, maxIndex);
        return {.offset = regionStart + core::Fraction(snapped) * step, .step = step};
    }

    const auto k0 =
        std::max<std::int64_t>(0, static_cast<std::int64_t>(std::floor(localPos / stepD)));
    const core::Fraction c0 = std::min(regionEnd, regionStart + core::Fraction(k0) * step);
    const core::Fraction c1 = std::min(regionEnd, regionStart + core::Fraction(k0 + 1) * step);
    const double d0 = localPos - (c0 - regionStart).toDouble();
    const double d1 = (c1 - regionStart).toDouble() - localPos;
    core::Fraction chosen = (c1 < measureLength && d0 >= d1) ? c1 : c0;
    if (chosen >= measureLength) {
        const core::Fraction ratio = regionLen / step;
        std::int64_t maxIndex = ratio.numerator() / ratio.denominator();
        if (regionStart + core::Fraction(maxIndex) * step >= measureLength && maxIndex > 0) {
            --maxIndex;
        }
        chosen = regionStart + core::Fraction(std::max<std::int64_t>(0, maxIndex)) * step;
    }
    return {.offset = chosen, .step = step};
}

std::optional<NotesLanePlace> notesLaneCellAt(const PlayedTime& time,
                                              std::span<const PitchRow> rows, double rowHeight,
                                              double scrollY, double x, double y, std::size_t track,
                                              std::size_t staff, core::Fraction fixedStep) {
    const audio::Sequence& sequence = time.sequence();
    const core::Song& song = time.song();
    const std::span<const audio::PlayedMeasure> played = sequence.measures();
    if (played.empty() || song.measureCount() == 0 || rows.empty() || !time.shows() ||
        !(rowHeight > 0.0) || !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(scrollY) ||
        x < 0.0 || x >= time.width() || y < 0.0) {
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
    const double seqSeconds = time.seconds(x);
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
    std::optional<std::size_t> trackOpt;
    if (track < song.trackCount()) {
        const core::Track& trackObj = song.track(track);
        if (staff < trackObj.staffCount() && sourceMeasure < trackObj.staff(staff).measureCount()) {
            sourceMeasure = core::repeatSource(song, trackObj.staff(staff), sourceMeasure);
            trackOpt = track;
        }
    }
    if (sourceMeasure >= song.measureCount()) {
        return std::nullopt;
    }
    const core::Fraction measureLength =
        song.measureHeader(sourceMeasure).timeSignature.measureLength();
    if (!(measureLength > core::Fraction{})) {
        return std::nullopt;
    }
    const double length = playedMeasure.end - playedMeasure.start;
    const double share = sequence.shareAt(idx, seqSeconds);
    MeasureSnap snapped;
    if (fixedStep > core::Fraction{}) {
        const double count = (measureLength / fixedStep).toDouble();
        const auto index = static_cast<std::int64_t>(
            std::min(std::floor(share * count + 1e-9), std::ceil(count) - 1.0));
        snapped = {.offset = core::Fraction(index) * fixedStep, .step = fixedStep};
    } else {
        snapped = snapOffsetInMeasure(song, sourceMeasure, length, time.pixelsPerSecond(), share,
                                      false, trackOpt, staff, kShortestStraightStep);
    }
    const auto placeX = [&](const core::Fraction& offset) {
        return time.x(sequence.secondsIn(idx, (offset / measureLength).toDouble()));
    };
    const double left = placeX(snapped.offset);
    return NotesLanePlace{.measure = sourceMeasure,
                          .offset = snapped.offset,
                          .step = snapped.step,
                          .key = rows[static_cast<std::size_t>(row)].key,
                          .x = left,
                          .width = placeX(snapped.offset + snapped.step) - left};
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
