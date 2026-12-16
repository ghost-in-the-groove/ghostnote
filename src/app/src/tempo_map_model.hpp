// SPDX-License-Identifier: AGPL-3.0-or-later
// Written tempo map snapshot and formatting helpers for the transport BPM
// popover (SE-22), kept free of QML so the model logic is tested directly.
#pragma once

#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/song.hpp>

#include <QString>

#include <cstdint>
#include <optional>
#include <vector>

namespace ghostnote::app {

/// How a tempo point moves toward the next written point.
enum class TempoTransition : std::uint8_t {
    Hold,
    Accelerando,
    Ritardando,
};

/// Inclusive 0-based written measure bounds when dragging a point horizontally.
struct TempoPointDragBounds {
    int minMeasure = 0;
    int maxMeasure = 0;

    friend bool operator==(const TempoPointDragBounds&, const TempoPointDragBounds&) = default;
};

/// Lightweight transient state of an in-progress graph drag before commit.
struct TempoDragPreview {
    bool active = false;
    int pointIndex = -1;
    int measure = 0;
    core::Fraction offset{};
    double bpm = 120.0;
};

/// One visual curve span between consecutive written tempo points (or song end).
struct TempoCurveSegment {
    double startPosition = 0.0;
    double endPosition = 0.0;
    double startBpm = 120.0;
    double endBpm = 120.0;
    TempoTransition transition = TempoTransition::Hold;
    bool gradual = false;
    bool preview = false;

    friend bool operator==(const TempoCurveSegment&, const TempoCurveSegment&) = default;
};

/// One written tempo mark in the song.
struct TempoMapPoint {
    int measure = 0; // 0-based written measure
    core::Fraction offset{};
    double position = 0.0; // cumulative written position in whole notes
    double bpm = 120.0;
    double wholesPerSecond = 0.5;
    int beatDenominator = 4;
    bool dotted = false;
    bool gradual = false;
    bool first = false;
    TempoTransition transition = TempoTransition::Hold;
    int playCount = 1; // how many times `measure` plays in playOrder()
};

/// Written tempo map of a song, built in a single pass over its measures.
struct TempoMapSnapshot {
    int measureCount = 0;
    double totalLength = 0.0;
    double minBpm = 120.0;
    double maxBpm = 120.0;
    bool hasRepeats = false;
    std::vector<double> measureStarts{0.0}; // size measureCount + 1
    std::vector<TempoMapPoint> points;
};

/// Extracts the written tempo points and measure positions of `song` in one pass.
[[nodiscard]] TempoMapSnapshot buildTempoMapSnapshot(const core::Song& song);

/// Effective playback BPM for `writtenBpm` at `speedPercent` (25 to 200).
[[nodiscard]] double effectiveTempoBpm(double writtenBpm, int speedPercent) noexcept;

/// Index of the point in force at the start of written `measure`, or -1 when
/// the snapshot has no points.
[[nodiscard]] int activeTempoPointIndex(const TempoMapSnapshot& snapshot, int measure) noexcept;

/// Pointer to the active point at written `measure`, or nullptr when empty.
[[nodiscard]] const TempoMapPoint* tempoPointAtMeasure(const TempoMapSnapshot& snapshot,
                                                       int measure) noexcept;

/// Formats `bpm` as an integer when whole, else with one decimal place.
[[nodiscard]] QString formatTempoBpm(double bpm);

/// 1-based measure label, appending "+ n/d" when a mid-measure offset is present.
[[nodiscard]] QString measurePositionLabel(int measure, const core::Fraction& offset);

/// Localised name of a metronome beat unit (e.g. "Quarter note", "Dotted quarter note").
[[nodiscard]] QString beatUnitLabel(int denominator, bool dotted);

/// SMuFL metronome glyph(s) for a beat unit and optional augmentation dot.
[[nodiscard]] QString beatUnitSymbol(int denominator, bool dotted);

/// Stable lowercase identifier for `transition` ("hold", "accelerando", "ritardando").
[[nodiscard]] QString transitionKey(TempoTransition transition);

/// Localised transition label ("Hold", "Accelerando", "Ritardando").
[[nodiscard]] QString transitionLabel(TempoTransition transition);

/// Short musical direction shown on gradual segments ("accel.", "rit.", or empty).
[[nodiscard]] QString transitionShortLabel(TempoTransition transition);

/// Classifies the transition between consecutive written tempo points using ADR-0082 speeds.
[[nodiscard]] TempoTransition classifyTempoTransition(bool gradual, double fromWholesPerSecond,
                                                      double toWholesPerSecond) noexcept;

/// Valid 0-based measure range for dragging `pointIndex` without crossing neighbors.
[[nodiscard]] TempoPointDragBounds tempoPointDragBounds(const TempoMapSnapshot& snapshot,
                                                        int pointIndex) noexcept;

/// Applies `preview` onto a copy of `snapshot` without rebuilding or touching `core::Song`.
[[nodiscard]] TempoMapSnapshot applyTempoDragPreview(const TempoMapSnapshot& snapshot,
                                                     const TempoDragPreview& preview);

/// Builds draw-ready step and gradual curve segments from `snapshot` and optional `preview`.
[[nodiscard]] std::vector<TempoCurveSegment>
buildTempoCurveSegments(const TempoMapSnapshot& snapshot, const TempoDragPreview& preview = {});

/// Standard metronome beat-unit choice for the tempo editor table.
struct TempoBeatUnitOption {
    int denominator = 4;
    bool dotted = false;
};

/// Ordered list of standard beat-unit options presented by the tempo editor.
[[nodiscard]] const std::vector<TempoBeatUnitOption>& standardTempoBeatUnits();

/// Parses numeric BPM text ('.' or ',' decimal separator) within core::Tempo limits.
[[nodiscard]] std::optional<double> parseTempoBpmInput(const QString& text);

/// Parses a strict 1-based measure number (>= 1).
[[nodiscard]] std::optional<int> parseMeasureNumberInput(const QString& text);

} // namespace ghostnote::app
