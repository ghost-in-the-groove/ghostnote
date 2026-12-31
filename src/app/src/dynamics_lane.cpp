// SPDX-License-Identifier: AGPL-3.0-or-later
#include "dynamics_lane.hpp"

#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/midi.hpp>
#include <ghostnote/core/percussion.hpp>
#include <ghostnote/core/signature.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <ranges>
#include <span>
#include <tuple>
#include <vector>

namespace ghostnote::app {

namespace {

constexpr double kBarlineMeetTolerance = 1e-6;

struct ResolvedWrittenEffects {
    std::size_t measure = 0;
    const core::NoteEffects* effects = nullptr;
};

ResolvedWrittenEffects resolveWrittenEffects(const core::Song& song,
                                             const audio::PlayedNote& played) noexcept {
    if (played.track >= song.trackCount()) {
        return {};
    }
    const core::Track& trackObj = song.track(played.track);
    if (played.staff >= trackObj.staffCount() || played.voice >= core::Measure::kMaxVoices) {
        return {};
    }
    const core::Staff& staffObj = trackObj.staff(played.staff);
    if (played.measure >= staffObj.measureCount()) {
        return {};
    }
    const std::size_t writtenMeasure = core::repeatSource(song, staffObj, played.measure);
    if (writtenMeasure >= staffObj.measureCount()) {
        return {};
    }
    const core::Voice& voiceObj = staffObj.measure(writtenMeasure).voices[played.voice];
    if (played.beat >= voiceObj.beats.size()) {
        return {.measure = writtenMeasure, .effects = nullptr};
    }
    const core::Beat& beatObj = voiceObj.beats[played.beat];
    if (played.grace == 0) {
        if (played.note >= beatObj.notes.size()) {
            return {.measure = writtenMeasure, .effects = nullptr};
        }
        return {.measure = writtenMeasure, .effects = &beatObj.notes[played.note].effects};
    }
    const std::size_t graceIdx = static_cast<std::size_t>(played.grace - 1U);
    if (graceIdx >= beatObj.graces.size() || played.note >= beatObj.graces[graceIdx].notes.size()) {
        return {.measure = writtenMeasure, .effects = nullptr};
    }
    return {.measure = writtenMeasure,
            .effects = &beatObj.graces[graceIdx].notes[played.note].effects};
}

// When `offset` whole notes into the `pass`th measure of `sequence` plays.
double playedSeqTime(const audio::Sequence& sequence, const core::Song& song, std::size_t pass,
                     const core::Fraction& offset) {
    const std::size_t measure = sequence.measures()[pass].measure;
    if (measure >= song.measureCount()) {
        return sequence.measures()[pass].start;
    }
    const core::Fraction measureLength = song.measureHeader(measure).timeSignature.measureLength();
    return sequence.secondsIn(
        pass, measureLength > core::Fraction{} ? (offset / measureLength).toDouble() : 0.0);
}

std::optional<core::Dynamic> struckDynamicOfBeat(const core::Beat& beat) noexcept {
    std::optional<core::Dynamic> loudest;
    for (const core::Note& note : beat.notes) {
        if (!note.effects.tiedFromPrevious && (!loudest || note.effects.dynamic > *loudest)) {
            loudest = note.effects.dynamic;
        }
    }
    return loudest;
}

struct StruckColumn {
    core::Fraction offset{};
    core::Dynamic dynamic = core::Dynamic::MF;
    std::uint32_t voice = 0;
    std::uint32_t beat = 0;
};

void collectStruckColumns(const core::Measure& measure, std::vector<StruckColumn>& out) {
    out.clear();
    for (std::size_t v = 0; v < core::Measure::kMaxVoices; ++v) {
        const std::vector<core::Beat>& beats = measure.voices[v].beats;
        core::Fraction offset;
        for (std::size_t b = 0; b < beats.size(); ++b) {
            if (const std::optional<core::Dynamic> struck = struckDynamicOfBeat(beats[b])) {
                const auto existing = std::ranges::find(out, offset, &StruckColumn::offset);
                if (existing == out.end()) {
                    out.push_back({.offset = offset,
                                   .dynamic = *struck,
                                   .voice = static_cast<std::uint32_t>(v),
                                   .beat = static_cast<std::uint32_t>(b)});
                } else if (*struck > existing->dynamic) {
                    existing->dynamic = *struck;
                    existing->voice = static_cast<std::uint32_t>(v);
                    existing->beat = static_cast<std::uint32_t>(b);
                }
            }
            offset += beats[b].duration.length();
        }
    }
    std::ranges::sort(out, std::less<>{}, &StruckColumn::offset);
}

struct WedgeRun {
    core::Hairpin kind = core::Hairpin::None;
    std::size_t startPass = 0;
    std::size_t endPass = 0;
    std::uint32_t firstMeasure = 0;
    std::uint32_t firstBeat = 0;
    std::uint32_t lastMeasure = 0;
    std::uint32_t lastBeat = 0;
    double startSeq = 0.0;
    double endSeq = 0.0;
    bool startsAtMeasureStart = false;
    bool endsAtMeasureEnd = false;
};

bool voiceFillsToBarline(const core::Song& song, const core::Staff& staffObj,
                         const audio::PlayedMeasure& pm, std::size_t voiceIdx,
                         const std::vector<core::Beat>& beats) {
    if (beats.empty() || pm.measure >= song.measureCount()) {
        return false;
    }
    const core::Fraction measureLength =
        song.measureHeader(pm.measure).timeSignature.measureLength();
    const core::Fraction voiceLength =
        staffObj.measure(core::repeatSource(song, staffObj, pm.measure)).voices[voiceIdx].length();
    return voiceLength >= measureLength;
}

} // namespace

int scaledVelocity(int current, double factor) noexcept {
    if (!std::isfinite(factor)) {
        return core::clampVelocity(current);
    }
    const double product = std::clamp(static_cast<double>(current) * factor, 0.0,
                                      static_cast<double>(core::kMidiMax + 1));
    return core::clampVelocity(static_cast<int>(std::lround(product)));
}

int offsetVelocity(int current, int delta) noexcept {
    const long long sum = static_cast<long long>(current) + static_cast<long long>(delta);
    return static_cast<int>(std::clamp(sum, 1LL, static_cast<long long>(core::kMidiMax)));
}

int lineVelocityAt(double x, double x0, int v0, double x1, int v1) noexcept {
    const int sv0 = core::clampVelocity(v0);
    const int sv1 = core::clampVelocity(v1);
    const double dx = x1 - x0;
    if (!std::isfinite(x) || !std::isfinite(x0) || !std::isfinite(x1) || std::abs(dx) < 1e-6) {
        return sv1;
    }
    const double t = std::clamp((x - x0) / dx, 0.0, 1.0);
    const double interp = static_cast<double>(sv0) + t * static_cast<double>(sv1 - sv0);
    return core::clampVelocity(static_cast<int>(std::lround(interp)));
}

bool lineAffectsStalk(const VelocityStalk& stalk, const VelocityLineDraft& draft,
                      bool selectedOnly) noexcept {
    if (stalk.grace != 0 || (selectedOnly && !stalk.selected)) {
        return false;
    }
    const double sx = static_cast<double>(stalk.x);
    const double minX = std::min(draft.x0, draft.x1);
    const double maxX = std::max(draft.x0, draft.x1);
    return sx >= minX && sx <= maxX;
}

core::Dynamic nearestDynamic(int velocity) noexcept {
    const int clamped = core::clampVelocity(velocity);
    core::Dynamic best = core::Dynamic::PPP;
    int bestDistance = std::numeric_limits<int>::max();
    for (int d = 0; d <= static_cast<int>(core::Dynamic::FFF); ++d) {
        const auto candidate = static_cast<core::Dynamic>(d);
        const int distance = std::abs(core::dynamicVelocity(candidate) - clamped);
        if (distance < bestDistance) {
            best = candidate;
            bestDistance = distance;
        }
    }
    return best;
}

double dynamicsStalkTop(double height) noexcept {
    const double body = std::max(0.0, height - kDynamicsMarkBand);
    return kDynamicsMarkBand + std::min(6.0, std::max(1.5, body * 0.14));
}

double dynamicsStalkBottom(double height) noexcept {
    const double body = std::max(0.0, height - kDynamicsMarkBand);
    const double pad = std::min(5.0, std::max(1.5, body * 0.12));
    return std::max(dynamicsStalkTop(height) + 1.0, height - pad);
}

std::array<double, 3> dynamicsScaleYs(double height) noexcept {
    const double top = dynamicsStalkTop(height);
    const double bottom = dynamicsStalkBottom(height);
    const auto at = [top, bottom](core::Dynamic dynamic) {
        return dynamicsVelocityY(core::dynamicVelocity(dynamic), top, bottom);
    };
    return {at(core::Dynamic::FFF), at(core::Dynamic::MF), at(core::Dynamic::PPP)};
}

double dynamicsVelocityY(int velocity, double top, double bottom) noexcept {
    if (!std::isfinite(top) || !std::isfinite(bottom) || !(bottom > top)) {
        return 0.5 * (top + bottom);
    }
    const int clamped = core::clampVelocity(velocity);
    const double share = static_cast<double>(clamped - 1) / static_cast<double>(core::kMidiMax - 1);
    return bottom - share * (bottom - top);
}

int dynamicsVelocityAtY(double y, double top, double bottom) noexcept {
    if (!std::isfinite(y) || !std::isfinite(top) || !std::isfinite(bottom) || !(bottom > top)) {
        return core::dynamicVelocity(core::Dynamic::MF);
    }
    const double share = std::clamp((bottom - y) / (bottom - top), 0.0, 1.0);
    const long rounded = std::lround(1.0 + share * static_cast<double>(core::kMidiMax - 1));
    return core::clampVelocity(static_cast<int>(rounded));
}

DynamicsLaneGeometry
dynamicsLaneGeometry(const PlayedTime& time, std::size_t caretTrack, const core::Caret& caret,
                     std::optional<std::pair<std::size_t, std::size_t>> selection,
                     std::span<const core::RollNoteRef> selectedNotes) {
    DynamicsLaneGeometry geometry;
    const audio::Sequence& sequence = time.sequence();
    const core::Song& song = time.song();
    if (caretTrack >= song.trackCount() || !time.shows()) {
        return geometry;
    }
    const double fromSeq = time.from();
    const double toSeq = time.to();
    if (!(toSeq > fromSeq)) {
        return geometry;
    }

    // 1. Velocity stalks: binary-search sequence.notes() for attacks in [fromSeq, toSeq).
    const std::vector<audio::PlayedNote>& notes = sequence.notes();
    const bool drums = song.track(caretTrack).instrument().kind == core::InstrumentKind::Percussion;
    if (!notes.empty()) {
        const auto beginIt =
            std::ranges::lower_bound(notes, fromSeq, {}, &audio::PlayedNote::start);
        const auto endIt =
            std::ranges::lower_bound(beginIt, notes.end(), toSeq, {}, &audio::PlayedNote::start);
        for (auto it = beginIt; it != endIt; ++it) {
            const audio::PlayedNote& note = *it;
            if (static_cast<std::size_t>(note.track) != caretTrack) {
                continue;
            }
            const ResolvedWrittenEffects resolved = resolveWrittenEffects(song, note);
            const std::size_t writtenMeasure = resolved.effects != nullptr
                                                   ? resolved.measure
                                                   : static_cast<std::size_t>(note.measure);
            const core::RollNoteRef stalkRef{
                .track = note.track,
                .staff = note.staff,
                .measure = writtenMeasure,
                .voice = note.voice,
                .beat = note.beat,
                .note = note.note,
            };
            const int stroke = drums ? note.strikeKey() : 0;
            const bool hat = core::drumOnPedal(stroke);
            const bool isCaret = note.track == caret.track && note.staff == caret.staff &&
                                 writtenMeasure == caret.measure && note.voice == caret.voice &&
                                 note.beat == caret.beat;
            const bool inRollSelection =
                note.grace == 0 && std::ranges::binary_search(selectedNotes, stalkRef);
            const bool isSelected = (selection && writtenMeasure >= selection->first &&
                                     writtenMeasure <= selection->second) ||
                                    inRollSelection;
            geometry.stalks.push_back({
                .x = static_cast<float>(time.x(note.start)),
                .velocity = note.velocity,
                .track = note.track,
                .staff = note.staff,
                .voice = note.voice,
                .measure = static_cast<std::uint32_t>(writtenMeasure),
                .beat = note.beat,
                .noteIndex = note.note,
                .grace = note.grace,
                .string = note.string,
                .dynamic =
                    resolved.effects != nullptr ? resolved.effects->dynamic : core::Dynamic::MF,
                .accent =
                    resolved.effects != nullptr ? resolved.effects->accent : core::Accent::None,
                .velocityOverride = note.velocityOverride,
                .ghostNote = resolved.effects != nullptr ? resolved.effects->ghost : false,
                .atCaret = isCaret,
                .selected = isSelected,
                .hatPedal =
                    static_cast<std::int8_t>(!hat                 ? -1
                                             : note.hatPedal >= 0 ? note.hatPedal
                                                                  : core::hatPedalOf(stroke)),
                .hatSaid = note.hatPedal >= 0,
                .hatTo = static_cast<std::int8_t>(note.hatPedalTo()),
                .end = static_cast<float>(time.x(note.end)),
            });
        }
    }

    // 2. Dynamic marks & hairpin wedges across visible played measures [firstIdx, lastIdx).
    const std::span<const audio::PlayedMeasure> played = sequence.measures();
    const std::size_t firstIdx = time.firstInView();
    const std::size_t lastIdx = firstIdx + time.measuresInView().size();
    if (firstIdx >= lastIdx) {
        return geometry;
    }

    const core::Track& trackObj = song.track(caretTrack);
    std::vector<StruckColumn> cols;
    std::vector<WedgeRun> runs;

    for (std::size_t s = 0; s < trackObj.staffCount(); ++s) {
        const core::Staff& staffObj = trackObj.staff(s);

        // 2a. Scan backwards before `firstIdx` for the dynamic in force (ADR-0045/0047).
        bool hasPriorStruck = false;
        core::Dynamic currentDynamic = core::Dynamic::MF;
        for (std::size_t p = firstIdx; p > 0;) {
            --p;
            const std::size_t pmMeasure = played[p].measure;
            if (pmMeasure >= staffObj.measureCount()) {
                continue;
            }
            const std::size_t src = core::repeatSource(song, staffObj, pmMeasure);
            if (src >= staffObj.measureCount()) {
                continue;
            }
            collectStruckColumns(staffObj.measure(src), cols);
            if (!cols.empty()) {
                hasPriorStruck = true;
                currentDynamic = cols.back().dynamic;
                break;
            }
        }

        // Visit [firstIdx, lastIdx) and emit DynamicMarks where the loudest dynamic changes
        // (or at the track's first note).
        for (std::size_t pass = firstIdx; pass < lastIdx; ++pass) {
            const audio::PlayedMeasure& pm = played[pass];
            if (pm.measure >= staffObj.measureCount()) {
                continue;
            }
            const std::size_t src = core::repeatSource(song, staffObj, pm.measure);
            if (src >= staffObj.measureCount()) {
                continue;
            }
            collectStruckColumns(staffObj.measure(src), cols);
            for (const StruckColumn& col : cols) {
                const bool shouldEmit = !hasPriorStruck || col.dynamic != currentDynamic;
                hasPriorStruck = true;
                currentDynamic = col.dynamic;
                if (!shouldEmit) {
                    continue;
                }
                const double seqT = playedSeqTime(sequence, song, pass, col.offset);
                if (seqT >= fromSeq && seqT < toSeq) {
                    geometry.marks.push_back({
                        .x = static_cast<float>(time.x(seqT)),
                        .dynamic = col.dynamic,
                        .staff = static_cast<std::uint32_t>(s),
                        .voice = col.voice,
                        .measure = static_cast<std::uint32_t>(src),
                        .beat = col.beat,
                    });
                }
            }
        }

        // 2b. Hairpin wedges per voice (ADR-0078): merge consecutive beats across barlines &
        // repeats, extending contiguous runs across viewport boundaries when needed.
        for (std::size_t v = 0; v < core::Measure::kMaxVoices; ++v) {
            runs.clear();
            bool hasOpen = false;
            WedgeRun open{};
            std::size_t openBeatIndex = 0;

            const auto flushOpen = [&] {
                if (hasOpen) {
                    runs.push_back(open);
                    hasOpen = false;
                }
            };

            for (std::size_t pass = firstIdx; pass < lastIdx; ++pass) {
                const audio::PlayedMeasure& pm = played[pass];
                if (pm.measure >= staffObj.measureCount() || pm.measure >= song.measureCount()) {
                    flushOpen();
                    continue;
                }
                const std::size_t src = core::repeatSource(song, staffObj, pm.measure);
                if (src >= staffObj.measureCount()) {
                    flushOpen();
                    continue;
                }
                const std::vector<core::Beat>& beats = staffObj.measure(src).voices[v].beats;
                if (beats.empty()) {
                    flushOpen();
                    continue;
                }
                const core::Fraction measureLength =
                    song.measureHeader(pm.measure).timeSignature.measureLength();
                core::Fraction offset;
                for (std::size_t b = 0; b < beats.size(); ++b) {
                    const core::Beat& beat = beats[b];
                    const core::Fraction nextOffset = offset + beat.duration.length();
                    const core::Hairpin kind = beat.effects.hairpin;
                    if (kind == core::Hairpin::None) {
                        flushOpen();
                        offset = nextOffset;
                        continue;
                    }
                    const double bStartSeq = playedSeqTime(sequence, song, pass, offset);
                    const double bEndSeq = playedSeqTime(sequence, song, pass, nextOffset);
                    const bool fillsMeasure =
                        (b + 1 == beats.size()) &&
                        (nextOffset >= measureLength || bEndSeq + kBarlineMeetTolerance >= pm.end);

                    bool extendsOpen = false;
                    if (hasOpen && open.kind == kind) {
                        if (open.endPass == pass && b == openBeatIndex + 1) {
                            extendsOpen = true;
                        } else if (b == 0 && offset.isZero() && open.endPass + 1 == pass &&
                                   open.endsAtMeasureEnd &&
                                   pm.measure == played[open.endPass].measure + 1) {
                            extendsOpen = true;
                        }
                    }

                    if (extendsOpen) {
                        open.endPass = pass;
                        open.lastMeasure = static_cast<std::uint32_t>(src);
                        open.lastBeat = static_cast<std::uint32_t>(b);
                        open.endSeq = bEndSeq;
                        open.endsAtMeasureEnd = fillsMeasure;
                        openBeatIndex = b;
                    } else {
                        flushOpen();
                        hasOpen = true;
                        openBeatIndex = b;
                        open = {
                            .kind = kind,
                            .startPass = pass,
                            .endPass = pass,
                            .firstMeasure = static_cast<std::uint32_t>(src),
                            .firstBeat = static_cast<std::uint32_t>(b),
                            .lastMeasure = static_cast<std::uint32_t>(src),
                            .lastBeat = static_cast<std::uint32_t>(b),
                            .startSeq = bStartSeq,
                            .endSeq = bEndSeq,
                            .startsAtMeasureStart = (b == 0 && offset.isZero()),
                            .endsAtMeasureEnd = fillsMeasure,
                        };
                    }
                    offset = nextOffset;
                }
            }
            flushOpen();

            // Extend the first run backwards past `firstIdx` if it starts at beat 0.
            if (!runs.empty() && runs.front().startsAtMeasureStart) {
                WedgeRun& front = runs.front();
                std::size_t p = front.startPass;
                while (p > 0) {
                    const std::size_t prevPass = p - 1;
                    if (played[p].measure != played[prevPass].measure + 1) {
                        break;
                    }
                    const audio::PlayedMeasure& prevPm = played[prevPass];
                    if (prevPm.measure >= staffObj.measureCount() ||
                        prevPm.measure >= song.measureCount()) {
                        break;
                    }
                    const std::size_t prevSrc = core::repeatSource(song, staffObj, prevPm.measure);
                    if (prevSrc >= staffObj.measureCount()) {
                        break;
                    }
                    const std::vector<core::Beat>& prevBeats =
                        staffObj.measure(prevSrc).voices[v].beats;
                    if (!voiceFillsToBarline(song, staffObj, prevPm, v, prevBeats) ||
                        prevBeats.back().effects.hairpin != front.kind) {
                        break;
                    }
                    std::size_t firstMatching = prevBeats.size() - 1;
                    while (firstMatching > 0 &&
                           prevBeats[firstMatching - 1].effects.hairpin == front.kind) {
                        --firstMatching;
                    }
                    core::Fraction beatOffset;
                    for (std::size_t k = 0; k < firstMatching; ++k) {
                        beatOffset += prevBeats[k].duration.length();
                    }
                    front.startPass = prevPass;
                    front.firstMeasure = static_cast<std::uint32_t>(prevSrc);
                    front.firstBeat = static_cast<std::uint32_t>(firstMatching);
                    front.startSeq = playedSeqTime(sequence, song, prevPass, beatOffset);
                    if (firstMatching > 0 || !beatOffset.isZero()) {
                        break;
                    }
                    p = prevPass;
                }
            }

            // Extend the last run forwards past `lastIdx` if it reaches the barline.
            if (!runs.empty() && runs.back().endsAtMeasureEnd) {
                WedgeRun& back = runs.back();
                std::size_t p = back.endPass + 1;
                while (p < played.size()) {
                    if (played[p].measure != played[p - 1].measure + 1) {
                        break;
                    }
                    const audio::PlayedMeasure& nextPm = played[p];
                    if (nextPm.measure >= staffObj.measureCount() ||
                        nextPm.measure >= song.measureCount()) {
                        break;
                    }
                    const std::size_t nextSrc = core::repeatSource(song, staffObj, nextPm.measure);
                    if (nextSrc >= staffObj.measureCount()) {
                        break;
                    }
                    const std::vector<core::Beat>& nextBeats =
                        staffObj.measure(nextSrc).voices[v].beats;
                    if (nextBeats.empty() || nextBeats.front().effects.hairpin != back.kind) {
                        break;
                    }
                    std::size_t lastMatching = 0;
                    core::Fraction endOffset = nextBeats[0].duration.length();
                    while (lastMatching + 1 < nextBeats.size() &&
                           nextBeats[lastMatching + 1].effects.hairpin == back.kind) {
                        ++lastMatching;
                        endOffset += nextBeats[lastMatching].duration.length();
                    }
                    back.endPass = p;
                    back.lastMeasure = static_cast<std::uint32_t>(nextSrc);
                    back.lastBeat = static_cast<std::uint32_t>(lastMatching);
                    back.endSeq = playedSeqTime(sequence, song, p, endOffset);
                    const core::Fraction measureLength =
                        song.measureHeader(nextPm.measure).timeSignature.measureLength();
                    const bool fillsNext = (lastMatching + 1 == nextBeats.size()) &&
                                           (endOffset >= measureLength ||
                                            back.endSeq + kBarlineMeetTolerance >= nextPm.end);
                    if (!fillsNext) {
                        break;
                    }
                    ++p;
                }
            }

            for (const WedgeRun& run : runs) {
                if (run.endSeq <= fromSeq || run.startSeq >= toSeq) {
                    continue;
                }
                geometry.hairpins.push_back({
                    .x0 = static_cast<float>(time.x(run.startSeq)),
                    .x1 = static_cast<float>(time.x(run.endSeq)),
                    .kind = run.kind,
                    .staff = static_cast<std::uint32_t>(s),
                    .voice = static_cast<std::uint32_t>(v),
                    .firstMeasure = run.firstMeasure,
                    .firstBeat = run.firstBeat,
                    .lastMeasure = run.lastMeasure,
                    .lastBeat = run.lastBeat,
                });
            }
        }
    }

    if (trackObj.staffCount() > 1) {
        std::ranges::stable_sort(geometry.marks, [](const DynamicMark& a, const DynamicMark& b) {
            return std::tie(a.x, a.staff, a.voice) < std::tie(b.x, b.staff, b.voice);
        });
    }
    std::ranges::stable_sort(geometry.hairpins, [](const HairpinWedge& a, const HairpinWedge& b) {
        return std::tie(a.x0, a.x1, a.staff, a.voice) < std::tie(b.x0, b.x1, b.staff, b.voice);
    });

    return geometry;
}

void showHatOpenings(DynamicsLaneGeometry& geometry) {
    geometry.marks.clear();
    geometry.hairpins.clear();
    std::erase_if(geometry.stalks, [](const VelocityStalk& stalk) { return stalk.hatPedal < 0; });
    for (VelocityStalk& stalk : geometry.stalks) {
        stalk.velocity = hatOpeningFrom(stalk.hatPedal);
        stalk.accent = core::Accent::None;
        stalk.velocityOverride = {}; // its head says whether the pedal is the note's own
        if (stalk.hatSaid) {
            stalk.velocityOverride.mode = core::VelocityMode::Value;
        }
    }
}

std::optional<std::size_t> hitVelocityStalk(std::span<const VelocityStalk> stalks, double x,
                                            double y, double top, double bottom,
                                            double radius) noexcept {
    if (stalks.empty() || !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(top) ||
        !std::isfinite(bottom) || !(bottom > top) || !std::isfinite(radius) || !(radius >= 0.0)) {
        return std::nullopt;
    }
    const double maxDistSq = radius * radius;
    std::optional<std::size_t> bestHead;
    double bestHeadDistSq = std::numeric_limits<double>::infinity();
    std::optional<std::size_t> bestStem;
    double bestStemDistSq = std::numeric_limits<double>::infinity();
    double bestStemHeadDelta = std::numeric_limits<double>::infinity();

    for (std::size_t i = 0; i < stalks.size(); ++i) {
        const VelocityStalk& stalk = stalks[i];
        const double sx = static_cast<double>(stalk.x);
        const double dx = sx - x;
        if (std::abs(dx) > radius) {
            continue;
        }
        const double headY = dynamicsVelocityY(stalk.velocity, top, bottom);
        const double headDy = headY - y;
        const double headDistSq = dx * dx + headDy * headDy;
        if (headDistSq <= maxDistSq) {
            const bool better =
                !bestHead || headDistSq < bestHeadDistSq ||
                (headDistSq == bestHeadDistSq && stalk.atCaret && !stalks[*bestHead].atCaret);
            if (better) {
                bestHead = i;
                bestHeadDistSq = headDistSq;
            }
        }

        const double clampedY = std::clamp(y, headY, bottom);
        const double stemDy = clampedY - y;
        const double stemDistSq = dx * dx + stemDy * stemDy;
        if (stemDistSq <= maxDistSq) {
            const double headDelta = std::abs(headY - y);
            const bool better = !bestStem || stemDistSq < bestStemDistSq ||
                                (stemDistSq == bestStemDistSq && headDelta < bestStemHeadDelta);
            if (better) {
                bestStem = i;
                bestStemDistSq = stemDistSq;
                bestStemHeadDelta = headDelta;
            }
        }
    }
    return bestHead ? bestHead : bestStem;
}

std::optional<std::size_t> hitHairpinWedge(std::span<const HairpinWedge> wedges, double x, double y,
                                           double markBand) noexcept {
    if (wedges.empty() || !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(markBand) ||
        !(markBand > 0.0) || y < 0.0 || y > markBand) {
        return std::nullopt;
    }
    std::optional<std::size_t> best;
    double bestSpan = std::numeric_limits<double>::infinity();
    for (std::size_t i = 0; i < wedges.size(); ++i) {
        const HairpinWedge& wedge = wedges[i];
        const double left = static_cast<double>(wedge.x0);
        const double right = static_cast<double>(wedge.x1);
        if (right > left && x >= left && x <= right) {
            const double span = right - left;
            if (!best || span < bestSpan) {
                best = i;
                bestSpan = span;
            }
        }
    }
    return best;
}

} // namespace ghostnote::app
