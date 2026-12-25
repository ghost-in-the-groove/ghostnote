// SPDX-License-Identifier: AGPL-3.0-or-later
#include "mix_lane.hpp"

#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/mix_changes.hpp>
#include <ghostnote/core/parameter_scale.hpp>
#include <ghostnote/core/signature.hpp>

#include "notes_lane.hpp"
#include "score_common.hpp"
#include <QCoreApplication>
#include <QLocale>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <limits>
#include <ranges>
#include <span>
#include <string_view>
#include <vector>

namespace ghostnote::app {

namespace {

struct ResolvedChange {
    core::Fraction offset{};
    double value = 0.0;
    bool gradual = false;
};

struct BoundaryChange {
    double x = 0.0;
    double value = 0.0;
    bool gradual = false;
};

// Appends resolved changes for `measure` from pre-filtered `measureChanges`,
// applying `drag` without copying the song.
template <typename Range, typename Pred>
void collectResolvedChanges(Range&& measureChanges, std::size_t measure, Pred&& matches,
                            bool canGlide, const MixLaneDrag* drag,
                            std::vector<ResolvedChange>& out) {
    out.clear();
    for (const auto& change : measureChanges) {
        if (!matches(change)) {
            continue;
        }
        if (drag != nullptr) {
            if (drag->moving && measure == drag->fromMeasure && change.offset == drag->fromOffset) {
                continue;
            }
            if (measure == drag->toMeasure && change.offset == drag->toOffset) {
                continue;
            }
        }
        out.push_back({.offset = change.offset,
                       .value = change.value,
                       .gradual = canGlide && change.gradual});
    }
    if (drag != nullptr && measure == drag->toMeasure) {
        const auto pos = std::ranges::lower_bound(out, drag->toOffset, {}, &ResolvedChange::offset);
        out.insert(
            pos,
            {.offset = drag->toOffset, .value = drag->value, .gradual = canGlide && drag->gradual});
    }
}

void changesInMeasure(std::span<const core::MixChange> trackChanges, std::size_t measure,
                      core::MixParameter parameter, const MixLaneDrag* drag,
                      std::vector<ResolvedChange>& out) {
    collectResolvedChanges(
        core::changesIn(trackChanges, measure), measure,
        [parameter](const core::MixChange& change) { return change.parameter == parameter; }, true,
        drag, out);
}

void effectChangesInMeasure(std::span<const core::EffectChange> effectChanges, std::size_t measure,
                            std::size_t paramIndex, bool canGlide, const MixLaneDrag* drag,
                            std::vector<ResolvedChange>& out) {
    const auto begin =
        std::ranges::lower_bound(effectChanges, measure, {}, &core::EffectChange::measure);
    auto end = begin;
    while (end != effectChanges.end() && end->measure == measure) {
        ++end;
    }
    collectResolvedChanges(
        std::ranges::subrange(begin, end), measure,
        [paramIndex](const core::EffectChange& change) { return change.parameter == paramIndex; },
        canGlide, drag, out);
}

// Where a change `offset` whole notes into the `pass`th measure played stands.
double changeX(const PlayedTime& time, std::size_t pass, const core::Fraction& offset,
               const core::Fraction& measureLength) {
    const double share =
        measureLength > core::Fraction{} ? (offset / measureLength).toDouble() : 0.0;
    return time.x(time.sequence().secondsIn(pass, share));
}

double interpolate(double x0, double v0, double x1, double v1, double x) noexcept {
    if (!(x1 > x0)) {
        return v1;
    }
    return v0 + (v1 - v0) * ((x - x0) / (x1 - x0));
}

template <typename CollectFn, typename YFn>
MixLaneGeometry buildAutomationGeometry(const PlayedTime& time, double height, double initialValue,
                                        bool hasAnyChanges, const MixLaneDrag* drag,
                                        CollectFn&& collectInMeasure, YFn&& yOf) {
    MixLaneGeometry geometry;
    const core::Song& song = time.song();
    const std::span<const audio::PlayedMeasure> played = time.sequence().measures();
    if (played.empty() || !time.shows() || !(height > 0.0)) {
        return geometry;
    }
    const double leftX = std::max(0.0, time.x(played.front().start));
    const double rightX = std::min(time.width(), time.x(played.back().end));
    if (!(rightX > leftX)) {
        return geometry;
    }

    if (!hasAnyChanges && drag == nullptr) {
        const double y = yOf(initialValue);
        geometry.line.emplace_back(leftX, y);
        geometry.line.emplace_back(rightX, y);
        return geometry;
    }

    const std::size_t firstIdx = time.firstInView();
    const std::size_t lastIdx = firstIdx + time.measuresInView().size();

    std::vector<ResolvedChange> scratch;
    // Scan backwards for the single incoming change before `leftX`.
    BoundaryChange incoming{.x = leftX, .value = initialValue, .gradual = false};
    if (firstIdx < played.size()) {
        for (std::size_t pass = firstIdx + 1; pass > 0; --pass) {
            const std::size_t idx = pass - 1;
            const audio::PlayedMeasure& pm = played[idx];
            const core::Fraction measureLength =
                song.measureHeader(pm.measure).timeSignature.measureLength();
            collectInMeasure(pm.measure, drag, scratch);
            bool found = false;
            for (auto it = scratch.rbegin(); it != scratch.rend(); ++it) {
                const double x = changeX(time, idx, it->offset, measureLength);
                if (idx == firstIdx && x >= leftX) {
                    continue;
                }
                incoming = {.x = x, .value = it->value, .gradual = it->gradual};
                found = true;
                break;
            }
            if (found) {
                break;
            }
        }
    }

    // Collect visible points across [firstIdx, lastIdx), plus the first point past `rightX` if
    // encountered in the last visible measure.
    std::optional<BoundaryChange> outgoing;
    for (std::size_t pass = firstIdx; pass < lastIdx; ++pass) {
        const audio::PlayedMeasure& pm = played[pass];
        const core::Fraction measureLength =
            song.measureHeader(pm.measure).timeSignature.measureLength();
        collectInMeasure(pm.measure, drag, scratch);
        for (const ResolvedChange& change : scratch) {
            const double x = changeX(time, pass, change.offset, measureLength);
            if (x < leftX) {
                continue;
            }
            if (x > rightX) {
                if (!outgoing) {
                    outgoing = {.x = x, .value = change.value, .gradual = change.gradual};
                }
                break;
            }
            geometry.points.push_back({.measure = pm.measure,
                                       .offset = change.offset,
                                       .pass = pass,
                                       .value = change.value,
                                       .gradual = change.gradual,
                                       .pos = QPointF(x, yOf(change.value))});
        }
        if (outgoing) {
            break;
        }
    }

    // If the last active state is gradual and no outgoing point was found yet, scan forwards for
    // the single outgoing target.
    const bool tailGradual =
        geometry.points.empty() ? incoming.gradual : geometry.points.back().gradual;
    if (tailGradual && !outgoing) {
        for (std::size_t pass = lastIdx; pass < played.size(); ++pass) {
            const audio::PlayedMeasure& pm = played[pass];
            collectInMeasure(pm.measure, drag, scratch);
            if (!scratch.empty()) {
                const core::Fraction measureLength =
                    song.measureHeader(pm.measure).timeSignature.measureLength();
                const ResolvedChange& change = scratch.front();
                outgoing = {.x = changeX(time, pass, change.offset, measureLength),
                            .value = change.value,
                            .gradual = change.gradual};
                break;
            }
        }
    }

    // Start of the clipped line at `leftX`.
    if (incoming.gradual) {
        if (!geometry.points.empty()) {
            const MixLanePoint& first = geometry.points.front();
            const double startVal =
                interpolate(incoming.x, incoming.value, first.pos.x(), first.value, leftX);
            geometry.line.emplace_back(leftX, yOf(startVal));
        } else if (outgoing) {
            const double startVal =
                interpolate(incoming.x, incoming.value, outgoing->x, outgoing->value, leftX);
            geometry.line.emplace_back(leftX, yOf(startVal));
        } else {
            geometry.line.emplace_back(leftX, yOf(incoming.value));
        }
    } else {
        geometry.line.emplace_back(leftX, yOf(incoming.value));
    }

    double prevX = incoming.x;
    double prevValue = incoming.value;
    bool prevGradual = incoming.gradual;
    for (const MixLanePoint& point : geometry.points) {
        if (!prevGradual) {
            const QPointF held(point.pos.x(), yOf(prevValue));
            if (held != geometry.line.back()) {
                geometry.line.push_back(held);
            }
        }
        if (point.pos != geometry.line.back()) {
            geometry.line.push_back(point.pos);
        }
        prevX = point.pos.x();
        prevValue = point.value;
        prevGradual = point.gradual;
    }

    // End of the clipped line at `rightX`.
    if (prevGradual && outgoing && outgoing->x > prevX) {
        const double endVal = interpolate(prevX, prevValue, outgoing->x, outgoing->value, rightX);
        const QPointF endPoint(rightX, yOf(endVal));
        if (endPoint != geometry.line.back()) {
            geometry.line.push_back(endPoint);
        }
    } else {
        const QPointF endPoint(rightX, yOf(prevValue));
        if (endPoint != geometry.line.back()) {
            geometry.line.push_back(endPoint);
        }
    }

    return geometry;
}

QString trimNumber(double value, int decimals) {
    QString text = QString::number(value, 'f', decimals);
    if (decimals > 0 && text.contains(QLatin1Char('.'))) {
        while (text.endsWith(QLatin1Char('0'))) {
            text.chop(1);
        }
        if (text.endsWith(QLatin1Char('.'))) {
            text.chop(1);
        }
    }
    return text;
}

QString titleCaseFallback(std::string_view raw) {
    QString out;
    out.reserve(static_cast<qsizetype>(raw.size()));
    bool wordStart = true;
    for (const char rawCh : raw) {
        const auto ch = static_cast<unsigned char>(rawCh);
        if (ch == '-' || ch == '_') {
            out.append(QLatin1Char(' '));
            wordStart = true;
        } else if (wordStart) {
            out.append(QLatin1Char(static_cast<char>(std::toupper(static_cast<int>(ch)))));
            wordStart = false;
        } else {
            out.append(QLatin1Char(static_cast<char>(ch)));
        }
    }
    return out;
}

constexpr std::array kEffectKindNames = {
    Translation{"utility", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Utility")},
    Translation{"eq", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Equalizer")},
    Translation{"compressor", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Compressor")},
    Translation{"saturation", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Saturation")},
    Translation{"reverb", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Reverb")},
    Translation{"delay", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Delay")},
    Translation{"transient-shaper",
                QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Transient shaper")},
    Translation{"limiter", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Limiter")},
    Translation{"multiband", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Multiband dynamics")},
    Translation{"overdrive", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Overdrive")},
    Translation{"distortion", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Distortion")},
    Translation{"fuzz", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Fuzz")},
    Translation{"cabinet", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Cabinet")},
    Translation{"amp", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Amp")},
    Translation{"split", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Split")},
    Translation{"mix", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Mix")},
    Translation{"chorus", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Chorus")},
    Translation{"flanger", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Flanger")},
    Translation{"phaser", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Phaser")},
    Translation{"tremolo", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Tremolo")},
    Translation{"capture", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Capture")},
    Translation{"gate", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Gate")},
    Translation{"rotary", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Rotary speaker")},
    Translation{"wah", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Wah")},
    Translation{"volume", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Volume pedal")},
    Translation{"octaver", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Octaver")},
    Translation{"whammy", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Whammy pedal")},
};
static_assert(kEffectKindNames.size() == core::kEnumCount<core::EffectKind>,
              "every kind of effect has a name in the window");

constexpr std::array kEffectParamNames = {
    Translation{"gain", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Gain")},
    Translation{"phase", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Phase")},
    Translation{"mono", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Mono")},
    Translation{"width", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Width")},
    Translation{"output", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Output")},
    Translation{"blend", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Blend")},
    Translation{"level", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Level")},
    Translation{"shape", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Shape")},
    Translation{"frequency", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Frequency")},
    Translation{"q", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Q")},
    Translation{"slope", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Slope")},
    Translation{"bypass", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Bypass")},
    Translation{"threshold", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Threshold")},
    Translation{"ratio", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Ratio")},
    Translation{"attack", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Attack")},
    Translation{"release", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Release")},
    Translation{"knee", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Knee")},
    Translation{"range", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Range")},
    Translation{"mix", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Mix")},
    Translation{"rate", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Rate")},
    Translation{"position", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Position")},
    Translation{"resonance", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Resonance")},
    Translation{"sensitivity", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Sensitivity")},
    Translation{"lag", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Lag")},
    Translation{"taper", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Taper")},
    Translation{"dry", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Dry")},
    Translation{"first", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "First interval")},
    Translation{"first-level", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "First level")},
    Translation{"second", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Second interval")},
    Translation{"second-level", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Second level")},
    Translation{"heel", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Heel")},
    Translation{"toe", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Toe")},
    Translation{"speed", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Speed")},
    Translation{"slow", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Slow speed")},
    Translation{"fast", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Fast speed")},
    Translation{"ramp", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Ramp")},
    Translation{"rate-note", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Rate note")},
    Translation{"depth", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Depth")},
    Translation{"feedback", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Feedback")},
    Translation{"stages", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Stages")},
    Translation{"vibe", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Vibe")},
    Translation{"makeup", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Makeup")},
    Translation{"auto-makeup", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Auto makeup")},
    Translation{"auto-gain", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Auto gain")},
    Translation{"link", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Link")},
    Translation{"sidechain-hp", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Sidechain HP")},
    Translation{"auto-release", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Auto release")},
    Translation{"character", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Character")},
    Translation{"hold", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Hold")},
    Translation{"hysteresis", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Hysteresis")},
    Translation{"lookahead", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Lookahead")},
    Translation{"oversample", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Oversample")},
    Translation{"low-cut", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Low cut")},
    Translation{"high-cut", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "High cut")},
    Translation{"dynamics", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Dynamics")},
    Translation{"bands", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Bands")},
    Translation{"low-split", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Low split")},
    Translation{"high-split", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "High split")},
    Translation{"low-drive", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Low drive")},
    Translation{"low-style", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Low style")},
    Translation{"high-drive", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "High drive")},
    Translation{"high-style", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "High style")},
    Translation{"solo", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Solo")},
    Translation{"low-mute", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Low mute")},
    Translation{"mid-mute", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Mid mute")},
    Translation{"high-mute", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "High mute")},
    Translation{"mode", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Mode")},
    Translation{"balance", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Balance")},
    Translation{"crossover", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Crossover")},
    Translation{"quality", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Quality")},
    Translation{"input", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Input")},
    Translation{"swap", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Swap")},
    Translation{"mono-below", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Mono below")},
    Translation{"warmth", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Warmth")},
    Translation{"colour", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Colour")},
    Translation{"colour-drive", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Colour drive")},
    Translation{"colour-place", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Colour place")},
    Translation{"colour-link", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Colour link")},
    Translation{"listen", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Listen")},
    Translation{"drive", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Drive")},
    Translation{"style", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Style")},
    Translation{"clean", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Clean")},
    Translation{"tone", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Tone")},
    Translation{"match", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Match level")},
    Translation{"oversampling", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Oversampling")},
    Translation{"type", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Type")},
    Translation{"space", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Space")},
    Translation{"decay", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Decay")},
    Translation{"pre-delay", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Pre-delay")},
    Translation{"pre-delay-note", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Pre-delay note")},
    Translation{"brightness", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Brightness")},
    Translation{"distance", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Distance")},
    Translation{"low-decay", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Low decay")},
    Translation{"high-decay", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "High decay")},
    Translation{"low-crossover", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Low crossover")},
    Translation{"high-crossover", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "High crossover")},
    Translation{"modulation", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Modulation")},
    Translation{"time", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Time")},
    Translation{"time-note", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Time note")},
    Translation{"wow", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Wow")},
    Translation{"glide", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Glide")},
    Translation{"duck", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Ducking")},
    Translation{"sustain", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Sustain")},
    Translation{"clip", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Clip")},
    Translation{"lows", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Lows")},
    Translation{"ceiling", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Ceiling")},
    Translation{"true-peak", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "True peak")},
    Translation{"low-threshold", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Low threshold")},
    Translation{"low-ratio", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Low ratio")},
    Translation{"low-gain", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Low gain")},
    Translation{"mid-threshold", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Mid threshold")},
    Translation{"mid-ratio", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Mid ratio")},
    Translation{"mid-gain", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Mid gain")},
    Translation{"high-threshold", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "High threshold")},
    Translation{"high-ratio", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "High ratio")},
    Translation{"high-gain", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "High gain")},
    Translation{"starve", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Starve")},
    Translation{"bass", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Bass")},
    Translation{"middle", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Middle")},
    Translation{"treble", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Treble")},
    Translation{"presence", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Presence")},
    Translation{"master", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Master")},
    Translation{"voicing", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Voicing")},
    Translation{"level-1", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Level 1")},
    Translation{"pan-1", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Pan 1")},
    Translation{"level-2", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Level 2")},
    Translation{"pan-2", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Pan 2")},
    Translation{"level-3", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Level 3")},
    Translation{"pan-3", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Pan 3")},
    Translation{"level-4", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Level 4")},
    Translation{"pan-4", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Pan 4")},
    Translation{"delay", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Delay")},
    Translation{"low", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Low frequency")},
    Translation{"high", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "High frequency")},
};

constexpr std::array kChoiceNames = {
    Translation{"none", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Off")},
    Translation{"bell", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Bell")},
    Translation{"low-shelf", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Low shelf")},
    Translation{"high-shelf", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "High shelf")},
    Translation{"low-cut", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Low cut")},
    Translation{"high-cut", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "High cut")},
    Translation{"notch", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Notch")},
    Translation{"12", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "12 dB/oct")},
    Translation{"24", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "24 dB/oct")},
    Translation{"36", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "36 dB/oct")},
    Translation{"48", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "48 dB/oct")},
    Translation{"pedal", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Pedal")},
    Translation{"envelope", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Envelope")},
    Translation{"audio", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Audio")},
    Translation{"linear", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Linear")},
    Translation{"slow", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Slow")},
    Translation{"fast", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Fast")},
    Translation{"sine", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Sine")},
    Translation{"triangle", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Triangle")},
    Translation{"square", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Square")},
    Translation{"clean", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Clean")},
    Translation{"glue", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Glue")},
    Translation{"punch", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Punch")},
    Translation{"opto", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Opto")},
    Translation{"tube", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Tube")},
    Translation{"tape", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Tape")},
    Translation{"warm", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Warm")},
    Translation{"clip", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Clip")},
    Translation{"fuzz", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Fuzz")},
    Translation{"fold", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Fold")},
    Translation{"crush", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Crush")},
    Translation{"one", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "One")},
    Translation{"two", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Two")},
    Translation{"three", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Three")},
    Translation{"low", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Low")},
    Translation{"mid", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Mid")},
    Translation{"high", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "High")},
    Translation{"crunch", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Crunch")},
    Translation{"lead", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Lead")},
    Translation{"both", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Both")},
    Translation{"balance", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Balance")},
    Translation{"frequency", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Frequency")},
    Translation{"automatic", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Automatic")},
    Translation{"light", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Light")},
    Translation{"full", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Full")},
    Translation{"notes", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Notes")},
    Translation{"level", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Level")},
    Translation{"off", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Off")},
    Translation{"after", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "After")},
    Translation{"before", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Before")},
    Translation{"lows", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Lows")},
    Translation{"highs", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Highs")},
    Translation{"room", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Room")},
    Translation{"hall", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Hall")},
    Translation{"plate", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Plate")},
    Translation{"stereo", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Stereo")},
    Translation{"ping-pong", QT_TRANSLATE_NOOP("ghostnote::app::MixLane", "Ping-pong")},
};

QString translateChoice(std::string_view key) {
    const auto found = std::ranges::find(kChoiceNames, key, &Translation::key);
    return found == kChoiceNames.end()
               ? titleCaseFallback(key)
               : QCoreApplication::translate("ghostnote::app::MixLane", found->text);
}

QString translateParamField(core::EffectKind kind, std::string_view key) {
    if (kind == core::EffectKind::Delay && key == "feedback") {
        // What it is heard as; the feedback of a flanger or a phaser is not.
        return QCoreApplication::translate("ghostnote::app::MixLane", "Repeats");
    }
    const auto found = std::ranges::find(kEffectParamNames, key, &Translation::key);
    return found == kEffectParamNames.end()
               ? titleCaseFallback(key)
               : QCoreApplication::translate("ghostnote::app::MixLane", found->text);
}

} // namespace

double mixLaneY(core::MixParameter parameter, double value, double height) noexcept {
    if (!(height > 2.0 * kMixLanePad)) {
        return height * 0.5;
    }
    const double usable = height - 2.0 * kMixLanePad;
    if (parameter != core::MixParameter::Pan && parameter != core::MixParameter::Program) {
        const double clamped = std::clamp(value, 0.0, 1.0);
        return kMixLanePad + (1.0 - clamped) * usable;
    }
    if (parameter == core::MixParameter::Pan) {
        const double clamped = std::clamp(value, -1.0, 1.0);
        return kMixLanePad + ((1.0 + clamped) * 0.5) * usable;
    }
    return height * 0.5;
}

double mixLaneValue(core::MixParameter parameter, double y, double height) noexcept {
    if (!(height > 2.0 * kMixLanePad)) {
        return parameter == core::MixParameter::Volume ? 0.5 : 0.0;
    }
    const double usable = height - 2.0 * kMixLanePad;
    const double share = std::clamp((y - kMixLanePad) / usable, 0.0, 1.0);
    if (parameter != core::MixParameter::Pan && parameter != core::MixParameter::Program) {
        return 1.0 - share;
    }
    if (parameter == core::MixParameter::Pan) {
        return share * 2.0 - 1.0;
    }
    return 0.0;
}

std::optional<MixLanePlace> mixLanePlaceAt(const PlayedTime& time, double x) {
    const audio::Sequence& sequence = time.sequence();
    const core::Song& song = time.song();
    const std::span<const audio::PlayedMeasure> played = sequence.measures();
    if (played.empty() || song.measureCount() == 0 || !(time.pixelsPerSecond() > 0.0) ||
        !std::isfinite(x) || x < 0.0) {
        return std::nullopt;
    }
    const double seqSeconds = time.seconds(x);
    if (seqSeconds < 0.0) {
        return std::nullopt;
    }
    const std::size_t idx = sequence.playedMeasureAt(seqSeconds);
    if (idx >= played.size()) {
        return std::nullopt;
    }
    const audio::PlayedMeasure& measure = played[idx];
    if (measure.measure >= song.measureCount()) {
        return std::nullopt;
    }
    const core::TimeSignature& sig = song.measureHeader(measure.measure).timeSignature;
    const core::Fraction measureLength = sig.measureLength();
    if (!(measureLength > core::Fraction{})) {
        return MixLanePlace{.measure = measure.measure, .offset = {}};
    }
    const double length = measure.end - measure.start;
    const double share = sequence.shareAt(idx, seqSeconds);
    const MeasureSnap snapped =
        snapOffsetInMeasure(song, measure.measure, length, time.pixelsPerSecond(), share, true);
    return MixLanePlace{.measure = measure.measure, .offset = snapped.offset};
}

MixLaneGeometry mixLaneGeometry(const PlayedTime& played, std::size_t track,
                                core::MixParameter parameter, double height,
                                const MixLaneDrag* drag) {
    const core::Song& song = played.song();
    if (track >= song.trackCount() || parameter == core::MixParameter::Program) {
        return {};
    }
    const core::Track& of = song.track(track);
    const std::span<const core::MixChange> trackChanges = of.mixChanges();
    const double initialValue = core::startValue(of, parameter);
    return buildAutomationGeometry(
        played, height, initialValue, !trackChanges.empty(), drag,
        [trackChanges, parameter](std::size_t measure, const MixLaneDrag* activeDrag,
                                  std::vector<ResolvedChange>& out) {
            changesInMeasure(trackChanges, measure, parameter, activeDrag, out);
        },
        [parameter, height](double value) { return mixLaneY(parameter, value, height); });
}

double effectShare(const core::EffectParameter& spec, double value) noexcept {
    return core::parameterShare(spec, value);
}

double effectValueAt(const core::EffectParameter& spec, double share) noexcept {
    return core::parameterValueAt(spec, share);
}

double effectLaneY(const core::EffectParameter& spec, double value, double height) noexcept {
    if (!(height > 2.0 * kMixLanePad)) {
        return height * 0.5;
    }
    const double usable = height - 2.0 * kMixLanePad;
    return kMixLanePad + (1.0 - effectShare(spec, value)) * usable;
}

double effectLaneValue(const core::EffectParameter& spec, double y, double height) noexcept {
    if (!(height > 2.0 * kMixLanePad)) {
        return effectLaneClampValue(spec, spec.initial);
    }
    const double usable = height - 2.0 * kMixLanePad;
    return effectValueAt(spec, 1.0 - std::clamp((y - kMixLanePad) / usable, 0.0, 1.0));
}

double effectLaneClampValue(const core::EffectParameter& spec, double value) noexcept {
    return core::clampParameterValue(spec, value);
}

MixLaneGeometry effectLaneGeometry(const PlayedTime& played, std::size_t track,
                                   std::size_t effectIndex, std::size_t paramIndex, double height,
                                   const MixLaneDrag* drag) {
    const core::Song& song = played.song();
    if (track >= song.trackCount()) {
        return {};
    }
    const std::span<const core::Effect> effects = song.track(track).effects();
    if (effectIndex >= effects.size()) {
        return {};
    }
    const core::Effect& effect = effects[effectIndex];
    const std::span<const core::EffectParameter> params = core::effectParameters(effect.kind);
    if (paramIndex >= params.size()) {
        return {};
    }
    const core::EffectParameter& spec = params[paramIndex];
    const double initialValue =
        paramIndex < effect.values.size() ? effect.values[paramIndex] : spec.initial;
    const bool hasAnyChanges =
        std::ranges::any_of(effect.changes, [paramIndex](const core::EffectChange& change) {
            return change.parameter == paramIndex;
        });
    const bool canGlide = spec.glides();
    const std::span<const core::EffectChange> effectChanges = effect.changes;
    return buildAutomationGeometry(
        played, height, initialValue, hasAnyChanges, drag,
        [effectChanges, paramIndex, canGlide](std::size_t measure, const MixLaneDrag* activeDrag,
                                              std::vector<ResolvedChange>& out) {
            effectChangesInMeasure(effectChanges, measure, paramIndex, canGlide, activeDrag, out);
        },
        [&spec, height](double value) { return effectLaneY(spec, value, height); });
}

QString formatEffectValue(const core::EffectParameter& spec, double value) {
    const double v = effectLaneClampValue(spec, value);
    switch (spec.unit) {
    case core::ParameterUnit::Decibels: {
        double rounded = std::round(v * 10.0) / 10.0;
        if (std::abs(rounded) < 0.05) {
            rounded = 0.0;
        }
        return (rounded > 0.0 ? QStringLiteral("+") : QString()) +
               QString::number(rounded, 'f', 1) + QStringLiteral(" dB");
    }
    case core::ParameterUnit::Percent: {
        const double rounded = std::round(v * 10.0) / 10.0;
        if (std::abs(rounded - std::round(rounded)) < 0.05) {
            return QString::number(std::llround(rounded)) + QLatin1Char('%');
        }
        return QString::number(rounded, 'f', 1) + QLatin1Char('%');
    }
    case core::ParameterUnit::Switch:
        return std::llround(v) != 0 ? QCoreApplication::translate("ghostnote::app::MixLane", "On")
                                    : QCoreApplication::translate("ghostnote::app::MixLane", "Off");
    case core::ParameterUnit::Hertz:
        if (v >= 1000.0) {
            return trimNumber(v / 1000.0, v >= 10000.0 ? 1 : 2) + QStringLiteral(" kHz");
        }
        return trimNumber(v, v < 100.0 ? 1 : 0) + QStringLiteral(" Hz");
    case core::ParameterUnit::Quality:
        return QStringLiteral("Q ") + trimNumber(v, v >= 10.0 ? 1 : 2);
    case core::ParameterUnit::Choice: {
        if (spec.choices.empty()) {
            return QString::number(std::llround(v));
        }
        const auto idx = std::clamp<long long>(std::llround(v), 0,
                                               static_cast<long long>(spec.choices.size()) - 1);
        return translateChoice(spec.choices[static_cast<std::size_t>(idx)]);
    }
    case core::ParameterUnit::Milliseconds:
        return (v < 10.0 ? trimNumber(v, 1) : QString::number(std::llround(v))) +
               QStringLiteral(" ms");
    case core::ParameterUnit::Seconds:
        return trimNumber(v, v < 10.0 ? 2 : 1) + QStringLiteral(" s");
    case core::ParameterUnit::Semitones:
        return (v > 0.0 ? QStringLiteral("+") : QString()) + trimNumber(v, 1) +
               QStringLiteral(" st");
    case core::ParameterUnit::Ratio:
        if (std::isinf(v) && v > 0.0) {
            return QStringLiteral("\u221E:1");
        }
        return QString::number(v, 'f', 1) + QStringLiteral(":1");
    }
    return trimNumber(v, 2);
}

QString withLocalDecimals(QString text) {
    const QString sign = QLocale().decimalPoint();
    if (sign == QLatin1String(".")) {
        return text;
    }
    for (qsizetype i = text.size() - 2; i > 0; --i) {
        if (text[i] == QLatin1Char('.') && text[i - 1].isDigit() && text[i + 1].isDigit()) {
            text.replace(i, 1, sign);
        }
    }
    return text;
}

std::optional<double> parseEffectValue(const core::EffectParameter& spec, const QString& text,
                                       const core::ValueReading& reading) {
    const QString typed = text.trimmed();
    if (typed.isEmpty()) {
        return std::nullopt;
    }
    if (spec.unit == core::ParameterUnit::Switch) {
        for (const double value : {0.0, 1.0}) {
            if (typed.compare(formatEffectValue(spec, value), Qt::CaseInsensitive) == 0) {
                return value;
            }
        }
    } else if (spec.unit == core::ParameterUnit::Choice) {
        for (std::size_t c = 0; c < spec.choices.size(); ++c) {
            if (typed.compare(translateChoice(spec.choices[c]), Qt::CaseInsensitive) == 0) {
                return static_cast<double>(c);
            }
        }
    }
    const std::optional<double> read =
        core::parseParameterValue(spec, typed.toStdString(), reading);
    if (!read || std::isnan(*read)) {
        return std::nullopt;
    }
    return effectLaneClampValue(spec, *read);
}

QString formatEffectName(core::EffectKind kind) {
    const std::string_view key = core::nameOf(kind);
    const auto found = std::ranges::find(kEffectKindNames, key, &Translation::key);
    return found == kEffectKindNames.end()
               ? titleCaseFallback(key)
               : QCoreApplication::translate("ghostnote::app::MixLane", found->text);
}

namespace {

// The word of parameter `paramIndex` of `kind` that names it: its identifier,
// without the group ("band3-") it repeats under.
std::string_view paramField(core::EffectKind kind, std::size_t paramIndex) noexcept {
    const std::string_view raw = core::effectParameters(kind)[paramIndex].name;
    const core::RepeatedParameters repeated = core::repeatedParameters(kind);
    if (repeated.count > 0 && paramIndex >= repeated.first &&
        paramIndex < repeated.first + (repeated.size * repeated.count)) {
        const std::size_t dash = raw.find('-');
        return dash != std::string_view::npos ? raw.substr(dash + 1) : raw;
    }
    return raw;
}

} // namespace

bool effectNamed(core::EffectKind kind) noexcept {
    return std::ranges::find(kEffectKindNames, core::nameOf(kind), &Translation::key) !=
           kEffectKindNames.end();
}

bool effectChoiceNamed(std::string_view choice) noexcept {
    return std::ranges::find(kChoiceNames, choice, &Translation::key) != kChoiceNames.end();
}

bool effectParamNamed(core::EffectKind kind, std::size_t paramIndex) noexcept {
    return paramIndex < core::effectParameters(kind).size() &&
           std::ranges::find(kEffectParamNames, paramField(kind, paramIndex), &Translation::key) !=
               kEffectParamNames.end();
}

QString formatEffectParamName(core::EffectKind kind, std::size_t paramIndex) {
    const std::span<const core::EffectParameter> params = core::effectParameters(kind);
    if (paramIndex >= params.size()) {
        return {};
    }
    const core::RepeatedParameters repeated = core::repeatedParameters(kind);
    const std::string_view field = paramField(kind, paramIndex);
    if (repeated.count > 0 && paramIndex >= repeated.first &&
        paramIndex < repeated.first + (repeated.size * repeated.count)) {
        const std::size_t band = (paramIndex - repeated.first) / repeated.size;
        const QString groupPrefix =
            repeated.prefix == "band"
                ? QCoreApplication::translate("ghostnote::app::MixLane", "Band %1")
                      .arg(static_cast<int>(band + 1))
                : QStringLiteral("%1 %2")
                      .arg(titleCaseFallback(repeated.prefix))
                      .arg(static_cast<int>(band + 1));
        return QStringLiteral("%1 %2").arg(groupPrefix, translateParamField(kind, field));
    }
    return translateParamField(kind, field);
}

QString formatEffectFieldName(core::EffectKind kind, std::size_t paramIndex) {
    return paramIndex < core::effectParameters(kind).size()
               ? translateParamField(kind, paramField(kind, paramIndex))
               : QString();
}

std::optional<std::size_t> hitMixLanePoint(const MixLaneGeometry& geometry, double x, double y,
                                           double radius) noexcept {
    if (!std::isfinite(x) || !std::isfinite(y) || !(radius >= 0.0)) {
        return std::nullopt;
    }
    const double maxDistSq = radius * radius;
    double bestDistSq = std::numeric_limits<double>::infinity();
    std::optional<std::size_t> best;
    for (std::size_t i = 0; i < geometry.points.size(); ++i) {
        const double dx = geometry.points[i].pos.x() - x;
        const double dy = geometry.points[i].pos.y() - y;
        const double distSq = dx * dx + dy * dy;
        if (distSq <= maxDistSq && distSq < bestDistSq) {
            bestDistSq = distSq;
            best = i;
        }
    }
    return best;
}

} // namespace ghostnote::app
